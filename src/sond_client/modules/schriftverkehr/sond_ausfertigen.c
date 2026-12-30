/*
 sond (sond_ausfertigen.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_ausfertigen.h"

#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include "../sond_odt.h"

gchar* sond_ausfertigen_soffice(void) {
#ifdef G_OS_WIN32
	/* feste Pfade als Rückfall: eine MSYS2-Shell reicht die Variablen nicht weiter */
	const gchar *wurzeln[] = { g_getenv("ProgramFiles"), g_getenv("ProgramFiles(x86)"),
			"C:\\Program Files", "C:\\Program Files (x86)" };

	for (guint i = 0; i < G_N_ELEMENTS(wurzeln); i++) {
		const gchar *wurzel = wurzeln[i];
		gchar *pfad = NULL;

		if (!wurzel)
			continue;
		pfad = g_build_filename(wurzel, "LibreOffice", "program", "soffice.exe", NULL);
		if (g_file_test(pfad, G_FILE_TEST_IS_REGULAR))
			return pfad;
		g_free(pfad);
	}
#endif

	return g_find_program_in_path("soffice");
}

gboolean sond_ausfertigen_offen(const gchar *odt) {
	g_autofree gchar *dir = g_path_get_dirname(odt);
	g_autofree gchar *name = g_path_get_basename(odt);
	g_autofree gchar *sperre = g_strconcat(".~lock.", name, "#", NULL);
	g_autofree gchar *pfad = g_build_filename(dir, sperre, NULL);

	return g_file_test(pfad, G_FILE_TEST_EXISTS);
}

typedef struct {
	const gchar *datum, *vermerk;
} Ausfuellen;

static gchar* datum_wert(const gchar *name, gpointer data) {
	const Ausfuellen *a = data;

	if (strcmp(name, "datum") == 0)
		return g_strdup(a->datum);
	if (strcmp(name, "vermerk") == 0)
		return g_strdup(a->vermerk ? a->vermerk : "");

	return NULL;
}

typedef struct {
	const gchar *name;
	gboolean da;
} Suche;

static gchar* merken(const gchar *name, gpointer data) {
	Suche *s = data;

	if (strcmp(name, s->name) == 0)
		s->da = TRUE;

	return NULL;            /* alles bleibt stehen */
}

static gboolean kopieren(const gchar *von, const gchar *nach, GError **error) {
	g_autoptr(GFile) a = g_file_new_for_path(von);
	g_autoptr(GFile) b = g_file_new_for_path(nach);

	return g_file_copy(a, b, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
}

/* eigenes Profil: ein geöffnetes LibreOffice stört sonst die Umwandlung */
static gchar* profil_argument(void) {
	g_autofree gchar *dir = g_build_filename(g_get_user_cache_dir(), "sond", "soffice", NULL);
	g_autofree gchar *uri = g_filename_to_uri(dir, NULL, NULL);

	return g_strconcat("-env:UserInstallation=", uri, NULL);
}

static gboolean umwandeln(const gchar *soffice, const gchar *dir, const gchar *odt,
		GError **error) {
	g_autofree gchar *profil = profil_argument();
	const gchar *argv[] = { soffice, profil, "--headless", "--norestore", "--convert-to", "pdf",
			"--outdir", dir, odt, NULL };
	gint status = 0;

	if (!g_spawn_sync(NULL, (gchar**) argv, NULL,
			G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL,
			&status, error))
		return FALSE;

	return g_spawn_check_wait_status(status, error);
}

/* den Arbeitsordner samt Inhalt entfernen */
static void aufraeumen(const gchar *dir) {
	GDir *d = g_dir_open(dir, 0, NULL);
	const gchar *name = NULL;

	while (d && (name = g_dir_read_name(d))) {
		g_autofree gchar *pfad = g_build_filename(dir, name, NULL);

		g_remove(pfad);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(dir);
}

gboolean sond_ausfertigen_hat_feld(const gchar *odt, const gchar *name) {
	Suche suche = { name, FALSE };
	SondOdtFuellung fuellung = { merken, NULL, NULL, NULL, &suche };
	g_autofree gchar *dir = g_dir_make_tmp("sond-feld-XXXXXX", NULL);
	g_autofree gchar *kopie = dir ? g_build_filename(dir, "f.odt", NULL) : NULL;

	if (!dir)
		return FALSE;
	sond_odt_erstellen(odt, kopie, &fuellung, NULL);
	aufraeumen(dir);

	return suche.da;
}

gboolean sond_ausfertigen_pdf(const gchar *odt, const gchar *datum, const gchar *vermerk,
		const gchar *ziel, GError **error) {
	g_autofree gchar *soffice = sond_ausfertigen_soffice();
	g_autofree gchar *dir = NULL, *arbeit = NULL, *pdf = NULL;
	Ausfuellen werte = { datum, vermerk };
	SondOdtFuellung fuellung = { datum_wert, NULL, NULL, NULL, &werte };
	gboolean ok = FALSE;

	if (!soffice) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				"LibreOffice ist nicht gefunden worden.");

		return FALSE;
	}
	if (g_file_test(ziel, G_FILE_TEST_EXISTS)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "'%s' ist schon vorhanden.", ziel);

		return FALSE;
	}
	dir = g_dir_make_tmp("sond-pdf-XXXXXX", error);
	if (!dir)
		return FALSE;
	/* schlichte Namen, unabhängig vom Namen des Schreibens */
	arbeit = g_build_filename(dir, "schreiben.odt", NULL);
	pdf = g_build_filename(dir, "schreiben.pdf", NULL);
	if (sond_odt_erstellen(odt, arbeit, &fuellung, error)
			&& umwandeln(soffice, dir, arbeit, error)) {
		if (!g_file_test(pdf, G_FILE_TEST_IS_REGULAR))
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"LibreOffice hat keine PDF-Datei erzeugt.");
		else
			ok = kopieren(pdf, ziel, error);
	}
	aufraeumen(dir);

	return ok;
}
