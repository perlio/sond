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
#include "sond_rvg_konto_server.h"
#include "../buch/sond_buchung_server.h"
#include "../buch/sond_konto_server.h"

/* das Neueste oben: nach Datum, am selben Tag nach Uhrzeit und Anlage */
static gint ordnen(gconstpointer a, gconstpointer b) {
	const SondVormerkung *x = *(SondVormerkung* const*) a, *y = *(SondVormerkung* const*) b;
	gint c = g_strcmp0(y->datum, x->datum);

	if (!c)
		c = g_strcmp0(y->von, x->von);

	return c ? c : (y->id > x->id) - (y->id < x->id);
}

/* an den Posten vermerken, welche gültige Rechnung sie berechnet */
static gboolean rechnungen_zuordnen(SondClient *client, gint64 akte_id, GPtrArray *liste,
		GError **error) {
	g_autoptr(GPtrArray) rechnungen = NULL;
	g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_autoptr(GHashTable) nummern = g_hash_table_new(g_int64_hash, g_int64_equal);
	GPtrArray *kanten = NULL;

	if (!liste->len)
		return TRUE;
	rechnungen = sond_rvg_konto_liste(client, akte_id, error);
	if (!rechnungen)
		return FALSE;
	for (guint i = 0; i < rechnungen->len; i++) {
		SondRechnung *r = g_ptr_array_index(rechnungen, i);

		if (!sond_rechnung_abziehbar(r))
			continue;
		g_array_append_val(ids, r->id);
		g_hash_table_insert(nummern, &r->id, r->nummer);
	}
	if (!ids->len)
		return TRUE;
	kanten = sond_client_load_edges_multi(client, (const gint64*) ids->data, ids->len,
			SOND_VORMERKUNG_BERECHNET, FALSE, error);
	if (!kanten)
		return FALSE;
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		gint64 von = sond_graph_edge_get_source_id(en->edge);
		gint64 zu = sond_graph_edge_get_target_id(en->edge);
		const gchar *nummer = g_hash_table_lookup(nummern, &von);

		for (guint k = 0; nummer && k < liste->len; k++) {
			SondVormerkung *v = g_ptr_array_index(liste, k);

			if (v->id == zu && !v->rechnung)
				v->rechnung = g_strdup(nummer);
		}
	}
	g_ptr_array_unref(kanten);

	return TRUE;
}

/* die gezahlten Auslagen: die Buchungen der Akte selbst */
static gboolean auslagen_lesen(SondClient *client, gint64 akte_id, GPtrArray *liste,
		GError **error) {
	g_autoptr(GPtrArray) buchungen = sond_buchung_der_akte(client, akte_id, error);
	g_autoptr(GPtrArray) konten = NULL;

	if (!buchungen)
		return FALSE;
	if (!buchungen->len)
		return TRUE;
	konten = sond_konto_liste(client, error);
	if (!konten)
		return FALSE;
	for (guint i = 0; i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);

		if (!sond_buchung_ist_auslage(b, konten))
			continue;

		SondVormerkung *v = sond_vormerkung_aus_buchung(b);

		for (guint k = 0; k < konten->len; k++) {
			const SondKonto *konto = g_ptr_array_index(konten, k);

			if (g_strcmp0(konto->nummer, b->gegenkonto) == 0)
				v->vv = g_strdup(konto->vv);
		}
		g_ptr_array_add(liste, v);
	}

	return TRUE;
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
		SondVormerkung *v = sond_vormerkung_aus_knoten(en->node);

		/* Auslagen kommen aus den Buchungen, nicht aus Knoten */
		if (g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) == 0)
			sond_vormerkung_free(v);
		else
			g_ptr_array_add(liste, v);
	}
	g_ptr_array_unref(kanten);
	if (!auslagen_lesen(client, akte_id, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}
	g_ptr_array_sort(liste, ordnen);
	if (!rechnungen_zuordnen(client, akte_id, liste, error))
		g_clear_pointer(&liste, g_ptr_array_unref);
	else
		sond_vormerkung_vorwahl(liste);

	return liste;
}

SondVormerkung* sond_vormerkung_laufend(SondClient *client, const gchar *kuerzel,
		gint64 *akte_id, SondGraphNode **akte, GError **error) {
	SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();
	GPtrArray *knoten = NULL, *kanten = NULL;
	SondVormerkung *v = NULL;

	c->label = g_strdup(SOND_VORMERKUNG_LABEL);
	c->limit = 0;
	sond_graph_node_search_criteria_add_property_filter(c, "laeuft", "1");
	sond_graph_node_search_criteria_add_property_filter(c, "bearbeiter", kuerzel);
	knoten = sond_client_search_nodes(client, c, error);
	sond_graph_node_search_criteria_free(c);
	if (!knoten)
		return NULL;
	if (knoten->len)
		v = sond_vormerkung_aus_knoten(g_ptr_array_index(knoten, 0));
	g_ptr_array_unref(knoten);
	if (!v)
		return NULL;
	kanten = sond_client_load_edges(client, v->id, SOND_VORMERKUNG_KANTE, TRUE, error);
	if (!kanten || !kanten->len) {
		g_clear_pointer(&kanten, g_ptr_array_unref);
		sond_vormerkung_free(v);

		return NULL;
	}

	SondClientEdgeNode *en = g_ptr_array_index(kanten, 0);

	if (akte_id)
		*akte_id = sond_graph_edge_get_source_id(en->edge);
	if (akte)
		*akte = g_object_ref(en->node);
	g_ptr_array_unref(kanten);

	return v;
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

gboolean sond_vormerkung_abrechnen(SondClient *client, gint64 akte_id, GArray *ids,
		gint64 rechnung_id, GError **error) {
	g_autoptr(GPtrArray) liste = NULL;
	g_autoptr(GArray) offen = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	if (!ids->len)
		return TRUE;
	liste = sond_vormerkung_liste(client, akte_id, error);
	if (!liste)
		return FALSE;
	for (guint i = 0; i < liste->len; i++) {
		const SondVormerkung *v = g_ptr_array_index(liste, i);

		for (guint k = 0; !v->rechnung && k < ids->len; k++) {
			if (g_array_index(ids, gint64, k) != v->id)
				continue;
			g_array_append_val(offen, v->id);
			break;
		}
	}
	if (!offen->len)
		return TRUE;
	/* für die Kanten genügt die Sperre auf der Rechnung */
	if (!sond_client_lock_node(client, rechnung_id, "Abrechnen", error))
		return FALSE;
	for (guint i = 0; ok && i < offen->len; i++) {
		SondGraphEdge *edge = sond_graph_edge_new();

		sond_graph_edge_set_label(edge, SOND_VORMERKUNG_BERECHNET);
		sond_graph_edge_set_source_id(edge, rechnung_id);
		sond_graph_edge_set_target_id(edge, g_array_index(offen, gint64, i));
		ok = sond_client_save_edge(client, edge, error);
		g_object_unref(edge);
	}
	sond_client_unlock_node(client, rechnung_id, NULL);

	return ok;
}
