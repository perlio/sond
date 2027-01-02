/*
 sond (test_sond_akten.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

/*
 sond (test_sond_akten.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

/* Lokale Kopie der Aktenliste und die Suche darin */

#include <glib.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/sond_akten_db.h"

static SondAkteEintrag* akte(gint64 id, guint lfd, guint year, const gchar *kurzb,
		const gchar *ggstd) {
	SondAkteEintrag *a = g_new0(SondAkteEintrag, 1);

	a->id = id;
	a->lfd_nr = lfd;
	a->year = year;
	a->bezeichnung = g_strdup(kurzb);
	a->gegenstand = g_strdup(ggstd);
	a->zustand = SOND_AKTE_ZUSTAND_AKTIV;

	return a;
}

static gchar* pfad_neu(gchar **dir) {
	*dir = g_dir_make_tmp("sond-akten-XXXXXX", NULL);

	return g_build_filename(*dir, "sond", "kopie.db", NULL);
}

static void aufraeumen(const gchar *dir, const gchar *pfad) {
	g_autofree gchar *sond = g_path_get_dirname(pfad);

	g_remove(pfad);
	g_rmdir(sond);
	g_rmdir(dir);
}

static GPtrArray* lesen(const gchar *pfad) {
	GError *error = NULL;
	GPtrArray *akten = sond_akten_db_lesen(pfad, &error);

	g_assert_no_error(error);

	return akten;
}

static void test_ersetzen_setzen_loeschen(void) {
	g_autofree gchar *dir = NULL;
	g_autofree gchar *pfad = pfad_neu(&dir);
	g_autoptr(GPtrArray) akten = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_akte_eintrag_free);
	SondAkteEintrag *a = NULL, *erste = NULL;
	GPtrArray *da = lesen(pfad);

	g_assert_cmpuint(da->len, ==, 0);
	g_ptr_array_unref(da);

	g_ptr_array_add(akten, akte(5, 3, 2026, "Meier ./. Müller", NULL));
	g_ptr_array_add(akten, akte(6, 1, 2027, "Schulz", "Miete"));
	g_assert_true(sond_akten_db_ersetzen(pfad, akten, NULL));

	/* neueste zuerst */
	da = lesen(pfad);
	g_assert_cmpuint(da->len, ==, 2);
	erste = g_ptr_array_index(da, 0);
	g_assert_cmpint(erste->id, ==, 6);
	g_assert_cmpstr(erste->library_name, ==, "2027-1");
	g_assert_cmpstr(erste->gegenstand, ==, "Miete");
	g_ptr_array_unref(da);

	a = akte(5, 3, 2026, "Meier ./. Maier", "Kauf");
	a->zustand = SOND_AKTE_ZUSTAND_ARCHIVIERT;
	a->archiv = g_strdup("archiv-2026");
	a->sb = g_strdup("PK, AB");
	a->ablnr = g_strdup("2027-4");
	g_assert_true(sond_akten_db_setzen(pfad, a, NULL));
	sond_akte_eintrag_free(a);
	g_assert_true(sond_akten_db_loeschen(pfad, 6, NULL));

	da = lesen(pfad);
	g_assert_cmpuint(da->len, ==, 1);
	erste = g_ptr_array_index(da, 0);
	g_assert_cmpstr(erste->bezeichnung, ==, "Meier ./. Maier");
	g_assert_cmpint(erste->zustand, ==, SOND_AKTE_ZUSTAND_ARCHIVIERT);
	g_assert_cmpstr(erste->archiv, ==, "archiv-2026");
	g_assert_cmpstr(erste->sb, ==, "PK, AB");
	g_assert_cmpstr(erste->ablnr, ==, "2027-4");
	g_ptr_array_unref(da);

	/* eine neue vollständige Liste ersetzt alles */
	g_ptr_array_set_size(akten, 0);
	g_assert_true(sond_akten_db_ersetzen(pfad, akten, NULL));
	da = lesen(pfad);
	g_assert_cmpuint(da->len, ==, 0);
	g_ptr_array_unref(da);
	aufraeumen(dir, pfad);
}

static guint treffer(GPtrArray *alle, const gchar *text) {
	GPtrArray *t = sond_akten_suchen(alle, text);
	guint n = t->len;

	g_ptr_array_unref(t);

	return n;
}

static void test_suchen(void) {
	g_autoptr(GPtrArray) alle = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_akte_eintrag_free);

	g_ptr_array_add(alle, akte(1, 23, 2026, "Meier ./. Müller", "Kündigung"));
	g_ptr_array_add(alle, akte(2, 23, 2027, "Schulz", NULL));
	for (guint i = 0; i < alle->len; i++) {
		SondAkteEintrag *a = g_ptr_array_index(alle, i);

		a->library_name = sond_akten_library_name(a->lfd_nr, a->year);
	}
	g_assert_cmpuint(treffer(alle, "23/26"), ==, 1);
	g_assert_cmpuint(treffer(alle, "2327"), ==, 1);
	g_assert_cmpuint(treffer(alle, "23"), ==, 2);
	g_assert_cmpuint(treffer(alle, "müller kündig"), ==, 1);
	g_assert_cmpuint(treffer(alle, "Huber"), ==, 0);
}

void test_sond_akten_register(void) {
	g_test_add_func("/sond_akten/kopie", test_ersetzen_setzen_loeschen);
	g_test_add_func("/sond_akten/suchen", test_suchen);
}
