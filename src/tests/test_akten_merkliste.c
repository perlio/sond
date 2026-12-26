/*
 sond (test_akten_merkliste.c) - Akten, Beweisstücke, Unterlagen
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

/*
 * Merkliste der Akten (sond_akten.c): Zustand (aktiv, abgelegt, archiviert) bleibt für die Arbeit
 * ohne Server erhalten. Archivierte Akten haben keine Library mehr und kommen aus der Merkliste;
 * liegt die Library trotz "archiviert" vor, ist der Stand veraltet.
 */

#include <glib.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/sond_akten.h"

static SondAkteEintrag* finde(GPtrArray *liste, const gchar *lib) {
	for (guint i = 0; i < liste->len; i++) {
		SondAkteEintrag *e = g_ptr_array_index(liste, i);

		if (!g_strcmp0(e->library_name, lib))
			return e;
	}

	return NULL;
}

static void test_zustand_im_scan(void) {
	gchar *root = g_dir_make_tmp("akten_XXXXXX", NULL);
	gchar *kat = g_build_filename(root, "Für meine Gruppen", NULL);
	gchar *ml = g_build_filename(root, "akten.json", NULL);
	gchar *l4 = g_build_filename(kat, "2026-4", NULL);
	gchar *l6 = g_build_filename(kat, "2026-6", NULL);
	//alter Ordner außerhalb der Gruppen-Bibliotheken: zählt nicht
	gchar *alt = g_build_filename(root, "Meine Bibliotheken", "2026-9", NULL);
	GPtrArray *liste = NULL;
	SondAkteEintrag *e = NULL;

	g_assert_cmpint(g_mkdir_with_parents(l4, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(l6, 0700), ==, 0);
	g_assert_cmpint(g_mkdir_with_parents(alt, 0700), ==, 0);

	sond_akten_merken(ml, "2026-4", "Müller ./. Meier", "Kaufvertrag");
	sond_akten_zustand_merken(ml, "2026-4", SOND_AKTE_ZUSTAND_ABGELEGT, NULL);
	//archiviert, keine Library mehr
	sond_akten_merken(ml, "2026-5", "Schulz", "Miete");
	sond_akten_zustand_merken(ml, "2026-5", SOND_AKTE_ZUSTAND_ARCHIVIERT, "A-2026-1");
	//archiviert gemerkt, die Library liegt aber vor: veralteter Stand
	sond_akten_zustand_merken(ml, "2026-6", SOND_AKTE_ZUSTAND_ARCHIVIERT, "A-2026-2");

	liste = sond_akten_scan(root, ml, NULL);
	g_assert_nonnull(liste);

	e = finde(liste, "2026-4");
	g_assert_nonnull(e);
	g_assert_cmpint(e->zustand, ==, SOND_AKTE_ZUSTAND_ABGELEGT);
	g_assert_nonnull(e->library_dir);
	g_assert_cmpstr(e->bezeichnung, ==, "Müller ./. Meier");

	e = finde(liste, "2026-5");
	g_assert_nonnull(e);
	g_assert_cmpint(e->zustand, ==, SOND_AKTE_ZUSTAND_ARCHIVIERT);
	g_assert_null(e->library_dir);
	g_assert_cmpstr(e->archiv, ==, "A-2026-1");
	g_assert_cmpstr(e->bezeichnung, ==, "Schulz");

	e = finde(liste, "2026-6");
	g_assert_nonnull(e);
	g_assert_cmpint(e->zustand, ==, SOND_AKTE_ZUSTAND_UNBEKANNT);
	g_assert_nonnull(e->library_dir);

	g_assert_null(finde(liste, "2026-9"));

	g_ptr_array_unref(liste);
	g_free(alt);
	g_free(l4);
	g_free(l6);
	g_free(kat);
	g_free(ml);
	g_free(root);
}

static void test_zustand_wird_ersetzt_und_nicht_angelegt_nicht_gemerkt(void) {
	gchar *root = g_dir_make_tmp("akten_XXXXXX", NULL);
	gchar *kat = g_build_filename(root, "Shared with groups", NULL);
	gchar *ml = g_build_filename(root, "akten.json", NULL);
	gchar *l7 = g_build_filename(kat, "2026-7", NULL);
	GPtrArray *liste = NULL;

	g_assert_cmpint(g_mkdir_with_parents(l7, 0700), ==, 0);

	sond_akten_merken(ml, "2026-7", "Test", "");
	sond_akten_zustand_merken(ml, "2026-7", SOND_AKTE_ZUSTAND_ABGELEGT, NULL);
	sond_akten_zustand_merken(ml, "2026-7", SOND_AKTE_ZUSTAND_AKTIV, NULL);
	sond_akten_zustand_merken(ml, "2026-8", SOND_AKTE_ZUSTAND_NICHT_ANGELEGT, NULL);

	liste = sond_akten_scan(root, ml, NULL);
	g_assert_cmpint(finde(liste, "2026-7")->zustand, ==, SOND_AKTE_ZUSTAND_AKTIV);
	g_assert_null(finde(liste, "2026-8"));

	g_ptr_array_unref(liste);
	g_free(l7);
	g_free(kat);
	g_free(ml);
	g_free(root);
}

void test_akten_merkliste_register(void) {
	g_test_add_func("/akten_merkliste/zustand_im_scan", test_zustand_im_scan);
	g_test_add_func("/akten_merkliste/zustand_ersetzt", test_zustand_wird_ersetzt_und_nicht_angelegt_nicht_gemerkt);
}
