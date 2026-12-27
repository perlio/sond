/*
 sond (test_sond_aufgabe.c) - Akten, Beweisstücke, Unterlagen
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

#include "../sond_client/modules/vorrat/sond_aufgabe.h"

static void test_erledigen(void) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, "AB");

    g_assert_true(sond_aufgabe_offen(a));
    g_assert_true(sond_aufgabe_erledigen(a, "2026-12-27", "11:30", "nutzer"));
    g_assert_false(sond_aufgabe_offen(a));
    g_assert_cmpstr(a->erledigt_am, ==, "2026-12-27");
    g_assert_cmpstr(a->erledigt_von, ==, "nutzer");
    /* ein zweites Mal ändert den Vermerk nicht */
    g_assert_false(sond_aufgabe_erledigen(a, "2027-01-01", "09:00", "anderer"));
    g_assert_cmpstr(a->erledigt_am, ==, "2026-12-27");

    sond_aufgabe_free(a);
}

static void test_knoten(void) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "Sekretariat");
    SondGraphNode *node = sond_graph_node_new();
    SondAufgabe *b = NULL;

    a->text = g_strdup("Mutter anrufen");
    a->angelegt_am = g_strdup("2026-12-27");
    a->akte_id = 7;
    sond_aufgabe_in_knoten(a, node);
    b = sond_aufgabe_aus_knoten(node);
    g_assert_cmpstr(sond_graph_node_get_label(node), ==, SOND_AUFGABE_LABEL);
    g_assert_cmpstr(b->kennung, ==, a->kennung);
    g_assert_cmpstr(b->art, ==, SOND_AUFGABE_AUFTRAG);
    g_assert_cmpstr(b->text, ==, "Mutter anrufen");
    g_assert_cmpstr(b->fuer, ==, "Sekretariat");
    g_assert_cmpstr(b->stand, ==, SOND_AUFGABE_OFFEN);
    g_assert_null(b->faellig);
    /* die Akte steht an der Kante, nicht am Knoten */
    g_assert_cmpint(b->akte_id, ==, 0);

    sond_aufgabe_free(a);
    sond_aufgabe_free(b);
    g_object_unref(node);
}

static SondAufgabe* aufgabe(const gchar *text, const gchar *angelegt, const gchar *faellig) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, "AB");

    a->text = g_strdup(text);
    a->angelegt_am = g_strdup(angelegt);
    a->faellig = g_strdup(faellig);

    return a;
}

static void test_reihenfolge(void) {
    GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
    const gchar *soll[] = { "bald fällig", "alt ohne Frist", "neu ohne Frist", "später fällig" };

    g_ptr_array_add(liste, aufgabe("später fällig", "2026-12-01", "2027-01-31"));
    g_ptr_array_add(liste, aufgabe("neu ohne Frist", "2026-12-20", NULL));
    g_ptr_array_add(liste, aufgabe("bald fällig", "2026-12-26", "2026-12-02"));
    g_ptr_array_add(liste, aufgabe("alt ohne Frist", "2026-12-05", NULL));
    g_ptr_array_sort(liste, sond_aufgabe_vergleich);
    for (guint i = 0; i < G_N_ELEMENTS(soll); i++)
        g_assert_cmpstr(((SondAufgabe*) g_ptr_array_index(liste, i))->text, ==, soll[i]);

    g_ptr_array_unref(liste);
}

void test_sond_aufgabe_register(void) {
    g_test_add_func("/sond_aufgabe/erledigen", test_erledigen);
    g_test_add_func("/sond_aufgabe/knoten", test_knoten);
    g_test_add_func("/sond_aufgabe/reihenfolge", test_reihenfolge);
}
