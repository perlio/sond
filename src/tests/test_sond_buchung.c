/*
 sond (test_sond_buchung.c) - Akten, Beweisstücke, Unterlagen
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

#include <gio/gio.h>

#include "../sond_client/modules/buch/sond_buchung.h"

static void test_betrag(void) {
	gint64 c = 0;

	g_assert_true(sond_buchung_betrag_lesen("+5.000", &c));
	g_assert_cmpint(c, ==, 500000);
	g_assert_true(sond_buchung_betrag_lesen(" -1.234,5 ", &c));
	g_assert_cmpint(c, ==, -123450);
	g_assert_true(sond_buchung_betrag_lesen("0,07", &c));
	g_assert_cmpint(c, ==, 7);
	g_assert_false(sond_buchung_betrag_lesen("", &c));
	g_assert_false(sond_buchung_betrag_lesen("-", &c));
	g_assert_false(sond_buchung_betrag_lesen("1,234", &c));
	g_assert_false(sond_buchung_betrag_lesen("1,2.3", &c));
	g_assert_false(sond_buchung_betrag_lesen("abc", &c));
	g_assert_cmpint(sond_buchung_steuer(11900, 19), ==, 1900);
	g_assert_cmpint(sond_buchung_steuer(-11900, 19), ==, -1900);
	g_assert_cmpint(sond_buchung_steuer(1000, 7), ==, 65);
	g_assert_cmpint(sond_buchung_steuer(1000, 0), ==, 0);
}

static GPtrArray* plan(void) {
	GPtrArray *konten = sond_konto_vorschlag();

	for (guint i = 0; i < konten->len; i++)
		((SondKonto*) g_ptr_array_index(konten, i))->id = i + 1;

	return konten;
}

static SondKonto* konto(GPtrArray *konten, const gchar *nummer) {
	for (guint i = 0; i < konten->len; i++) {
		SondKonto *k = g_ptr_array_index(konten, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}
	g_assert_not_reached();

	return NULL;
}

static SondBuchung* zeile(GPtrArray *zeilen, const gchar *datum, gint64 betrag,
		const gchar *gegen, gint64 akte) {
	SondBuchung *b = sond_buchung_new();

	b->datum = g_strdup(datum);
	b->betrag = betrag;
	b->gegenkonto = g_strdup(gegen);
	b->akte_id = akte;
	b->text = g_strdup("Text");
	g_ptr_array_add(zeilen, b);

	return b;
}

static void test_bank(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	SondKonto *bank = konto(konten, "1200");
	SondAuszug *a = sond_auszug_new("1200");
	SondBuchung *b = NULL;

	a->datum = g_strdup("2026-12-31");
	a->anfang = 431000;
	a->ende = 879750;
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));    /* keine Zeile */
	zeile(zeilen, "2026-12-29", 500000, "1592", 7);
	zeile(zeilen, "2026-12-30", -50000, "4210", 0);
	b = zeile(zeilen, "2026-12-30", -1250, "1590", 7);
	g_assert_true(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
	a->ende++;
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
	a->ende--;
	b->akte_id = 0;    /* durchlaufender Posten ohne Akte */
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
	b->akte_id = 7;
	g_free(b->gegenkonto);
	b->gegenkonto = g_strdup("1200");    /* sich selbst */
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
	g_free(b->gegenkonto);
	b->gegenkonto = g_strdup("1590");
	bank->anfang_datum = g_strdup("2026-12-30");    /* die erste Zeile liegt davor */
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
	g_clear_pointer(&bank->anfang_datum, g_free);
	g_assert_false(sond_buchung_pruefen(konto(konten, "4210"), a, zeilen, konten, NULL));
	sond_auszug_free(a);
}

static void test_kasse_umbuchung(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	SondAuszug *a = sond_auszug_new("1000");
	SondBuchung *aus = NULL;

	a->datum = g_strdup("2026-12-31");
	a->anfang = 1000;
	a->ende = 500;
	aus = zeile(zeilen, "2026-12-01", -2000, "4930", 0);
	zeile(zeilen, "2026-12-02", 1500, "1360", 0);
	/* erst ausgegeben, dann eingelegt: die Kasse wäre leer gewesen */
	g_assert_false(sond_buchung_pruefen(konto(konten, "1000"), a, zeilen, konten, NULL));
	g_free(aus->datum);
	aus->datum = g_strdup("2026-12-02");
	g_assert_true(sond_buchung_pruefen(konto(konten, "1000"), a, zeilen, konten, NULL));

	g_ptr_array_set_size(zeilen, 0);
	a->anfang = 0;    /* nichts auf dem Umbuchungskonto */
	zeile(zeilen, "2026-12-31", -120000, "1592", 7);
	aus = zeile(zeilen, "2026-12-31", 120000, "8400", 7);
	g_assert_true(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	aus->betrag++;
	g_assert_false(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));

	/* -100 geparkt: davon darf ein Teil weg, nicht mehr und nicht in die andere Richtung */
	g_ptr_array_set_size(zeilen, 0);
	a->anfang = -10000;
	aus = zeile(zeilen, "2026-12-31", -4000, "4210", 0);
	g_assert_true(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	aus->betrag = -10001;
	g_assert_false(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	aus->betrag = 4000;
	g_assert_false(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	aus->gegenkonto[0] = '1';
	g_free(aus->gegenkonto);
	aus->gegenkonto = g_strdup("1399");    /* auf sich selbst */
	aus->betrag = -4000;
	g_assert_false(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	sond_auszug_free(a);
}

static void test_auslage(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);

	g_assert_true(sond_buchung_ist_auslage(
			zeile(zeilen, "2026-12-31", -100, "4670", 7), konten));
	g_assert_false(sond_buchung_ist_auslage(    /* ohne Akte */
			zeile(zeilen, "2026-12-31", -100, "4670", 0), konten));
	g_assert_true(sond_buchung_ist_auslage(     /* Erstattung: negativer Posten */
			zeile(zeilen, "2026-12-31", 100, "4670", 7), konten));
	g_assert_false(sond_buchung_ist_auslage(    /* Rückzahlung eines Erlöses */
			zeile(zeilen, "2026-12-31", -100, "8400", 7), konten));
	g_assert_false(sond_buchung_ist_auslage(    /* Fremdgeld */
			zeile(zeilen, "2026-12-31", -100, "1592", 7), konten));
}

static void test_saldo_sperren(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	SondKonto *bank = konto(konten, "1200");
	SondKonto *neu = NULL;
	SondBuchung *b = NULL;

	bank->anfang = 10000;
	b = zeile(zeilen, "2026-12-29", 5000, "1592", 7);
	b->konto = g_strdup("1200");
	b = zeile(zeilen, "2026-12-30", -2000, "4210", 0);
	b->konto = g_strdup("1200");
	g_assert_cmpint(sond_buchung_saldo(bank, NULL, 0, zeilen), ==, 13000);
	g_assert_cmpint(sond_buchung_saldo(konto(konten, "1592"), NULL, 0, zeilen), ==, 5000);
	g_assert_cmpint(sond_buchung_saldo(konto(konten, "4210"), NULL, 0, zeilen), ==, -2000);
	g_assert_true(sond_buchung_bebucht(zeilen, "1200"));
	g_assert_true(sond_buchung_bebucht(zeilen, "4210"));
	g_assert_false(sond_buchung_bebucht(zeilen, "8400"));

	neu = sond_konto_new("1200", "Hausbank", SOND_KONTO_BANK);
	neu->anfang = 10000;
	g_assert_true(sond_buchung_konto_aenderbar(bank, neu, NULL));    /* nur der Name */
	neu->anfang = 1;
	g_assert_false(sond_buchung_konto_aenderbar(bank, neu, NULL));
	sond_konto_free(neu);
}

static void buche(GPtrArray *alle, const gchar *datum, const gchar *konto_nr,
		const gchar *gegen, gint64 betrag) {
	SondBuchung *b = sond_buchung_new();

	g_free(b->datum);
	b->datum = g_strdup(datum);
	g_free(b->konto);
	b->konto = g_strdup(konto_nr);
	g_free(b->gegenkonto);
	b->gegenkonto = g_strdup(gegen);
	b->betrag = betrag;
	g_ptr_array_add(alle, b);
}

/* Bestände werden vorgetragen, Erlöse beginnen jedes Jahr bei null */
static void test_abschluss(void) {
	g_autoptr(GPtrArray) konten = g_ptr_array_new_with_free_func((GDestroyNotify) sond_konto_free);
	g_autoptr(GPtrArray) alle = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	g_autoptr(GPtrArray) abschluesse =
			g_ptr_array_new_with_free_func((GDestroyNotify) sond_abschluss_free);
	SondKonto *bank = sond_konto_new("1200", "Bank", SOND_KONTO_BANK);
	SondKonto *fremd = sond_konto_new("1592", "Fremdgeld", NULL);
	SondKonto *erloes = sond_konto_new("8400", "Erlöse", NULL);
	SondKonto *privat = sond_konto_new("1800", "Privat", NULL);
	SondAbschluss *a = NULL;
	SondGraphNode *node = sond_graph_node_new();
	SondAbschluss *gelesen = NULL;
	GError *error = NULL;

	bank->anfang = 10000;
	g_ptr_array_add(konten, bank);
	g_ptr_array_add(konten, fremd);
	g_ptr_array_add(konten, erloes);
	g_ptr_array_add(konten, privat);
	buche(alle, "2025-03-01", "1200", "8400", 5000);
	buche(alle, "2025-04-01", "1200", "1592", 2000);
	buche(alle, "2026-02-01", "1200", "8400", 300);

	g_assert_cmpuint(sond_abschluss_bis(abschluesse), ==, 0);
	g_assert_cmpint(sond_buchung_saldo(bank, NULL, 2025, alle), ==, 17000);
	g_assert_cmpint(sond_buchung_saldo(bank, NULL, 2026, alle), ==, 17300);
	g_assert_cmpint(sond_buchung_saldo(erloes, NULL, 2025, alle), ==, 5000);
	g_assert_cmpint(sond_buchung_saldo(erloes, NULL, 2026, alle), ==, 300);

	a = sond_abschluss_bilden(2025, konten, NULL, alle);
	g_ptr_array_add(abschluesse, a);
	g_assert_cmpuint(g_hash_table_size(a->salden), ==, 3);    /* auch das Privatkonto */
	g_assert_true(sond_abschluss_vor(abschluesse, 2025) == NULL);
	g_assert_true(sond_abschluss_vor(abschluesse, 2026) == a);
	/* die Buchungen von 2025 werden nicht mehr gebraucht */
	g_ptr_array_remove_range(alle, 0, 2);
	g_assert_cmpint(sond_buchung_saldo(bank, a, 2026, alle), ==, 17300);
	g_assert_cmpint(sond_buchung_saldo(bank, a, 0, alle), ==, 17300);
	g_assert_cmpint(sond_buchung_saldo(fremd, a, 2026, alle), ==, 2000);
	g_assert_cmpint(sond_buchung_saldo(erloes, a, 2026, alle), ==, 300);
	g_autofree gchar *ab = sond_abschluss_ab(a);
	g_assert_cmpstr(ab, ==, "2026-01-01");

	sond_abschluss_in_knoten(a, node);
	gelesen = sond_abschluss_aus_knoten(node, konten);
	g_assert_cmpuint(gelesen->jahr, ==, 2025);
	g_assert_cmpint(sond_buchung_saldo(bank, gelesen, 2026, alle), ==, 17300);

	/* ohne Abschluss beginnt es bei der ältesten Buchung, danach beim nächsten Jahr */
	g_assert_cmpuint(sond_abschluss_erstes(NULL, konten, alle, 2028), ==, 2026);
	g_assert_cmpuint(sond_abschluss_erstes(abschluesse, konten, alle, 2028), ==, 2026);
	g_assert_true(sond_abschluss_pruefen(alle, 2025, NULL));
	g_assert_false(sond_abschluss_pruefen(alle, 2026, &error));
	g_assert_cmpstr(error->message, ==, "Das Jahr 2026 ist "
			"abgeschlossen. Erst den Abschluss auf der Seite Konten aufheben.");
	g_clear_error(&error);
	sond_abschluss_free(gelesen);
	g_object_unref(node);
}

/* abgerechnete Auslagen: nur dieselbe Akte mit demselben Netto übernimmt sie */
static void test_passende_zeile(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) neu = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	gboolean frei[3] = { FALSE };

	zeile(neu, "2026-12-29", -11900, "4670", 7)->ust = 19;
	zeile(neu, "2026-12-29", -11900, "4670", 7)->ust = 19;
	zeile(neu, "2026-12-29", -10000, "4670", 8);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 7, 11900, frei), ==, -1);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 9, 10000, frei), ==, -1);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 7, 10000, frei), ==, 0);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 7, 10000, frei), ==, 1);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 7, 10000, frei), ==, -1);
	g_assert_cmpint(sond_buchung_passende_zeile(NULL, konten, 8, 10000, frei), ==, -1);
	g_assert_cmpint(sond_buchung_passende_zeile(neu, konten, 8, 10000, frei), ==, 2);
}

static void test_nummern_knoten(void) {
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	SondGraphNode *node = sond_graph_node_new();
	SondBuchung *b = NULL, *z = NULL;

	zeile(zeilen, "2026-12-29", 1, "4210", 0)->unter = 2;    /* die erste ist nie ein Teil */
	zeile(zeilen, "2026-12-29", 2, "4210", 0);
	zeile(zeilen, "2026-12-29", 3, "4210", 0)->unter = 2;
	zeile(zeilen, "2026-12-29", 4, "4210", 0)->unter = 2;
	g_assert_cmpuint(sond_buchung_nummerieren(zeilen, 10), ==, 2);
	b = g_ptr_array_index(zeilen, 0);
	g_assert_cmpuint(b->nummer, ==, 10);
	g_assert_cmpuint(b->unter, ==, 1);
	b = g_ptr_array_index(zeilen, 3);
	g_assert_cmpuint(b->nummer, ==, 11);
	g_assert_cmpuint(b->unter, ==, 3);

	b->betrag = -4;
	b->ust = 19;
	b->konto = g_strdup("1200");
	b->auszug = g_strdup("abc");
	sond_buchung_in_knoten(b, node);
	z = sond_buchung_aus_knoten(node);
	g_assert_cmpint(z->betrag, ==, -4);
	g_assert_cmpint(z->ust, ==, 19);
	g_assert_cmpuint(z->unter, ==, 3);
	g_assert_cmpstr(z->konto, ==, "1200");
	g_assert_cmpstr(z->auszug, ==, "abc");
	sond_buchung_free(z);
	g_object_unref(node);
}

/* was zusammen storniert wird, die Gegenbuchungen und was danach noch zählt */
static void test_storno(void) {
	g_autoptr(GPtrArray) konten = sond_konto_vorschlag();
	g_autoptr(GPtrArray) buchungen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	const struct { guint nummer, unter; const gchar *konto, *auszug; gint64 betrag; } z[] = {
			{ 1, 2, "1200", "a", 2000 }, { 1, 1, "1200", "a", 1000 },
			{ 2, 1, "1200", "a", -500 }, { 3, 1, "1399", "u", 700 }, { 4, 1, "1399", "u", -700 } };
	g_autoptr(GPtrArray) gruppe = NULL;
	g_autoptr(GPtrArray) beleg = NULL;
	g_autoptr(GPtrArray) gegen = NULL;

	for (guint i = 0; i < G_N_ELEMENTS(z); i++) {
		SondBuchung *b = sond_buchung_new();

		b->id = i + 1;
		b->nummer = z[i].nummer;
		b->unter = z[i].unter;
		b->konto = g_strdup(z[i].konto);
		b->auszug = g_strdup(z[i].auszug);
		b->betrag = z[i].betrag;
		b->text = g_strdup("x");
		b->rechnung_id = 9;
		g_ptr_array_add(buchungen, b);
	}
	gruppe = sond_buchung_gruppe(buchungen, g_ptr_array_index(buchungen, 0), konten);
	g_assert_cmpuint(gruppe->len, ==, 2);        /* beide Teile der Nummer 1 */
	g_assert_cmpuint(((SondBuchung*) g_ptr_array_index(gruppe, 0))->unter, ==, 1);
	beleg = sond_buchung_gruppe(buchungen, g_ptr_array_index(buchungen, 3), konten);
	g_assert_cmpuint(beleg->len, ==, 2);         /* Umbuchung: der ganze Beleg */

	gegen = sond_buchung_gegenbuchungen(gruppe);
	SondBuchung *g = g_ptr_array_index(gegen, 0);
	g_assert_cmpint(g->betrag, ==, -1000);
	g_assert_cmpint(g->storno_zu, ==, 2);
	g_assert_cmpint(g->rechnung_id, ==, 0);
	g_assert_cmpstr(g->text, ==, "Storno Nr. 1: x");
	g_assert_false(sond_buchung_gilt(g));
	g_assert_cmpuint(sond_buchung_nummerieren(gegen, 5), ==, 1);
	g_assert_cmpuint(g->nummer, ==, 5);

}

/* geteilt: auch der erste Teil nennt seine Unternummer */
static void test_nummer_text(void) {
	SondBuchung *b = sond_buchung_new();

	b->nummer = 12;
	b->unter = 1;
	g_autofree gchar *einzeln = sond_buchung_nummer_text(b);
	g_assert_cmpstr(einzeln, ==, "12");
	b->geteilt = TRUE;
	g_autofree gchar *erster = sond_buchung_nummer_text(b);
	g_assert_cmpstr(erster, ==, "12.1");
	b->unter = 2;
	g_autofree gchar *zweiter = sond_buchung_nummer_text(b);
	g_assert_cmpstr(zweiter, ==, "12.2");
	sond_buchung_free(b);
}

/* Anlagen netto; Plus heißt, das Geld kam von dort */
static void test_bestand(void) {
	SondKonto *anlage = sond_konto_new("0420", "Büroeinrichtung", NULL);
	SondKonto *kredit = sond_konto_new("0630", "Darlehen", NULL);
	SondKonto *umb = sond_konto_new("1399", "Umbuchungen", SOND_KONTO_UMBUCHUNG);
	g_autoptr(GPtrArray) liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	struct { const gchar *konto, *gegen; gint64 betrag; gint ust; } z[] = {
			{ "1200", "0420", -119000, 19 }, { "1200", "0630", 5000000, 0 },
			{ "1200", "0630", -100000, 0 }, { "1200", "1399", -10000, 0 },
			{ "1399", "4910", -4000, 0 } };

	for (guint i = 0; i < G_N_ELEMENTS(z); i++) {
		SondBuchung *b = sond_buchung_new();

		b->datum = g_strdup("2027-01-02");
		g_free(b->konto);
		b->konto = g_strdup(z[i].konto);
		b->gegenkonto = g_strdup(z[i].gegen);
		b->betrag = z[i].betrag;
		b->ust = z[i].ust;
		g_ptr_array_add(liste, b);
	}
	g_assert_cmpstr(anlage->art, ==, SOND_KONTO_BESTAND);
	g_assert_false(sond_konto_ohne_ust(anlage));
	g_assert_true(sond_konto_ohne_ust(umb));
	g_assert_cmpint(sond_buchung_saldo(anlage, NULL, 0, liste), ==, -100000);
	g_assert_cmpint(sond_buchung_saldo(kredit, NULL, 0, liste), ==, 4900000);
	/* -100 geparkt, davon 40 weggeräumt */
	g_assert_cmpint(sond_buchung_saldo(umb, NULL, 0, liste), ==, -6000);
	anlage->anfang = -50000;
	g_assert_cmpint(sond_buchung_saldo(anlage, NULL, 0, liste), ==, -150000);
	sond_konto_free(anlage);
	sond_konto_free(kredit);
	sond_konto_free(umb);
}

/* ein Erlös darf ohne Akte, Fremdgeld nicht */
static void test_erloes_ohne_akte(void) {
	g_autoptr(GPtrArray) konten = plan();
	g_autoptr(GPtrArray) zeilen = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	SondAuszug *a = sond_auszug_new("1200");
	SondBuchung *b = NULL;

	a->datum = g_strdup("2027-01-02");
	a->ende = 1000;
	b = zeile(zeilen, "2027-01-02", 1000, "8400", 0);
	g_assert_cmpuint(sond_buchung_erloese_ohne_akte(zeilen, konten), ==, 1);
	g_assert_true(sond_buchung_pruefen(konto(konten, "1200"), a, zeilen, konten, NULL));
	b->akte_id = 7;
	g_assert_cmpuint(sond_buchung_erloese_ohne_akte(zeilen, konten), ==, 0);
	b->akte_id = 0;
	g_free(b->gegenkonto);
	b->gegenkonto = g_strdup("1592");
	g_assert_false(sond_buchung_pruefen(konto(konten, "1200"), a, zeilen, konten, NULL));
	sond_auszug_free(a);
}

void test_sond_buchung_register(void) {
	g_test_add_func("/sond_buchung/erloes_ohne_akte", test_erloes_ohne_akte);
	g_test_add_func("/sond_buchung/bestand", test_bestand);
	g_test_add_func("/sond_buchung/storno", test_storno);
	g_test_add_func("/sond_buchung/betrag", test_betrag);
	g_test_add_func("/sond_buchung/bank", test_bank);
	g_test_add_func("/sond_buchung/kasse_umbuchung", test_kasse_umbuchung);
	g_test_add_func("/sond_buchung/auslage", test_auslage);
	g_test_add_func("/sond_buchung/saldo_sperren", test_saldo_sperren);
	g_test_add_func("/sond_buchung/nummern_knoten", test_nummern_knoten);
	g_test_add_func("/sond_buchung/passende_zeile", test_passende_zeile);
	g_test_add_func("/sond_buchung/nummer_text", test_nummer_text);
	g_test_add_func("/sond_buchung/abschluss", test_abschluss);
}
