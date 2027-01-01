/*
 sond (sond_nachricht_server.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

#include "sond_nachricht_server.h"

#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

static void person_free(gpointer p) {
	SondNachrichtPerson *person = p;

	g_free(person->sb.kuerzel);
	g_free(person);
}

static gint person_vergleich(gconstpointer a, gconstpointer b) {
	return g_utf8_collate((*(SondNachrichtPerson* const*) a)->sb.kuerzel,
			(*(SondNachrichtPerson* const*) b)->sb.kuerzel);
}

GPtrArray* sond_nachricht_server_personen(SondClient *client, const SondNachrichtPerson **ich,
		GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	const gchar *konto = sond_client_get_user_id(client);
	g_autofree gchar *heute = kal_heute_iso();
	g_autoptr(GPtrArray) knoten = NULL;
	GPtrArray *personen = NULL;
	GError *local = NULL;

	if (ich)
		*ich = NULL;
	criteria->label = g_strdup("Sachbearbeiter");
	criteria->limit = 0;
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);

		return NULL;
	}
	personen = g_ptr_array_new_with_free_func(person_free);
	for (guint i = 0; knoten && i < knoten->len; i++) {
		SondGraphNode *n = g_ptr_array_index(knoten, i);
		g_autofree gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
		g_autofree gchar *bis = sond_graph_node_get_property_string(n, "bis");
		g_autofree gchar *rolle = sond_graph_node_get_property_string(n, "rolle");
		g_autofree gchar *user = sond_graph_node_get_property_string(n, "konto");
		SondNachrichtPerson *p = NULL;

		if (!kuerzel || !*kuerzel || (bis && *bis && g_strcmp0(bis, heute) <= 0))
			continue;
		p = g_new0(SondNachrichtPerson, 1);
		p->sb.kuerzel = g_steal_pointer(&kuerzel);
		p->sb.sekretariat = !g_strcmp0(rolle, KAL_ROLLE_SEKRETARIAT);
		p->id = sond_graph_node_get_id(n);
		g_ptr_array_add(personen, p);
		if (ich && !*ich && konto && !g_strcmp0(user, konto))
			*ich = p;
	}
	g_ptr_array_sort(personen, person_vergleich);

	return personen;
}

static gboolean anhaengen(SondClient *client, gint64 sb_id, const gchar *label, GHashTable *ids,
		GPtrArray *liste, GError **error) {
	GError *local = NULL;
	g_autoptr(GPtrArray) kanten = sond_client_load_edges(client, sb_id, label, TRUE, &local);

	if (!kanten && local) {
		g_propagate_error(error, local);

		return FALSE;
	}
	for (guint i = 0; kanten && i < kanten->len; i++) {
		const SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondNachricht *n = sond_nachricht_aus_knoten(en->node);

		if (g_hash_table_contains(ids, &n->id)) {
			sond_nachricht_free(n);
			continue;
		}
		if (!g_strcmp0(label, SOND_NACHRICHT_AN)) {
			g_autofree gchar *gelesen = sond_graph_edge_get_property_string(en->edge,
					SOND_NACHRICHT_GELESEN);

			n->kante_id = sond_graph_edge_get_id(en->edge);
			n->ungelesen = !gelesen || !*gelesen;
		}
		g_hash_table_add(ids, g_memdup2(&n->id, sizeof n->id));
		g_ptr_array_add(liste, n);
	}

	return TRUE;
}

GPtrArray* sond_nachricht_server_laden(SondClient *client, gint64 sb_id, GError **error) {
	GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_nachricht_free);
	g_autoptr(GHashTable) ids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);

	if (!anhaengen(client, sb_id, SOND_NACHRICHT_AN, ids, liste, error) ||
			!anhaengen(client, sb_id, SOND_NACHRICHT_VON, ids, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}
	g_ptr_array_sort(liste, sond_nachricht_vergleichen);

	return liste;
}

static gboolean kante_anlegen(SondClient *client, const gchar *label, gint64 von, gint64 nach,
		GError **error) {
	g_autoptr(SondGraphEdge) edge = sond_graph_edge_new();

	sond_graph_edge_set_label(edge, label);
	sond_graph_edge_set_source_id(edge, von);
	sond_graph_edge_set_target_id(edge, nach);

	return sond_client_save_edge(client, edge, error);
}

gboolean sond_nachricht_server_senden(SondClient *client, const SondNachricht *n, gint64 sb_id,
		const GPtrArray *personen, const GPtrArray *empfaenger, GError **error) {
	g_autoptr(SondGraphNode) node = sond_graph_node_new();
	gint64 id = 0;
	gboolean ok = FALSE;

	sond_nachricht_in_knoten(n, node);
	if (!sond_client_create_and_lock_node(client, node, "Nachricht", error))
		return FALSE;
	id = sond_graph_node_get_id(node);
	ok = kante_anlegen(client, SOND_NACHRICHT_VON, id, sb_id, error);
	for (guint i = 0; ok && i < empfaenger->len; i++)
		for (guint k = 0; ok && k < personen->len; k++) {
			const SondNachrichtPerson *p = g_ptr_array_index((GPtrArray*) personen, k);

			if (!g_strcmp0(p->sb.kuerzel, g_ptr_array_index((GPtrArray*) empfaenger, i)))
				ok = kante_anlegen(client, SOND_NACHRICHT_AN, id, p->id, error);
		}
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

gboolean sond_nachricht_server_gelesen(SondClient *client, gint64 sb_id, const GArray *kanten,
		const gchar *zeit, GError **error) {
	g_autoptr(GPtrArray) alle = NULL;
	gboolean ok = TRUE;

	if (!kanten->len)
		return TRUE;
	if (!sond_client_lock_node(client, sb_id, "Nachrichten", error))
		return FALSE;
	alle = sond_client_load_edges(client, sb_id, SOND_NACHRICHT_AN, TRUE, error);
	ok = alle != NULL;
	for (guint i = 0; ok && i < alle->len; i++) {
		const SondClientEdgeNode *en = g_ptr_array_index(alle, i);
		gint64 id = sond_graph_edge_get_id(en->edge);

		for (guint k = 0; k < kanten->len; k++)
			if (g_array_index((GArray*) kanten, gint64, k) == id) {
				sond_graph_edge_set_property_string(en->edge, SOND_NACHRICHT_GELESEN, zeit);
				ok = sond_client_save_edge(client, en->edge, error);
				break;
			}
	}
	sond_client_unlock_node(client, sb_id, NULL);

	return ok;
}
