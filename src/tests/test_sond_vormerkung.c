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

#include "../sond_client/modules/buch/sond_buchung.h"
#include "../sond_client/modules/schriftverkehr/sond_ausfertigen.h"
#include "../sond_client/modules/rvg/sond_vormerkung.h"
#include "../sond_client/modules/rvg/sond_rvg.h"
#include "../sond_client/modules/rvg/sond_rvg_konto.h"
#include "../sond_client/modules/rvg/sond_rvg_posten.h"
#include "../sond_client/modules/rvg/sond_rvg_datei.h"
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

static SondRechnung* gebucht(gint64 id, const gchar *nummer, const gchar *datum, gint64 netto,
		gint64 ust) {
	SondRechnung *r = rechnung(nummer, NULL);

	r->id = id;
	g_free(r->datum);
	r->datum = g_strdup(datum);
	r->netto = netto;
	r->ust = ust;

	return r;
}

static const SondKontoZeile* konto_zeile(GPtrArray *zeilen, guint i) {
	return g_ptr_array_index(zeilen, i);
}

/* Vorschuss, Schlussrechnung mit Abzug, Storno: Reihenfolge, Vorzeichen, Saldo */
static void test_konto(void) {
	GPtrArray *r = g_ptr_array_new_with_free_func((GDestroyNotify) sond_rechnung_free);
	SondRechnung *a = gebucht(10, "2026-0001", "2026-11-01", 100000, 19000);
	SondRechnung *b = gebucht(11, "2026-0002", "2026-12-31", 50000, 9500);
	SondRechnung *c = gebucht(12, "2026-0003", "2026-12-31", -50000, -9500);
	GPtrArray *zeilen = NULL;
	gint64 h = 1, aus = 1, fremd = 1;

	b->durchlaufend = 1200;
	c->durchlaufend = -1200;
	g_free(a->empfaenger);
	a->empfaenger = g_strdup("per E-Mail: m@example.org\nManfred Muster\nWeg 1");
	g_free(b->empfaenger);
	b->empfaenger = g_strdup("Erika Muster\nWeg 2");
	g_free(b->abgezogen);
	b->abgezogen = g_strdup("2026-0001\n");
	g_free(b->storniert);
	b->storniert = g_strdup("2026-0003");
	g_free(c->bezug);
	c->bezug = g_strdup("2026-0002");

	/* unsortiert, wie es kommen mag */
	g_ptr_array_add(r, c);
	g_ptr_array_add(r, a);
	g_ptr_array_add(r, b);
	zeilen = sond_konto_zeilen(r);
	g_assert_cmpuint(zeilen->len, ==, 3);
	g_assert_true(konto_zeile(zeilen, 0)->rechnung == a);
	g_assert_true(konto_zeile(zeilen, 1)->rechnung == b);
	g_assert_true(konto_zeile(zeilen, 2)->rechnung == c);
	g_assert_cmpstr(konto_zeile(zeilen, 0)->text, ==, "Rechnung 2026-0001 an Manfred Muster");
	g_assert_cmpstr(konto_zeile(zeilen, 1)->text, ==, "Rechnung 2026-0002 an Erika Muster "
			"(abzüglich 2026-0001) – storniert durch 2026-0003, dazu 12,00 € "
			"durchlaufende Posten");
	g_assert_true(g_str_has_prefix(konto_zeile(zeilen, 2)->text,
			"Stornorechnung 2026-0003 zu 2026-0002"));
	g_assert_cmpint(konto_zeile(zeilen, 0)->honorar, ==, -119000);
	g_assert_cmpint(konto_zeile(zeilen, 1)->honorar, ==, -59500);
	g_assert_cmpint(konto_zeile(zeilen, 2)->honorar, ==, 59500);
	/* Storno hebt genau auf: es bleibt die erste Rechnung */
	sond_konto_saldo(zeilen, &h, &aus, &fremd);
	g_assert_cmpint(h, ==, -119000);
	g_assert_cmpint(aus, ==, 0);
	g_assert_cmpint(fremd, ==, 0);
	g_ptr_array_unref(zeilen);

	/* leeres Konto */
	g_ptr_array_set_size(r, 0);
	zeilen = sond_konto_zeilen(r);
	sond_konto_saldo(zeilen, &h, &aus, &fremd);
	g_assert_cmpuint(zeilen->len, ==, 0);
	g_assert_cmpint(h, ==, 0);
	g_ptr_array_unref(zeilen);
	g_ptr_array_unref(r);
}

static void test_konto_betrag(void) {
	static const struct {
		gint64 cent;
		const gchar *text;
	} faelle[] = { { 103244, "+1.032,44" }, { -43800, "-438,00" }, { 0, "0,00" },
			{ 5, "+0,05" }, { -5, "-0,05" }, { -123456789, "-1.234.567,89" } };

	for (guint i = 0; i < G_N_ELEMENTS(faelle); i++) {
		g_autofree gchar *text = sond_konto_betrag_text(faelle[i].cent);

		g_assert_cmpstr(text, ==, faelle[i].text);
	}
}

/* Zeilen aus dem, was im Knoten steht: so, wie die Seite sie bekommt */
static void test_konto_knoten(void) {
	GPtrArray *r = g_ptr_array_new_with_free_func((GDestroyNotify) sond_rechnung_free);
	SondRechnung *a = gebucht(7, "2026-0001", "2026-12-31", 86760, 16484);
	SondGraphNode *node = sond_graph_node_new();
	GPtrArray *zeilen = NULL;

	sond_rechnung_in_knoten(a, node);
	g_ptr_array_add(r, sond_rechnung_aus_knoten(node));
	zeilen = sond_konto_zeilen(r);
	g_assert_cmpint(konto_zeile(zeilen, 0)->honorar, ==, -103244);
	g_assert_cmpstr(konto_zeile(zeilen, 0)->datum, ==, "2026-12-31");
	g_ptr_array_unref(zeilen);
	g_ptr_array_unref(r);
	g_object_unref(node);
	sond_rechnung_free(a);
}

/* Zahlungen aus dem Journal in ihren Spalten; durchlaufende Posten zählen nicht doppelt */
static void test_konto_buchungen(void) {
	static const struct {
		const gchar *datum, *gegen;
		gint64 betrag;
	} faelle[] = { { "2026-12-30", "8400", 119000 }, { "2026-12-30", "1590", 1250 },
			{ "2026-12-01", "1590", -1250 }, { "2026-12-30", "1592", 500000 },
			{ "2026-12-30", "4670", -999 } };
	g_autoptr(GPtrArray) konten = sond_konto_vorschlag();
	g_autoptr(GPtrArray) buchungen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	g_autoptr(GPtrArray) rechnungen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_rechnung_free);
	g_autoptr(GPtrArray) zeilen = NULL;
	SondRechnung *r = g_new0(SondRechnung, 1);
	gint64 h = 0, aus = 0, fremd = 0;

	r->nummer = g_strdup("2026-0001");
	r->datum = g_strdup("2026-12-30");
	r->netto = 100000;
	r->ust = 19000;
	r->durchlaufend = 1250;
	g_ptr_array_add(rechnungen, r);
	for (guint i = 0; i < G_N_ELEMENTS(faelle); i++) {
		SondBuchung *b = sond_buchung_new();

		b->datum = g_strdup(faelle[i].datum);
		b->konto = g_strdup("1200");
		b->gegenkonto = g_strdup(faelle[i].gegen);
		b->betrag = faelle[i].betrag;
		b->nummer = i + 1;
		b->text = g_strdup("Zahlung");
		g_ptr_array_add(buchungen, b);
	}
	zeilen = sond_konto_zeilen(rechnungen);
	sond_konto_buchungen(zeilen, buchungen, konten);
	g_assert_cmpuint(zeilen->len, ==, 5);    /* die Kosten auf 4670 nicht */
	g_assert_cmpstr(konto_zeile(zeilen, 0)->datum, ==, "2026-12-01");
	g_assert_true(konto_zeile(zeilen, 1)->rechnung == r);    /* vor den Zahlungen des Tages */
	g_assert_true(g_str_has_suffix(konto_zeile(zeilen, 1)->text, " – bezahlt"));
	g_assert_cmpstr(konto_zeile(zeilen, 2)->text, ==, "Zahlung (Bank, Nr. 1)");
	sond_konto_saldo(zeilen, &h, &aus, &fremd);
	g_assert_cmpint(h, ==, 0);
	g_assert_cmpint(aus, ==, 0);
	g_assert_cmpint(fremd, ==, 500000);

	/* Storniertes und Gegenbuchung stehen grau da und heben sich auf */
	{
		SondBuchung *alt = g_ptr_array_index(buchungen, 0);
		SondBuchung *gegen = sond_buchung_kopie(alt);
		g_autoptr(GPtrArray) neu = sond_konto_zeilen(rechnungen);
		guint grau = 0;

		alt->storniert = TRUE;
		gegen->storno_zu = 1;
		gegen->betrag = -alt->betrag;
		g_ptr_array_add(buchungen, gegen);
		sond_konto_buchungen(neu, buchungen, konten);
		g_assert_cmpuint(neu->len, ==, 6);
		for (guint i = 0; i < neu->len; i++)
			grau += konto_zeile(neu, i)->grau;
		g_assert_cmpuint(grau, ==, 2);
		sond_konto_saldo(neu, &h, &aus, &fremd);
		g_assert_cmpint(h, ==, -119000);    /* die Zahlung ist storniert: die Rechnung steht */
		g_assert_cmpint(fremd, ==, 500000);
	}
}

/* gewählte Rechnung vor § 366, Überzahlung und Rest auf die älteste, Rückzahlung */
static void test_konto_offen(void) {
	g_autoptr(GPtrArray) konten = sond_konto_vorschlag();
	g_autoptr(GPtrArray) r = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_rechnung_free);
	g_autoptr(GPtrArray) buchungen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	gint64 offen[3] = { 0 };
	SondBuchung *b = NULL;

	/* neueste zuerst, wie sie vom Server kommen */
	g_ptr_array_add(r, gebucht(12, "2026-0003", "2026-12-20", 30000, 0));
	g_ptr_array_add(r, gebucht(11, "2026-0002", "2026-11-01", 20000, 0));
	g_ptr_array_add(r, gebucht(10, "2026-0001", "2026-10-01", 10000, 0));
	b = sond_buchung_new();
	b->gegenkonto = g_strdup("8400");
	b->betrag = 25000;
	g_ptr_array_add(buchungen, b);
	sond_konto_offen(r, buchungen, konten, offen);
	g_assert_cmpint(offen[2], ==, 0);        /* die älteste */
	g_assert_cmpint(offen[1], ==, 5000);
	g_assert_cmpint(offen[0], ==, 30000);

	b->rechnung_id = 12;                     /* auf die jüngste gezahlt */
	sond_konto_offen(r, buchungen, konten, offen);
	g_assert_cmpint(offen[0], ==, 5000);
	g_assert_cmpint(offen[1], ==, 20000);
	g_assert_cmpint(offen[2], ==, 10000);

	b->betrag = 35000;                       /* mehr als sie: Rest auf die älteste */
	sond_konto_offen(r, buchungen, konten, offen);
	g_assert_cmpint(offen[0], ==, 0);
	g_assert_cmpint(offen[2], ==, 5000);
	g_assert_cmpint(offen[1], ==, 20000);

	b = sond_buchung_new();                  /* Rückzahlung ohne Angabe: von der jüngsten */
	b->gegenkonto = g_strdup("8400");
	b->betrag = -10000;
	g_ptr_array_add(buchungen, b);
	sond_konto_offen(r, buchungen, konten, offen);
	g_assert_cmpint(offen[0] + offen[1] + offen[2], ==, 35000);

	b->storno_zu = 1;                        /* eine Gegenbuchung zählt nicht */
	((SondBuchung*) g_ptr_array_index(buchungen, 0))->storniert = TRUE;
	sond_konto_offen(r, buchungen, konten, offen);
	g_assert_cmpint(offen[0] + offen[1] + offen[2], ==, 60000);
}

static SondVormerkung* posten(gint64 id, const gchar *art, const gchar *datum, gint64 menge) {
	SondVormerkung *v = sond_vormerkung_new(art);

	v->id = id;
	g_free(v->datum);
	v->datum = g_strdup(datum);
	v->menge = menge;

	return v;
}

static SondVormerkung* zeitposten(gint64 id, const gchar *von, const gchar *bis, gint64 satz) {
	SondVormerkung *v = posten(id, SOND_VORMERKUNG_ZEIT, "2026-12-12", 0);

	v->von = g_strdup(von);
	v->bis = g_strdup(bis);
	v->satz = satz;

	return v;
}

static void test_uhr(void) {
	SondVormerkung *v = zeit("23:50", "23:50"), *w = NULL;
	SondGraphNode *node = sond_graph_node_new();
	g_autofree gchar *ende = NULL, *frueh = NULL, *angabe = NULL;

	g_clear_pointer(&v->bis, g_free);
	g_free(v->datum);
	v->datum = g_strdup("2026-12-31");
	v->laeuft = TRUE;
	g_assert_cmpint(sond_vormerkung_laufzeit(v, "2026-12-31", "23:55"), ==, 5);
	g_assert_cmpint(sond_vormerkung_laufzeit(v, "2027-01-01", "00:05"), ==, 15);
	g_assert_cmpint(sond_vormerkung_laufzeit(v, "2026-12-31", "23:00"), ==, 0);
	ende = sond_vormerkung_ende(v, "2026-12-31", "23:50");
	g_assert_cmpstr(ende, ==, "23:51");
	g_assert_null(sond_vormerkung_ende(v, "2027-01-01", "00:05"));
	angabe = sond_vormerkung_angabe(v);
	g_assert_cmpstr(angabe, ==, "23:50 – läuft");

	sond_vormerkung_in_knoten(v, node);
	w = sond_vormerkung_aus_knoten(node);
	g_assert_true(w->laeuft);
	/* gestoppt: die Eigenschaft verschwindet */
	w->laeuft = FALSE;
	w->bis = g_strdup("23:59");
	sond_vormerkung_in_knoten(w, node);
	sond_vormerkung_free(w);
	w = sond_vormerkung_aus_knoten(node);
	g_assert_false(w->laeuft);

	sond_vormerkung_free(w);
	sond_vormerkung_free(v);
	g_object_unref(node);
}

static void test_takt(void) {
	g_assert_cmpint(sond_rvg_takt_minuten(1, 5), ==, 5);
	g_assert_cmpint(sond_rvg_takt_minuten(5, 5), ==, 5);
	g_assert_cmpint(sond_rvg_takt_minuten(6, 5), ==, 10);
	g_assert_cmpint(sond_rvg_takt_minuten(75, 1), ==, 75);
	g_assert_cmpint(sond_rvg_takt_minuten(61, 15), ==, 75);
	g_assert_cmpint(sond_rvg_zeitbetrag(75, 25000), ==, 31250);
	g_assert_cmpint(sond_rvg_zeitbetrag(5, 25000), ==, 2083);
	g_assert_cmpint(sond_rvg_zeitbetrag(10, 25000), ==, 4167);
}

/* alle Arten übernehmen, rechnen, speichern, laden, nicht doppelt */
static void test_posten(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *ang = sond_rvg_angelegenheit_new(abr, NULL);
	GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_vormerkung_free);
	GError *error = NULL;
	SondRvgErgebnis *erg = NULL;
	SondRvgDatei *d = NULL;
	g_autofree gchar *json = NULL;
	g_autoptr(GArray) ids = NULL;
	SondRvgPosition *p = NULL;
	SondRvgAngelegenheit *anlage = NULL;

	g_ptr_array_add(liste, zeitposten(1, "09:00", "10:13", 25000));
	g_ptr_array_add(liste, posten(2, SOND_VORMERKUNG_KILOMETER, "2026-12-12", 100));
	g_ptr_array_add(liste, posten(3, SOND_VORMERKUNG_KILOMETER, "2026-12-13", 20));
	g_ptr_array_add(liste, posten(4, SOND_VORMERKUNG_KOPIEN, "2026-12-13", 40));
	g_ptr_array_add(liste, posten(5, SOND_VORMERKUNG_KOPIEN, "2026-12-14", 30));
	g_ptr_array_add(liste, posten(6, SOND_VORMERKUNG_ABWESENHEIT, "2026-12-12", 1));
	g_ptr_array_add(liste, posten(7, SOND_VORMERKUNG_ABWESENHEIT, "2026-12-13", 2));
	g_ptr_array_add(liste, posten(8, SOND_VORMERKUNG_ABWESENHEIT, "2026-12-14", 3));

	/* ohne Takt: nichts übernommen */
	g_assert_false(sond_rvg_posten_uebernehmen(abr, ang, liste, 0, &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpuint(ang->positionen->len, ==, 0);

	g_assert_true(sond_rvg_posten_uebernehmen(abr, ang, liste, 5, &error));
	/* Zeit und Kopien in der Angelegenheit, Fahrten und Abwesenheiten einzeln in der Anlage */
	g_assert_cmpuint(ang->positionen->len, ==, 2);
	g_assert_cmpuint(abr->angelegenheiten->len, ==, 2);
	g_assert_cmpuint(sond_rvg_anzahl(abr), ==, 1);
	anlage = sond_rvg_anlage(abr);
	g_assert_true(anlage->anlage);
	g_assert_false(anlage->pauschale);
	g_assert_cmpuint(anlage->positionen->len, ==, 5);
	p = g_ptr_array_index(ang->positionen, 0);
	g_assert_cmpuint(p->minuten, ==, 75);
	g_assert_cmpstr(p->tag, ==, "12.12.2026");
	g_assert_cmpint(p->betrag, ==, 31250);
	p = g_ptr_array_index(ang->positionen, 1);
	g_assert_cmpuint(p->menge, ==, 70);
	g_assert_cmpstr(p->posten, ==, "4,5");
	p = g_ptr_array_index(anlage->positionen, 0);
	g_assert_cmpuint(p->menge, ==, 100);
	g_assert_cmpstr(p->posten, ==, "2");
	g_assert_nonnull(strstr(p->text, " am 12.12.2026 (100 km)"));

	erg = sond_rvg_berechnen(abr, &error);
	g_assert_no_error(error);
	/* 312,50 + 120 km 50,40 + 50 x 0,50 + 20 x 0,15 = 28,00 + 30 + 50 + 80; keine Pauschale */
	g_assert_cmpint(erg->netto, ==, 31250 + 5040 + 2800 + 3000 + 5000 + 8000);
	sond_rvg_ergebnis_free(erg);

	/* dieselben noch einmal: nichts doppelt */
	g_assert_true(sond_rvg_posten_uebernehmen(abr, ang, liste, 5, &error));
	g_assert_cmpuint(ang->positionen->len, ==, 2);
	g_assert_cmpuint(anlage->positionen->len, ==, 5);

	/* mit den Eingaben gespeichert und wieder gelesen */
	json = sond_rvg_datei_text(abr, NULL, NULL);
	d = sond_rvg_datei_aus_text(json, &error);
	g_assert_no_error(error);
	ids = sond_rvg_posten_ids(d->abr);
	g_assert_cmpuint(ids->len, ==, 8);
	for (gint64 i = 1; i <= 8; i++)
		g_assert_true(sond_rvg_posten_enthalten(d->abr, i));
	g_assert_false(sond_rvg_posten_enthalten(d->abr, 9));

	/* die Anlage bleibt beim Lesen Anlage und hinter neuen Angelegenheiten */
	g_assert_cmpuint(sond_rvg_anzahl(d->abr), ==, 1);
	sond_rvg_angelegenheit_new(d->abr, "zweite");
	g_assert_cmpuint(sond_rvg_anzahl(d->abr), ==, 2);
	g_assert_true(sond_rvg_anlage(d->abr)->anlage);
	g_assert_cmpuint(d->abr->angelegenheiten->len, ==, 3);

	/* Position entfernt: ihre Posten sind wieder frei */
	sond_rvg_position_entfernen(abr, ang, g_ptr_array_index(ang->positionen, 1));
	g_assert_false(sond_rvg_posten_enthalten(abr, 4));
	g_assert_false(sond_rvg_posten_enthalten(abr, 5));

	sond_rvg_datei_free(d);
	g_ptr_array_unref(liste);
	sond_rvg_abrechnung_free(abr);
}

/* gezahlte Auslage aus dem Journal: netto in die Anlage, keine Gebühr */
static void test_gezahlt(void) {
	SondRvgAbrechnung *abr = sond_rvg_abrechnung_new();
	SondRvgAngelegenheit *ang = sond_rvg_angelegenheit_new(abr, NULL);
	g_autoptr(GPtrArray) liste = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_vormerkung_free);
	g_autofree gchar *json = NULL;
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_AUSLAGE);
	SondGraphNode *node = sond_graph_node_new();
	SondRvgErgebnis *erg = NULL;
	SondRvgDatei *d = NULL;
	GError *error = NULL;

	v->datum = g_strdup("2026-12-30");
	v->text = g_strdup("Bahnfahrt Bonn");
	g_assert_false(sond_vormerkung_pruefen(v, NULL));    /* ohne Betrag */
	v->betrag = 4000;
	v->buchung = 5;
	g_assert_true(sond_vormerkung_pruefen(v, NULL));
	sond_vormerkung_in_knoten(v, node);
	g_ptr_array_add(liste, sond_vormerkung_aus_knoten(node));
	sond_vormerkung_free(v);
	g_object_unref(node);
	v = g_ptr_array_index(liste, 0);
	v->id = 9;
	g_assert_cmpint(v->betrag, ==, 4000);
	g_assert_cmpint(v->buchung, ==, 5);

	g_assert_true(sond_rvg_posten_uebernehmen(abr, ang, liste, 0, &error));
	g_assert_cmpuint(ang->positionen->len, ==, 0);
	g_assert_cmpuint(sond_rvg_anlage(abr)->positionen->len, ==, 1);
	g_assert_true(sond_rvg_posten_enthalten(abr, 9));
	json = sond_rvg_datei_text(abr, NULL, NULL);
	d = sond_rvg_datei_aus_text(json, &error);
	g_assert_no_error(error);
	abr->ust_prozent = d->abr->ust_prozent = 19;
	erg = sond_rvg_berechnen(d->abr, &error);
	g_assert_no_error(error);
	g_assert_cmpint(erg->netto, ==, 4000);
	g_assert_cmpint(erg->ust, ==, 760);
	g_assert_cmpint(erg->gebuehren, ==, 0);
	{
		g_autoptr(GPtrArray) auslagen = sond_rvg_auslagen(d->abr, erg);

		g_assert_cmpuint(auslagen->len, ==, 1);
		g_assert_cmpstr(((SondRvgAuslage*) g_ptr_array_index(auslagen, 0))->text, ==,
				"30.12.2026 Bahnfahrt Bonn (Vorb. 7 Abs. 1 S. 2 VV RVG)");
	}
	sond_rvg_ergebnis_free(erg);
	sond_rvg_datei_free(d);

	/* Gegenposten: negativ übernommen, die Rechnung schreibt gut */
	{
		SondVormerkung *g = sond_vormerkung_new(SOND_VORMERKUNG_AUSLAGE);

		g->id = 10;
		g->datum = g_strdup("2026-12-31");
		g->text = g_strdup("Storno: Bahnfahrt Bonn");
		g->betrag = -1500;
		g_assert_true(sond_vormerkung_pruefen(g, NULL));
		g_ptr_array_add(liste, g);
	}
	g_assert_true(sond_rvg_posten_uebernehmen(abr, ang, liste, 0, &error));
	erg = sond_rvg_berechnen(abr, &error);
	g_assert_no_error(error);
	g_assert_cmpint(erg->netto, ==, 2500);
	g_assert_cmpint(erg->ust, ==, 475);
	{
		g_autoptr(GPtrArray) auslagen = sond_rvg_auslagen(abr, erg);
		g_autofree gchar *betrag = sond_rvg_betrag_text(-1500);

		/* eine Gruppe, beide Zeilen, saldiert */
		g_assert_cmpuint(auslagen->len, ==, 1);
		g_assert_cmpuint(((SondRvgAuslage*) g_ptr_array_index(auslagen, 0))->zeilen->len, ==, 2);
		g_assert_cmpint(((SondRvgAuslage*) g_ptr_array_index(auslagen, 0))->betrag, ==, 2500);
		g_assert_cmpstr(betrag, ==, "-15,00");
	}
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);
}

/* Auslagen sind die Buchungen selbst; Buchung und Storno ohne Rechnung ohne Haken */
static void test_aus_buchung(void) {
	g_autoptr(GPtrArray) liste = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_vormerkung_free);
	const struct {
		gint64 id, betrag, storno_zu;
		gboolean storniert;
	} faelle[] = { { 1, -11900, 0, TRUE }, { 2, 11900, 1, FALSE }, { 3, -11900, 0, FALSE } };
	SondVormerkung *alt = NULL, *gegen = NULL, *neu = NULL;

	for (guint i = 0; i < G_N_ELEMENTS(faelle); i++) {
		SondBuchung *b = sond_buchung_new();

		b->id = faelle[i].id;
		b->nummer = i + 1;
		b->datum = g_strdup("2026-12-30");
		b->text = g_strdup("Bahn");
		b->sb = g_strdup("AB");
		b->betrag = faelle[i].betrag;
		b->ust = 19;
		b->storno_zu = faelle[i].storno_zu;
		b->storniert = faelle[i].storniert;
		g_ptr_array_add(liste, sond_vormerkung_aus_buchung(b));
		sond_buchung_free(b);
	}
	alt = g_ptr_array_index(liste, 0);
	gegen = g_ptr_array_index(liste, 1);
	neu = g_ptr_array_index(liste, 2);
	g_assert_cmpint(alt->id, ==, 1);
	g_assert_cmpstr(alt->art, ==, SOND_VORMERKUNG_AUSLAGE);
	g_assert_cmpint(alt->betrag, ==, 10000);
	g_assert_cmpint(gegen->betrag, ==, -10000);
	g_assert_cmpstr(alt->bearbeiter, ==, "AB");
	g_assert_true(alt->aus_journal && alt->grau && gegen->grau);
	g_assert_false(neu->grau);
	sond_vormerkung_vorwahl(liste);
	g_assert_true(alt->ohne_haken && gegen->ohne_haken);
	g_assert_false(neu->ohne_haken);

	/* abgerechnet: das Storno ist eine Gutschrift und bleibt vorgewählt */
	alt->ohne_haken = gegen->ohne_haken = FALSE;
	alt->rechnung = g_strdup("2026-0001");
	sond_vormerkung_vorwahl(liste);
	g_assert_false(gegen->ohne_haken);
}

void test_sond_vormerkung_register(void) {
	g_test_add_func("/sond_vormerkung/takt", test_takt);
	g_test_add_func("/sond_vormerkung/posten", test_posten);
	g_test_add_func("/sond_vormerkung/gezahlt", test_gezahlt);
	g_test_add_func("/sond_vormerkung/aus_buchung", test_aus_buchung);
	g_test_add_func("/sond_vormerkung/konto", test_konto);
	g_test_add_func("/sond_vormerkung/konto_betrag", test_konto_betrag);
	g_test_add_func("/sond_vormerkung/konto_knoten", test_konto_knoten);
	g_test_add_func("/sond_vormerkung/konto_buchungen", test_konto_buchungen);
	g_test_add_func("/sond_vormerkung/konto_offen", test_konto_offen);
	g_test_add_func("/sond_vormerkung/entwurf", test_entwurf);
	g_test_add_func("/sond_vormerkung/dateien", test_dateien);
	g_test_add_func("/sond_vormerkung/abzug", test_abzug);
	g_test_add_func("/sond_vormerkung/rechnung", test_rechnung);
	g_test_add_func("/sond_vormerkung/zeit", test_zeit);
	g_test_add_func("/sond_vormerkung/uhr", test_uhr);
	g_test_add_func("/sond_vormerkung/arten", test_arten);
	g_test_add_func("/sond_vormerkung/knoten", test_knoten);
}
