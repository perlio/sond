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
#include <gio/gio.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/schriftverkehr/sond_dokument.h"
#include "../sond_client/modules/schriftverkehr/sond_ausfertigen.h"
#include "../sond_client/modules/sond_odt.h"
#include "../sond_client/modules/schriftverkehr/sond_umzug.h"

static gchar* kein_wert(const gchar *name, gpointer data) {
    return NULL;
}

static SondDokument* beispiel(void) {
    SondDokument *d = sond_dokument_new();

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

    sond_dokument_anlage_anhaengen(d, 7, "Ausgang/x.pdf");
    sond_dokument_in_knoten(d, node);
    e = sond_dokument_aus_knoten(node);
    g_assert_cmpstr(e->kennung, ==, d->kennung);
    g_assert_cmpuint(d->anlagen->len, ==, 1);
    g_assert_null(e->anlagen);
    {
        g_autofree gchar *v = sond_dokument_verlauf(d, NULL, NULL);

        g_assert_true(g_str_has_suffix(v, "\nAnlage: Ausgang/x.pdf"));
    }
    g_assert_cmpstr(e->richtung, ==, "ausgang");
    g_assert_cmpstr(e->stand, ==, "entwurf");
    g_assert_cmpstr(e->betreff, ==, d->betreff);
    g_assert_cmpstr(sond_dokument_titel(e), ==, "Klage wegen Miete");
    {
        /* ohne Betreff, wie beim Eingang, heißt es wie die erste Datei */
        SondDokument *eingang = sond_dokument_eingang_new();

        sond_dokument_datei_anhaengen(eingang, "Eingang/2026-12-28/Urteil.pdf");
        g_assert_cmpstr(sond_dokument_titel(eingang), ==, "Urteil.pdf");
        sond_dokument_free(eingang);
    }
    g_assert_cmpstr(e->dateien[0], ==, d->dateien[0]);
    g_assert_null(e->dateien[1]);
    g_assert_null(e->neu);

    sond_dokument_free(e);
    sond_dokument_free(d);
    g_object_unref(node);
}

static void test_zustellung(void) {
    SondDokument *d = sond_dokument_eingang_new();
    SondDokument *e = NULL;
    SondGraphNode *node = sond_graph_node_new();
    gchar *text = NULL;

    g_assert_null(sond_dokument_zustellung_text(d));
    g_assert_false(sond_dokument_eb_offen(d));
    g_assert_null(sond_zustellung_wege(NULL));
    d->zustellung = g_strdup(SOND_ZUSTELLUNG_EB);
    g_assert_true(sond_dokument_eb_offen(d));
    text = sond_dokument_zustellung_text(d);
    g_assert_cmpstr(text, ==, "EB offen");
    g_free(text);
    d->zugestellt_am = g_strdup("2026-12-14");
    g_assert_false(sond_dokument_eb_offen(d));
    sond_dokument_in_knoten(d, node);
    e = sond_dokument_aus_knoten(node);
    text = sond_dokument_zustellung_text(e);
    g_assert_cmpstr(text, ==, "zugestellt 14.12.2026 (EB)");
    g_free(text);
    g_assert_true(g_strv_contains(sond_zustellung_wege(SOND_ZUSTELLUNG_EB), "beA"));
    g_assert_false(g_strv_contains(sond_zustellung_wege(SOND_ZUSTELLUNG_PZU), "beA"));
    sond_dokument_free(d);
    sond_dokument_free(e);
    g_object_unref(node);
}

static void test_eingang(void) {
    SondDokument *d = sond_dokument_eingang_new();
    SondDokument *e = NULL;
    SondGraphNode *node = sond_graph_node_new();
    GPtrArray *punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
    SondGraphNode *punkt = NULL;
    SondVerfuegung *gelesen = NULL;
    SondVerfuegung *v = NULL;

    d->datum = g_strdup("2026-12-24");
    d->weg = g_strdup("beA");
    d->von_name = g_strdup("Amtsgericht Musterstadt");
    sond_dokument_datei_anhaengen(d, "Anschreiben.pdf");
    sond_dokument_datei_anhaengen(d, "Ermittlungsakte.zip");

    sond_dokument_in_knoten(d, node);
    e = sond_dokument_aus_knoten(node);
    g_assert_cmpstr(e->richtung, ==, "eingang");
    g_assert_cmpstr(e->neu, ==, SOND_DOKUMENT_NEU);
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

    /* eine Frist, die der Eingang ausgelöst hat */
    punkt = sond_graph_node_new();
    sond_graph_node_set_property_string(punkt, "typ", "Frist");
    sond_graph_node_set_property_string(punkt, "ende", "2026-12-30T23:59");
    sond_graph_node_set_property_string(punkt, "grund", "Berufung");
    gelesen = sond_verfuegung_aus_termin(punkt);
    g_assert_cmpstr(gelesen->stand, ==, SOND_VERFUEGUNG_OFFEN);
    {
        g_autofree gchar *zeile = sond_verfuegung_text(gelesen);
        g_autofree gchar *durch = sond_verfuegung_text(v);
        g_autofree gchar *akten = sond_verfuegung_text(g_ptr_array_index(punkte, 0));

        g_assert_cmpstr(zeile, ==, "Frist: Berufung, bis 30.12.2026");
        g_assert_cmpstr(durch, ==,
                "Durchschrift an Mandant: mit Bitte um Stellungnahme, Sekretariat (offen)");
        g_assert_cmpstr(akten, ==, "zu den Akten");
    }

    sond_verfuegung_free(gelesen);
    g_object_unref(punkt);
    g_ptr_array_unref(punkte);
    g_object_unref(node);
    sond_dokument_free(d);
}

static void test_versand(void) {
    SondDokument *d = beispiel();
    SondEmpfaenger *e = g_new0(SondEmpfaenger, 1), *f = NULL;
    SondGraphEdge *edge = NULL;

    d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
    g_assert_false(sond_empfaenger_alle_versandt(d->empfaenger));

    e->an_id = 42;
    e->name = g_strdup("Amtsgericht Musterstadt");
    e->anschrift = g_strdup("Musterweg 1");
    g_ptr_array_add(d->empfaenger, e);
    g_assert_false(sond_empfaenger_alle_versandt(d->empfaenger));
    g_assert_false(sond_empfaenger_versandt_an_einen(d->empfaenger));

    g_free(d->stand);
    d->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
    d->ausgefertigt_am = g_strdup("2026-12-26T11:00");
    d->ausgefertigt_von = g_strdup("kr");
    {
        g_autofree gchar *t = sond_dokument_offen_text(d, NULL, NULL, NULL);

        g_assert_cmpstr(t, ==, "zu versenden");
    }

    e->weg = g_strdup("beA");
    e->datum = g_strdup("2026-12-27");
    e->von = g_strdup("kr");
    g_assert_true(sond_empfaenger_alle_versandt(d->empfaenger));
    g_assert_true(sond_empfaenger_versandt_an_einen(d->empfaenger));

    edge = sond_empfaenger_in_kante(e, 7);
    g_assert_cmpint(sond_graph_edge_get_source_id(edge), ==, 7);
    f = sond_empfaenger_aus_kante(edge);
    g_assert_cmpint(f->an_id, ==, 42);
    g_assert_cmpstr(f->datum, ==, "2026-12-27");
    g_assert_cmpstr(f->weg, ==, "beA");
    g_assert_null(f->ausfertigungen);
    {
        g_autofree gchar *t = sond_dokument_verlauf(d, NULL, NULL);

        g_assert_cmpstr(t, ==,
                "Schreiben vom 25.12.2026\n"
                "Ausgefertigt 26.12.2026 11:00 von kr\n"
                "Versandt an Amtsgericht Musterstadt per beA am 27.12.2026 (kr)\n"
                "Dateien: Schriftverkehr/2026-12-25 Amtsgericht.odt");
    }

    sond_dokument_datei_anhaengen(d, "Ausgang/2026-12-25 Amtsgericht.pdf");
    g_assert_cmpstr(sond_dokument_entwurf(d), ==, d->dateien[0]);
    g_assert_cmpstr(sond_dokument_pdf(d), ==, "Ausgang/2026-12-25 Amtsgericht.pdf");

    g_free(e->datum);
    e->datum = g_strdup("2026-12-27T14:05");
    {
        g_autofree gchar *t = sond_dokument_verlauf(d, NULL, NULL);

        g_assert_nonnull(strstr(t, "am 27.12.2026 14:05 (kr)"));
    }

    {
        g_autofree gchar *mit = sond_zeitpunkt("2026-12-27", "14:05");
        g_autofree gchar *ohne = sond_zeitpunkt("2026-12-27", NULL);
        g_autofree gchar *tag = sond_zeitpunkt_tag(mit);
        g_autofree gchar *a = sond_zeitpunkt_anzeige(mit);
        g_autofree gchar *b = sond_zeitpunkt_anzeige(ohne);

        g_assert_cmpstr(mit, ==, "2026-12-27T14:05");
        g_assert_cmpstr(ohne, ==, "2026-12-27");
        g_assert_cmpstr(tag, ==, "2026-12-27");
        g_assert_cmpstr(a, ==, "27.12.2026 14:05");
        g_assert_cmpstr(b, ==, "27.12.2026");
        g_assert_null(sond_zeitpunkt(NULL, "14:05"));
        /* als Text geordnet: ohne Uhrzeit zuerst */
        g_assert_cmpint(g_strcmp0(ohne, "2026-12-27T00:00"), <, 0);
    }

    sond_empfaenger_free(f);
    g_object_unref(edge);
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

    g_clear_pointer(&d->neu, g_free);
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
    g_free(d->verfuegt_am);
    d->verfuegt_am = g_strdup("2026-12-21T10:05");
    g_free(v->ausgefuehrt_am);
    v->ausgefuehrt_am = g_strdup("2026-12-22T09:30");
    {
        g_autofree gchar *t = sond_dokument_verlauf(d, punkte, kuerzel);

        g_assert_nonnull(strstr(t, "Verfügt 21.12.2026 10:05 von KR:"));
        g_assert_nonnull(strstr(t, "(ausgeführt 22.12.2026 09:30 von KR)"));
    }
    /* die Kopie für die Anzeige hat den Punkt nicht geändert */
    g_assert_cmpstr(v->ausgefuehrt_von, ==, "name@example.org");

    /* Aufgaben erscheinen wie Punkte, dazu der Vermerk zu den Fristen */
    d->fristen_geprueft_am = g_strdup("2026-12-21");
    d->fristen_geprueft_von = g_strdup("name@example.org");
    {
        SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "Sekretariat");

        a->text = g_strdup("Max Muster");
        g_ptr_array_add(punkte, sond_verfuegung_aus_aufgabe(a));
        sond_aufgabe_erledigen(a, "2026-12-23T08:00", "name@example.org");
        g_ptr_array_add(punkte, sond_verfuegung_aus_aufgabe(a));
        sond_aufgabe_free(a);
    }
    {
        g_autofree gchar *t = sond_dokument_verlauf(d, punkte, kuerzel);

        g_assert_nonnull(strstr(t, "\nAuf Fristen geprüft 21.12.2026 von KR"));
        g_assert_nonnull(strstr(t, "Auftrag: Max Muster, Sekretariat (offen)"));
        g_assert_nonnull(strstr(t,
                "Auftrag: Max Muster, Sekretariat (ausgeführt 23.12.2026 08:00 von KR)"));
    }

    g_hash_table_destroy(kuerzel);
    g_ptr_array_unref(punkte);
    sond_dokument_free(d);
}

/* gegen das installierte LibreOffice */
static void test_ausfertigen(void) {
    static const gchar *absaetze[] = { "{{datum}}", "Text" };
    g_autofree gchar *soffice = sond_ausfertigen_soffice();
    g_autofree gchar *dir = NULL, *vorlage = NULL, *odt = NULL, *pdf = NULL, *sperre = NULL,
            *inhalt = NULL;
    SondOdtFuellung leer = { 0 };
    GError *error = NULL;
    gsize laenge = 0;

    if (!soffice) {
        g_test_skip("LibreOffice nicht gefunden");

        return;
    }
    dir = g_dir_make_tmp("sond-dok-XXXXXX", &error);
    g_assert_no_error(error);
    vorlage = g_build_filename(dir, "v.ott", NULL);
    odt = g_build_filename(dir, "Entwurf für Müller.odt", NULL);
    pdf = g_build_filename(dir, "Müller.pdf", NULL);
    sperre = g_build_filename(dir, ".~lock.Entwurf für Müller.odt#", NULL);
    g_assert_true(sond_odt_vorlage_schreiben(vorlage, absaetze, G_N_ELEMENTS(absaetze), &error));
    leer.wert = kein_wert;
    g_assert_true(sond_odt_erstellen(vorlage, odt, &leer, &error));

    g_assert_false(sond_ausfertigen_offen(odt));
    g_assert_true(g_file_set_contents(sperre, "x", -1, &error));
    g_assert_true(sond_ausfertigen_offen(odt));
    g_remove(sperre);

    g_assert_true(sond_ausfertigen_pdf(odt, "26.12.2026", "per Telefax", NULL, pdf, &error));
    g_assert_no_error(error);
    g_assert_true(g_file_get_contents(pdf, &inhalt, &laenge, &error));
    g_assert_cmpuint(laenge, >, 100);
    g_assert_true(g_str_has_prefix(inhalt, "%PDF"));
    {
        g_autofree gchar *kopf = g_build_filename(dir, "mit.pdf", NULL);

        g_assert_true(sond_ausfertigen_briefkopf(pdf, pdf, kopf, &error));
        g_assert_no_error(error);
        g_assert_true(g_file_test(kopf, G_FILE_TEST_EXISTS));
        g_remove(kopf);
    }
    /* Vorhandenes wird nicht überschrieben */
    g_assert_false(sond_ausfertigen_pdf(odt, "26.12.2026", "per Telefax", NULL, pdf, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS);
    g_clear_error(&error);

    g_remove(pdf);
    g_remove(odt);
    g_remove(vorlage);
    g_rmdir(dir);
}

static void test_umzug(void) {
    g_autofree gchar *tmp = g_dir_make_tmp("sond-umzug-XXXXXX", NULL);
    g_autofree gchar *von = g_build_filename(tmp, "von", NULL);
    g_autofree gchar *nach = g_build_filename(tmp, "nach", NULL);
    g_autofree gchar *ordner = g_build_filename(von, "Eingang", "cd", "unten", NULL);
    g_autofree gchar *datei = g_build_filename(ordner, "a.txt", NULL);
    g_autofree gchar *quelle = g_build_filename(von, "Eingang", "cd", NULL);
    g_autofree gchar *kopie = NULL, *neu = NULL, *zweite = NULL;
    GError *error = NULL;

    g_assert_cmpint(g_mkdir_with_parents(ordner, 0700), ==, 0);
    g_assert_true(g_file_set_contents(datei, "Inhalt", -1, NULL));

    g_assert_true(sond_umzug_kopieren(von, nach, "Eingang/cd", &neu, &error));
    g_assert_no_error(error);
    g_assert_cmpstr(neu, ==, "Eingang/cd");
    kopie = g_build_filename(nach, "Eingang", "cd", "unten", "a.txt", NULL);
    g_assert_true(g_file_test(kopie, G_FILE_TEST_EXISTS));
    /* belegt: mit Zähler */
    g_assert_true(sond_umzug_kopieren(von, nach, "Eingang/cd", &zweite, &error));
    g_assert_cmpstr(zweite, ==, "Eingang/cd (2)");

    g_assert_true(sond_umzug_loeschen(von, "Eingang/cd", &error));
    g_assert_false(g_file_test(quelle, G_FILE_TEST_EXISTS));
    g_assert_false(sond_umzug_kopieren(von, nach, "Eingang/cd", &zweite, &error));
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error(&error);

    sond_umzug_loeschen(tmp, "nach", NULL);
    sond_umzug_loeschen(tmp, "von", NULL);
    g_rmdir(tmp);
}

static void test_unversandt(void) {
	SondDokument *d = sond_dokument_new();
	SondEmpfaenger *e = g_new0(SondEmpfaenger, 1);

	g_free(d->stand);
	d->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
	/* die gesendete E-Mail hat keinen Entwurf und wird nie verworfen */
	sond_dokument_datei_anhaengen(d, "Ausgang/x.eml");
	g_assert_false(sond_dokument_unversandt(d));
	sond_dokument_datei_anhaengen(d, "Entwuerfe/x.odt");
	g_assert_true(sond_dokument_unversandt(d));
	d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	g_ptr_array_add(d->empfaenger, e);
	g_assert_true(sond_dokument_unversandt(d));
	e->datum = g_strdup("2026-12-29T12:00");
	g_assert_false(sond_dokument_unversandt(d));
	sond_dokument_free(d);
}

static void test_planen(void) {
	SondDokument *d = sond_dokument_new();
	SondEmpfaenger *e = g_new0(SondEmpfaenger, 1), *f = NULL;
	g_autoptr(GPtrArray) erst = NULL;
	g_autoptr(GPtrArray) nochmal = NULL;
	g_autoptr(GPtrArray) spaeter = NULL;

	d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	e->an_id = 42;
	e->kante_id = 1;
	e->name = g_strdup("Meier");
	g_ptr_array_add(d->empfaenger, e);

	/* die vorhandene Kante bekommt den ersten Weg, der zweite eine neue */
	erst = sond_empfaenger_planen(d, SOND_WEG_POST | SOND_WEG_EMAIL);
	g_assert_cmpuint(erst->len, ==, 2);
	g_assert_cmpuint(d->empfaenger->len, ==, 2);
	g_assert_true(g_ptr_array_index(erst, 0) == e);
	g_assert_cmpstr(e->weg, ==, "Post");
	f = g_ptr_array_index(erst, 1);
	g_assert_cmpstr(f->weg, ==, "E-Mail");
	g_assert_cmpint(f->an_id, ==, 42);
	g_assert_cmpint(f->kante_id, ==, 0);
	g_assert_true(sond_empfaenger_offen(f));

	nochmal = sond_empfaenger_planen(d, SOND_WEG_POST);
	g_assert_cmpuint(nochmal->len, ==, 0);

	g_assert_false(sond_dokument_mail_offen(d));
	sond_dokument_datei_anhaengen(d, "Ausgang/x.pdf");
	sond_dokument_datei_anhaengen(d, "Ausgang/x.eml");
	sond_dokument_datei_anhaengen(d, "Ausgang/x (2).eml");
	g_assert_cmpstr(sond_dokument_mail(d), ==, "Ausgang/x (2).eml");
	g_assert_true(sond_dokument_mail_offen(d));
	g_assert_true(sond_dokument_unversandt(d));

	/* ein versandter Weg darf noch einmal gewählt werden */
	e->datum = g_strdup("2026-12-29T12:00");
	spaeter = sond_empfaenger_planen(d, SOND_WEG_POST);
	g_assert_cmpuint(spaeter->len, ==, 1);
	g_assert_cmpuint(d->empfaenger->len, ==, 3);
	sond_dokument_free(d);
}

static void test_versandwege(void) {
    static const struct {
        const gchar *zeile;
        guint wege;
    } faelle[] = {
        { "per beA", SOND_WEG_BEA },
        { "per beA/vorab per E-Mail", SOND_WEG_BEA | SOND_WEG_EMAIL },
        { "per Fax und per E-Mail", SOND_WEG_FAX | SOND_WEG_EMAIL },
        { "Vorab per Telefax", SOND_WEG_FAX | SOND_WEG_POST },
        { "vorab per E-Mail!", SOND_WEG_EMAIL | SOND_WEG_POST },
        { "Einschreiben/Rückschein", SOND_WEG_POST },
        { "Einschreiben, vorab per Fax", SOND_WEG_POST | SOND_WEG_FAX },
        { "Per Boten", SOND_WEG_UEBERGABE },
        { "Persönlich/Vertraulich", SOND_WEG_POST },
        { "Deutsche Post AG", SOND_WEG_POST },
        { "Fax GmbH", SOND_WEG_POST },
        { "Herrn", SOND_WEG_POST },
    };
    g_autofree gchar *vermerk = sond_versandvermerk("per beA\nAmtsgericht Bonn");

    for (guint i = 0; i < G_N_ELEMENTS(faelle); i++) {
        g_autofree gchar *block = g_strconcat(faelle[i].zeile, "\nName\nOrt", NULL);

        g_test_message("%s", faelle[i].zeile);
        g_assert_cmpuint(sond_versandwege(block), ==, faelle[i].wege);
    }
    g_assert_cmpstr(vermerk, ==, "per beA");
    g_assert_null(sond_versandvermerk("Herrn\nMax Muster"));
    g_assert_cmpuint(sond_versandwege(NULL), ==, SOND_WEG_POST);

    /* Vermerk aus den Wegen; passt er zur Anschrift, bleibt ihr Wortlaut */
    {
        static const struct {
            guint wege;
            const gchar *anschrift, *vermerk;
        } bilden[] = {
            { SOND_WEG_POST, "Herrn\nOrt", "" },
            { SOND_WEG_POST, "per Einschreiben\nHerrn", "per Einschreiben" },
            { SOND_WEG_FAX | SOND_WEG_POST, "Herrn", "vorab per Telefax" },
            { SOND_WEG_EMAIL, "Herrn", "per E-Mail" },
            { SOND_WEG_UEBERGABE, "Herrn", "per Boten" },
            { SOND_WEG_BEA | SOND_WEG_EMAIL, "Herrn", "per beA und per E-Mail" },
            { SOND_WEG_POST, "per beA\nGericht", "" },
        };
        g_autofree gchar *ohne = sond_anschrift_ohne_vermerk("per beA\nGericht\nOrt");
        g_autofree gchar *name = sond_anschrift_ohne_vermerk("Herrn Per Olsen\nOrt");

        for (guint i = 0; i < G_N_ELEMENTS(bilden); i++) {
            g_autofree gchar *v = sond_vermerk_bilden(bilden[i].wege, bilden[i].anschrift);

            g_assert_cmpstr(v, ==, bilden[i].vermerk);
        }
        g_assert_cmpstr(ohne, ==, "Gericht\nOrt");
        g_assert_cmpstr(name, ==, "Herrn Per Olsen\nOrt");
    }
}

/* die gesendete E-Mail geht vom Schreiben an ihren eigenen Eintrag über */
static void test_begleitmail(void) {
    SondDokument *brief = sond_dokument_new(), *mail = NULL;
    SondEmpfaenger an = { 0 };

    brief->betreff = g_strdup("Klage");
    sond_dokument_datei_anhaengen(brief, "Ausgang/k.pdf");
    sond_dokument_datei_anhaengen(brief, "Entw\303\274rfe/k.odt");
    g_assert_null(sond_dokument_begleitmail(brief, &an, NULL));
    sond_dokument_datei_anhaengen(brief, "Ausgang/k.eml");
    an.an_id = 7;
    an.name = "M\303\274ller";
    an.weg = "E-Mail";
    an.datum = "2026-12-31T10:00";
    an.von = "u";
    mail = sond_dokument_begleitmail(brief, &an, "Bitte um R\303\274ckruf");

    g_assert_cmpstr(mail->dateien[0], ==, "Ausgang/k.eml");
    g_assert_null(mail->dateien[1]);
    g_assert_cmpstr(mail->stand, ==, SOND_DOKUMENT_VERSANDT);
    g_assert_cmpstr(mail->betreff, ==, "Bitte um R\303\274ckruf");
    g_assert_cmpstr(mail->begleitmail, ==, "1");
    g_assert_cmpint(mail->an_id, ==, 7);
    g_assert_cmpuint(mail->empfaenger->len, ==, 1);
    g_assert_cmpuint(g_strv_length(brief->dateien), ==, 2);
    g_assert_null(sond_dokument_mail(brief));

    sond_dokument_free(mail);
    sond_dokument_free(brief);
}

static void test_bestaetigung(void) {
    SondDokument *d = sond_dokument_new();
    SondEmpfaenger *e = g_new0(SondEmpfaenger, 1), *zurueck = NULL;
    SondGraphEdge *edge = NULL;

    d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
    e->an_id = 7;
    e->weg = g_strdup("beA");
    g_ptr_array_add(d->empfaenger, e);
    g_assert_null(sond_dokument_bestaetigung_offen(d));      /* noch nicht versandt */
    e->datum = g_strdup("2026-12-31T10:00");
    g_assert_true(sond_dokument_bestaetigung_offen(d) == e);
    e->bestaetigung = g_strdup("Ausgang/b.zip");
    g_assert_null(sond_dokument_bestaetigung_offen(d));
    edge = sond_empfaenger_in_kante(e, 1);
    zurueck = sond_empfaenger_aus_kante(edge);
    g_assert_cmpstr(zurueck->bestaetigung, ==, "Ausgang/b.zip");

    sond_empfaenger_free(zurueck);
    g_object_unref(edge);
    sond_dokument_free(d);
}

/* Aktenvermerk: Text übersteht den Knoten, liegt im Korb, bis er erledigt ist */
static void test_notiz(void) {
    SondDokument *d = sond_dokument_notiz_new("Rechnung prüfen", "Zeile 1\nZeile 2");
    SondGraphNode *node = sond_graph_node_new();
    SondDokument *z = NULL;

    sond_dokument_in_knoten(d, node);
    z = sond_dokument_aus_knoten(node);
    g_assert_cmpstr(z->richtung, ==, SOND_DOKUMENT_INTERN);
    g_assert_cmpstr(z->neu, ==, SOND_DOKUMENT_NEU);
    g_assert_cmpstr(z->text, ==, "Zeile 1\nZeile 2");
    g_assert_cmpstr(sond_dokument_titel(z), ==, "Rechnung prüfen");
    g_autofree gchar *art = sond_dokument_art_text(z);
    g_assert_cmpstr(art, ==, "Aktenvermerk");
    g_autofree gchar *verlauf = sond_dokument_verlauf(z, NULL, NULL);
    g_assert_true(g_str_has_prefix(verlauf, "Aktenvermerk vom "));
    g_assert_true(g_str_has_suffix(verlauf, "Zeile 2"));
    sond_dokument_free(z);
    sond_dokument_free(d);
    g_object_unref(node);
}

void test_sond_dokument_register(void) {
    g_test_add_func("/sond_dokument/bestaetigung", test_bestaetigung);
    g_test_add_func("/sond_dokument/begleitmail", test_begleitmail);
    g_test_add_func("/sond_dokument/ausfertigen", test_ausfertigen);
    g_test_add_func("/sond_dokument/planen", test_planen);
    g_test_add_func("/sond_dokument/offen", test_offen_und_verlauf);
    g_test_add_func("/sond_dokument/eingang", test_eingang);
    g_test_add_func("/sond_dokument/zustellung", test_zustellung);
    g_test_add_func("/sond_dokument/dateiname", test_dateiname);
    g_test_add_func("/sond_dokument/knoten", test_knoten);
    g_test_add_func("/sond_dokument/versand", test_versand);
    g_test_add_func("/sond_dokument/versandwege", test_versandwege);
    g_test_add_func("/sond_dokument/unversandt", test_unversandt);
    g_test_add_func("/sond_dokument/umzug", test_umzug);
    g_test_add_func("/sond_dokument/notiz", test_notiz);
}
