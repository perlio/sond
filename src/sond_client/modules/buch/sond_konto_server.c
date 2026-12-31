/*
 sond (sond_konto_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_konto_server.h"

#include "../../../sond_graph/sond_graph_db.h"

static gint nach_nummer(gconstpointer a, gconstpointer b) {
	const SondKonto *x = *(SondKonto* const*) a, *y = *(SondKonto* const*) b;

	return g_strcmp0(x->nummer, y->nummer);
}

GPtrArray* sond_konto_liste(SondClient *client, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;
	GPtrArray *liste = NULL;

	criteria->label = g_strdup(SOND_KONTO_LABEL);
	criteria->limit = 0;
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_konto_free);
	for (guint i = 0; knoten && i < knoten->len; i++)
		g_ptr_array_add(liste, sond_konto_aus_knoten(g_ptr_array_index(knoten, i)));
	g_clear_pointer(&knoten, g_ptr_array_unref);
	g_ptr_array_sort(liste, nach_nummer);

	return liste;
}

gboolean sond_konto_speichern(SondClient *client, SondKonto *k, GError **error) {
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (k->id <= 0) {
		node = sond_graph_node_new();
		sond_konto_in_knoten(k, node);
		ok = sond_client_create_and_lock_node(client, node, "Konto anlegen", error);
		if (ok) {
			k->id = sond_graph_node_get_id(node);
			sond_client_unlock_node(client, k->id, NULL);
		}
		g_object_unref(node);

		return ok;
	}
	if (!sond_client_lock_node(client, k->id, "Konto ändern", error))
		return FALSE;
	node = sond_client_load_node(client, k->id, error);
	if (node) {
		sond_konto_in_knoten(k, node);
		ok = sond_client_save_node(client, node, error);
		g_object_unref(node);
	}
	sond_client_unlock_node(client, k->id, NULL);

	return ok;
}

gboolean sond_konto_loeschen(SondClient *client, gint64 id, GError **error) {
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
