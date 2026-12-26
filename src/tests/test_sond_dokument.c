/*
 sond (test_sond_dokument.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/schriftverkehr/sond_dokument.h"

static SondDokument* beispiel(void) {
    SondDokument *d = sond_dokument_new();

    d->art = g_strdup("Schreiben");
    d->datum = g_strdup("2026-12-25");
    d->betreff = g_strdup("Klage wegen Miete");
    sond_dokument_datei_anhaengen(d, "Schriftverkehr/2026-12-25 Amtsgericht.odt");
    d->an_id = 42;
    d->an_name = g_strdup("Amtsgericht Musterstadt");
    d->anschrift = g_strdup("Amtsgericht Musterstadt\nMusterweg 1\n53111 Bonn");

    return d;
}

static void test_dateiname(void) {
    g_autofree gchar *a = sond_dokument_dateiname("2026-12-25", "Max Muster", "Az. 1/26: Klage?");
    g_autofree gchar *b = sond_dokument_dateiname("2026-12-25", "", NULL);
    g_autofree gchar *lang = g_strnfill(200, 'x');
    g_autofree gchar *c = sond_dokument_dateiname("2026-12-25", lang, lang);

    g_assert_cmpstr(a, ==, "2026-12-25 Max Muster - Az. 1_26_ Klage_.odt");
    g_assert_cmpstr(b, ==, "2026-12-25.odt");
    g_assert_cmpuint(strlen(c), <, 140);
}

static void test_knoten(void) {
    SondDokument *d = beispiel();
    SondGraphNode *node = sond_graph_node_new();
    SondDokument *e = NULL;

    sond_dokument_in_knoten(d, node);
    e = sond_dokument_aus_knoten(node);
    g_assert_cmpstr(e->kennung, ==, d->kennung);
    g_assert_cmpstr(e->richtung, ==, "ausgang");
    g_assert_cmpstr(e->stand, ==, "entwurf");
    g_assert_cmpstr(e->betreff, ==, d->betreff);
    g_assert_cmpstr(e->dateien[0], ==, d->dateien[0]);
    g_assert_null(e->dateien[1]);
    g_assert_null(e->korb);

    sond_dokument_free(e);
    sond_dokument_free(d);
    g_object_unref(node);
}

static void test_zettel(void) {
    GError *error = NULL;
    g_autofree gchar *dir = g_dir_make_tmp("sond-dok-XXXXXX", &error);
    g_autofree gchar *pfad = NULL, *unter = NULL, *sond = NULL, *vorgang = NULL;
    SondDokument *d = beispiel();
    SondDokument *e = NULL;

    g_assert_no_error(error);
    pfad = sond_dokument_zettel_schreiben(d, dir, "angelegt", "kr", NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(pfad);
    e = sond_dokument_zettel_lesen(pfad, &vorgang, NULL, &error);
    g_assert_no_error(error);
    g_assert_cmpstr(vorgang, ==, "angelegt");
    g_assert_cmpstr(e->kennung, ==, d->kennung);
    g_assert_cmpstr(e->anschrift, ==, d->anschrift);
    g_assert_cmpint(e->an_id, ==, 42);

    g_remove(pfad);
    unter = g_path_get_dirname(pfad);
    g_rmdir(unter);
    sond = g_path_get_dirname(unter);
    g_rmdir(sond);
    g_rmdir(dir);
    sond_dokument_free(e);
    sond_dokument_free(d);
}

static void test_eingang(void) {
    GError *error = NULL;
    g_autofree gchar *dir = g_dir_make_tmp("sond-dok-XXXXXX", &error);
    g_autofree gchar *pfad = NULL, *unter = NULL, *sond = NULL;
    SondDokument *d = sond_dokument_eingang_new();
    SondDokument *e = NULL;
    SondGraphNode *node = sond_graph_node_new();
    GPtrArray *punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
    GPtrArray *gelesen = NULL;
    SondVerfuegung *v = NULL;

    g_assert_no_error(error);
    d->datum = g_strdup("2026-12-24");
    d->weg = g_strdup("beA");
    d->von_name = g_strdup("Amtsgericht Musterstadt");
    sond_dokument_datei_anhaengen(d, "Anschreiben.pdf");
    sond_dokument_datei_anhaengen(d, "Ermittlungsakte.zip");

    sond_dokument_in_knoten(d, node);
    e = sond_dokument_aus_knoten(node);
    g_assert_cmpstr(e->richtung, ==, "eingang");
    g_assert_cmpstr(e->korb, ==, SOND_DOKUMENT_ZU_VERFUEGEN);
    g_assert_cmpstr(e->von_name, ==, d->von_name);
    g_assert_cmpuint(g_strv_length(e->dateien), ==, 2);
    g_assert_cmpstr(e->dateien[1], ==, "Ermittlungsakte.zip");
    sond_dokument_free(e);

    g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_ZU_DEN_AKTEN, NULL));
    v = sond_verfuegung_new(SOND_VERFUEGUNG_DURCHSCHRIFT, SOND_VERFUEGUNG_SEKRETARIAT);
    v->text = g_strdup("mit Bitte um Stellungnahme");
    g_ptr_array_add(punkte, v);
    g_assert_cmpstr(((SondVerfuegung*) punkte->pdata[0])->stand, ==, SOND_VERFUEGUNG_AUSGEFUEHRT);
    g_assert_cmpstr(v->stand, ==, SOND_VERFUEGUNG_OFFEN);

    pfad = sond_dokument_zettel_schreiben(d, dir, "verfuegt", "kr", punkte, &error);
    g_assert_no_error(error);
    e = sond_dokument_zettel_lesen(pfad, NULL, &gelesen, &error);
    g_assert_no_error(error);
    g_assert_cmpuint(g_strv_length(e->dateien), ==, 2);
    g_assert_cmpuint(gelesen->len, ==, 2);
    v = g_ptr_array_index(gelesen, 1);
    g_assert_cmpstr(v->fuer, ==, "Sekretariat");
    g_assert_cmpstr(v->text, ==, "mit Bitte um Stellungnahme");
    {
        g_autofree gchar *zeile = sond_verfuegung_text(v);
        g_autofree gchar *akten = sond_verfuegung_text(g_ptr_array_index(gelesen, 0));

        g_assert_cmpstr(zeile, ==,
                "Durchschrift an Mandant: mit Bitte um Stellungnahme, Sekretariat (offen)");
        g_assert_cmpstr(akten, ==, "zu den Akten");
    }

    g_remove(pfad);
    unter = g_path_get_dirname(pfad);
    g_rmdir(unter);
    sond = g_path_get_dirname(unter);
    g_rmdir(sond);
    g_rmdir(dir);
    g_ptr_array_unref(gelesen);
    g_ptr_array_unref(punkte);
    g_object_unref(node);
    sond_dokument_free(e);
    sond_dokument_free(d);
}

static void test_offen_und_verlauf(void) {
    SondDokument *d = sond_dokument_eingang_new();
    GPtrArray *punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
    GHashTable *kuerzel = g_hash_table_new(g_str_hash, g_str_equal);
    SondVerfuegung *v = NULL;
    gboolean ueber = TRUE;

    d->datum = g_strdup("2026-12-20");
    d->weg = g_strdup("beA");
    {
        g_autofree gchar *t = sond_dokument_offen_text(d, NULL, "2026-12-26", &ueber);

        g_assert_cmpstr(t, ==, "zu verfügen");
        g_assert_false(ueber);
    }

    g_clear_pointer(&d->korb, g_free);
    g_assert_null(sond_dokument_offen_text(d, NULL, NULL, NULL));

    d->verfuegt_am = g_strdup("2026-12-21");
    d->verfuegt_von = g_strdup("name@example.org");
    g_hash_table_insert(kuerzel, "name@example.org", "KR");
    g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_ZU_DEN_AKTEN, NULL));
    v = sond_verfuegung_new(SOND_VERFUEGUNG_DURCHSCHRIFT, SOND_VERFUEGUNG_SEKRETARIAT);
    v->faellig = g_strdup("2026-12-23");
    g_ptr_array_add(punkte, v);
    {
        g_autofree gchar *t = sond_dokument_offen_text(d, punkte, "2026-12-26", &ueber);

        g_assert_cmpstr(t, ==,
                "offen: Durchschrift an Mandant (Sekretariat, bis 23.12.2026)");
        g_assert_true(ueber);
    }

    g_free(v->stand);
    v->stand = g_strdup(SOND_VERFUEGUNG_AUSGEFUEHRT);
    v->ausgefuehrt_am = g_strdup("2026-12-22");
    v->ausgefuehrt_von = g_strdup("name@example.org");
    g_assert_null(sond_dokument_offen_text(d, punkte, "2026-12-26", NULL));
    {
        g_autofree gchar *t = sond_dokument_verlauf(d, punkte, kuerzel);

        g_assert_cmpstr(t, ==,
                "Eingegangen 20.12.2026 per beA\n"
                "Verfügt 21.12.2026 von KR:\n"
                "  zu den Akten\n"
                "  Durchschrift an Mandant, Sekretariat, bis 23.12.2026 (ausgeführt 22.12.2026 von KR)");
    }
    /* die Kopie für die Anzeige hat den Punkt nicht geändert */
    g_assert_cmpstr(v->ausgefuehrt_von, ==, "name@example.org");

    g_hash_table_destroy(kuerzel);
    g_ptr_array_unref(punkte);
    sond_dokument_free(d);
}

void test_sond_dokument_register(void) {
    g_test_add_func("/sond_dokument/offen", test_offen_und_verlauf);
    g_test_add_func("/sond_dokument/eingang", test_eingang);
    g_test_add_func("/sond_dokument/dateiname", test_dateiname);
    g_test_add_func("/sond_dokument/knoten", test_knoten);
    g_test_add_func("/sond_dokument/zettel", test_zettel);
}
