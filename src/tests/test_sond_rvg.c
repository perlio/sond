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

#include "../sond_client/modules/rvg/sond_rvg.h"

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
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "außergerichtlich", EURO(10000));
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "Klage", EURO(10000));
	SondRvgErgebnis *erg = NULL;

	pos(a, "2300");
	pos(a, "7002");
	pos(g, "3100");
	pos(g, "3104");
	pos(g, "7002");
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
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a", EURO(10000));
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g", EURO(10000));
	SondRvgPosition *q = pos(a, "2300");
	SondRvgPosition *z = pos(g, "3100");
	SondRvgErgebnis *erg = NULL;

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
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g", EURO(5000));
	SondRvgPosition *z = pos(g, "3100");
	SondRvgAnrechnung *a = sond_rvg_anrechnung_new(z, NULL);
	SondRvgErgebnis *erg = NULL;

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
	g->wert = EURO(10000);
	erg = rechnen(abr);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_ANRECHNUNG), ==, -46086);
	g_assert_cmpint(summe(erg, SOND_RVG_ZEILE_KAPPUNG), ==, 46086 - 42380);
	sond_rvg_ergebnis_free(erg);

	sond_rvg_abrechnung_free(abr);
}

static void test_mahnverfahren(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a", EURO(10000));
	SondRvgAngelegenheit *m = sond_rvg_angelegenheit_new(abr, "m", EURO(10000));
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g", EURO(10000));
	SondRvgErgebnis *erg = NULL;

	pos(a, "2300");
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
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g", EURO(10000));
	SondRvgErgebnis *erg = NULL;

	pos(g, "3100");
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
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a", 0);
	SondRvgAngelegenheit *g = sond_rvg_angelegenheit_new(abr, "g", 0);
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
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a", EURO(500));
	SondRvgPosition *p = NULL;
	SondRvgErgebnis *erg = NULL;

	/* Pauschale: 20 % von 15,45 € */
	pos(a, "2301");
	pos(a, "7002");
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
	SondRvgAngelegenheit *a = sond_rvg_angelegenheit_new(abr, "a", 0);
	SondRvgPosition *p = pos(a, "2300");

	g_assert_null(sond_rvg_position_new(a, "9999"));
	fehler_erwartet(abr, SOND_RVG_ERROR_EINGABE); /* kein Wert */

	a->wert = EURO(1000);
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

void test_sond_rvg_register(void) {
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
}
