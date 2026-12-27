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

#include "../vorrat/sond_aufgabe_server.h"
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
	gint cmp = sond_zeitpunkt_vergleich(y->datum, y->zeit, x->datum, x->zeit);

	return cmp ? cmp : (y->id > x->id) - (y->id < x->id);
}

/* Empfänger von den Kanten "An" */
static gboolean empfaenger_laden(SondClient *client, GPtrArray *liste, GError **error) {
	GHashTable *nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);

		if (!d->empfaenger)
			d->empfaenger = g_ptr_array_new_with_free_func(
					(GDestroyNotify) sond_empfaenger_free);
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
			SondEmpfaenger *e = NULL;

			if (!d)
				continue;
			e = sond_empfaenger_aus_kante(en->edge);
			e->an_id = sond_graph_node_get_id(en->node);
			g_ptr_array_add(d->empfaenger, e);
			/* für die Listen: der erste Empfänger, weitere nur als Zahl */
			if (!d->an_name) {
				d->an_name = g_strdup(e->name);
				d->an_id = e->an_id;
			}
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

/* die Punkte hinter den Kanten @label je Dokument einsammeln */
static gboolean punkte_laden(SondClient *client, GArray *ids, const gchar *label,
		GHashTable *nach_id, GError **error) {
	gboolean aufgaben = g_strcmp0(label, SOND_AUFGABE_KANTE_ANLASS) == 0;

	for (guint i = 0; i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), label, FALSE, error);

		if (!kanten)
			return FALSE;
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 von = sond_graph_edge_get_source_id(en->edge);
			GPtrArray *punkte = g_hash_table_lookup(nach_id, &von);
			SondVerfuegung *v = NULL;

			if (!punkte) {
				gint64 *key = g_new(gint64, 1);

				*key = von;
				punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
				g_hash_table_insert(nach_id, key, punkte);
			}
			if (aufgaben) {
				SondAufgabe *a = sond_aufgabe_aus_knoten(en->node);

				v = sond_verfuegung_aus_aufgabe(a);
				sond_aufgabe_free(a);
			} else
				v = sond_verfuegung_aus_knoten(en->node);
			g_ptr_array_add(punkte, v);
		}
		g_ptr_array_unref(kanten);
	}

	return TRUE;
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
	if (!punkte_laden(client, ids, SOND_VERFUEGUNG_KANTE, nach_id, error)
			|| !punkte_laden(client, ids, SOND_AUFGABE_KANTE_ANLASS, nach_id, error))
		g_clear_pointer(&nach_id, g_hash_table_destroy);
	g_array_unref(ids);

	return nach_id;
}

static gchar* heute(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

	return g_date_time_format(jetzt, "%Y-%m-%d");
}

static gchar* uhrzeit(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

	return g_date_time_format(jetzt, "%H:%M");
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
		GPtrArray *verfuegungen, GPtrArray *aufgaben, gboolean fristen_geprueft,
		GError **error) {
	SondGraphNode *dokument = NULL;
	GPtrArray *angelegt = g_ptr_array_new_with_free_func(g_object_unref);
	g_autofree gchar *korb = NULL;
	g_autofree gchar *tag = heute();
	g_autofree gchar *uhr = uhrzeit();
	gboolean ok = FALSE;
	guint neue = 0;         /* angelegte Aufgaben */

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
	for (; neue < aufgaben->len; neue++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, neue);

		a->dokument_id = d->id;
		if (!sond_aufgabe_anlegen(client, a, error))
			goto ende;
	}
	if (fristen_geprueft) {
		sond_graph_node_set_property_string(dokument, "fristen_geprueft_am", tag);
		sond_graph_node_set_property_string(dokument, "fristen_geprueft_zeit", uhr);
		sond_graph_node_set_property_string(dokument, "fristen_geprueft_von",
				sond_client_get_user_id(client));
	}
	sond_graph_node_remove_property(dokument, "korb");
	sond_graph_node_set_property_string(dokument, "verfuegt_am", tag);
	sond_graph_node_set_property_string(dokument, "verfuegt_zeit", uhr);
	sond_graph_node_set_property_string(dokument, "verfuegt_von", sond_client_get_user_id(client));
	ok = sond_client_save_node(client, dokument, error);

ende:
	for (guint i = 0; !ok && i < neue; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		sond_aufgabe_server_loeschen(client, a->id, NULL);
		a->id = 0;
	}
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
		g_free(d->verfuegt_zeit);
		d->verfuegt_zeit = g_strdup(uhr);
		g_free(d->verfuegt_von);
		d->verfuegt_von = g_strdup(sond_client_get_user_id(client));
		if (fristen_geprueft) {
			g_free(d->fristen_geprueft_am);
			d->fristen_geprueft_am = g_strdup(tag);
			g_free(d->fristen_geprueft_zeit);
			d->fristen_geprueft_zeit = g_strdup(uhr);
			g_free(d->fristen_geprueft_von);
			d->fristen_geprueft_von = g_strdup(sond_client_get_user_id(client));
		}
	}
	g_clear_object(&dokument);
	g_ptr_array_unref(angelegt);
	sond_client_unlock_node(client, d->id, NULL);

	return ok;
}

/* die Kante Akte -> Dokument auf die neue Akte umhängen */
static gboolean akte_umhaengen(SondClient *client, gint64 dokument_id, gint64 alte_akte,
		gint64 neue_akte, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, dokument_id, SOND_DOKUMENT_KANTE_AKTE,
			TRUE, error);
	gboolean ok = FALSE;

	if (!kanten)
		return FALSE;
	ok = kante(client, SOND_DOKUMENT_KANTE_AKTE, neue_akte, dokument_id, NULL, NULL, error);
	for (guint i = 0; ok && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		if (sond_graph_node_get_id(en->node) == alte_akte)
			ok = sond_client_delete_edge(client, sond_graph_edge_get_id(en->edge), error);
	}
	g_ptr_array_unref(kanten);

	return ok;
}

/* offene Punkte und Aufgaben hinter den Kanten @label löschen */
static gboolean offene_hinter_loeschen(SondClient *client, gint64 dokument_id,
		const gchar *label, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, dokument_id, label, FALSE, error);
	gboolean ok = TRUE;

	if (!kanten)
		return FALSE;
	for (guint i = 0; ok && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *stand = sond_graph_node_get_property_string(en->node, "stand");

		if (g_strcmp0(stand, SOND_VERFUEGUNG_OFFEN) == 0) {
			gint64 id = sond_graph_node_get_id(en->node);

			ok = sond_client_lock_node(client, id, "Verschieben", error)
					&& sond_client_delete_node(client, en->node, error);
		}
	}
	g_ptr_array_unref(kanten);

	return ok;
}

static gboolean offene_loeschen(SondClient *client, gint64 dokument_id, GError **error) {
	return offene_hinter_loeschen(client, dokument_id, SOND_VERFUEGUNG_KANTE, error)
			&& offene_hinter_loeschen(client, dokument_id, SOND_AUFGABE_KANTE_ANLASS, error);
}

gboolean sond_schriftverkehr_verschieben(SondClient *client, gint64 dokument_id, gint64 alte_akte,
		gint64 neue_akte, const gchar *const *dateien, const gchar *vermerk, GError **error) {
	SondGraphNode *node = NULL;
	SondDokument *d = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, dokument_id, "Verschieben", error))
		return FALSE;
	node = sond_client_load_node(client, dokument_id, error);
	if (node && akte_umhaengen(client, dokument_id, alte_akte, neue_akte, error)) {
		d = sond_dokument_aus_knoten(node);
		g_strfreev(d->dateien);
		d->dateien = g_strdupv((gchar**) dateien);
		g_free(d->korb);
		d->korb = g_strdup(SOND_DOKUMENT_ZU_VERFUEGEN);
		g_clear_pointer(&d->verfuegt_am, g_free);
		g_clear_pointer(&d->verfuegt_zeit, g_free);
		g_clear_pointer(&d->verfuegt_von, g_free);
		gchar *verlauf = d->verschoben ?
				g_strconcat(d->verschoben, "\n", vermerk, NULL) : g_strdup(vermerk);

		g_free(d->verschoben);
		d->verschoben = verlauf;
		sond_graph_node_remove_property(node, "korb");
		sond_graph_node_remove_property(node, "verfuegt_am");
		sond_graph_node_remove_property(node, "verfuegt_zeit");
		sond_graph_node_remove_property(node, "verfuegt_von");
		sond_dokument_in_knoten(d, node);
		ok = sond_client_save_node(client, node, error);
		if (!ok)    /* zurück, die Dateien bleiben in der alten Akte */
			akte_umhaengen(client, dokument_id, neue_akte, alte_akte, NULL);
	}
	/* der Eintrag ist umgezogen; bleibt ein alter Punkt stehen, schadet das weniger als ein
	 * halber Umzug */
	if (ok)
		offene_loeschen(client, dokument_id, NULL);
	sond_dokument_free(d);
	g_clear_object(&node);
	sond_client_unlock_node(client, dokument_id, NULL);

	return ok;
}

gboolean sond_schriftverkehr_ausgefuehrt(SondClient *client, SondVerfuegung *v, GError **error) {
	SondGraphNode *node = NULL;
	g_autofree gchar *tag = heute();
	g_autofree gchar *uhr = uhrzeit();
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, v->id, "Ausführen", error))
		return FALSE;
	node = sond_client_load_node(client, v->id, error);
	if (node && g_strcmp0(sond_graph_node_get_label(node), SOND_AUFGABE_LABEL) == 0) {
		SondAufgabe *a = sond_aufgabe_aus_knoten(node);

		/* die Aufgabe sperrt selbst */
		g_object_unref(node);
		sond_client_unlock_node(client, v->id, NULL);
		ok = sond_aufgabe_server_erledigen(client, a, error);
		if (ok) {
			g_free(v->stand);
			v->stand = g_strdup(SOND_VERFUEGUNG_AUSGEFUEHRT);
		}
		sond_aufgabe_free(a);

		return ok;
	}
	if (node) {
		sond_graph_node_set_property_string(node, "stand", SOND_VERFUEGUNG_AUSGEFUEHRT);
		sond_graph_node_set_property_string(node, "ausgefuehrt_am", tag);
		sond_graph_node_set_property_string(node, "ausgefuehrt_zeit", uhr);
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
		g_free(v->ausgefuehrt_zeit);
		v->ausgefuehrt_zeit = g_strdup(uhr);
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
	sond_empfaenger_free(e->empfaenger);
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
	gint cmp = sond_zeitpunkt_vergleich(x->dokument->datum, x->dokument->zeit,
			y->dokument->datum, y->dokument->zeit);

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

/* offene Punkte mit @label samt dem Dokument, von dem die Kante @kanten_label kommt */
static gboolean offene_anhaengen(SondClient *client, const gchar *label,
		const gchar *kanten_label, GPtrArray *liste, GError **error) {
	GPtrArray *knoten = suchen(client, label, "stand", SOND_VERFUEGUNG_OFFEN, error);
	gboolean aufgaben = g_strcmp0(label, SOND_AUFGABE_LABEL) == 0;
	GPtrArray *kanten = NULL;
	GArray *ids = NULL;

	if (!knoten)
		return FALSE;
	ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	for (guint i = 0; i < knoten->len; i++) {
		gint64 id = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		g_array_append_val(ids, id);
	}
	/* am Ende der eingehenden Kante steht hier das Dokument */
	kanten = eingehende(client, ids, kanten_label, error);
	g_array_unref(ids);
	if (!kanten) {
		g_ptr_array_unref(knoten);

		return FALSE;
	}
	for (guint i = 0; i < knoten->len; i++) {
		SondGraphNode *node = g_ptr_array_index(knoten, i);

		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			SondKorbEintrag *e = NULL;

			if (sond_graph_edge_get_target_id(en->edge) != sond_graph_node_get_id(node))
				continue;
			e = g_new0(SondKorbEintrag, 1);
			if (aufgaben) {
				SondAufgabe *a = sond_aufgabe_aus_knoten(node);

				e->verfuegung = sond_verfuegung_aus_aufgabe(a);
				sond_aufgabe_free(a);
			} else
				e->verfuegung = sond_verfuegung_aus_knoten(node);
			e->dokument = sond_dokument_aus_knoten(en->node);
			g_ptr_array_add(liste, e);
			break;
		}
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_unref(knoten);

	return TRUE;
}

GPtrArray* sond_schriftverkehr_auszufuehren(SondClient *client, GError **error) {
	GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);

	if (!offene_anhaengen(client, SOND_VERFUEGUNG_LABEL, SOND_VERFUEGUNG_KANTE, liste, error)
			|| !offene_anhaengen(client, SOND_AUFGABE_LABEL, SOND_AUFGABE_KANTE_ANLASS, liste,
					error)
			|| !akten_zuordnen(client, liste, error))
		g_clear_pointer(&liste, g_ptr_array_unref);
	if (liste)
		g_ptr_array_sort(liste, aelteste_zuerst);

	return liste;
}

SondDokument* sond_schriftverkehr_laden_dokument(SondClient *client, gint64 id, GError **error) {
	SondGraphNode *node = sond_client_load_node(client, id, error);
	GPtrArray *liste = NULL;
	SondDokument *d = NULL;

	if (!node)
		return NULL;
	d = sond_dokument_aus_knoten(node);
	g_object_unref(node);
	liste = g_ptr_array_new();
	g_ptr_array_add(liste, d);
	if (!empfaenger_laden(client, liste, error))
		g_clear_pointer(&d, sond_dokument_free);
	g_ptr_array_unref(liste);

	return d;
}

/* Stand, Dateien und Ausfertigung von @neu in den Knoten und nach @d */
static gboolean stand_speichern(SondClient *client, SondGraphNode *node, SondDokument *d,
		SondDokument *neu, GError **error) {
	static const gchar *weg[] = { "datei", "ausgefertigt_am", "ausgefertigt_zeit",
			"ausgefertigt_von" };

	for (guint i = 0; i < G_N_ELEMENTS(weg); i++)
		sond_graph_node_remove_property(node, weg[i]);
	sond_dokument_in_knoten(neu, node);
	if (!sond_client_save_node(client, node, error))
		return FALSE;
	g_free(d->stand);
	d->stand = g_strdup(neu->stand);
	g_free(d->datum);
	d->datum = g_strdup(neu->datum);
	g_free(d->zeit);
	d->zeit = g_strdup(neu->zeit);
	g_free(d->ausgefertigt_am);
	d->ausgefertigt_am = g_strdup(neu->ausgefertigt_am);
	g_free(d->ausgefertigt_zeit);
	d->ausgefertigt_zeit = g_strdup(neu->ausgefertigt_zeit);
	g_free(d->ausgefertigt_von);
	d->ausgefertigt_von = g_strdup(neu->ausgefertigt_von);
	g_strfreev(d->dateien);
	d->dateien = g_strdupv(neu->dateien);

	return TRUE;
}

/* sperrt den Knoten und lädt ihn frisch: ein anderer kann schon gehandelt haben. Bei Erfolg
 * bleibt er gesperrt. */
static SondGraphNode* gesperrt_laden(SondClient *client, gint64 id, const gchar *grund,
		GError **error) {
	SondGraphNode *node = NULL;

	if (!sond_client_lock_node(client, id, grund, error))
		return NULL;
	node = sond_client_load_node(client, id, error);
	if (!node)
		sond_client_unlock_node(client, id, NULL);

	return node;
}

static void freigeben(SondClient *client, SondGraphNode *node) {
	sond_client_unlock_node(client, sond_graph_node_get_id(node), NULL);
	g_object_unref(node);
}

gboolean sond_schriftverkehr_ausfertigen(SondClient *client, SondDokument *d, const gchar *pdf,
		const gchar *datum, GError **error) {
	SondGraphNode *node = gesperrt_laden(client, d->id, "Ausfertigen", error);
	SondDokument *neu = NULL;
	g_autofree gchar *tag = heute();
	const gchar *entwurf = NULL;
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	neu = sond_dokument_aus_knoten(node);
	entwurf = sond_dokument_entwurf(neu);
	if (g_strcmp0(neu->stand, SOND_DOKUMENT_ENTWURF) != 0 || !entwurf)
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Schreiben ist kein Entwurf mehr.");
	else {
		gchar **dateien = g_new0(gchar*, 3);

		dateien[0] = g_strdup(pdf);
		dateien[1] = g_strdup(entwurf);
		g_strfreev(neu->dateien);
		neu->dateien = dateien;
		g_free(neu->stand);
		neu->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
		g_free(neu->datum);
		neu->datum = g_strdup(datum);
		{
			g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

			g_free(neu->zeit);
			neu->zeit = g_date_time_format(jetzt, "%H:%M");
		}
		g_free(neu->ausgefertigt_am);
		neu->ausgefertigt_am = g_strdup(tag);
		g_free(neu->ausgefertigt_zeit);
		neu->ausgefertigt_zeit = uhrzeit();
		g_free(neu->ausgefertigt_von);
		neu->ausgefertigt_von = g_strdup(sond_client_get_user_id(client));
		ok = stand_speichern(client, node, d, neu, error);
	}
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

gboolean sond_schriftverkehr_zuruecknehmen(SondClient *client, SondDokument *d, GError **error) {
	SondGraphNode *node = gesperrt_laden(client, d->id, "Zurücknehmen", error);
	SondDokument *neu = NULL, *mit = NULL;
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	neu = sond_dokument_aus_knoten(node);
	mit = sond_schriftverkehr_laden_dokument(client, d->id, error);
	if (!mit)
		goto ende;
	if (g_strcmp0(neu->stand, SOND_DOKUMENT_AUSGEFERTIGT) != 0
			|| sond_empfaenger_versandt_an_einen(mit->empfaenger)) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Schreiben ist nicht (mehr) zurückzunehmen: es ist kein unversandt "
				"ausgefertigtes Schreiben.");
		goto ende;
	}
	{
		gchar **dateien = g_new0(gchar*, 2);

		dateien[0] = g_strdup(sond_dokument_entwurf(neu));
		g_strfreev(neu->dateien);
		neu->dateien = dateien;
	}
	g_free(neu->stand);
	neu->stand = g_strdup(SOND_DOKUMENT_ENTWURF);
	g_clear_pointer(&neu->ausgefertigt_am, g_free);
	g_clear_pointer(&neu->ausgefertigt_zeit, g_free);
	g_clear_pointer(&neu->ausgefertigt_von, g_free);
	ok = stand_speichern(client, node, d, neu, error);

ende:
	sond_dokument_free(mit);
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

gboolean sond_schriftverkehr_versenden(SondClient *client, SondDokument *d, GPtrArray *versand,
		GError **error) {
	SondGraphNode *node = gesperrt_laden(client, d->id, "Versenden", error);
	SondDokument *neu = NULL, *mit = NULL;
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	neu = sond_dokument_aus_knoten(node);
	if (g_strcmp0(neu->stand, SOND_DOKUMENT_AUSGEFERTIGT) != 0
			&& g_strcmp0(neu->stand, SOND_DOKUMENT_VERSANDT) != 0) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Schreiben ist nicht ausgefertigt.");
		goto ende;
	}
	for (guint i = 0; i < versand->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(versand, i);
		SondGraphEdge *edge = NULL;
		gboolean gespeichert = FALSE;

		g_free(e->von);
		e->von = g_strdup(sond_client_get_user_id(client));
		edge = sond_empfaenger_in_kante(e, d->id);
		gespeichert = sond_client_save_edge(client, edge, error);
		if (gespeichert)
			e->kante_id = sond_graph_edge_get_id(edge);
		g_object_unref(edge);
		if (!gespeichert)
			goto ende;
	}
	mit = sond_schriftverkehr_laden_dokument(client, d->id, error);
	if (!mit)
		goto ende;
	g_free(neu->stand);
	neu->stand = g_strdup(sond_empfaenger_alle_versandt(mit->empfaenger) ?
			SOND_DOKUMENT_VERSANDT : SOND_DOKUMENT_AUSGEFERTIGT);
	ok = stand_speichern(client, node, d, neu, error);
	if (ok) {
		if (d->empfaenger)
			g_ptr_array_unref(d->empfaenger);
		d->empfaenger = g_steal_pointer(&mit->empfaenger);
	}

ende:
	sond_dokument_free(mit);
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

/* Dokumente eines Standes als Korbeinträge anhängen */
static gboolean ausgang_suchen(SondClient *client, const gchar *stand, GPtrArray *liste,
		GError **error) {
	GPtrArray *knoten = suchen(client, SOND_DOKUMENT_LABEL, "stand", stand, error);

	if (!knoten)
		return FALSE;
	for (guint i = 0; i < knoten->len; i++) {
		SondKorbEintrag *e = g_new0(SondKorbEintrag, 1);

		e->dokument = sond_dokument_aus_knoten(g_ptr_array_index(knoten, i));
		g_ptr_array_add(liste, e);
	}
	g_ptr_array_unref(knoten);

	return TRUE;
}

/* Empfänger und Akten der Einträge nachladen */
static gboolean ausgang_ergaenzen(SondClient *client, GPtrArray *liste, GError **error) {
	GPtrArray *dokumente = g_ptr_array_new();
	gboolean ok = FALSE;

	for (guint i = 0; i < liste->len; i++)
		g_ptr_array_add(dokumente, ((SondKorbEintrag*) g_ptr_array_index(liste, i))->dokument);
	ok = empfaenger_laden(client, dokumente, error) && akten_zuordnen(client, liste, error);
	g_ptr_array_unref(dokumente);

	return ok;
}

static gint ausfertigung_aelteste_zuerst(gconstpointer a, gconstpointer b) {
	const SondDokument *x = (*(SondKorbEintrag* const*) a)->dokument;
	const SondDokument *y = (*(SondKorbEintrag* const*) b)->dokument;
	gint cmp = sond_zeitpunkt_vergleich(x->ausgefertigt_am, x->ausgefertigt_zeit,
			y->ausgefertigt_am, y->ausgefertigt_zeit);

	return cmp ? cmp : (x->id > y->id) - (x->id < y->id);
}

GPtrArray* sond_schriftverkehr_zu_versenden(SondClient *client, GError **error) {
	GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);

	if (!ausgang_suchen(client, SOND_DOKUMENT_AUSGEFERTIGT, liste, error)
			|| !ausgang_ergaenzen(client, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}
	g_ptr_array_sort(liste, ausfertigung_aelteste_zuerst);

	return liste;
}

static gint versand_neueste_zuerst(gconstpointer a, gconstpointer b) {
	const SondKorbEintrag *x = *(SondKorbEintrag* const*) a;
	const SondKorbEintrag *y = *(SondKorbEintrag* const*) b;
	gint cmp = sond_zeitpunkt_vergleich(y->empfaenger->datum, y->empfaenger->zeit,
			x->empfaenger->datum, x->empfaenger->zeit);

	return cmp ? cmp : (y->dokument->id > x->dokument->id) - (y->dokument->id < x->dokument->id);
}

GPtrArray* sond_schriftverkehr_ausgangsbuch(SondClient *client, const gchar *von,
		const gchar *bis, GError **error) {
	GPtrArray *alle = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);
	GPtrArray *liste = NULL;

	/* auch teilweise versandte Schreiben stehen im Ausgangsbuch */
	if (!ausgang_suchen(client, SOND_DOKUMENT_VERSANDT, alle, error)
			|| !ausgang_suchen(client, SOND_DOKUMENT_AUSGEFERTIGT, alle, error)
			|| !ausgang_ergaenzen(client, alle, error)) {
		g_ptr_array_unref(alle);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_korb_eintrag_free);
	for (guint i = 0; i < alle->len; i++) {
		SondKorbEintrag *e = g_ptr_array_index(alle, i);

		for (guint k = 0; e->dokument->empfaenger && k < e->dokument->empfaenger->len; k++) {
			SondEmpfaenger *an = g_ptr_array_index(e->dokument->empfaenger, k);

			if (!an->datum || g_strcmp0(an->datum, von) < 0 || g_strcmp0(an->datum, bis) > 0)
				continue;

			SondKorbEintrag *neu = g_new0(SondKorbEintrag, 1);
			SondGraphNode *node = sond_graph_node_new();
			SondGraphEdge *edge = sond_empfaenger_in_kante(an, e->dokument->id);

			/* eigene Kopie je Zeile */
			sond_dokument_in_knoten(e->dokument, node);
			neu->dokument = sond_dokument_aus_knoten(node);
			neu->dokument->id = e->dokument->id;
			neu->empfaenger = sond_empfaenger_aus_kante(edge);
			neu->akte_id = e->akte_id;
			g_object_unref(node);
			g_object_unref(edge);
			g_ptr_array_add(liste, neu);
		}
	}
	g_ptr_array_unref(alle);
	g_ptr_array_sort(liste, versand_neueste_zuerst);

	return liste;
}
