/*
 Tests für den Posteingangsordner (sond_posteingang.c)
 */

#include <glib.h>
#include <glib/gstdio.h>
#ifdef G_OS_WIN32
#include <windows.h>
#endif

#include "../sond_client/modules/sond_posteingang.h"

static gchar* anlegen(const gchar *ordner, const gchar *name) {
	gchar *pfad = g_build_filename(ordner, name, NULL);

	g_assert_true(g_file_set_contents(pfad, "x", -1, NULL));

	return pfad;
}

static void entfernen(const gchar *pfad) {
	if (g_file_test(pfad, G_FILE_TEST_IS_DIR)) {
		GDir *dir = g_dir_open(pfad, 0, NULL);
		const gchar *name = NULL;

		while (dir && (name = g_dir_read_name(dir))) {
			g_autofree gchar *kind = g_build_filename(pfad, name, NULL);

			entfernen(kind);
		}
		if (dir)
			g_dir_close(dir);
	}
	g_remove(pfad);
}

static void test_lesen_und_ablegen(void) {
	g_autofree gchar *ordner = g_dir_make_tmp("sond-post-XXXXXX", NULL);
	g_autofree gchar *scan = anlegen(ordner, "Scan.pdf");
	g_autofree gchar *mappe = g_build_filename(ordner, "Akteneinsicht", NULL);
	g_autofree gchar *erledigt = g_build_filename(ordner, SOND_POSTEINGANG_ERLEDIGT, NULL);
	g_autofree gchar *zweite = g_build_filename(erledigt, "Scan (2).pdf", NULL);
	GPtrArray *dateien = NULL;

	g_free(anlegen(ordner, "halb.zip.crdownload"));
	g_free(anlegen(ordner, ".versteckt"));
	g_free(anlegen(ordner, "~$offen.docx"));
	g_assert_cmpint(g_mkdir(mappe, 0700), ==, 0);

	dateien = sond_posteingang_lesen(ordner, NULL);
	g_assert_cmpuint(dateien->len, ==, 2);
	g_ptr_array_unref(dateien);

	g_assert_true(sond_posteingang_liegt_in(ordner, scan));
	g_assert_false(sond_posteingang_liegt_in(mappe, scan));

	/* zweimal derselbe Name: nichts wird überschrieben */
	g_assert_true(sond_posteingang_ablegen(ordner, scan, NULL));
	g_free(anlegen(ordner, "Scan.pdf"));
	g_assert_true(sond_posteingang_ablegen(ordner, scan, NULL));
	g_assert_true(g_file_test(zweite, G_FILE_TEST_EXISTS));
	g_assert_true(sond_posteingang_ablegen(ordner, mappe, NULL));

	dateien = sond_posteingang_lesen(ordner, NULL);
	g_assert_cmpuint(dateien->len, ==, 0);
	g_ptr_array_unref(dateien);
	entfernen(ordner);
}

#ifdef G_OS_WIN32
static void test_versteckt(void) {
	g_autofree gchar *ordner = g_dir_make_tmp("sond-post-XXXXXX", NULL);
	g_autofree gchar *sichtbar = anlegen(ordner, "da.pdf");
	g_autofree gchar *geheim = anlegen(ordner, "Eigene Bilder");
	g_autofree gunichar2 *breit = g_utf8_to_utf16(geheim, -1, NULL, NULL, NULL);
	GPtrArray *dateien = NULL;

	g_assert_true(SetFileAttributesW((const wchar_t*) breit, FILE_ATTRIBUTE_HIDDEN));
	dateien = sond_posteingang_lesen(ordner, NULL);
	g_assert_cmpuint(dateien->len, ==, 1);
	g_ptr_array_unref(dateien);
	entfernen(ordner);
}
#endif

static void test_weg(void) {
	g_assert_cmpstr(sond_posteingang_weg("C:/x/Nachricht.ZIP"), ==, "beA");
	g_assert_cmpstr(sond_posteingang_weg("Re Termin.eml"), ==, "E-Mail");
	g_assert_null(sond_posteingang_weg("Scan.pdf"));
}

void test_sond_posteingang_register(void) {
	g_test_add_func("/sond_posteingang/lesen_und_ablegen", test_lesen_und_ablegen);
	g_test_add_func("/sond_posteingang/weg", test_weg);
#ifdef G_OS_WIN32
	g_test_add_func("/sond_posteingang/versteckt", test_versteckt);
#endif
}
