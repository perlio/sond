/*
 sond (sond_rvg_konto_server.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_rvg_konto_server.h"

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

static gint neueste_zuerst(gconstpointer a, gconstpointer b) {
	const SondRechnung *x = *(SondRechnung* const*) a, *y = *(SondRechnung* const*) b;
	gint c = g_strcmp0(y->datum, x->datum);

	return c ? c : (y->id > x->id) - (y->id < x->id);
}

GPtrArray* sond_rvg_konto_liste(SondClient *client, gint64 akte_id, GError **error) {
	GError *local = NULL;
	GPtrArray *kanten = sond_client_load_edges(client, akte_id, SOND_RECHNUNG_KANTE, FALSE,
			&local);
	GPtrArray *liste = NULL;

	if (!kanten) {
		g_propagate_error(error, local);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_rechnung_free);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		g_ptr_array_add(liste, sond_rechnung_aus_knoten(en->node));
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_sort(liste, neueste_zuerst);

	return liste;
}

gboolean sond_rvg_konto_buchen(SondClient *client, gint64 akte_id, SondRechnung *r,
		GError **error) {
	SondGraphNode *node = sond_graph_node_new();
	SondGraphEdge *edge = NULL;
	gboolean ok = FALSE;

	sond_rechnung_in_knoten(r, node);
	if (!sond_client_create_and_lock_node(client, node, "Rechnung buchen", error)) {
		g_object_unref(node);

		return FALSE;
	}
	r->id = sond_graph_node_get_id(node);
	edge = sond_graph_edge_new();
	sond_graph_edge_set_label(edge, SOND_RECHNUNG_KANTE);
	sond_graph_edge_set_source_id(edge, akte_id);
	sond_graph_edge_set_target_id(edge, r->id);
	ok = sond_client_save_edge(client, edge, error);
	g_object_unref(edge);
	if (ok)
		sond_client_unlock_node(client, r->id, NULL);
	else {
		sond_client_delete_node(client, node, NULL);
		r->id = 0;
	}
	g_object_unref(node);

	return ok;
}

gboolean sond_rvg_konto_storniert(SondClient *client, gint64 id, const gchar *nummer,
		GError **error) {
	SondGraphNode *node = sond_client_load_node(client, id, error);
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	sond_graph_node_set_property_string(node, "storniert", nummer);
	ok = sond_client_save_node(client, node, error);
	g_object_unref(node);

	return ok;
}
