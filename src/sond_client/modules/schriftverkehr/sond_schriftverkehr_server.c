/*
 sond (sond_schriftverkehr_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_schriftverkehr_server.h"

#include <string.h>

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"

#define EINSTELLUNG "Schriftverkehr_Einstellung"
#define JE_ANFRAGE 1000

/* der älteste Einstellungsknoten gilt; 0 = keiner, -1 = Fehler */
static gint64 einstellung_suchen(SondClient *client, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;
	gint64 id = 0;

	criteria->label = g_strdup(EINSTELLUNG);
	criteria->limit = 0;
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten) {
		if (local) {
			g_propagate_error(error, local);

			return -1;
		}

		return 0;
	}
	for (guint i = 0; i < knoten->len; i++) {
		gint64 k = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		if (!id || k < id)
			id = k;
	}
	g_ptr_array_unref(knoten);

	return id;
}

gchar* sond_schriftverkehr_bibliothek(SondClient *client, GError **error) {
	gint64 id = einstellung_suchen(client, error);
	SondGraphNode *node = NULL;
	gchar *name = NULL;

	if (id < 0)
		return NULL;
	if (id > 0) {
		node = sond_client_load_node(client, id, error);
		if (!node)
			return NULL;
		name = sond_graph_node_get_property_string(node, "bibliothek");
		g_object_unref(node);
	}

	return name ? name : g_strdup(SOND_SCHRIFTVERKEHR_BIBLIOTHEK_STANDARD);
}

gboolean sond_schriftverkehr_bibliothek_speichern(SondClient *client, const gchar *name,
		GError **error) {
	gint64 id = einstellung_suchen(client, error);
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (id < 0)
		return FALSE;
	if (id == 0) {
		node = sond_graph_node_new();
		sond_graph_node_set_label(node, EINSTELLUNG);
		sond_graph_node_set_property_string(node, "bibliothek", name);
		ok = sond_client_create_and_lock_node(client, node, "Einstellung", error);
		if (ok)
			sond_client_unlock_node(client, sond_graph_node_get_id(node), NULL);
		g_object_unref(node);

		return ok;
	}
	if (!sond_client_lock_node(client, id, "Einstellung", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	if (node) {
		sond_graph_node_set_property_string(node, "bibliothek", name);
		ok = sond_client_save_node(client, node, error);
		g_object_unref(node);
	}
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

static gboolean kante(SondClient *client, const gchar *label, gint64 von, gint64 nach,
		const gchar *name, const gchar *anschrift, GError **error) {
	SondGraphEdge *edge = sond_graph_edge_new();
	gboolean ok = FALSE;

	sond_graph_edge_set_label(edge, label);
	sond_graph_edge_set_source_id(edge, von);
	sond_graph_edge_set_target_id(edge, nach);
	if (name && name[0])
		sond_graph_edge_set_property_string(edge, "name", name);
	if (anschrift && anschrift[0])
		sond_graph_edge_set_property_string(edge, "anschrift", anschrift);
	ok = sond_client_save_edge(client, edge, error);
	g_object_unref(edge);

	return ok;
}

gboolean sond_schriftverkehr_eintragen(SondClient *client, gint64 akte_id, SondDokument *d,
		GError **error) {
	SondGraphNode *node = sond_graph_node_new();
	gboolean ok = FALSE;

	sond_dokument_in_knoten(d, node);
	if (!sond_client_create_and_lock_node(client, node, "Schreiben anlegen", error)) {
		g_object_unref(node);

		return FALSE;
	}
	d->id = sond_graph_node_get_id(node);
	ok = kante(client, SOND_DOKUMENT_KANTE_AKTE, akte_id, d->id, NULL, NULL, error)
			&& (d->an_id <= 0 || kante(client, SOND_DOKUMENT_KANTE_AN, d->id, d->an_id,
					d->an_name, d->anschrift, error));
	if (ok)
		sond_client_unlock_node(client, d->id, NULL);
	else {
		sond_client_delete_node(client, node, NULL);
		d->id = 0;
	}
	g_object_unref(node);

	return ok;
}

static gint neueste_zuerst(gconstpointer a, gconstpointer b) {
	const SondDokument *x = *(SondDokument* const*) a;
	const SondDokument *y = *(SondDokument* const*) b;
	gint cmp = g_strcmp0(y->datum, x->datum);

	return cmp ? cmp : (y->id > x->id) - (y->id < x->id);
}

/* Empfängernamen von den Kanten "An" */
static gboolean empfaenger_laden(SondClient *client, GPtrArray *liste, GError **error) {
	GHashTable *nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);

		g_hash_table_insert(nach_id, &d->id, d);
		g_array_append_val(ids, d->id);
	}
	for (guint i = 0; ok && i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), SOND_DOKUMENT_KANTE_AN, FALSE, error);

		if (!kanten) {
			ok = FALSE;
			break;
		}
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 von = sond_graph_edge_get_source_id(en->edge);
			SondDokument *d = g_hash_table_lookup(nach_id, &von);
			GPtrArray *name = sond_graph_edge_get_property(en->edge, "name");

			if (d && !d->an_name && name && name->len)
				d->an_name = g_strdup(g_ptr_array_index(name, 0));
			if (d)
				d->an_id = sond_graph_node_get_id(en->node);
			if (name)
				g_ptr_array_unref(name);
		}
		g_ptr_array_unref(kanten);
	}
	g_array_unref(ids);
	g_hash_table_unref(nach_id);

	return ok;
}

GPtrArray* sond_schriftverkehr_liste(SondClient *client, gint64 akte_id, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, akte_id, SOND_DOKUMENT_KANTE_AKTE, FALSE,
			error);
	GPtrArray *liste = NULL;

	if (!kanten)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_dokument_free);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		g_ptr_array_add(liste, sond_dokument_aus_knoten(en->node));
	}
	g_ptr_array_unref(kanten);
	if (liste->len && !empfaenger_laden(client, liste, error))
		g_clear_pointer(&liste, g_ptr_array_unref);
	if (liste)
		g_ptr_array_sort(liste, neueste_zuerst);

	return liste;
}
