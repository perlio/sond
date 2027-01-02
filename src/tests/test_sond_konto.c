/*
 sond (test_sond_konto.c) - Akten, Beweisstücke, Unterlagen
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

#include "../sond_client/modules/buch/sond_konto.h"

static SondKonto* finden(GPtrArray *liste, const gchar *nummer) {
	for (guint i = 0; i < liste->len; i++) {
		SondKonto *k = g_ptr_array_index(liste, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}

	return NULL;
}

/* jedes vorgeschlagene Konto ist gültig und hat eine eigene Nummer */
static void test_vorschlag(void) {
	g_autoptr(GPtrArray) liste = sond_konto_vorschlag();

	for (guint i = 0; i < liste->len; i++) {
		SondKonto *k = g_ptr_array_index(liste, i);
		GError *error = NULL;

		k->id = i + 1;
		g_assert_true(sond_konto_pruefen(k, liste, &error));
		g_assert_no_error(error);
		g_assert_true(!k->spalte || g_strcmp0(k->art,
				g_strcmp0(k->spalte, SOND_KONTO_HONORAR) == 0 ?
						SOND_KONTO_ERLOES : SOND_KONTO_BESTAND) == 0);
	}
	g_assert_cmpstr(finden(liste, "1592")->spalte, ==, SOND_KONTO_FREMDGELD);
	g_assert_cmpstr(finden(liste, "1590")->spalte, ==, SOND_KONTO_AUSLAGEN);
	g_assert_cmpstr(finden(liste, "8400")->spalte, ==, SOND_KONTO_HONORAR);
	g_assert_cmpint(finden(liste, "8400")->ust, ==, 19);
	g_assert_cmpstr(finden(liste, "4910")->art, ==, SOND_KONTO_AUFWAND);
	g_assert_cmpstr(finden(liste, "2120")->art, ==, SOND_KONTO_AUFWAND);
	g_assert_cmpstr(finden(liste, "1800")->art, ==, SOND_KONTO_BESTAND);
	g_assert_cmpstr(finden(liste, "0420")->art, ==, SOND_KONTO_BESTAND);
	g_assert_cmpstr(finden(liste, "1399")->finanz, ==, SOND_KONTO_UMBUCHUNG);
	g_assert_true(sond_konto_ist_geld(finden(liste, "1000")));
	g_assert_true(sond_konto_ist_geld(finden(liste, "1200")));
}

static void test_pruefen(void) {
	g_autoptr(GPtrArray) liste = sond_konto_vorschlag();
	SondKonto *k = sond_konto_new("1210", "Anderkonto", SOND_KONTO_BANK);
	GError *error = NULL;

	g_assert_true(sond_konto_pruefen(k, liste, NULL));
	k->anfang = -5000;    /* ohne Datum */
	g_assert_false(sond_konto_pruefen(k, liste, NULL));
	k->anfang_datum = g_strdup("2027-01-01");
	g_assert_true(sond_konto_pruefen(k, liste, NULL));
	k->ust = 16;
	g_assert_false(sond_konto_pruefen(k, liste, NULL));
	k->ust = 0;
	g_free(k->nummer);
	k->nummer = g_strdup("121");
	g_assert_false(sond_konto_pruefen(k, liste, NULL));
	g_free(k->nummer);
	k->nummer = g_strdup("12a0");
	g_assert_false(sond_konto_pruefen(k, liste, NULL));
	g_free(k->nummer);
	k->nummer = g_strdup("1200");    /* gibt es schon */
	k->id = 99;
	((SondKonto*) finden(liste, "1200"))->id = 1;
	g_assert_false(sond_konto_pruefen(k, liste, &error));
	g_assert_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS);
	g_clear_error(&error);
	k->id = 1;    /* es selbst */
	g_assert_true(sond_konto_pruefen(k, liste, NULL));
	sond_konto_free(k);
}

static void test_knoten(void) {
	SondKonto *k = sond_konto_new("1200", "Bank", SOND_KONTO_BANK);
	SondKonto *z = NULL;
	SondGraphNode *node = sond_graph_node_new();

	k->anfang = -12345;
	k->anfang_datum = g_strdup("2027-01-01");
	k->spalte = g_strdup(SOND_KONTO_HONORAR);    /* bei Geldkonten ohne Bedeutung */
	k->ausgeblendet = TRUE;
	sond_konto_in_knoten(k, node);
	z = sond_konto_aus_knoten(node);
	g_assert_cmpstr(z->nummer, ==, "1200");
	g_assert_cmpint(z->anfang, ==, -12345);
	g_assert_cmpstr(z->anfang_datum, ==, "2027-01-01");
	g_assert_null(z->spalte);
	g_assert_true(z->ausgeblendet);
	sond_konto_free(z);

	/* aus Bank wird Sachkonto: der Anfangsbestand verschwindet */
	g_free(k->art);
	k->art = g_strdup(SOND_KONTO_ERLOES);
	k->ausgeblendet = FALSE;
	sond_konto_in_knoten(k, node);
	z = sond_konto_aus_knoten(node);
	g_assert_cmpint(z->anfang, ==, 0);
	g_assert_null(z->anfang_datum);
	g_assert_cmpstr(z->spalte, ==, SOND_KONTO_HONORAR);    /* jeder Erlös */
	g_assert_false(z->ausgeblendet);
	g_assert_null(z->finanz);
	sond_konto_free(z);

	/* ein Knoten aus der Zeit davor */
	sond_graph_node_set_property_string(node, "art", "Kasse");
	z = sond_konto_aus_knoten(node);
	g_assert_cmpstr(z->art, ==, SOND_KONTO_BESTAND);
	g_assert_cmpstr(z->finanz, ==, SOND_KONTO_KASSE);
	sond_konto_free(z);
	sond_konto_free(k);
	g_object_unref(node);
}

void test_sond_konto_register(void) {
	g_test_add_func("/sond_konto/vorschlag", test_vorschlag);
	g_test_add_func("/sond_konto/pruefen", test_pruefen);
	g_test_add_func("/sond_konto/knoten", test_knoten);
}
