/*
 sond (test_sond_rvg.c) - Akten, Beweisstücke, Unterlagen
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

/* Tests des RVG-Rechenkerns (sond_rvg.c); Beträge in Cent, Sätze in Tausendsteln */

#include <glib.h>

#include <string.h>
#include <zip.h>
#include <libxml/parser.h>
#include <glib/gstdio.h>

#include "../sond_client/modules/rvg/sond_rvg.h"
#include "../sond_client/modules/rvg/sond_rvg_odt.h"
#include "../sond_client/modules/rvg/sond_rvg_datei.h"
#include "../sond_client/modules/schriftverkehr/sond_ausfertigen.h"

#define EURO(e) ((gint64) (e) * 100)

static SondRvgPosition* pos(SondRvgAngelegenheit *ang, const gchar *nr) {
	SondRvgPosition *p = sond_rvg_position_new(ang, nr);

	g_assert_nonnull(p);

	return p;
}

static SondRvgErgebnis* rechnen(const SondRvgAbrechnung *abr) {
	GError *error = NULL;
	SondRvgErgebnis *erg = sond_rvg_berechnen(abr, &error);

	g_assert_no_error(error);
	g_assert_nonnull(erg);

	return erg;
}

static void fehler_erwartet(const SondRvgAbrechnung *abr, gint code) {
	GError *error = NULL;

	g_assert_null(sond_rvg_berechnen(abr, &error));
	g_assert_error(error, SOND_RVG_ERROR, code);
	g_clear_error(&error);
}

/* Summe aller Zeilen einer Art */
static gint64 summe(const SondRvgErgebnis *erg, SondRvgZeilenArt art) {
	gint64 s = 0;

	for (guint i = 0; i < erg->zeilen->len; i++) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		if (z->art == art)
			s += z->betrag;
	}

	return s;
}

/* Anlage 2 RVG (BGBl. 2025 I Nr. 109) */
static void test_tabelle(void) {
	static const struct {
		gint64 wert, gebuehr;
	} anlage2[] = {
		{ 500, 5150 }, { 1000, 9300 }, { 1500, 13450 }, { 2000, 17600 }, { 3000, 23550 },
		{ 4000, 29500 }, { 5000, 35450 }, { 6000, 41400 }, { 7000, 47350 }, { 8000, 53300 },
		{ 9000, 59250 }, { 10000, 65200 }, { 13000, 70700 }, { 16000, 76200 },
		{ 19000, 81700 }, { 22000, 87200 }, { 25000, 92700 }, { 30000, 101300 },
		{ 35000, 109900 }, { 40000, 118500 }, { 45000, 127100 }, { 50000, 135700 },
		{ 65000, 145650 }, { 80000, 155600 }, { 95000, 165550 }, { 110000, 175500 },
		{ 125000, 185450 }, { 140000, 195400 }, { 155000, 205350 }, { 170000, 215300 },
		{ 185000, 225250 }, { 200000, 235200 }, { 230000, 249200 }, { 260000, 263200 },
		{ 290000, 277200 }, { 320000, 291200 }, { 350000, 305200 }, { 380000, 319200 },
		{ 410000, 333200 }, { 440000, 347200 }, { 470000, 361200 }, { 500000, 375200 },
	};

	for (guint i = 0; i < G_N_ELEMENTS(anlage2); i++) {
		g_assert_cmpint(sond_rvg_wertgebuehr(EURO(anlage2[i].wert), FALSE), ==,
				anlage2[i].gebuehr);
		/* ein Cent mehr ist die nächste Stufe */
		if (i + 1 < G_N_ELEMENTS(anlage2))
			g_assert_cmpint(sond_rvg_wertgebuehr(EURO(anlage2[i].wert) + 1, FALSE), ==,
					anlage2[i + 1].gebuehr);
	}

	g_assert_cmpint(sond_rvg_wertgebuehr(1, FALSE), ==, 5150);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(500001), FALSE), ==, 392700);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(550000), FALSE), ==, 392700);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(40000000), FALSE), ==,
			sond_rvg_wertgebuehr(EURO(30000000), FALSE));

	/* § 49 */
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(4000), TRUE), ==, 29500);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(4000) + 1, TRUE), ==, 31900);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(10000), TRUE), ==, 37400);
	g_assert_cmpint(sond_rvg_wertgebuehr(EURO(100000), TRUE), ==, 78600);

	/* Rundung und Mindestbetrag */
	g_assert_cmpint(sond_rvg_gebuehr(EURO(500), 300, FALSE), ==, 1545);
	g_assert_cmpint(sond_rvg_gebuehr(EURO(500), 100, FALSE), ==, 1500);
}

static void test_katalog(void) {
	guint n = 0;
	const SondRvgVV *vv = sond_rvg_vv_katalog(&n);
	GHashTable *nummern = g_hash_table_new(g_str_hash, g_str_equal);

	for (guint i = 0; i < n; i++) {
		g_assert_true(g_hash_table_add(nummern, (gpointer) vv[i].nummer));
		g_assert_cmpint(vv[i].satz_min, <=, vv[i].satz_max);
		g_assert_cmpint(vv[i].betrag_min, <=, vv[i].betrag_max);
	}
	g_assert_null(sond_rvg_vv_suchen("3103"));

	g_hash_table_unref(nummern);
}

/* außergerichtlich und Klage über 10.000 € */
static void test_klage(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "außergerichtlich");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "Klage");
	SondRvgErgebnis *erg = NULL;

	pos(a, "2300")->wert = EURO(10000);
	pos(g, "3100");
	pos(g, "3104");
	g_assert_cmpuint(sond_rvg_anrechnungen_vorschlagen(abr), ==, 1);
	g_assert_cmpuint(sond_rvg_anrechnungen_vorschlagen(abr), ==, 0);

	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 84760 + 84760 + 78240);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -42380);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==, 4000);
	g_assert_cmpint(erg->netto, ==, 209380);
	g_assert_cmpint(erg->ust, ==, 39782);
	g_assert_cmpint(erg->brutto, ==, 249162);
	sond_rvg_ergebnis_free(erg);

	abr->vorschuss = EURO(1000);
	erg = rechnen(abr);
	g_assert_cmpint(erg->zahlbetrag, ==, 149162);
	sond_rvg_ergebnis_free(erg);

	abr->ust_prozent = 0;
	erg = rechnen(abr);
	g_assert_cmpint(erg->brutto, ==, 209380);
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_mehrere_auftraggeber(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *q = pos(a, "2300");
	SondRvgPosition *z = pos(g, "3100");
	SondRvgErgebnis *erg = NULL;

	q->wert = EURO(10000);
	q->weitere_auftraggeber = 2;
	z->weitere_auftraggeber = 2;
	sond_rvg_anrechnung_new(z, q);

	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 2 * (84760 + 39120));
	/* Hälfte von 1,9, höchstens 0,75 */
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -48900);
	sond_rvg_ergebnis_free(erg);

	/* Erhöhung höchstens 2,0 */
	q->weitere_auftraggeber = 10;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 84760 + 130400 + 84760 + 39120);
	sond_rvg_ergebnis_free(erg);

	pos(g, "3104")->weitere_auftraggeber = 1;
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE);

	sond_rvg_abrechnung_free(abr);
}

static void test_anrechnung(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *z = pos(g, "3100");
	SondRvgAnrechnung *a = sond_rvg_anrechnung_new(z, NULL);
	SondRvgErgebnis *erg = NULL;

	z->wert = EURO(5000);
	/* früher abgerechnet, nur ein Teil ist ins Verfahren übergegangen */
	a->quelle_vv = g_strdup("2300");
	a->quelle_wert = EURO(10000);
	a->quelle_satz = 1300;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -23043);
	sond_rvg_ergebnis_free(erg);

	/* Satz 2,0: höchstens 0,75 */
	a->quelle_satz = 2000;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -26588);
	sond_rvg_ergebnis_free(erg);

	/* § 15 Abs. 5 S. 2 */
	a->quelle_erledigt_jahr = 2024;
	g->auftrag = 20261231;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -26588);
	sond_rvg_ergebnis_free(erg);
	g->auftrag = 20270101;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, 0);
	g_assert_cmpuint(erg->hinweise->len, ==, 1);
	sond_rvg_ergebnis_free(erg);

	/* § 15a Abs. 2: zwei Anrechnungen auf eine Gebühr */
	a->quelle_erledigt_jahr = 0;
	a->quelle_wert = EURO(5000);
	a->quelle_satz = 1300;
	a = sond_rvg_anrechnung_new(z, NULL);
	a->quelle_vv = g_strdup("2300");
	a->quelle_wert = EURO(5000);
	a->quelle_satz = 1300;
	z->wert = EURO(10000);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -46086);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_KAPPUNG), ==, 46086 - 42380);
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_mahnverfahren(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *m = sond_rvg_angelegenheit_new(abr, "m");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgErgebnis *erg = NULL;

	pos(a, "2300")->wert = EURO(10000);
	pos(m, "3305");
	pos(g, "3100");
	g_assert_cmpuint(sond_rvg_anrechnungen_vorschlagen(abr), ==, 2);

	erg = rechnen(abr);
	/* 0,65 auf 3305, 1,0 (3305) auf 3100 */
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -(42380 + 65200));
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_teilwerte(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgErgebnis *erg = NULL;

	pos(g, "3100")->wert = EURO(10000);
	pos(g, "3101")->wert = EURO(5000);
	erg = rechnen(abr);
	/* höchstens 1,3 aus 15.000 € */
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 84760 + 28360);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_KAPPUNG), ==, 99060 - (84760 + 28360));
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_betragsrahmen(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *q = pos(a, "2302");
	SondRvgPosition *z = pos(g, "3102");
	SondRvgErgebnis *erg = NULL;

	sond_rvg_anrechnung_new(z, q);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 45100 + 39200);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -22500);
	sond_rvg_ergebnis_free(erg);

	q->betrag = EURO(838);
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE);

	sond_rvg_abrechnung_free(abr);
}

static void test_auslagen(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgPosition *p = NULL;
	SondRvgErgebnis *erg = NULL;

	/* Pauschale: 20 % von 15,45 € */
	pos(a, "2301")->wert = EURO(500);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==, 309);
	sond_rvg_ergebnis_free(erg);

	pos(a, "7000")->menge = 60;              /* 26,50 */
	pos(a, "7000.2")->menge = 5;             /* 5,00 */
	pos(a, "7003")->menge = 100;             /* 42,00 */
	p = pos(a, "7005");                      /* 75,00 */
	p->menge = 300;
	p->ausland = TRUE;
	p = pos(a, NULL);                        /* verauslagte Gerichtskosten */
	p->text = g_strdup("Gerichtskosten");
	p->betrag = EURO(100);
	p->ohne_ust = TRUE;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==,
			309 + 2650 + 500 + 4200 + 7500);
	g_assert_cmpint(erg->durchlaufend, ==, EURO(100));
	g_assert_cmpint(erg->netto, ==, 1545 + 309 + 2650 + 500 + 4200 + 7500);
	sond_rvg_ergebnis_free(erg);

	/* Hebegebühr aus 20.000 € */
	p = pos(a, "1009");
	p->betrag = EURO(20000);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_GEBUEHR), ==, 1545 + 8750);
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_fehler(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgPosition *p = pos(a, "2300");

	g_assert_null(sond_rvg_position_new(a, "9999"));
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE); /* kein Wert */

	p->wert = EURO(1000);
	p->satz = 2600;
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE);

	p->satz = 0;
	a->auftrag = 20250531;
	fehler_erwartet(abr, SOND_RVG_ERROR_RECHTSSTAND);

	a->auftrag = 20250601;
	pos(a, "1008");
	fehler_erwartet(abr, SOND_RVG_ERROR_VV);

	sond_rvg_abrechnung_free(abr);
}

static void test_eingabe(void) {
	static const struct {
		const gchar *text;
		gint64 cent;
	} betraege[] = {
		{ "", 0 }, { "500", 50000 }, { "10.000", 1000000 }, { "10.000,5", 1000050 },
		{ "1.234.567,89 €", 123456789 }, { "1234.5", 123450 }, { "0,01", 1 },
	};
	gint64 cent = 0;
	gint satz = 0;
	gchar *s = NULL;

	for (guint i = 0; i < G_N_ELEMENTS(betraege); i++) {
		g_assert_true(sond_rvg_betrag_lesen(betraege[i].text, &cent));
		g_assert_cmpint(cent, ==, betraege[i].cent);
	}
	g_assert_false(sond_rvg_betrag_lesen("1,234", &cent));
	g_assert_false(sond_rvg_betrag_lesen("12a", &cent));
	g_assert_false(sond_rvg_betrag_lesen("-5", &cent));

	g_assert_true(sond_rvg_satz_lesen("1,3", &satz));
	g_assert_cmpint(satz, ==, 1300);
	g_assert_true(sond_rvg_satz_lesen("0.65", &satz));
	g_assert_cmpint(satz, ==, 650);
	g_assert_false(sond_rvg_satz_lesen("x", &satz));

	s = sond_rvg_betrag_text(-123456789);
	g_assert_cmpstr(s, ==, "-1.234.567,89");
	g_free(s);
	s = sond_rvg_betrag_text(5);
	g_assert_cmpstr(s, ==, "0,05");
	g_free(s);
	s = sond_rvg_satz_text(1000);
	g_assert_cmpstr(s, ==, "1,0");
	g_free(s);
	s = sond_rvg_satz_text(650);
	g_assert_cmpstr(s, ==, "0,65");
	g_free(s);
}

static void test_entfernen(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *q = pos(a, "2300");
	SondRvgPosition *z = pos(g, "3100");

	q->wert = EURO(10000);
	sond_rvg_anrechnung_new(z, q);
	sond_rvg_position_entfernen(abr, a, q);
	/* der vorgeschlagene Wert bleibt, wenn seine Herkunft wegfällt */
	g_assert_cmpint(z->wert, ==, EURO(10000));
	g_assert_cmpuint(z->anrechnungen->len, ==, 0);

	sond_rvg_anrechnung_new(z, pos(a, "2300"));
	sond_rvg_angelegenheit_entfernen(abr, a);
	g_assert_cmpuint(z->anrechnungen->len, ==, 0);
	g_assert_cmpuint(abr->angelegenheiten->len, ==, 1);

	sond_rvg_abrechnung_free(abr);
}

static void test_wert_vorschlag(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *p1 = pos(a, "2300");
	SondRvgPosition *p2 = pos(a, "1000");
	SondRvgPosition *p3 = pos(a, "1003");
	SondRvgPosition *p4 = pos(g, "3100");

	g_assert_cmpint(sond_rvg_wert_vorschlag(abr, p1), ==, 0);
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE);

	p1->wert = EURO(10000);
	p2->wert = EURO(5000);
	/* in der Angelegenheit der erste Wert, in der nächsten der zuletzt verwendete */
	g_assert_cmpint(sond_rvg_wert_vorschlag(abr, p2), ==, EURO(10000));
	g_assert_cmpint(sond_rvg_wert_vorschlag(abr, p3), ==, EURO(10000));
	g_assert_cmpint(sond_rvg_wert_vorschlag(abr, p4), ==, EURO(5000));

	sond_rvg_angelegenheit_entfernen(abr, a);
	g_assert_cmpint(p4->wert, ==, EURO(5000));

	sond_rvg_abrechnung_free(abr);
}

static void test_entgelte(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgErgebnis *erg = NULL;
	SondRvgZeile *z = NULL;

	pos(a, "2300")->wert = EURO(10000);
	pos(g, "3100");

	/* bis zur Summe der Pauschalen bleibt es bei diesen */
	abr->entgelte = 4000;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==, 4000);
	sond_rvg_ergebnis_free(erg);

	abr->entgelte = 4001;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==, 4001);
	z = g_ptr_array_index(erg->zeilen, erg->zeilen->len - 1);
	g_assert_cmpstr(z->nummer, ==, "7001");
	g_assert_cmpuint(z->angelegenheit, ==, SOND_RVG_GESAMTMANDAT);
	sond_rvg_ergebnis_free(erg);

	a->pauschale = FALSE;
	g->pauschale = FALSE;
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_AUSLAGE), ==, 0);
	sond_rvg_ergebnis_free(erg);

	pos(a, "7002");
	fehler_erwartet(abr, SOND_RVG_ERROR_VV);

	sond_rvg_abrechnung_free(abr);
}

static void test_position(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a");
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g");
	SondRvgPosition *q = pos(a, "2300");
	SondRvgPosition *e = pos(a, "1000");
	SondRvgPosition *z = pos(g, "3100");
	SondRvgPosition *km = pos(g, "7003");
	gint64 wert = 0, betrag = 0;
	gint satz = 0;

	g_assert_false(sond_rvg_position_betrag(abr, q, &wert, &satz, &betrag));
	q->wert = EURO(10000);
	q->weitere_auftraggeber = 1;
	g_assert_true(sond_rvg_position_betrag(abr, q, &wert, &satz, &betrag));
	g_assert_cmpint(wert, ==, EURO(10000));
	g_assert_cmpint(satz, ==, 1600);
	g_assert_cmpint(betrag, ==, 84760 + 19560);

	km->menge = 10;
	g_assert_true(sond_rvg_position_betrag(abr, km, &wert, &satz, &betrag));
	g_assert_cmpint(betrag, ==, 420);

	gchar *nr = sond_rvg_position_nummer(abr, e);

	g_assert_cmpstr(nr, ==, "1.2");
	g_free(nr);

	g_assert_true(sond_rvg_anrechnung_moeglich(abr, q, z));
	g_assert_false(sond_rvg_anrechnung_moeglich(abr, q, e)); /* dieselbe Angelegenheit */
	g_assert_false(sond_rvg_anrechnung_moeglich(abr, z, q));
	g_assert_false(sond_rvg_anrechnung_moeglich(abr, km, z));
	g_assert_true(sond_rvg_anrechnung_frueher(z->vv));
	g_assert_true(sond_rvg_anrechnung_frueher(q->vv));
	g_assert_false(sond_rvg_anrechnung_frueher(e->vv));

	sond_rvg_abrechnung_free(abr);
}

static void test_nummer(void) {
	gchar *a = sond_rvg_nummer_text("JJJJ-NNNN", 2027, 1);
	gchar *b = sond_rvg_nummer_text("R JJ/NN", 2027, 123);

	g_assert_cmpstr(a, ==, "2027-0001");
	g_assert_cmpstr(b, ==, "R 27/123");
	g_free(a);
	g_free(b);
}

static gchar* odt_teil(const gchar *pfad, const gchar *name) {
	zip_t *zip = zip_open(pfad, ZIP_RDONLY, NULL);
	zip_stat_t st;
	zip_file_t *datei = NULL;
	gchar *text = NULL;

	g_assert_nonnull(zip);
	g_assert_cmpint(zip_stat(zip, name, 0, &st), ==, 0);
	text = g_malloc0(st.size + 1);
	datei = zip_fopen(zip, name, 0);
	g_assert_cmpint(zip_fread(datei, text, st.size), ==, st.size);
	zip_fclose(datei);
	zip_discard(zip);

	return text;
}

/* content.xml der Vorlage ersetzen */
static void odt_aendern(const gchar *pfad, const gchar *content) {
	zip_t *zip = zip_open(pfad, 0, NULL);
	zip_source_t *quelle = zip_source_buffer(zip, content, strlen(content), 0);

	g_assert_cmpint(zip_file_add(zip, "content.xml", quelle, ZIP_FL_OVERWRITE), >=, 0);
	g_assert_cmpint(zip_close(zip), ==, 0);
}

static void zeitposition(SondRvgAngelegenheit *a, const gchar *tag, guint minuten,
		const gchar *text, gint64 betrag) {
	SondRvgPosition *p = sond_rvg_position_new(a, NULL);

	p->minuten = minuten;
	p->stundensatz = EURO(250);
	p->tag = g_strdup(tag);
	p->bearbeiter = g_strdup("PK");
	g_free(p->text);
	p->text = g_strdup(text);
	p->betrag = betrag;
}

static void test_nachweis(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "Beratung");
	SondRvgRechnung r = { "2027-0002", "02.01.2027", "Frau Muster\nWeg 1\n12345 Ort", "23/26 Test",
			"01.12.2026 – 02.01.2027", "Sehr geehrte Frau Muster,", "Muster ./. Meier",
			"23/26 ab", "23/26", "Muster" };
	g_autofree gchar *dir = g_dir_make_tmp("rvg-test-XXXXXX", NULL);
	g_autofree gchar *vorlage = g_build_filename(dir, "Vorlage.ott", NULL);
	g_autofree gchar *ziel = g_build_filename(dir, "n.odt", NULL);
	g_autofree gchar *ziel2 = g_build_filename(dir, "e.odt", NULL);
	g_autofree gchar *content = NULL, *json = NULL;
	SondRvgErgebnis *erg = NULL;
	SondRvgDatei *d = NULL;
	GError *error = NULL;

	zeitposition(a, "03.01.2027", 75, "Telefonat mit Gericht", EURO(312) + 50);
	zeitposition(a, "04.01.2027", 30, NULL, EURO(125));
	pos(a, "7000")->menge = 10;
	a->pauschale = FALSE;
	erg = rechnen(abr);
	g_assert_cmpint(erg->netto, ==, 31250 + 12500 + 500);
	g_assert_cmpint(erg->gebuehren, ==, 31250 + 12500);

	g_assert_true(sond_ausfertigen_vorlage_anlegen(vorlage, &error));
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	g_assert_no_error(error);
	content = odt_teil(ziel, "content.xml");
	g_assert_nonnull(strstr(content, "Zeitvergütung, 1:45 Std. (siehe Anlage)"));
	g_assert_nonnull(strstr(content, "Anlage zur Rechnung Nr. 2027-0002: Leistungsnachweis"));
	g_assert_nonnull(strstr(content, "Telefonat mit Gericht (PK)"));
	g_assert_nonnull(strstr(content, "Summe, 1:45 Std."));
	g_assert_null(strstr(content, "nach dem RVG"));
	g_assert_null(strstr(content, "Zeitvergütung 03.01.2027"));
	g_clear_pointer(&content, g_free);
	sond_rvg_ergebnis_free(erg);

	/* einzeln in der Rechnung, und die Wahl übersteht das Speichern */
	abr->zeiten_einzeln = TRUE;
	json = sond_rvg_datei_text(abr, NULL, NULL);
	d = sond_rvg_datei_aus_text(json, &error);
	g_assert_no_error(error);
	g_assert_true(d->abr->zeiten_einzeln);
	erg = rechnen(d->abr);
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel2, &r, d->abr, erg, &error));
	content = odt_teil(ziel2, "content.xml");
	g_assert_null(strstr(content, "Leistungsnachweis"));
	g_assert_nonnull(strstr(content,
			"Zeitvergütung 03.01.2027 (PK): 1:15 Std. zu 250,00 €, Telefonat mit Gericht"));

	sond_rvg_datei_free(d);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

static void auslage_position(SondRvgAngelegenheit *a, const gchar *gruppe, const gchar *text,
		gint64 betrag) {
	SondRvgPosition *p = sond_rvg_position_new(a, NULL);

	g_free(p->text);
	p->text = g_strdup(text);
	p->betrag = betrag;
	p->auslage = TRUE;
	p->gruppe = g_strdup(gruppe);
}

/* gezahlte Auslagen: nach der Gruppe des Kontos, der Rest nach Vorb. 7 und hinten */
static void test_auslagen_gruppen(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, NULL);
	SondRvgErgebnis *erg = NULL;
	GPtrArray *g = NULL;
	SondRvgAuslage *x = NULL;

	a->pauschale = FALSE;
	auslage_position(a, NULL, "Aktenversendung", EURO(12));
	auslage_position(a, "7006", "Hotel", EURO(90));
	auslage_position(a, "7004", "Bahn", EURO(80));
	auslage_position(a, NULL, "Auskunft", EURO(5));
	pos(a, "7000")->menge = 10;
	erg = rechnen(abr);
	g = sond_rvg_auslagen(abr, erg);
	g_assert_cmpuint(g->len, ==, 4);
	x = g_ptr_array_index(g, 0);
	g_assert_cmpstr(x->nummer, ==, "7000");
	x = g_ptr_array_index(g, 1);
	g_assert_cmpstr(x->nummer, ==, "7004");
	g_assert_true(x->anlage);
	x = g_ptr_array_index(g, 2);
	g_assert_cmpstr(x->nummer, ==, "7006");
	x = g_ptr_array_index(g, 3);
	g_assert_null(x->nummer);
	g_assert_cmpstr(x->text, ==, "Auslagen nach Vorb. 7 Abs. 1 S. 2 VV RVG");
	g_assert_cmpint(x->betrag, ==, EURO(17));
	g_ptr_array_unref(g);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);

	/* eine einzelne: ihr Text, dahinter die Grundlage */
	abr = sond_rvg_abrechnung_new();
	a = sond_rvg_angelegenheit_new(abr, NULL);
	a->pauschale = FALSE;
	auslage_position(a, NULL, "Aktenversendung", EURO(12));
	erg = rechnen(abr);
	g = sond_rvg_auslagen(abr, erg);
	x = g_ptr_array_index(g, 0);
	g_assert_cmpstr(x->text, ==, "Aktenversendung (Vorb. 7 Abs. 1 S. 2 VV RVG)");
	g_ptr_array_unref(g);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

static void test_odt(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "Klage <Müller & Co>");
	SondRvgRechnung r = { "2027-0001", "02.01.2027", "Frau Muster\nWeg 1\n12345 Ort", "23/26 Test",
			"01.12.2026 – 02.01.2027", "Sehr geehrte Frau Muster,", "Muster ./. Meier",
			"23/26 ab", "23/26", "Muster" };
	SondRvgErgebnis *erg = NULL;
	GError *error = NULL;
	gchar *dir = g_dir_make_tmp("rvg-test-XXXXXX", NULL);
	gchar *vorlage = g_build_filename(dir, "Vorlage.ott", NULL);
	gchar *ziel = g_build_filename(dir, "a.odt", NULL);
	gchar *ziel2 = g_build_filename(dir, "b.odt", NULL);
	gchar *content = NULL, *mimetype = NULL;
	xmlDocPtr doc = NULL;

	pos(a, "3100")->wert = EURO(10000);
	erg = rechnen(abr);

	g_assert_true(sond_ausfertigen_vorlage_anlegen(vorlage, &error));
	g_assert_no_error(error);
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	g_assert_no_error(error);
	mimetype = odt_teil(ziel, "mimetype");
	g_assert_cmpstr(mimetype, ==, "application/vnd.oasis.opendocument.text");
	content = odt_teil(ziel, "META-INF/manifest.xml");
	g_assert_null(strstr(content, "text-template"));
	g_free(content);
	content = odt_teil(vorlage, "mimetype");
	g_assert_cmpstr(content, ==, "application/vnd.oasis.opendocument.text-template");
	g_free(content);
	content = odt_teil(ziel, "content.xml");
	doc = xmlReadMemory(content, strlen(content), "content.xml", NULL, 0);
	g_assert_nonnull(doc);
	xmlFreeDoc(doc);
	/* der Vermerk bleibt bis zum Ausfertigen stehen */
	g_assert_nonnull(strstr(content, "{{vermerk}}"));
	g_assert_null(strstr(strstr(content, "{{vermerk}}") + 2, "{{"));
	g_assert_nonnull(strstr(content, "Rechnung Nr. 2027-0001"));
	g_assert_nonnull(strstr(content, "Akte: 23/26<"));
	g_assert_nonnull(strstr(content, ">Muster<"));
	/* Nummer und Zeitraum im Betreff, die Tabelle hinter der Anrede */
	g_assert_nonnull(strstr(content, "Muster ./. Meier<text:line-break/>Rechnung Nr. 2027-0001"
			"<text:line-break/>Leistungszeitraum: "));
	g_assert_nonnull(strstr(content, "Sehr geehrte Frau Muster,"));
	g_assert_true(strstr(content, "Sehr geehrte Frau Muster,") < strstr(content, "<table:table "));
	g_assert_true(strstr(content, "<table:table ") < strstr(content, "Mit freundlichen"));
	g_assert_nonnull(strstr(content, "Muster ./. Meier"));
	g_assert_nonnull(strstr(content, "Frau Muster<text:line-break/>Weg 1<text:line-break/>"));
	g_assert_nonnull(strstr(content, "Klage &lt;Müller &amp; Co&gt;"));
	g_assert_nonnull(strstr(content, "<table:table "));
	g_assert_nonnull(strstr(content, "847,60"));
	g_free(content);

	/* ein vorhandenes Ziel bleibt unberührt */
	g_assert_false(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	g_clear_error(&error);
	g_assert_true(g_file_test(ziel, G_FILE_TEST_EXISTS));

	/* Platzhalter, die LibreOffice auf mehrere Spans verteilt hat */
	odt_aendern(vorlage, "<?xml version=\"1.0\" encoding=\"UTF-8\"?><office:document-content "
			"xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
			"xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\"><office:body><office:text>"
			"<text:p>Nr. {<text:span>{rechnungs</text:span>nummer}} vom {{datum}}</text:p>"
			"<text:p><text:span>{{an</text:span>rede}}</text:p>"
			"</office:text></office:body></office:document-content>");
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel2, &r, abr, erg, &error));
	g_assert_no_error(error);
	content = odt_teil(ziel2, "content.xml");
	g_assert_null(strstr(content, "{"));
	g_assert_nonnull(strstr(content, "<table:table "));
	g_assert_nonnull(strstr(content, "2027-0001"));
	g_assert_nonnull(strstr(content, " vom 02.01.2027"));
	g_free(content);
	g_remove(ziel2);

	/* ohne {{anrede}} keine Rechnung */
	odt_aendern(vorlage, "<?xml version=\"1.0\" encoding=\"UTF-8\"?><office:document-content "
			"xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" "
			"xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\"><office:body><office:text>"
			"<text:p>{{rechnungsnummer}}</text:p></office:text></office:body></office:document-content>");
	g_assert_false(sond_rvg_odt_erstellen(vorlage, ziel2, &r, abr, erg, &error));
	g_clear_error(&error);
	g_assert_false(g_file_test(ziel2, G_FILE_TEST_EXISTS));

	g_remove(ziel);
	g_remove(vorlage);
	g_rmdir(dir);
	g_free(mimetype);
	g_free(dir);
	g_free(vorlage);
	g_free(ziel);
	g_free(ziel2);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

/* erst die Gebühren, dann die Auslagen je Nummer; aufgeschlüsselt wird in der Anlage */
static void test_anlage(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "Klage");
	SondRvgRechnung r = { NULL, "02.01.2027", "Frau Muster", "23/26", "2026",
			"Sehr geehrte Frau Muster,", "Muster ./. Meier", "23/26 ab", "23/26", "Muster" };
	SondRvgErgebnis *erg = NULL;
	GError *error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp("rvg-test-XXXXXX", NULL);
	g_autofree gchar *vorlage = g_build_filename(dir, "Vorlage.ott", NULL);
	g_autofree gchar *ziel = g_build_filename(dir, "a.odt", NULL);
	g_autofree gchar *content = NULL;
	const gchar *gebuehren = NULL, *auslagen = NULL, *anlage = NULL;

	pos(a, "3100")->wert = EURO(10000);
	pos(a, "7004")->betrag = EURO(30);    /* von Hand bei der Angelegenheit */
	pos(sond_rvg_anlage(abr), "7003")->menge = 100;
	erg = rechnen(abr);
	g_assert_cmpint(erg->gebuehren, ==, 84760);    /* ohne Pauschale und Fahrten */
	g_assert_cmpint(erg->netto_voll, ==, 84760 + 2000 + 3000 + 4200);

	g_assert_true(sond_ausfertigen_vorlage_anlegen(vorlage, &error));
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	g_assert_no_error(error);
	content = odt_teil(ziel, "content.xml");
	gebuehren = strstr(content, "Gesamt Gebühren netto");
	auslagen = strstr(content, "Gesamt Auslagen netto");
	anlage = strstr(content, "table:name=\"Anlage\"");
	g_assert_nonnull(gebuehren);
	g_assert_nonnull(auslagen);
	g_assert_nonnull(anlage);
	g_assert_nonnull(strstr(gebuehren, "847,60"));
	g_assert_true(strstr(content, "Post- und Telekommunikationspauschale") > gebuehren);
	/* eine Pauschale bei einer Angelegenheit braucht keine Aufschlüsselung */
	g_assert_null(strstr(anlage, "7002"));
	g_assert_true(strstr(content, "Fahrtkosten eigenes Kraftfahrzeug (siehe Anlage)") < auslagen);
	/* die Anlage steht hinter dem Gruß */
	g_assert_true(strstr(content, "Mit freundlichen") < anlage);
	g_assert_nonnull(strstr(anlage, "Summe Nr. 7003"));
	g_assert_nonnull(strstr(anlage, "Summe der Anlage"));
	g_assert_nonnull(strstr(anlage, "72,00"));
	/* die Nummer setzt erst das Ausfertigen ein */
	g_assert_nonnull(strstr(content, "Anlage zur Rechnung Nr. {{rechnungsnummer}}: Auslagen"));
	g_remove(ziel);
	g_clear_pointer(&content, g_free);
	sond_rvg_ergebnis_free(erg);

	/* zwei Angelegenheiten: auch die Pauschalen werden aufgeschlüsselt */
	pos(sond_rvg_angelegenheit_new(abr, "Berufung"), "3200")->wert = EURO(10000);
	erg = rechnen(abr);
	g_assert_true(sond_rvg_odt_erstellen(vorlage, ziel, &r, abr, erg, &error));
	content = odt_teil(ziel, "content.xml");
	anlage = strstr(content, "table:name=\"Anlage\"");
	g_assert_nonnull(strstr(content, "Post- und Telekommunikationspauschale (siehe Anlage)"));
	g_assert_nonnull(strstr(anlage, "Angelegenheit 1: Klage – "));
	g_assert_nonnull(strstr(anlage, "Angelegenheit 2: Berufung – "));
	g_assert_nonnull(strstr(anlage, "Summe Nr. 7002"));

	g_remove(ziel);
	g_remove(vorlage);
	g_rmdir(dir);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

static void test_datei(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "außergerichtlich");
	SondRvgAngelegenheit *b = sond_rvg_angelegenheit_new(abr, NULL);
	SondRvgRechnung r = { "2027-0001", "02.01.2027", "Frau Muster\nWeg 1", "23/26 Test", "2026" };
	SondRvgPosition *quelle = NULL, *ziel = NULL, *frei = NULL;
	GHashTable *abgewaehlt = g_hash_table_new(NULL, NULL);
	SondRvgDatei *d = NULL;
	SondRvgErgebnis *vorher = NULL, *nachher = NULL;
	GError *error = NULL;
	g_autofree gchar *json = NULL;

	quelle = pos(a, "2300");
	quelle->wert = EURO(10000);
	ziel = pos(b, "3100");
	sond_rvg_anrechnung_new(ziel, quelle);
	frei = sond_rvg_position_new(b, NULL);
	frei->text = g_strdup("Gerichtskosten");
	frei->betrag = EURO(100);
	frei->ohne_ust = TRUE;
	b->pauschale = FALSE;
	abr->vorschuss = EURO(50);
	g_hash_table_add(abgewaehlt, ziel);
	vorher = rechnen(abr);

	json = sond_rvg_datei_text(abr, abgewaehlt, &r);
	d = sond_rvg_datei_aus_text(json, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(d->nummer, ==, "2027-0001");
	g_assert_cmpstr(d->empfaenger, ==, "Frau Muster\nWeg 1");
	g_assert_cmpstr(d->akte, ==, "23/26 Test");
	g_assert_cmpuint(g_hash_table_size(d->abgewaehlt), ==, 1);
	nachher = rechnen(d->abr);
	g_assert_cmpuint(nachher->zeilen->len, ==, vorher->zeilen->len);
	g_assert_cmpint(nachher->brutto, ==, vorher->brutto);
	g_assert_cmpint(nachher->zahlbetrag, ==, vorher->zahlbetrag);
	sond_rvg_datei_free(d);

	g_assert_null(sond_rvg_datei_aus_text("{\"version\": 1}", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);

	g_hash_table_unref(abgewaehlt);
	sond_rvg_ergebnis_free(vorher);
	sond_rvg_ergebnis_free(nachher);
	sond_rvg_abrechnung_free(abr);
}

static void test_straf(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "Verteidigung");
	SondRvgPosition *einzel = NULL, *grund = NULL, *verf = NULL, *adhaesion = NULL,
			*zivil = NULL;
	SondRvgErgebnis *erg = NULL;
	GError *error = NULL;

	/* Wahlanwalt: Mittelgebühren 240 + 198 + 330, Pauschale 20 */
	grund = pos(a, "4100");
	verf = pos(a, "4106");
	pos(a, "4108");
	erg = rechnen(abr);
	g_assert_cmpint(erg->netto, ==, EURO(240) + EURO(198) + EURO(330) + EURO(20));
	sond_rvg_ergebnis_free(erg);

	/* bestellt: 192 + 158 + 264, dazu der Längenzuschlag */
	a->pkh = TRUE;
	pos(a, "4110");
	erg = rechnen(abr);
	g_assert_cmpint(erg->netto, ==, EURO(192) + EURO(158) + EURO(264) + EURO(132) + EURO(20));
	sond_rvg_ergebnis_free(erg);

	/* den Längenzuschlag gibt es nur für den bestellten Anwalt */
	a->pkh = FALSE;
	g_assert_null(sond_rvg_berechnen(abr, &error));
	g_assert_error(error, SOND_RVG_ERROR, SOND_RVG_ERROR_EINGABE);
	g_clear_error(&error);
	sond_rvg_abrechnung_free(abr);

	/* die Einzeltätigkeit wird angerechnet, auch in derselben Angelegenheit */
	abr = sond_rvg_abrechnung_new();
	a = sond_rvg_angelegenheit_new(abr, NULL);
	a->pauschale = FALSE;
	einzel = pos(a, "4302");
	verf = pos(a, "4106");
	grund = pos(a, "4100");
	g_assert_true(sond_rvg_anrechnung_moeglich(abr, einzel, verf));
	g_assert_false(sond_rvg_anrechnung_moeglich(abr, verf, grund));
	sond_rvg_anrechnung_new(verf, einzel);
	erg = rechnen(abr);
	g_assert_cmpint(erg->netto, ==, EURO(192) + EURO(198) - EURO(192) + EURO(240));
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);

	/* was auf die Zielgebühr nicht passt, geht auf die nächste - auch bei doppelter Wahl nur
	 * einmal: 4300 (437,50) auf 4100 (240) und 4106 (198) */
	abr = sond_rvg_abrechnung_new();
	a = sond_rvg_angelegenheit_new(abr, NULL);
	a->pauschale = FALSE;
	einzel = pos(a, "4300");
	grund = pos(a, "4100");
	verf = pos(a, "4106");
	sond_rvg_anrechnung_new(grund, einzel);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -43750);
	g_assert_cmpint(erg->netto, ==, EURO(240) + EURO(198));
	sond_rvg_ergebnis_free(erg);
	sond_rvg_anrechnung_new(verf, einzel);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -43750);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);

	/* wo der Anrechnungsknopf ohne passende Position erscheint */
	g_assert_true(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("4100")));
	g_assert_true(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("4105")));
	g_assert_true(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("5103")));
	g_assert_false(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("4108")));
	g_assert_false(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("4143")));
	g_assert_false(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("4302")));
	g_assert_false(sond_rvg_anrechnung_frueher(sond_rvg_vv_suchen("5104")));

	/* Variante ohne Zusatz auf der Rechnung; ein Drittel von 4143 auf 3100 */
	abr = sond_rvg_abrechnung_new();
	a = sond_rvg_angelegenheit_new(abr, NULL);
	a->pauschale = FALSE;
	pos(a, "4141.2");
	adhaesion = pos(a, "4143");
	adhaesion->wert = EURO(10000);
	a = sond_rvg_angelegenheit_new(abr, NULL);
	a->pauschale = FALSE;
	zivil = pos(a, "3100");
	zivil->wert = EURO(10000);
	g_assert_false(sond_rvg_anrechnung_moeglich(abr, zivil, adhaesion));
	sond_rvg_anrechnung_new(zivil, adhaesion);
	erg = rechnen(abr);
	g_assert_cmpstr(((SondRvgZeile*) g_ptr_array_index(erg->zeilen, 0))->nummer, ==, "4141");
	/* 198 + 2 x 652 + 847,60 - 1.304,00 / 3 */
	g_assert_cmpint(erg->netto, ==, 19800 + 130400 + 84760 - 43467);
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

void test_sond_rvg_register(void) {
	g_test_add_func("/sond_rvg/nummer", test_nummer);
	g_test_add_func("/sond_rvg/odt", test_odt);
	g_test_add_func("/sond_rvg/anlage", test_anlage);
	g_test_add_func("/sond_rvg/datei", test_datei);
	g_test_add_func("/sond_rvg/tabelle", test_tabelle);
	g_test_add_func("/sond_rvg/katalog", test_katalog);
	g_test_add_func("/sond_rvg/klage", test_klage);
	g_test_add_func("/sond_rvg/mehrere_auftraggeber", test_mehrere_auftraggeber);
	g_test_add_func("/sond_rvg/anrechnung", test_anrechnung);
	g_test_add_func("/sond_rvg/mahnverfahren", test_mahnverfahren);
	g_test_add_func("/sond_rvg/teilwerte", test_teilwerte);
	g_test_add_func("/sond_rvg/betragsrahmen", test_betragsrahmen);
	g_test_add_func("/sond_rvg/auslagen", test_auslagen);
	g_test_add_func("/sond_rvg/fehler", test_fehler);
	g_test_add_func("/sond_rvg/eingabe", test_eingabe);
	g_test_add_func("/sond_rvg/entfernen", test_entfernen);
	g_test_add_func("/sond_rvg/wert_vorschlag", test_wert_vorschlag);
	g_test_add_func("/sond_rvg/entgelte", test_entgelte);
	g_test_add_func("/sond_rvg/position", test_position);
	g_test_add_func("/sond_rvg/nachweis", test_nachweis);
	g_test_add_func("/sond_rvg/auslagen_gruppen", test_auslagen_gruppen);
	g_test_add_func("/sond_rvg/straf", test_straf);
}
