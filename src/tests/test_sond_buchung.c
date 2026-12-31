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

	a->nummer = g_strdup("12");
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
	g_clear_pointer(&a->nummer, g_free);
	g_assert_false(sond_buchung_pruefen(bank, a, zeilen, konten, NULL));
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
	zeile(zeilen, "2026-12-31", -120000, "1592", 7);
	aus = zeile(zeilen, "2026-12-31", 120000, "8400", 7);
	g_assert_true(sond_buchung_pruefen(konto(konten, "1399"), a, zeilen, konten, NULL));
	aus->betrag++;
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
	g_assert_false(sond_buchung_ist_auslage(    /* Eingang */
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
	g_assert_cmpint(sond_buchung_saldo(bank, zeilen), ==, 13000);
	g_assert_cmpint(sond_buchung_saldo(konto(konten, "1592"), zeilen), ==, 5000);
	g_assert_cmpint(sond_buchung_saldo(konto(konten, "4210"), zeilen), ==, -2000);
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

void test_sond_buchung_register(void) {
	g_test_add_func("/sond_buchung/betrag", test_betrag);
	g_test_add_func("/sond_buchung/bank", test_bank);
	g_test_add_func("/sond_buchung/kasse_umbuchung", test_kasse_umbuchung);
	g_test_add_func("/sond_buchung/auslage", test_auslage);
	g_test_add_func("/sond_buchung/saldo_sperren", test_saldo_sperren);
	g_test_add_func("/sond_buchung/nummern_knoten", test_nummern_knoten);
}
