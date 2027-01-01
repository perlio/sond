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
#include "../sond_client/modules/vorrat/sond_stapel.h"

static void test_erledigen(void) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "AB");

    g_assert_true(sond_aufgabe_offen(a));
    g_assert_true(sond_aufgabe_erledigen(a, "2026-12-27T11:30", "nutzer"));
    g_assert_false(sond_aufgabe_offen(a));
    g_assert_cmpstr(a->erledigt_am, ==, "2026-12-27T11:30");
    g_assert_cmpstr(a->erledigt_von, ==, "nutzer");
    /* ein zweites Mal ändert den Vermerk nicht */
    g_assert_false(sond_aufgabe_erledigen(a, "2027-01-01T09:00", "anderer"));
    g_assert_cmpstr(a->erledigt_am, ==, "2026-12-27T11:30");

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

static void test_diktat_gruende(void) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "Sekretariat");
    SondGraphNode *node = sond_graph_node_new();
    SondGraphNode *frist = sond_graph_node_new();
    SondAufgabe *b = NULL;
    g_autofree gchar *satz = NULL;

    /* die Fristen stehen als Kanten, nicht am Knoten */
    a->gruende = g_strsplit("17,23", ",", -1);
    sond_aufgabe_in_knoten(a, node);
    b = sond_aufgabe_aus_knoten(node);
    g_assert_null(b->gruende);

    sond_graph_node_set_property_string(frist, "typ", "Frist");
    sond_graph_node_set_property_string(frist, "ende", "2026-12-30T23:59");
    sond_graph_node_set_property_string(frist, "grund", "Klage");
    satz = sond_aufgabe_grund_satz(frist);
    g_assert_cmpstr(satz, ==, "Frist bis 30.12.2026: Klage");

    g_object_unref(node);
    g_object_unref(frist);
    sond_aufgabe_free(a);
    sond_aufgabe_free(b);
}

/* aufgehoben ist nicht mehr offen, aber nicht erledigt */
static void test_abschliessen(void) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "Sekretariat");

    g_assert_true(sond_aufgabe_offen(a));
    g_assert_true(sond_aufgabe_abschliessen(a, SOND_AUFGABE_AUFGEHOBEN, "2026-12-27T10:00",
            "x"));
    g_assert_false(sond_aufgabe_offen(a));
    g_assert_cmpstr(a->stand, ==, SOND_AUFGABE_AUFGEHOBEN);
    g_assert_false(sond_aufgabe_erledigen(a, "2026-12-27T10:01", "y"));
    sond_aufgabe_free(a);
}

static SondAufgabe* aufgabe(const gchar *text, const gchar *angelegt, const gchar *faellig) {
    SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, "AB");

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

static SondStapelPunkt* punkt(SondStapelArt art, gint64 akte, gint64 id, const gchar *datum) {
    SondStapelPunkt *p = g_new0(SondStapelPunkt, 1);

    p->art = art;
    p->akte_id = akte;
    p->id = id;
    p->datum = g_strdup(datum);

    return p;
}

static void test_stapel_faellig(void) {
    /* Wiedervorlage ab ihrem Tag, Frist eine Woche vorher, über die Monatsgrenze */
    g_assert_true(sond_stapel_faellig(SOND_STAPEL_WIEDERVORLAGE, "2026-12-27T00:00",
            "2026-12-27"));
    g_assert_false(sond_stapel_faellig(SOND_STAPEL_WIEDERVORLAGE, "2026-12-28", "2026-12-27"));
    g_assert_true(sond_stapel_faellig(SOND_STAPEL_FRIST, "2027-01-03T00:00", "2026-12-27"));
    g_assert_false(sond_stapel_faellig(SOND_STAPEL_FRIST, "2027-01-04", "2026-12-27"));
    g_assert_true(sond_stapel_faellig(SOND_STAPEL_FRIST, "2026-01-01", "2026-12-27"));
    g_assert_false(sond_stapel_faellig(SOND_STAPEL_FRIST, NULL, "2026-12-27"));
}

static void test_stapel_ordnen(void) {
    g_autoptr(GPtrArray) punkte = g_ptr_array_new_with_free_func(
            (GDestroyNotify) sond_stapel_punkt_free);
    static const gint64 reihe[] = { 5, 6, 2, 3, 1, 4 };
    SondStapelPunkt *fern = NULL;

    g_ptr_array_add(punkte, punkt(SOND_STAPEL_WIEDERVORLAGE, 10, 1, "2026-12-26"));
    g_ptr_array_add(punkte, punkt(SOND_STAPEL_FRIST, 20, 2, "2026-12-30"));
    g_ptr_array_add(punkte, punkt(SOND_STAPEL_WIEDERVORLAGE, 20, 3, "2026-12-20"));
    g_ptr_array_add(punkte, punkt(SOND_STAPEL_WIEDERVORLAGE, 40, 4, "2026-12-27"));
    g_ptr_array_add(punkte, punkt(SOND_STAPEL_FRIST, 30, 5, "2026-12-28"));
    fern = punkt(SOND_STAPEL_FRIST, 30, 6, "2027-02-01");
    g_ptr_array_add(punkte, fern);
    g_assert_false(sond_stapel_anlass(fern, "2026-12-27"));
    g_assert_true(sond_stapel_anlass(g_ptr_array_index(punkte, 1), "2026-12-27"));
    sond_stapel_ordnen(punkte);
    /* Akten mit Frist (30, dann 20), dann die am längsten liegende (10, dann 40) */
    g_assert_cmpuint(punkte->len, ==, G_N_ELEMENTS(reihe));
    for (guint i = 0; i < punkte->len; i++)
        g_assert_cmpint(((SondStapelPunkt*) g_ptr_array_index(punkte, i))->id, ==, reihe[i]);
}

static SondStapelPunkt* stapelpunkt(SondStapelArt art, gint64 id, const gchar *datum) {
    SondStapelPunkt *p = g_new0(SondStapelPunkt, 1);

    p->art = art;
    p->id = id;
    p->datum = g_strdup(datum);

    return p;
}

static void test_stapel_sperre(void) {
    /* 31.12.2026 ist Donnerstag, der nächste Arbeitstag Montag, 04.01.2027 */
    g_autofree gchar *n = sond_stapel_naechster_arbeitstag("2026-12-31");
    SondStapelPunkt *f = stapelpunkt(SOND_STAPEL_FRIST, 1, "2027-01-04");
    SondStapelPunkt *w = stapelpunkt(SOND_STAPEL_WIEDERVORLAGE, 2, "2026-12-31");

    g_assert_cmpstr(n, ==, "2027-01-04");
    g_assert_true(sond_stapel_sperrt(f, "2026-12-31"));
    g_assert_false(sond_stapel_sperrt(f, "2026-12-30"));
    g_assert_true(sond_stapel_sperrt(f, "2027-02-01"));
    g_assert_true(sond_stapel_sperrt(w, "2026-12-31"));
    g_assert_false(sond_stapel_sperrt(w, "2026-12-30"));
    sond_stapel_punkt_free(f);
    sond_stapel_punkt_free(w);
}

static void test_stapel_gehoert(void) {
    SondStapelPunkt *f = stapelpunkt(SOND_STAPEL_FRIST, 1, "2027-01-04");
    SondStapelPunkt *w = stapelpunkt(SOND_STAPEL_WIEDERVORLAGE, 2, "2027-01-04");
    g_autoptr(GPtrArray) akte = g_ptr_array_new();

    g_ptr_array_add(akte, "PK");
    w->sb = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(w->sb, g_strdup("AB"));
    g_assert_true(sond_stapel_gehoert(f, akte, "PK"));
    g_assert_false(sond_stapel_gehoert(f, akte, "AB"));
    g_assert_true(sond_stapel_gehoert(f, NULL, "AB"));
    g_assert_true(sond_stapel_gehoert(w, akte, "AB"));
    g_assert_false(sond_stapel_gehoert(w, akte, "PK"));
    sond_stapel_punkt_free(f);
    sond_stapel_punkt_free(w);
}

static void test_stapel_abgleich(void) {
    g_autoptr(GPtrArray) p = g_ptr_array_new_with_free_func((GDestroyNotify) sond_stapel_punkt_free);
    g_autofree gchar *m = NULL, *m2 = NULL;

    /* ohne Anlass: nur was man selbst hineingelegt hat, liegt dort */
    g_assert_cmpint(sond_stapel_abgleich(FALSE, NULL, p, "2027-01-04"), ==, SOND_STAPEL_NICHTS);
    g_assert_true(sond_stapel_liegt(TRUE, NULL, SOND_STAPEL_NICHTS));
    g_assert_null(sond_stapel_merkmal(p, "2027-01-04"));

    g_ptr_array_add(p, stapelpunkt(SOND_STAPEL_FRIST, 7, "2027-01-11"));
    g_assert_cmpint(sond_stapel_abgleich(FALSE, NULL, p, "2027-01-04"), ==, SOND_STAPEL_ANLEGEN);
    m = sond_stapel_merkmal(p, "2027-01-04");
    g_assert_cmpstr(m, ==, ";7:2027-01-11;");
    /* weggelegt bleibt weggelegt ... */
    g_assert_cmpint(sond_stapel_abgleich(TRUE, m, p, "2027-01-05"), ==, SOND_STAPEL_NICHTS);
    g_assert_false(sond_stapel_liegt(TRUE, m, SOND_STAPEL_NICHTS));
    /* ... bis zur Sperrzone */
    g_assert_cmpint(sond_stapel_abgleich(TRUE, m, p, "2027-01-08"), ==, SOND_STAPEL_HERVORHOLEN);
    /* oder eine zweite nahe Frist dazukommt */
    g_ptr_array_add(p, stapelpunkt(SOND_STAPEL_FRIST, 8, "2027-01-11"));
    g_assert_cmpint(sond_stapel_abgleich(TRUE, m, p, "2027-01-05"), ==, SOND_STAPEL_HERVORHOLEN);
    m2 = sond_stapel_merkmal(p, "2027-01-05");
    g_assert_cmpstr(m2, ==, ";7:2027-01-11;8:2027-01-11;");
    g_assert_cmpint(sond_stapel_abgleich(TRUE, m2, p, "2027-01-05"), ==, SOND_STAPEL_NICHTS);
    /* erledigt: die Marke wird nicht mehr gebraucht */
    g_ptr_array_set_size(p, 0);
    g_assert_cmpint(sond_stapel_abgleich(TRUE, m2, p, "2027-01-05"), ==, SOND_STAPEL_ENTFERNEN);
    g_assert_false(sond_stapel_liegt(TRUE, m2, SOND_STAPEL_ENTFERNEN));
}

static void test_tonziel(void) {
    g_autofree gchar *ziel = sond_aufgabe_tonziel("gibt/es/nicht", "C:/diktat/DS30001.ds2");

    g_assert_cmpstr(ziel, ==, "Diktate/DS30001.ds2");
}

void test_sond_aufgabe_register(void) {
    g_test_add_func("/sond_aufgabe/tonziel", test_tonziel);
    g_test_add_func("/sond_aufgabe/stapel_sperre", test_stapel_sperre);
    g_test_add_func("/sond_aufgabe/stapel_gehoert", test_stapel_gehoert);
    g_test_add_func("/sond_aufgabe/stapel_abgleich", test_stapel_abgleich);
    g_test_add_func("/sond_aufgabe/diktat_gruende", test_diktat_gruende);
    g_test_add_func("/sond_aufgabe/abschliessen", test_abschliessen);
    g_test_add_func("/sond_aufgabe/stapel_faellig", test_stapel_faellig);
    g_test_add_func("/sond_aufgabe/stapel_ordnen", test_stapel_ordnen);
    g_test_add_func("/sond_aufgabe/erledigen", test_erledigen);
    g_test_add_func("/sond_aufgabe/knoten", test_knoten);
    g_test_add_func("/sond_aufgabe/reihenfolge", test_reihenfolge);
}
