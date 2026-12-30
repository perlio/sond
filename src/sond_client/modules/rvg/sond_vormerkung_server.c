/*
 sond (sond_vormerkung_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_vormerkung_server.h"

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

/* neuestes Datum oben, am selben Tag nach Uhrzeit und Anlage */
static gint ordnen(gconstpointer a, gconstpointer b) {
	const SondVormerkung *x = *(SondVormerkung* const*) a, *y = *(SondVormerkung* const*) b;
	gint c = g_strcmp0(y->datum, x->datum);

	if (!c)
		c = g_strcmp0(x->von, y->von);

	return c ? c : (x->id > y->id) - (x->id < y->id);
}

GPtrArray* sond_vormerkung_liste(SondClient *client, gint64 akte_id, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, akte_id, SOND_VORMERKUNG_KANTE, FALSE,
			error);
	GPtrArray *liste = NULL;

	if (!kanten)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_vormerkung_free);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		g_ptr_array_add(liste, sond_vormerkung_aus_knoten(en->node));
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_sort(liste, ordnen);

	return liste;
}

static gboolean anlegen(SondClient *client, gint64 akte_id, SondVormerkung *v, GError **error) {
	SondGraphNode *node = sond_graph_node_new();
	SondGraphEdge *edge = NULL;
	gboolean ok = FALSE;

	sond_vormerkung_in_knoten(v, node);
	if (!sond_client_create_and_lock_node(client, node, "Vormerken", error)) {
		g_object_unref(node);

		return FALSE;
	}
	v->id = sond_graph_node_get_id(node);
	edge = sond_graph_edge_new();
	sond_graph_edge_set_label(edge, SOND_VORMERKUNG_KANTE);
	sond_graph_edge_set_source_id(edge, akte_id);
	sond_graph_edge_set_target_id(edge, v->id);
	ok = sond_client_save_edge(client, edge, error);
	g_object_unref(edge);
	if (ok)
		sond_client_unlock_node(client, v->id, NULL);
	else {
		sond_client_delete_node(client, node, NULL);
		v->id = 0;
	}
	g_object_unref(node);

	return ok;
}

gboolean sond_vormerkung_speichern(SondClient *client, gint64 akte_id, SondVormerkung *v,
		GError **error) {
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (v->id <= 0)
		return anlegen(client, akte_id, v, error);
	if (!sond_client_lock_node(client, v->id, "Vormerkung ändern", error))
		return FALSE;
	node = sond_client_load_node(client, v->id, error);
	if (node) {
		sond_vormerkung_in_knoten(v, node);
		ok = sond_client_save_node(client, node, error);
		g_object_unref(node);
	}
	sond_client_unlock_node(client, v->id, NULL);

	return ok;
}

gboolean sond_vormerkung_loeschen(SondClient *client, gint64 id, GError **error) {
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, id, "Löschen", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	ok = node && sond_client_delete_node(client, node, error);
	if (!ok)
		sond_client_unlock_node(client, id, NULL);
	g_clear_object(&node);

	return ok;
}
