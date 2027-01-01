/*
 sond (test_sond_nachricht.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

#include "../sond_client/modules/nachricht/sond_nachricht.h"

static GPtrArray* mitarbeiter(void) {
	static SondNachrichtSb sb[] = { { "AB", FALSE }, { "CD", FALSE }, { "EF", TRUE } };
	GPtrArray *a = g_ptr_array_new();

	for (guint i = 0; i < G_N_ELEMENTS(sb); i++)
		g_ptr_array_add(a, &sb[i]);

	return a;
}

static gchar* an(const gchar *gruppe, const gchar *ich) {
	g_autoptr(GPtrArray) sb = mitarbeiter();
	g_autoptr(GPtrArray) e = sond_nachricht_empfaenger(gruppe, sb, ich);

	g_ptr_array_add(e, NULL);

	return g_strjoinv(",", (gchar**) e->pdata);
}

static void pruefen(const gchar *gruppe, const gchar *ich, const gchar *soll) {
	g_autofree gchar *ist = an(gruppe, ich);

	g_assert_cmpstr(ist, ==, soll);
}

static void test_empfaenger(void) {
	pruefen("Alle", "AB", "CD,EF");
	pruefen("Anwälte", "AB", "CD");
	pruefen("Anwälte", "EF", "AB,CD");
	pruefen("Sekretariat", "AB", "EF");
	pruefen("CD", "AB", "CD");
	pruefen("AB", "AB", "");
	pruefen("XY", "AB", "");
}

static void test_gespraech(void) {
	SondNachricht eigene = { .von = "AB", .an = "CD" };
	SondNachricht fremde = { .von = "CD", .an = "AB", .ungelesen = TRUE };
	SondNachricht gruppe = { .von = "CD", .an = "Alle", .ungelesen = TRUE };
	g_autoptr(GPtrArray) a = g_ptr_array_new();

	g_assert_cmpstr(sond_nachricht_gespraech(&eigene, "AB"), ==, "CD");
	g_assert_cmpstr(sond_nachricht_gespraech(&fremde, "AB"), ==, "CD");
	g_assert_cmpstr(sond_nachricht_gespraech(&gruppe, "AB"), ==, "Alle");
	g_ptr_array_add(a, &eigene);
	g_ptr_array_add(a, &fremde);
	g_ptr_array_add(a, &gruppe);
	g_assert_cmpuint(sond_nachricht_ungelesen(a, "AB", NULL), ==, 2);
	g_assert_cmpuint(sond_nachricht_ungelesen(a, "AB", "CD"), ==, 1);
	g_assert_cmpuint(sond_nachricht_ungelesen(a, "AB", "Anwälte"), ==, 0);
}

static void test_knoten(void) {
	SondNachricht n = { .text = "Rückruf \"Meier\"\nbitte", .von = "AB", .an = "Alle",
			.zeit = "2027-01-01T09:05:00", .az = "23/26", .akte_id = 77 };
	g_autoptr(SondGraphNode) node = sond_graph_node_new();
	SondNachricht *z = NULL;

	sond_nachricht_in_knoten(&n, node);
	sond_graph_node_set_id(node, 5);
	z = sond_nachricht_aus_knoten(node);
	g_assert_cmpint(z->id, ==, 5);
	g_assert_cmpstr(z->text, ==, n.text);
	g_assert_cmpstr(z->von, ==, "AB");
	g_assert_cmpstr(z->an, ==, "Alle");
	g_assert_cmpstr(z->az, ==, "23/26");
	g_assert_cmpint(z->akte_id, ==, 77);
	sond_nachricht_free(z);
}

static void zeit(const gchar *wert, const gchar *soll) {
	g_autofree gchar *ist = sond_nachricht_zeit_text(wert, "2027-01-02");

	g_assert_cmpstr(ist, ==, soll);
}

static void test_zeit(void) {
	zeit("2027-01-02T09:05:00", "09:05");
	zeit("2027-01-01T23:59:00", "01.01. 23:59");
	zeit("2026-12-31T08:00:00", "31.12.2026 08:00");
	zeit(NULL, "");
}

void test_sond_nachricht_register(void) {
	g_test_add_func("/sond_nachricht/empfaenger", test_empfaenger);
	g_test_add_func("/sond_nachricht/gespraech", test_gespraech);
	g_test_add_func("/sond_nachricht/knoten", test_knoten);
	g_test_add_func("/sond_nachricht/zeit", test_zeit);
}
