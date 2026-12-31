/*
 sond (test_sond_vormerkung.c) - Akten, Beweisstücke, Unterlagen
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

#include <glib.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/schriftverkehr/sond_ausfertigen.h"
#include "../sond_client/modules/rvg/sond_vormerkung.h"
#include "../sond_client/modules/rvg/sond_rvg.h"
#include "../sond_client/modules/rvg/sond_rvg_konto.h"
#include "../sond_client/modules/rvg/sond_rvg_odt.h"

static SondVormerkung* zeit(const gchar *von, const gchar *bis) {
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_ZEIT);

	v->datum = g_strdup("2026-12-30");
	v->von = g_strdup(von);
	v->bis = g_strdup(bis);
	v->satz = 25000;

	return v;
}

static void test_zeit(void) {
	SondVormerkung *v = zeit("09:00", "10:15");
	SondVormerkung *rueck = zeit("10:00", "10:00");
	g_autofree gchar *angabe = sond_vormerkung_angabe(v);

	g_assert_cmpint(sond_vormerkung_minuten(v), ==, 75);
	g_assert_cmpstr(angabe, ==, "09:00–10:15 (1:15 Std.) zu 250,00 €");
	g_assert_true(sond_vormerkung_pruefen(v, NULL));
	g_assert_cmpint(sond_vormerkung_minuten(rueck), ==, -1);
	g_assert_false(sond_vormerkung_pruefen(rueck, NULL));
	v->satz = 0;
	g_assert_false(sond_vormerkung_pruefen(v, NULL));
	sond_vormerkung_free(v);
	sond_vormerkung_free(rueck);
}

static void test_arten(void) {
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_KILOMETER);

	v->datum = g_strdup("2026-12-30");
	g_assert_false(sond_vormerkung_pruefen(v, NULL));
	v->menge = 120;
	g_assert_true(sond_vormerkung_pruefen(v, NULL));
	g_free(v->art);
	v->art = g_strdup(SOND_VORMERKUNG_ABWESENHEIT);
	g_assert_false(sond_vormerkung_pruefen(v, NULL));
	v->menge = 2;
	g_assert_true(sond_vormerkung_pruefen(v, NULL));
	sond_vormerkung_free(v);
}

static void test_knoten(void) {
	SondVormerkung *v = zeit("09:00", "10:15"), *w = NULL;
	SondGraphNode *node = sond_graph_node_new();

	v->bearbeiter = g_strdup("PK");
	v->menge = 7;           /* gehört nicht zur Zeit */
	sond_vormerkung_in_knoten(v, node);
	w = sond_vormerkung_aus_knoten(node);
	g_assert_cmpstr(w->art, ==, SOND_VORMERKUNG_ZEIT);
	g_assert_cmpstr(w->bearbeiter, ==, "PK");
	g_assert_cmpint(sond_vormerkung_minuten(w), ==, 75);
	g_assert_cmpint(w->satz, ==, 25000);
	g_assert_cmpint(w->menge, ==, 0);
	sond_vormerkung_free(v);
	sond_vormerkung_free(w);
	g_object_unref(node);
}

static void test_abzug(void) {
	/* 3.000 netto, Vorschussrechnung über 1.000 netto, noch offen; 500 ohne Rechnung */
	SondRvgErgebnis *erg = sond_rvg_storno("x", -300000, -57000, 0);

	erg->zahlbetrag -= 50000;
	sond_rvg_abziehen(erg, "12", "01.11.2026", 100000, 19000, 0, 119000);
	g_assert_cmpint(erg->netto_voll, ==, 300000);
	g_assert_cmpint(erg->netto, ==, 200000);
	g_assert_cmpint(erg->ust, ==, 38000);
	g_assert_cmpint(erg->brutto, ==, 238000);
	g_assert_cmpint(erg->zahlbetrag, ==, 188000);
	g_assert_cmpint(erg->zahlbetrag + erg->offen, ==, 307000);
	sond_rvg_ergebnis_free(erg);
}

static SondRechnung* rechnung(const gchar *nummer, const gchar *abgezogen) {
	SondRechnung *r = g_new0(SondRechnung, 1);

	r->nummer = g_strdup(nummer);
	r->abgezogen = g_strdup(abgezogen);
	r->netto = -100000;
	r->ust = -19000;

	return r;
}

static void test_rechnung(void) {
	GPtrArray *alle = g_ptr_array_new_with_free_func((GDestroyNotify) sond_rechnung_free);
	SondRechnung *eins = rechnung("2026-0001", NULL);
	SondRechnung *zwei = rechnung("2026-0002", "2026-0001");
	SondRechnung *w = NULL;
	SondGraphNode *node = sond_graph_node_new();
	g_autofree gchar *grund = NULL;

	g_ptr_array_add(alle, eins);
	g_ptr_array_add(alle, zwei);
	sond_rechnung_in_knoten(zwei, node);
	w = sond_rechnung_aus_knoten(node);
	g_assert_cmpint(sond_rechnung_brutto(w), ==, -119000);
	g_assert_cmpstr(w->abgezogen, ==, "2026-0001");
	g_assert_null(w->bezug);
	grund = sond_rechnung_storno_hindernis(eins, alle);
	g_assert_nonnull(grund);                /* zwei zieht eins ab */
	g_assert_null(sond_rechnung_storno_hindernis(zwei, alle));
	zwei->storniert = g_strdup("2026-0003");
	g_assert_null(sond_rechnung_storno_hindernis(eins, alle));
	g_assert_false(sond_rechnung_abziehbar(zwei));
	sond_rechnung_free(w);
	g_object_unref(node);
	g_ptr_array_unref(alle);
}

/* Rechnung mit Abzug und Stornorechnung lassen sich schreiben */
static void test_dateien(void) {
	g_autofree gchar *dir = g_dir_make_tmp("sond-konto-XXXXXX", NULL);
	g_autofree gchar *vorlage = g_build_filename(dir, "Schreiben.ott", NULL);
	g_autofree gchar *ziel = g_build_filename(dir, "s.odt", NULL);
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgErgebnis *erg = sond_rvg_storno("Storno der Rechnung Nr. 12", 100000, 19000, 500);
	SondRvgRechnung r = { .nummer = "2026-0003", .datum = "30.12.2026",
			.empfaenger = "Max Muster", .akte = "1/26 Muster", .storno = TRUE };
	GError *error = NULL;

	abr->ust_prozent = 19;
	g_assert_cmpint(erg->brutto, ==, -119500);
	sond_rvg_abziehen(erg, "11", "01.11.2026", 1000, 190, 0, 1190);
	g_assert_true(sond_ausfertigen_vorlage_anlegen(vorlage, &error));
	g_assert_no_error(error);
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	g_assert_no_error(error);
	g_remove(ziel);
	g_remove(vorlage);
	g_rmdir(dir);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

static void test_entwurf(void) {
	SondRechnung r = { .netto = -100, .ust = -19, .ust_prozent = 19, .bezug = "2026-0001",
			.abgezogen = "a\nb" };
	g_autofree gchar *text = sond_rechnung_entwurf_text(&r, "2026-0001\n");
	g_autofree gchar *stand = NULL;
	SondRechnung *w = sond_rechnung_aus_entwurf(text, &stand);
	GPtrArray *alle = g_ptr_array_new_with_free_func((GDestroyNotify) sond_rechnung_free);
	g_autofree gchar *jetzt = NULL;

	g_assert_nonnull(w);
	g_assert_cmpint(w->netto, ==, -100);
	g_assert_cmpstr(w->bezug, ==, "2026-0001");
	g_assert_cmpstr(w->abgezogen, ==, "a\nb");
	g_assert_cmpstr(stand, ==, "2026-0001\n");
	g_assert_null(sond_rechnung_aus_entwurf("quatsch", NULL));
	g_ptr_array_add(alle, rechnung("2026-0002", NULL));
	g_ptr_array_add(alle, rechnung("2026-0001", NULL));
	jetzt = sond_rechnung_stand(alle, "2026-0002");
	g_assert_cmpstr(jetzt, ==, "2026-0001\n");
	sond_rechnung_free(w);
	g_ptr_array_unref(alle);
}

void test_sond_vormerkung_register(void) {
	g_test_add_func("/sond_vormerkung/entwurf", test_entwurf);
	g_test_add_func("/sond_vormerkung/dateien", test_dateien);
	g_test_add_func("/sond_vormerkung/abzug", test_abzug);
	g_test_add_func("/sond_vormerkung/rechnung", test_rechnung);
	g_test_add_func("/sond_vormerkung/zeit", test_zeit);
	g_test_add_func("/sond_vormerkung/arten", test_arten);
	g_test_add_func("/sond_vormerkung/knoten", test_knoten);
}
