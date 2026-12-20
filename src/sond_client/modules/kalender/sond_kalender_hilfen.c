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

GPtrArray* kal_sb_kuerzel_laden(SondClient *client, gchar **eigenes) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *error = NULL;
    const gchar *nutzer = sond_client_get_user_id(client);
    gchar *heute = kal_heute_iso();

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;
    if (eigenes != NULL)
        *eigenes = NULL;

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
            g_ptr_array_add(liste, g_strdup(kuerzel));
            if (eigenes != NULL && *eigenes == NULL && nutzer != NULL && g_strcmp0(konto, nutzer) == 0)
                *eigenes = g_strdup(kuerzel);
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

static void kategorie_free(KalKategorie *k) {
    g_free(k->name);
    g_free(k->akte);
    g_free(k);
}

static void art_free(KalArt *a) {
    g_free(a->name);
    g_free(a->kategorie);
    g_free(a);
}

KalListen* kal_listen_laden(SondClient *client) {
    KalListen *l = g_new0(KalListen, 1);
    gchar *heute = kal_heute_iso();
    GPtrArray *knoten;

    l->kategorien = g_ptr_array_new_with_free_func((GDestroyNotify)kategorie_free);
    l->arten = g_ptr_array_new_with_free_func((GDestroyNotify)art_free);

    knoten = knoten_suchen(client, "Terminkategorie");
    for (guint i = 0; knoten != NULL && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *name = sond_graph_node_get_property_string(n, "name");
        gchar *sperre = sond_graph_node_get_property_string(n, "sperre");

        if (name != NULL && name[0] != '\0' && !abgelaufen(n, heute)) {
            KalKategorie *k = g_new0(KalKategorie, 1);
            gchar *akte = sond_graph_node_get_property_string(n, "akte");

            k->name = g_strdup(name);
            k->akte = (akte != NULL && akte[0] != '\0') ? akte : (g_free(akte), g_strdup("optional"));
            k->sperre = g_strcmp0(sperre, "ja") == 0;
            g_ptr_array_add(l->kategorien, k);
        }
        g_free(name);
        g_free(sperre);
    }
    if (knoten != NULL)
        g_ptr_array_unref(knoten);

    knoten = knoten_suchen(client, "Terminart");
    for (guint i = 0; knoten != NULL && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *name = sond_graph_node_get_property_string(n, "name");

        if (name != NULL && name[0] != '\0' && !abgelaufen(n, heute)) {
            KalArt *a = g_new0(KalArt, 1);
            gchar *kat = sond_graph_node_get_property_string(n, "kategorie");

            a->name = g_strdup(name);
            a->kategorie = kat != NULL ? kat : g_strdup("");
            g_ptr_array_add(l->arten, a);
        }
        g_free(name);
    }
    if (knoten != NULL)
        g_ptr_array_unref(knoten);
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

const KalKategorie* kal_listen_kategorie(const KalListen *listen, const gchar *name) {
    for (guint i = 0; listen != NULL && name != NULL && i < listen->kategorien->len; i++) {
        const KalKategorie *k = g_ptr_array_index(listen->kategorien, i);

        if (strcmp(k->name, name) == 0)
            return k;
    }

    return NULL;
}
