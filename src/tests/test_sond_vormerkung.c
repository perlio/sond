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

#include "../sond_client/modules/rvg/sond_vormerkung.h"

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
	g_free(v->art);
	v->art = g_strdup(SOND_VORMERKUNG_AUSLAGE);
	v->betrag = 2350;
	g_assert_false(sond_vormerkung_pruefen(v, NULL));   /* wofür? */
	v->text = g_strdup("Parkgebühr");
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

void test_sond_vormerkung_register(void) {
	g_test_add_func("/sond_vormerkung/zeit", test_zeit);
	g_test_add_func("/sond_vormerkung/arten", test_arten);
	g_test_add_func("/sond_vormerkung/knoten", test_knoten);
}
