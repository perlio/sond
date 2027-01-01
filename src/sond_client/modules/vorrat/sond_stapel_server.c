/*
 sond (sond_stapel_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_stapel_server.h"

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

GHashTable* sond_stapel_server_sachbearbeiter(SondClient *client, GError **error) {
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *local = NULL;
    GPtrArray *knoten = NULL;
    GHashTable *ids = NULL;

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;
    knoten = sond_client_search_nodes(client, criteria, &local);
    sond_graph_node_search_criteria_free(criteria);
    if (!knoten && local) {
        g_propagate_error(error, local);

        return NULL;
    }
    ids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (guint i = 0; knoten && i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
        gint64 id = sond_graph_node_get_id(n);

        if (kuerzel && *kuerzel)
            g_hash_table_replace(ids, kuerzel, g_memdup2(&id, sizeof id));
        else
            g_free(kuerzel);
    }
    if (knoten)
        g_ptr_array_unref(knoten);

    return ids;
}

GPtrArray* sond_stapel_server_kanten(SondClient *client, gint64 sb_id, GError **error) {
    return sond_client_load_edges(client, sb_id, SOND_STAPEL_KANTE, FALSE, error);
}

const SondClientEdgeNode* sond_stapel_server_kante(const GPtrArray *kanten, gint64 akte_id) {
    for (guint i = 0; kanten && i < kanten->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index((GPtrArray*) kanten, i);

        if (sond_graph_edge_get_target_id(en->edge) == akte_id)
            return en;
    }

    return NULL;
}

gchar* sond_stapel_server_weggelegt(const SondClientEdgeNode *en) {
    gchar *w = en ? sond_graph_edge_get_property_string(en->edge, SOND_STAPEL_WEGGELEGT) : NULL;

    if (w && !*w)
        g_clear_pointer(&w, g_free);

    return w;
}

static gboolean kante_anlegen(SondClient *client, gint64 sb_id, gint64 akte_id, GError **error) {
    SondGraphEdge *edge = sond_graph_edge_new();
    gboolean ok = FALSE;

    sond_graph_edge_set_label(edge, SOND_STAPEL_KANTE);
    sond_graph_edge_set_source_id(edge, sb_id);
    sond_graph_edge_set_target_id(edge, akte_id);
    ok = sond_client_save_edge(client, edge, error);
    g_object_unref(edge);

    return ok;
}

static gboolean kante_kennzeichnen(SondClient *client, const SondClientEdgeNode *en,
        const gchar *merkmal, GError **error) {
    sond_graph_edge_set_property_string(en->edge, SOND_STAPEL_WEGGELEGT, merkmal);

    return sond_client_save_edge(client, en->edge, error);
}

gboolean sond_stapel_server_abgleichen(SondClient *client, gint64 sb_id, const GArray *aenderungen,
        GError **error) {
    GPtrArray *kanten = NULL;
    gboolean ok = TRUE;

    if (!aenderungen->len)
        return TRUE;
    if (!sond_client_lock_node(client, sb_id, "Stapel", error))
        return FALSE;
    kanten = sond_stapel_server_kanten(client, sb_id, error);
    ok = kanten != NULL;
    for (guint i = 0; ok && i < aenderungen->len; i++) {
        const SondStapelAenderung *a = &g_array_index((GArray*) aenderungen,
                SondStapelAenderung, i);
        const SondClientEdgeNode *en = sond_stapel_server_kante(kanten, a->akte_id);

        if (a->tun == SOND_STAPEL_ANLEGEN && !en)
            ok = kante_anlegen(client, sb_id, a->akte_id, error);
        else if (a->tun == SOND_STAPEL_HERVORHOLEN && en)
            ok = kante_kennzeichnen(client, en, "", error);
        else if (a->tun == SOND_STAPEL_ENTFERNEN && en)
            ok = sond_client_delete_edge(client, sond_graph_edge_get_id(en->edge), error);
    }
    if (kanten)
        g_ptr_array_unref(kanten);
    sond_client_unlock_node(client, sb_id, NULL);

    return ok;
}

gboolean sond_stapel_server_ziehen(SondClient *client, gint64 sb_id, gint64 akte_id, GError **error) {
    GPtrArray *kanten = NULL;
    const SondClientEdgeNode *en = NULL;
    gboolean ok = FALSE;

    if (!sond_client_lock_node(client, sb_id, "Stapel", error))
        return FALSE;
    kanten = sond_stapel_server_kanten(client, sb_id, error);
    if (kanten) {
        en = sond_stapel_server_kante(kanten, akte_id);
        ok = en ? kante_kennzeichnen(client, en, "", error) :
                kante_anlegen(client, sb_id, akte_id, error);
        g_ptr_array_unref(kanten);
    }
    sond_client_unlock_node(client, sb_id, NULL);

    return ok;
}

gboolean sond_stapel_server_weglegen(SondClient *client, gint64 sb_id, gint64 akte_id,
        const gchar *merkmal, GError **error) {
    GPtrArray *kanten = NULL;
    const SondClientEdgeNode *en = NULL;
    gboolean ok = FALSE;

    if (!sond_client_lock_node(client, sb_id, "Stapel", error))
        return FALSE;
    kanten = sond_stapel_server_kanten(client, sb_id, error);
    if (kanten) {
        en = sond_stapel_server_kante(kanten, akte_id);
        if (!en)
            ok = TRUE;
        else
            ok = merkmal ? kante_kennzeichnen(client, en, merkmal, error) :
                    sond_client_delete_edge(client, sond_graph_edge_get_id(en->edge), error);
        g_ptr_array_unref(kanten);
    }
    sond_client_unlock_node(client, sb_id, NULL);

    return ok;
}
