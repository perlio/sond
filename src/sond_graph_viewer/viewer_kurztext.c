/*
 sond (viewer_kurztext.c) - Akten, Beweisstücke, Unterlagen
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

#include "viewer_kurztext.h"

#include "../sond_graph/sond_graph_db.h"

#include <string.h>

/* Erster Wert einer Property als neuer String, "" wenn es sie nicht gibt */
static gchar* prop_first(SondGraphNode *node, const gchar *key) {
    gchar *value = sond_graph_node_get_property_string(node, key);

    return value ? value : g_strdup("");
}

/* Nicht leere Teile mit Trenner verbinden */
static gchar* join_nonempty(const gchar *sep, gchar **parts, guint n) {
    GString *s = g_string_new(NULL);

    for (guint i = 0; i < n; i++) {
        if (parts[i] == NULL || parts[i][0] == '\0')
            continue;
        if (s->len > 0)
            g_string_append(s, sep);
        g_string_append(s, parts[i]);
    }

    return g_string_free(s, FALSE);
}

static gchar* kontakt_name(SondGraphNode *node) {
    gchar *vorname = prop_first(node, "vorname");
    gchar *name = prop_first(node, "name");
    gchar *parts[] = {vorname, name};
    gchar *text = join_nonempty(" ", parts, 2);

    g_free(vorname);
    g_free(name);

    return text;
}

static gchar* akte_nummer(SondGraphNode *node) {
    GPtrArray *regnr = sond_graph_node_get_property(node, "regnr");
    gchar *text = NULL;

    if (regnr != NULL && regnr->len >= 2) {
        gint jahr = (gint)g_ascii_strtoll(g_ptr_array_index(regnr, 0), NULL, 10);

        text = g_strdup_printf("%s/%02d", (gchar*)g_ptr_array_index(regnr, 1), jahr % 100);
    }
    if (regnr != NULL)
        g_ptr_array_unref(regnr);

    return text ? text : g_strdup("");
}

gchar* viewer_kurztext_node(SondGraphNode *node) {
    const gchar *label = sond_graph_node_get_label(node);
    gchar *text = NULL;

    if (g_strcmp0(label, "Akte") == 0) {
        gchar *nr = akte_nummer(node);
        gchar *kurzb = prop_first(node, "kurzb");
        gchar *parts[] = {nr, kurzb};

        text = join_nonempty(" ", parts, 2);
        g_free(nr);
        g_free(kurzb);
    } else if (g_strcmp0(label, "Kontakt") == 0) {
        text = kontakt_name(node);
    } else if (g_strcmp0(label, "Anschrift") == 0) {
        gchar *strasse = prop_first(node, "strasse");
        gchar *plz = prop_first(node, "plz");
        gchar *ort = prop_first(node, "ort");
        gchar *plz_ort_parts[] = {plz, ort};
        gchar *plz_ort = join_nonempty(" ", plz_ort_parts, 2);
        gchar *parts[] = {strasse, plz_ort};

        text = join_nonempty(", ", parts, 2);
        g_free(strasse);
        g_free(plz);
        g_free(ort);
        g_free(plz_ort);
    } else if (g_strcmp0(label, "Rufnummer") == 0) {
        text = prop_first(node, "nummer");
    } else if (g_strcmp0(label, "Termin") == 0) {
        gchar *beginn = prop_first(node, "beginn");
        gchar *titel = prop_first(node, "titel");
        gchar *parts[] = {beginn, titel};

        text = join_nonempty(" ", parts, 2);
        g_free(beginn);
        g_free(titel);
    } else {
        text = g_strdup("");
    }

    gchar *result = (text[0] != '\0') ? g_strdup_printf("%s: %s", label, text) : g_strdup(label);

    g_free(text);

    return result;
}

static void table_put(GHashTable *table, gint64 id, gchar *text) {
    gint64 *key = g_new(gint64, 1);

    *key = id;
    g_hash_table_replace(table, key, text);
}

/* Anzeigenamen zu Kontakt-IDs: "Behörde, Einheit", wenn der Kontakt über "Teil von"
 * zu einem anderen gehört, sonst der eigene Name. Schlüssel gint64*, Wert gchar*. */
static GHashTable* kontakt_anzeige(MYSQL *conn, const gint64 *ids, guint n_ids) {
    GHashTable *result = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
    GPtrArray *own = sond_graph_db_load_nodes_plain(conn, ids, n_ids, NULL);
    GArray *pairs = g_array_new(FALSE, FALSE, sizeof(gint64));
    GArray *parent_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
    GString *query = g_string_new("SELECT source_id, target_id FROM edges "
            "WHERE label = 'Teil von' AND source_id IN (");

    for (guint i = 0; i < n_ids; i++)
        g_string_append_printf(query, "%s%" G_GINT64_FORMAT, i ? "," : "", ids[i]);
    g_string_append_c(query, ')');

    if (n_ids > 0 && mysql_query(conn, query->str) == 0) {
        MYSQL_RES *res = mysql_store_result(conn);
        MYSQL_ROW row;

        while (res != NULL && (row = mysql_fetch_row(res)) != NULL) {
            gint64 child = g_ascii_strtoll(row[0], NULL, 10);
            gint64 parent = g_ascii_strtoll(row[1], NULL, 10);

            g_array_append_val(pairs, child);
            g_array_append_val(pairs, parent);
            g_array_append_val(parent_ids, parent);
        }
        if (res != NULL)
            mysql_free_result(res);
    }
    g_string_free(query, TRUE);

    GPtrArray *parents = sond_graph_db_load_nodes_plain(conn, (gint64*)parent_ids->data,
            parent_ids->len, NULL);
    GHashTable *parent_names = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);

    for (guint i = 0; parents != NULL && i < parents->len; i++) {
        SondGraphNode *p = g_ptr_array_index(parents, i);

        table_put(parent_names, sond_graph_node_get_id(p), kontakt_name(p));
    }

    for (guint i = 0; own != NULL && i < own->len; i++) {
        SondGraphNode *node = g_ptr_array_index(own, i);
        gint64 id = sond_graph_node_get_id(node);
        gchar *name = kontakt_name(node);
        const gchar *parent_name = NULL;

        for (guint k = 0; k + 1 < pairs->len; k += 2) {
            if (g_array_index(pairs, gint64, k) == id) {
                gint64 parent = g_array_index(pairs, gint64, k + 1);

                parent_name = g_hash_table_lookup(parent_names, &parent);
                break;
            }
        }

        table_put(result, id, (parent_name != NULL && parent_name[0] != '\0') ?
                g_strdup_printf("%s, %s", parent_name, name) : g_strdup(name));
        g_free(name);
    }

    g_hash_table_unref(parent_names);
    if (parents != NULL)
        g_ptr_array_unref(parents);
    if (own != NULL)
        g_ptr_array_unref(own);
    g_array_unref(pairs);
    g_array_unref(parent_ids);

    return result;
}

GHashTable* viewer_kurztexte(MYSQL *conn, const gint64 *ids, guint n_ids) {
    GHashTable *table = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
    GPtrArray *nodes = sond_graph_db_load_nodes_plain(conn, ids, n_ids, NULL);
    GArray *kon_ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; nodes != NULL && i < nodes->len; i++) {
        SondGraphNode *node = g_ptr_array_index(nodes, i);
        gint64 id = sond_graph_node_get_id(node);

        if (g_strcmp0(sond_graph_node_get_label(node), "Kontakt") == 0)
            g_array_append_val(kon_ids, id);
        else
            table_put(table, id, viewer_kurztext_node(node));
    }

    if (kon_ids->len > 0) {
        GHashTable *namen = kontakt_anzeige(conn, (gint64*)kon_ids->data, kon_ids->len);
        GHashTableIter it;
        gpointer key, value;

        g_hash_table_iter_init(&it, namen);
        while (g_hash_table_iter_next(&it, &key, &value))
            table_put(table, *(gint64*)key, g_strdup_printf("Kontakt: %s", (gchar*)value));
        g_hash_table_unref(namen);
    }

    g_array_unref(kon_ids);
    if (nodes != NULL)
        g_ptr_array_unref(nodes);

    return table;
}

static void props_text_append(GString *s, GPtrArray *props) {
    for (guint i = 0; props != NULL && i < props->len; i++) {
        SondGraphProperty *p = g_ptr_array_index(props, i);
        GPtrArray *values = sond_graph_property_get_values(p);
        GPtrArray *subs = sond_graph_property_get_properties(p);

        if (s->len > 0)
            g_string_append(s, "; ");
        g_string_append_printf(s, "%s=", sond_graph_property_get_key(p));
        for (guint k = 0; values != NULL && k < values->len; k++)
            g_string_append_printf(s, "%s%s", k ? ", " : "", (gchar*)g_ptr_array_index(values, k));

        if (subs != NULL && subs->len > 0) {
            GString *inner = g_string_new(NULL);

            props_text_append(inner, subs);
            g_string_append_printf(s, " (%s)", inner->str);
            g_string_free(inner, TRUE);
        }
    }
}

gchar* viewer_props_text(GPtrArray *props) {
    GString *s = g_string_new(NULL);

    props_text_append(s, props);

    return g_string_free(s, FALSE);
}
