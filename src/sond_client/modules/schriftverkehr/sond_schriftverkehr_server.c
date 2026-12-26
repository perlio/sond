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
					d->an_name, d->anschrift, error))
			&& (d->von_id <= 0 || kante(client, SOND_DOKUMENT_KANTE_VON, d->id, d->von_id,
					d->von_name, NULL, error));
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

GHashTable* sond_schriftverkehr_verfuegungen(SondClient *client, GPtrArray *dokumente,
		GError **error) {
	GHashTable *nach_id = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
			(GDestroyNotify) g_ptr_array_unref);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

	for (guint i = 0; i < dokumente->len; i++) {
		SondDokument *d = g_ptr_array_index(dokumente, i);

		g_array_append_val(ids, d->id);
	}
	for (guint i = 0; i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), SOND_VERFUEGUNG_KANTE, FALSE, error);

		if (!kanten) {
			g_clear_pointer(&nach_id, g_hash_table_destroy);
			break;
		}
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 von = sond_graph_edge_get_source_id(en->edge);
			GPtrArray *punkte = g_hash_table_lookup(nach_id, &von);

			if (!punkte) {
				gint64 *key = g_new(gint64, 1);

				*key = von;
				punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
				g_hash_table_insert(nach_id, key, punkte);
			}
			g_ptr_array_add(punkte, sond_verfuegung_aus_knoten(en->node));
		}
		g_ptr_array_unref(kanten);
	}
	g_array_unref(ids);

	return nach_id;
}

static gchar* heute(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

	return g_date_time_format(jetzt, "%Y-%m-%d");
}

/* Punkt anlegen und an das Dokument hängen */
static SondGraphNode* punkt_anlegen(SondClient *client, gint64 dokument_id, SondVerfuegung *v,
		GError **error) {
	SondGraphNode *node = sond_graph_node_new();

	sond_verfuegung_in_knoten(v, node);
	if (!sond_client_create_and_lock_node(client, node, "Verfügung", error)) {
		g_object_unref(node);

		return NULL;
	}
	v->id = sond_graph_node_get_id(node);
	if (!kante(client, SOND_VERFUEGUNG_KANTE, dokument_id, v->id, NULL, NULL, error)) {
		sond_client_delete_node(client, node, NULL);
		v->id = 0;
		g_clear_object(&node);
	}

	return node;
}

gboolean sond_schriftverkehr_verfuegen(SondClient *client, SondDokument *d,
		GPtrArray *verfuegungen, GError **error) {
	SondGraphNode *dokument = NULL;
	GPtrArray *angelegt = g_ptr_array_new_with_free_func(g_object_unref);
	g_autofree gchar *korb = NULL;
	g_autofree gchar *tag = heute();
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, d->id, "Verfügen", error)) {
		g_ptr_array_unref(angelegt);

		return FALSE;
	}
	/* frisch laden: ein anderer kann schon verfügt haben */
	dokument = sond_client_load_node(client, d->id, error);
	if (!dokument)
		goto ende;
	korb = sond_graph_node_get_property_string(dokument, "korb");
	if (g_strcmp0(korb, SOND_DOKUMENT_ZU_VERFUEGEN) != 0) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Der Eingang ist schon verfügt.");
		goto ende;
	}
	for (guint i = 0; i < verfuegungen->len; i++) {
		SondGraphNode *node = punkt_anlegen(client, d->id,
				g_ptr_array_index(verfuegungen, i), error);

		if (!node)
			goto ende;
		g_ptr_array_add(angelegt, node);
	}
	sond_graph_node_remove_property(dokument, "korb");
	sond_graph_node_set_property_string(dokument, "verfuegt_am", tag);
	sond_graph_node_set_property_string(dokument, "verfuegt_von", sond_client_get_user_id(client));
	ok = sond_client_save_node(client, dokument, error);

ende:
	for (guint i = 0; i < angelegt->len; i++) {
		SondGraphNode *node = g_ptr_array_index(angelegt, i);

		if (ok)
			sond_client_unlock_node(client, sond_graph_node_get_id(node), NULL);
		else
			sond_client_delete_node(client, node, NULL);
	}
	if (ok) {
		g_clear_pointer(&d->korb, g_free);
		g_free(d->verfuegt_am);
		d->verfuegt_am = g_strdup(tag);
		g_free(d->verfuegt_von);
		d->verfuegt_von = g_strdup(sond_client_get_user_id(client));
	}
	g_clear_object(&dokument);
	g_ptr_array_unref(angelegt);
	sond_client_unlock_node(client, d->id, NULL);

	return ok;
}

gboolean sond_schriftverkehr_ausgefuehrt(SondClient *client, SondVerfuegung *v, GError **error) {
	SondGraphNode *node = NULL;
	g_autofree gchar *tag = heute();
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, v->id, "Ausführen", error))
		return FALSE;
	node = sond_client_load_node(client, v->id, error);
	if (node) {
		sond_graph_node_set_property_string(node, "stand", SOND_VERFUEGUNG_AUSGEFUEHRT);
		sond_graph_node_set_property_string(node, "ausgefuehrt_am", tag);
		sond_graph_node_set_property_string(node, "ausgefuehrt_von",
				sond_client_get_user_id(client));
		ok = sond_client_save_node(client, node, error);
		g_object_unref(node);
	}
	sond_client_unlock_node(client, v->id, NULL);
	if (ok) {
		g_free(v->stand);
		v->stand = g_strdup(SOND_VERFUEGUNG_AUSGEFUEHRT);
		g_free(v->ausgefuehrt_am);
		v->ausgefuehrt_am = g_strdup(tag);
		g_free(v->ausgefuehrt_von);
		v->ausgefuehrt_von = g_strdup(sond_client_get_user_id(client));
	}

	return ok;
}

void sond_korb_eintrag_free(SondKorbEintrag *e) {
	if (!e)
		return;
	sond_dokument_free(e->dokument);
	sond_verfuegung_free(e->verfuegung);
	g_free(e);
}

/* alle Knoten mit label, deren Property den Wert hat; NULL nur bei Fehler */
static GPtrArray* suchen(SondClient *client, const gchar *label, const gchar *key,
		const gchar *wert, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;

	criteria->label = g_strdup(label);
	criteria->limit = 0;
	sond_graph_node_search_criteria_add_property_filter(criteria, key, wert);
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten) {
		if (local)
			g_propagate_error(error, local);
		else
			knoten = g_ptr_array_new_with_free_func(g_object_unref);
	}

	return knoten;
}

/* eingehende Kanten eines Labels je Zielknoten, in Portionen */
static GPtrArray* eingehende(SondClient *client, GArray *ids, const gchar *label,
		GError **error) {
	GPtrArray *alle = g_ptr_array_new_with_free_func((GDestroyNotify) sond_client_edge_node_free);

	for (guint i = 0; i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), label, TRUE, error);

		if (!kanten) {
			g_ptr_array_unref(alle);

			return NULL;
		}
		while (kanten->len)
			g_ptr_array_add(alle, g_ptr_array_steal_index(kanten, 0));
		g_ptr_array_unref(kanten);
	}

	return alle;
}

/* akte_id der Einträge aus den Kanten Akte -> Dokument */
static gboolean akten_zuordnen(SondClient *client, GPtrArray *liste, GError **error) {
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	GPtrArray *kanten = NULL;

	for (guint i = 0; i < liste->len; i++) {
		SondKorbEintrag *e = g_ptr_array_index(liste, i);

		if (e->dokument)
			g_array_append_val(ids, e->dokument->id);
	}
	kanten = eingehende(client, ids, SOND_DOKUMENT_KANTE_AKTE, error);
	g_array_unref(ids);
	if (!kanten)
		return FALSE;
	for (guint k = 0; k < kanten->len; k++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

		for (guint i = 0; i < liste->len; i++) {
			SondKorbEintrag *e = g_ptr_array_index(liste, i);

			if (e->dokument && e->dokument->id == sond_graph_edge_get_target_id(en->edge))
				e->akte_id = sond_graph_edge_get_source_id(en->edge);
		}
	}
	g_ptr_array_unref(kanten);

	return TRUE;
}

static gint aelteste_zuerst(gconstpointer a, gconstpointer b) {
	const SondKorbEintrag *x = *(SondKorbEintrag* const*) a;
	const SondKorbEintrag *y = *(SondKorbEintrag* const*) b;
	gint cmp = g_strcmp0(x->dokument->datum, y->dokument->datum);

	return cmp ? cmp : (x->dokument->id > y->dokument->id) - (x->dokument->id < y->dokument->id);
}

GPtrArray* sond_schriftverkehr_zu_verfuegen(SondClient *client, GError **error) {
	GPtrArray *knoten = suchen(client, SOND_DOKUMENT_LABEL, "korb", SOND_DOKUMENT_ZU_VERFUEGEN,
			error);
	GPtrArray *liste = NULL;

	if (!knoten)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);
	for (guint i = 0; i < knoten->len; i++) {
		SondKorbEintrag *e = g_new0(SondKorbEintrag, 1);

		e->dokument = sond_dokument_aus_knoten(g_ptr_array_index(knoten, i));
		g_ptr_array_add(liste, e);
	}
	g_ptr_array_unref(knoten);
	if (!akten_zuordnen(client, liste, error))
		g_clear_pointer(&liste, g_ptr_array_unref);
	if (liste)
		g_ptr_array_sort(liste, aelteste_zuerst);

	return liste;
}

GPtrArray* sond_schriftverkehr_auszufuehren(SondClient *client, GError **error) {
	GPtrArray *knoten = suchen(client, SOND_VERFUEGUNG_LABEL, "stand", SOND_VERFUEGUNG_OFFEN,
			error);
	GPtrArray *liste = NULL, *kanten = NULL;
	GArray *ids = NULL;

	if (!knoten)
		return NULL;
	ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	for (guint i = 0; i < knoten->len; i++) {
		gint64 id = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		g_array_append_val(ids, id);
	}
	/* Dokument -> Verfuegung: am Ende der Kante steht hier das Dokument */
	kanten = eingehende(client, ids, SOND_VERFUEGUNG_KANTE, error);
	g_array_unref(ids);
	if (!kanten) {
		g_ptr_array_unref(knoten);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);
	for (guint i = 0; i < knoten->len; i++) {
		SondGraphNode *node = g_ptr_array_index(knoten, i);

		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

			if (sond_graph_edge_get_target_id(en->edge) == sond_graph_node_get_id(node)) {
				SondKorbEintrag *e = g_new0(SondKorbEintrag, 1);

				e->verfuegung = sond_verfuegung_aus_knoten(node);
				e->dokument = sond_dokument_aus_knoten(en->node);
				g_ptr_array_add(liste, e);
				break;
			}
		}
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_unref(knoten);
	if (!akten_zuordnen(client, liste, error))
		g_clear_pointer(&liste, g_ptr_array_unref);
	if (liste)
		g_ptr_array_sort(liste, aelteste_zuerst);

	return liste;
}
