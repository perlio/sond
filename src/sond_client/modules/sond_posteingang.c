/*
 sond (sond_posteingang.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026  pelo america

 This program is free software: you can redistribute it and/or modify
 it under the terms of the GNU Affero General Public License as
 published by the Free Software Foundation, either version 3 of the
 License, or (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU Affero General Public License for more details.

 You should have received a copy of the GNU Affero General Public License
 along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "sond_posteingang.h"

#include <string.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

void sond_post_datei_free(SondPostDatei *datei) {
	if (!datei)
		return;
	g_free(datei->pfad);
	g_free(datei);
}

/* Verstecktes, Sperrdateien und was noch geschrieben wird */
static gboolean uebergehen(const gchar *name) {
	g_autofree gchar *klein = g_ascii_strdown(name, -1);

	return name[0] == '.' || name[0] == '~'
			|| g_str_has_suffix(klein, ".tmp") || g_str_has_suffix(klein, ".part")
			|| g_str_has_suffix(klein, ".crdownload") || g_str_has_suffix(klein, ".partial")
			|| !strcmp(klein, "thumbs.db") || !strcmp(klein, "desktop.ini")
			|| !strcmp(klein, SOND_POSTEINGANG_ERLEDIGT);
}

/* was auch der Explorer nicht zeigt, etwa "Eigene Bilder" unter Documents */
static gboolean versteckt(const gchar *pfad) {
	g_autoptr(GFile) datei = g_file_new_for_path(pfad);
	g_autoptr(GFileInfo) info = g_file_query_info(datei, G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN,
			G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);

	return info && g_file_info_get_is_hidden(info);
}

static gint nach_zeit(gconstpointer a, gconstpointer b) {
	const SondPostDatei *x = *(SondPostDatei* const*) a, *y = *(SondPostDatei* const*) b;

	if (x->mtime != y->mtime)
		return x->mtime < y->mtime ? -1 : 1;

	return strcmp(x->pfad, y->pfad);
}

GPtrArray* sond_posteingang_lesen(const gchar *ordner, GError **error) {
	GDir *dir = g_dir_open(ordner, 0, error);
	GPtrArray *dateien = NULL;
	const gchar *name = NULL;

	if (!dir)
		return NULL;
	dateien = g_ptr_array_new_with_free_func((GDestroyNotify) sond_post_datei_free);
	while ((name = g_dir_read_name(dir))) {
		SondPostDatei *d = NULL;
		GStatBuf st;
		g_autofree gchar *pfad = NULL;

		if (uebergehen(name))
			continue;
		pfad = g_build_filename(ordner, name, NULL);
		if (versteckt(pfad) || g_stat(pfad, &st) != 0)
			continue;
		d = g_new0(SondPostDatei, 1);
		d->pfad = g_steal_pointer(&pfad);
		d->is_dir = g_file_test(d->pfad, G_FILE_TEST_IS_DIR);
		d->mtime = st.st_mtime;
		g_ptr_array_add(dateien, d);
	}
	g_dir_close(dir);
	g_ptr_array_sort(dateien, nach_zeit);

	return dateien;
}

const gchar* sond_posteingang_weg(const gchar *pfad) {
	g_autofree gchar *klein = g_ascii_strdown(pfad, -1);

	if (g_str_has_suffix(klein, ".zip"))
		return "beA";
	if (g_str_has_suffix(klein, ".eml"))
		return "E-Mail";

	return NULL;
}

gboolean sond_posteingang_liegt_in(const gchar *ordner, const gchar *pfad) {
	g_autofree gchar *eltern = g_path_get_dirname(pfad);
	g_autoptr(GFile) a = g_file_new_for_path(ordner);
	g_autoptr(GFile) b = g_file_new_for_path(eltern);

	return g_file_equal(a, b);
}

gboolean sond_posteingang_ablegen(const gchar *ordner, const gchar *pfad, GError **error) {
	g_autofree gchar *erledigt = g_build_filename(ordner, SOND_POSTEINGANG_ERLEDIGT, NULL);
	g_autofree gchar *name = g_path_get_basename(pfad);
	g_autofree gchar *ziel = g_build_filename(erledigt, name, NULL);
	const gchar *punkt = strrchr(name, '.');
	gint stamm = punkt && punkt != name && !g_file_test(pfad, G_FILE_TEST_IS_DIR) ?
			(gint) (punkt - name) : (gint) strlen(name);

	if (g_mkdir_with_parents(erledigt, 0700) != 0) {
		g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
				"Ordner \"%s\" nicht angelegt: %s", erledigt, g_strerror(errno));

		return FALSE;
	}
	for (guint i = 2; g_file_test(ziel, G_FILE_TEST_EXISTS); i++) {
		g_autofree gchar *neu = g_strdup_printf("%.*s (%u)%s", stamm, name, i, name + stamm);

		g_free(ziel);
		ziel = g_build_filename(erledigt, neu, NULL);
	}
	if (g_rename(pfad, ziel) != 0) {
		g_set_error(error, G_FILE_ERROR, g_file_error_from_errno(errno),
				"\"%s\" nicht verschoben: %s", name, g_strerror(errno));

		return FALSE;
	}

	return TRUE;
}

static gchar* merkdatei(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "posteingang_ordner", NULL);
}

gchar* sond_posteingang_ordner_laden(void) {
	g_autofree gchar *datei = merkdatei();
	gchar *inhalt = NULL;

	if (!g_file_get_contents(datei, &inhalt, NULL, NULL))
		return NULL;
	g_strstrip(inhalt);
	if (!*inhalt)
		g_clear_pointer(&inhalt, g_free);

	return inhalt;
}

void sond_posteingang_ordner_merken(const gchar *ordner) {
	g_autofree gchar *datei = merkdatei();
	g_autofree gchar *dir = g_path_get_dirname(datei);

	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(datei, ordner, -1, NULL);
}

static gchar* ausgeblendet_datei(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "posteingang_ausgeblendet", NULL);
}

GHashTable* sond_posteingang_ausgeblendet(void) {
	GHashTable *tabelle = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	g_autofree gchar *datei = ausgeblendet_datei();
	g_autofree gchar *inhalt = NULL;

	if (g_file_get_contents(datei, &inhalt, NULL, NULL)) {
		g_auto(GStrv) zeilen = g_strsplit(inhalt, "\n", -1);

		for (guint i = 0; zeilen[i]; i++)
			if (*g_strstrip(zeilen[i]))
				g_hash_table_add(tabelle, g_strdup(zeilen[i]));
	}

	return tabelle;
}

void sond_posteingang_ausblenden(const gchar *schluessel) {
	g_autofree gchar *datei = ausgeblendet_datei();
	g_autofree gchar *dir = g_path_get_dirname(datei);
	g_autofree gchar *alt = NULL;
	g_autofree gchar *neu = NULL;

	g_file_get_contents(datei, &alt, NULL, NULL);
	neu = g_strconcat(alt ? alt : "", schluessel, "\n", NULL);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(datei, neu, -1, NULL);
}

void sond_posteingang_alle_einblenden(void) {
	g_autofree gchar *datei = ausgeblendet_datei();

	g_remove(datei);
}
