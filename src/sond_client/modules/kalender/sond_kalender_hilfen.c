/*
 sond (sond_kalender_hilfen.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#include "sond_kalender_hilfen.h"
#include "../sond_akten.h"
#include "../../../gtk4/sond_datum_feld.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

gchar* kal_heute_iso(void) {
    GDateTime *jetzt = g_date_time_new_now_local();
    gchar *s = g_date_time_format(jetzt, "%Y-%m-%d");

    g_date_time_unref(jetzt);

    return s;
}

gchar* kal_datum_anzeige(const gchar *iso) {
    gint j, m, t;

    if (iso == NULL || sscanf(iso, "%4d-%2d-%2d", &j, &m, &t) != 3)
        return g_strdup("");

    return g_strdup_printf("%02d.%02d.%04d", t, m, j);
}

gchar* kal_zeit_anzeige(const gchar *iso) {
    gint h = 0, mi = 0;

    if (iso == NULL || strlen(iso) < 16 || sscanf(iso + 11, "%2d:%2d", &h, &mi) != 2)
        return g_strdup("00:00");

    return g_strdup_printf("%02d:%02d", h, mi);
}

gchar* kal_datum_zu_iso(const gchar *text) {
    GDate *d = g_date_new();
    gchar *iso = NULL;

    if (sond_datum_feld_parse(text, d))
        iso = g_strdup_printf("%04d-%02d-%02d", (gint)g_date_get_year(d), (gint)g_date_get_month(d),
                (gint)g_date_get_day(d));
    g_date_free(d);

    return iso;
}

gchar* kal_zeit_zu_text(const gchar *text) {
    gint h, mi;

    if (text == NULL || sscanf(text, "%d:%d", &h, &mi) != 2 || h < 0 || h > 23 || mi < 0 || mi > 59)
        return NULL;

    return g_strdup_printf("%02d:%02d", h, mi);
}

gchar* kal_akte_regnr(SondGraphNode *akte) {
    GPtrArray *regnr = sond_graph_node_get_property(akte, "regnr");
    gchar *text = NULL;

    if (regnr != NULL && regnr->len >= 2) {
        guint jahr = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
        guint lfd = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);

        text = sond_akten_regnr_anzeige(lfd, jahr);
    }
    if (regnr != NULL)
        g_ptr_array_unref(regnr);

    return text ? text : g_strdup("");
}

gchar* kal_akte_text(SondGraphNode *akte) {
    gchar *regnr = kal_akte_regnr(akte);
    gchar *kurzb = sond_graph_node_get_property_string(akte, "kurzb");
    gchar *text = g_strdup_printf("%s%s%s", regnr, (regnr[0] && kurzb && kurzb[0]) ? " " : "", kurzb ? kurzb : "");

    g_free(regnr);
    g_free(kurzb);

    return text;
}

gchar* kal_fehlertext(const GError *error) {
    if (error != NULL && sond_client_error_is_conflict(error) &&
            sond_client_error_get_locked_by(error) != NULL && sond_client_error_get_locked_by(error)[0])
        return g_strdup_printf("Gesperrt von %s.", sond_client_error_get_locked_by(error));

    return g_strdup(error ? error->message : "Unbekannter Fehler");
}

void kal_eigenschaft_setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
    if (wert != NULL && wert[0] != '\0')
        sond_graph_node_set_property_string(node, key, wert);
    else
        sond_graph_node_remove_property(node, key);
}

static gint kuerzel_vergleich(gconstpointer a, gconstpointer b) {
    return g_strcmp0(*(gchar* const*)a, *(gchar* const*)b);
}

GHashTable* kal_sb_konten_laden(SondClient *client) {
    GHashTable *konten = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *error = NULL;
    GPtrArray *knoten = NULL;

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;
    knoten = sond_client_search_nodes(client, criteria, &error);
    sond_graph_node_search_criteria_free(criteria);
    g_clear_error(&error);
    for (guint i = 0; knoten != NULL && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *konto = sond_graph_node_get_property_string(n, "konto");
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");

        if (konto != NULL && konto[0] != '\0' && kuerzel != NULL) {
            g_hash_table_insert(konten, konto, kuerzel);
        } else {
            g_free(konto);
            g_free(kuerzel);
        }
    }
    if (knoten != NULL)
        g_ptr_array_unref(knoten);

    return konten;
}

GPtrArray* kal_sb_kuerzel_laden(SondClient *client, gchar **eigenes) {
    return kal_sb_laden(client, eigenes, NULL, FALSE);
}

GPtrArray* kal_sb_laden(SondClient *client, gchar **eigenes, gboolean *sekretariat,
        gboolean nur_anwaelte) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *error = NULL;
    const gchar *nutzer = sond_client_get_user_id(client);
    gchar *heute = kal_heute_iso();

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;
    if (eigenes != NULL)
        *eigenes = NULL;
    if (sekretariat != NULL)
        *sekretariat = FALSE;

    GPtrArray *knoten = sond_client_search_nodes(client, criteria, &error);

    sond_graph_node_search_criteria_free(criteria);
    g_clear_error(&error);
    for (guint i = 0; knoten != NULL && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
        gchar *bis = sond_graph_node_get_property_string(n, "bis");
        gchar *konto = sond_graph_node_get_property_string(n, "konto");
        gboolean ehemalig = bis != NULL && bis[0] != '\0' && strcmp(bis, heute) <= 0;

        if (kuerzel != NULL && kuerzel[0] != '\0' && !ehemalig) {
            gchar *rolle = sond_graph_node_get_property_string(n, "rolle");
            gboolean sekr = g_strcmp0(rolle, KAL_ROLLE_SEKRETARIAT) == 0;
            gboolean meins = nutzer != NULL && g_strcmp0(konto, nutzer) == 0;

            g_free(rolle);
            if (!nur_anwaelte || !sekr)
                g_ptr_array_add(liste, g_strdup(kuerzel));
            if (meins && eigenes != NULL && *eigenes == NULL)
                *eigenes = g_strdup(kuerzel);
            if (meins && sekr && sekretariat != NULL)
                *sekretariat = TRUE;
        }
        g_free(kuerzel);
        g_free(bis);
        g_free(konto);
    }
    if (knoten != NULL)
        g_ptr_array_unref(knoten);
    g_free(heute);
    g_ptr_array_sort(liste, kuerzel_vergleich);

    return liste;
}

static gint sort_wert(SondGraphNode *n) {
    gchar *w = sond_graph_node_get_property_string(n, "sort");
    gint v = w != NULL ? (gint)g_ascii_strtoll(w, NULL, 10) : 0;

    g_free(w);

    return v;
}

static gint knoten_vergleich(gconstpointer a, gconstpointer b) {
    return sort_wert(*(SondGraphNode* const*)a) - sort_wert(*(SondGraphNode* const*)b);
}

static GPtrArray* knoten_suchen(SondClient *client, const gchar *label) {
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *error = NULL;
    GPtrArray *knoten;

    criteria->label = g_strdup(label);
    criteria->limit = 0;
    knoten = sond_client_search_nodes(client, criteria, &error);
    sond_graph_node_search_criteria_free(criteria);
    g_clear_error(&error);
    if (knoten != NULL)
        g_ptr_array_sort(knoten, knoten_vergleich);

    return knoten;
}

static gboolean abgelaufen(SondGraphNode *n, const gchar *heute) {
    gchar *bis = sond_graph_node_get_property_string(n, "bis");
    gboolean ja = bis != NULL && bis[0] != '\0' && strcmp(bis, heute) <= 0;

    g_free(bis);

    return ja;
}

static const KalKategorie KATEGORIEN[] = {
    { "G", "Gerichtstermin", "pflicht", FALSE, TRUE },
    { "D", "Sonstiger dienstlicher Termin", "optional", FALSE, FALSE },
    { "P", "Privat", "keine", FALSE, FALSE },
    { "S", "Sperrzeit", "keine", TRUE, FALSE }
};

static gint art_vergleich(gconstpointer a, gconstpointer b) {
    const KalArt *x = *(KalArt* const*)a;
    const KalArt *y = *(KalArt* const*)b;

    return x->sort != y->sort ? x->sort - y->sort : g_utf8_collate(x->name, y->name);
}

static void art_free(KalArt *a) {
    g_free(a->name);
    g_free(a->kuerzel);
    g_free(a->kategorie);
    g_free(a);
}

KalListen* kal_listen_laden(SondClient *client) {
    KalListen *l = g_new0(KalListen, 1);
    gchar *heute = kal_heute_iso();
    GPtrArray *knoten;

    l->kategorien = g_ptr_array_new();
    l->arten = g_ptr_array_new_with_free_func((GDestroyNotify)art_free);
    for (guint i = 0; i < G_N_ELEMENTS(KATEGORIEN); i++)
        g_ptr_array_add(l->kategorien, (gpointer)&KATEGORIEN[i]);

    knoten = knoten_suchen(client, "Terminart");
    for (guint i = 0; knoten != NULL && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *name = sond_graph_node_get_property_string(n, "name");

        if (name != NULL && name[0] != '\0') {
            KalArt *a = g_new0(KalArt, 1);
            gchar *kat = sond_graph_node_get_property_string(n, "kat");
            gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
            gchar *sort = sond_graph_node_get_property_string(n, "sort");

            a->name = g_strdup(name);
            a->kuerzel = g_strdup(kuerzel != NULL && kuerzel[0] != '\0' ? kuerzel : name);
            a->kategorie = kat != NULL ? kat : g_strdup("");
            a->ausgelaufen = abgelaufen(n, heute);
            a->sort = sort != NULL ? atoi(sort) : 0;
            g_ptr_array_add(l->arten, a);
            g_free(kuerzel);
            g_free(sort);
        }
        g_free(name);
    }
    if (knoten != NULL)
        g_ptr_array_unref(knoten);
    g_ptr_array_sort(l->arten, art_vergleich);
    g_free(heute);

    return l;
}

void kal_listen_free(KalListen *listen) {
    if (listen == NULL)
        return;
    g_ptr_array_unref(listen->kategorien);
    g_ptr_array_unref(listen->arten);
    g_free(listen);
}

const KalKategorie* kal_kategorien(guint *n) {
    *n = G_N_ELEMENTS(KATEGORIEN);

    return KATEGORIEN;
}

const KalKategorie* kal_listen_kategorie(const KalListen *listen, const gchar *kuerzel) {
    for (guint i = 0; listen != NULL && kuerzel != NULL && i < listen->kategorien->len; i++) {
        const KalKategorie *k = g_ptr_array_index(listen->kategorien, i);

        if (strcmp(k->kuerzel, kuerzel) == 0)
            return k;
    }

    return NULL;
}

const gchar* kal_listen_art_name(const KalListen *listen, const gchar *kuerzel) {
    for (guint i = 0; listen != NULL && kuerzel != NULL && i < listen->arten->len; i++) {
        const KalArt *a = g_ptr_array_index(listen->arten, i);

        if (strcmp(a->kuerzel, kuerzel) == 0)
            return a->name;
    }

    return kuerzel;
}

/* ========================================================================
 * Gerichte einer Akte
 * ======================================================================== */

gchar* kal_aktenzeichen_suchen(const gchar *text) {
    static GRegex *muster = NULL;
    GMatchInfo *info = NULL;
    gchar *az = NULL;

    if (text == NULL)
        return NULL;
    if (muster == NULL)
        muster = g_regex_new("\\b\\d{1,4}\\s+[A-ZÄÖÜ][A-Za-zÄÖÜäöüß]{0,6}\\.?\\s+\\d{1,6}(?:\\s*-\\s*\\d+)?/\\d{2,4}\\b",
                G_REGEX_OPTIMIZE, 0, NULL);
    if (muster != NULL && g_regex_match(muster, text, 0, &info))
        az = g_match_info_fetch(info, 0);
    g_match_info_free(info);

    return az;
}

gchar* kal_gericht_kurz(const gchar *name) {
    static const gchar *kurz[][2] = {
        { "Oberlandesgericht", "OLG" }, { "Landesarbeitsgericht", "LAG" }, { "Landessozialgericht", "LSG" },
        { "Landgericht", "LG" }, { "Amtsgericht", "AG" }, { "Arbeitsgericht", "ArbG" }, { "Sozialgericht", "SG" },
        { "Oberverwaltungsgericht", "OVG" }, { "Verwaltungsgericht", "VG" }, { "Finanzgericht", "FG" },
        { "Bundesverwaltungsgericht", "BVerwG" }, { "Bundesverfassungsgericht", "BVerfG" },
        { "Bundesgerichtshof", "BGH" }, { "Bundesfinanzhof", "BFH" }, { "Bundesarbeitsgericht", "BAG" },
        { "Bundessozialgericht", "BSG" }
    };

    if (name == NULL)
        return g_strdup("");
    for (guint i = 0; i < G_N_ELEMENTS(kurz); i++) {
        if (g_str_has_prefix(name, kurz[i][0]))
            return g_strconcat(kurz[i][1], name + strlen(kurz[i][0]), NULL);
    }

    return g_strdup(name);
}

static void gericht_free(KalGericht *g) {
    g_free(g->name);
    g_free(g->aktenzeichen);
    g_free(g->instanz);
    g_free(g);
}

/* Rolle ist eine Gerichtsgattung: enthält "gericht", aber nicht "gerichts" (Gerichtsvollzieher) */
static gboolean rolle_ist_gericht(const gchar *rolle) {
    gchar *klein;
    const gchar *p;
    gboolean ja = FALSE;

    if (rolle == NULL)
        return FALSE;
    klein = g_utf8_strdown(rolle, -1);
    p = strstr(klein, "gericht");
    ja = p != NULL && p[7] != 's';
    g_free(klein);

    return ja;
}

GPtrArray* kal_gerichte_der_akte(SondClient *client, gint64 akte_id) {
    GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify)gericht_free);
    GPtrArray *kanten;

    if (akte_id <= 0)
        return liste;
    kanten = sond_client_load_edges(client, akte_id, "Beteiligter", FALSE, NULL);
    for (guint i = 0; kanten != NULL && i < kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
        gchar *rolle = sond_graph_edge_get_property_string(en->edge, "rolle");

        if (rolle_ist_gericht(rolle)) {
            KalGericht *g = g_new0(KalGericht, 1);
            const gchar *schluessel[] = { "betreff1", "betreff2", "betreff3" };

            g->name = sond_graph_node_get_property_string(en->node, "name");
            g->instanz = sond_graph_edge_get_property_string(en->edge, "instanz");
            for (guint k = 0; k < G_N_ELEMENTS(schluessel) && g->aktenzeichen == NULL; k++) {
                gchar *betreff = sond_graph_edge_get_property_string(en->edge, schluessel[k]);

                g->aktenzeichen = kal_aktenzeichen_suchen(betreff);
                g_free(betreff);
            }
            if (g->name != NULL && g->name[0] != '\0')
                g_ptr_array_add(liste, g);
            else
                gericht_free(g);
        }
        g_free(rolle);
    }
    if (kanten != NULL)
        g_ptr_array_unref(kanten);

    return liste;
}
