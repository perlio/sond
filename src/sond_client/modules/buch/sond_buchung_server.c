/*
 sond (sond_buchung_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_buchung_server.h"

#include <gio/gio.h>
#include <string.h>

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"
#include "../rvg/sond_rvg_konto.h"
#include "../rvg/sond_vormerkung.h"
#include "sond_konto_server.h"

#define ZAEHLER "Buchungszaehler"

static GPtrArray* suchen(SondClient *client, const gchar *label, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;

	criteria->label = g_strdup(label);
	criteria->limit = 0;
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

gboolean sond_buchung_laden(SondClient *client, GPtrArray **buchungen, GPtrArray **auszuege,
		GError **error) {
	g_autoptr(GPtrArray) a = suchen(client, SOND_AUSZUG_LABEL, error);
	g_autoptr(GPtrArray) b = a ? suchen(client, SOND_BUCHUNG_LABEL, error) : NULL;
	g_autoptr(GHashTable) kennungen = g_hash_table_new(g_str_hash, g_str_equal);

	if (!b)
		return FALSE;
	*auszuege = g_ptr_array_new_with_free_func((GDestroyNotify) sond_auszug_free);
	*buchungen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	for (guint i = 0; i < a->len; i++) {
		SondAuszug *auszug = sond_auszug_aus_knoten(g_ptr_array_index(a, i));

		g_ptr_array_add(*auszuege, auszug);
		if (auszug->kennung)
			g_hash_table_add(kennungen, auszug->kennung);
	}
	for (guint i = 0; i < b->len; i++) {
		SondBuchung *buchung = sond_buchung_aus_knoten(g_ptr_array_index(b, i));

		if (buchung->auszug && g_hash_table_contains(kennungen, buchung->auszug))
			g_ptr_array_add(*buchungen, buchung);
		else
			sond_buchung_free(buchung);
	}

	return TRUE;
}

GPtrArray* sond_buchung_der_akte(SondClient *client, gint64 akte_id, GError **error) {
	GError *local = NULL;
	g_autoptr(GPtrArray) kanten = sond_client_load_edges(client, akte_id, SOND_BUCHUNG_KANTE,
			FALSE, &local);
	g_autoptr(GHashTable) ids = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GPtrArray) auszuege = NULL;
	GPtrArray *alle = NULL;

	if (!kanten) {
		g_propagate_error(error, local);

		return NULL;
	}
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		gint64 id = sond_graph_node_get_id(en->node);

		g_hash_table_add(ids, g_memdup2(&id, sizeof(id)));
	}
	if (!sond_buchung_laden(client, &alle, &auszuege, error))
		return NULL;
	for (guint i = alle->len; i > 0; i--) {
		const SondBuchung *b = g_ptr_array_index(alle, i - 1);

		if (!g_hash_table_contains(ids, &b->id))
			g_ptr_array_remove_index(alle, i - 1);
	}

	if (alle->len) {    /* auf welche Rechnung gezahlt ist */
		g_autofree gint64 *b_ids = g_new(gint64, alle->len);
		g_autoptr(GPtrArray) bezahlt = NULL;

		for (guint i = 0; i < alle->len; i++)
			b_ids[i] = ((SondBuchung*) g_ptr_array_index(alle, i))->id;
		bezahlt = sond_client_load_edges_multi(client, b_ids, alle->len, SOND_BUCHUNG_BEZAHLT,
				TRUE, &local);
		if (!bezahlt) {
			g_propagate_error(error, local);
			g_ptr_array_unref(alle);

			return NULL;
		}
		for (guint i = 0; i < bezahlt->len; i++) {
			SondClientEdgeNode *en = g_ptr_array_index(bezahlt, i);
			SondRechnung *r = sond_rechnung_aus_knoten(en->node);

			for (guint k = 0; k < alle->len; k++) {
				SondBuchung *b = g_ptr_array_index(alle, k);

				if (b->id != sond_graph_edge_get_target_id(en->edge))
					continue;
				b->rechnung_id = r->id;
				g_free(b->rechnung);
				b->rechnung = g_strdup(r->nummer);
			}
			sond_rechnung_free(r);
		}
	}

	return alle;
}

static gboolean sperren(SondClient *client, gint64 id, const gchar *grund, GError **error) {
	for (guint i = 0; ; i++) {
		g_autofree gchar *von = NULL;
		GError *local = NULL;

		if (sond_client_lock_node_ex(client, id, grund, &von, NULL, NULL, &local))
			return TRUE;
		/* gerade bucht ein anderer: kurz warten */
		if (!von || !von[0] || i >= 9) {
			g_propagate_error(error, local);

			return FALSE;
		}
		g_clear_error(&local);
		g_usleep(300000);
	}
}

/* @anzahl Buchungsnummern reservieren; Returns: die erste, 0 mit @error */
static guint nummern(SondClient *client, guint anzahl, GError **error) {
	g_autoptr(GPtrArray) knoten = suchen(client, ZAEHLER, error);
	SondGraphNode *node = NULL;
	g_autofree gchar *letzte = NULL, *neu = NULL;
	gint64 id = 0;
	guint erste = 0;

	if (!knoten)
		return 0;
	for (guint i = 0; i < knoten->len; i++) {
		gint64 k = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		if (!id || k < id)
			id = k;
	}
	if (!id) {
		SondGraphNode *zaehler = sond_graph_node_new();

		sond_graph_node_set_label(zaehler, ZAEHLER);
		if (sond_client_create_and_lock_node(client, zaehler, "Buchungsnummer", error)) {
			id = sond_graph_node_get_id(zaehler);
			sond_client_unlock_node(client, id, NULL);
		}
		g_object_unref(zaehler);
		if (!id)
			return 0;
	}
	if (!sperren(client, id, "Buchungsnummer", error))
		return 0;
	node = sond_client_load_node(client, id, error);
	if (node) {
		letzte = sond_graph_node_get_property_string(node, "letzte");
		erste = (letzte ? (guint) g_ascii_strtoull(letzte, NULL, 10) : 0) + 1;
		neu = g_strdup_printf("%u", erste + anzahl - 1);
		sond_graph_node_set_property_string(node, "letzte", neu);
		if (!sond_client_save_node(client, node, error))
			erste = 0;
		g_object_unref(node);
	}
	sond_client_unlock_node(client, id, NULL);

	return erste;
}

/* anlegen, ggf. an die Akte hängen; die ID kommt in @angelegt */
static gboolean anlegen(SondClient *client, SondGraphNode *node, gint64 akte_id,
		const gchar *kante, GArray *angelegt, GError **error) {
	gint64 id = 0;
	gboolean ok = TRUE;

	if (!sond_client_create_and_lock_node(client, node, "Buchen", error))
		return FALSE;
	id = sond_graph_node_get_id(node);
	g_array_append_val(angelegt, id);
	if (akte_id > 0) {
		SondGraphEdge *edge = sond_graph_edge_new();

		sond_graph_edge_set_label(edge, kante);
		sond_graph_edge_set_source_id(edge, akte_id);
		sond_graph_edge_set_target_id(edge, id);
		ok = sond_client_save_edge(client, edge, error);
		g_object_unref(edge);
	}
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

static gboolean kante(SondClient *client, gint64 von, gint64 zu, const gchar *label,
		GError **error) {
	SondGraphEdge *edge = sond_graph_edge_new();
	gboolean ok = FALSE;

	sond_graph_edge_set_label(edge, label);
	sond_graph_edge_set_source_id(edge, von);
	sond_graph_edge_set_target_id(edge, zu);
	ok = sond_client_save_edge(client, edge, error);
	g_object_unref(edge);

	return ok;
}

static void zuruecknehmen(SondClient *client, GArray *angelegt) {
	for (guint i = 0; i < angelegt->len; i++) {
		gint64 id = g_array_index(angelegt, gint64, i);
		SondGraphNode *node = NULL;

		if (!sond_client_lock_node(client, id, "Buchen abgebrochen", NULL))
			continue;
		node = sond_client_load_node(client, id, NULL);
		if (!node || !sond_client_delete_node(client, node, NULL))
			sond_client_unlock_node(client, id, NULL);
		g_clear_object(&node);
	}
}

/* die Auslage fürs Kostenblatt, netto */
static gboolean vormerken(SondClient *client, const SondBuchung *b, GArray *angelegt,
		GError **error) {
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_AUSLAGE);
	SondGraphNode *node = sond_graph_node_new();
	gboolean ok = FALSE;

	v->datum = g_strdup(b->datum);
	v->text = g_strdup(b->text);
	v->betrag = sond_buchung_steuer(b->betrag, b->ust) - b->betrag;
	v->buchung = b->nummer;
	sond_vormerkung_in_knoten(v, node);
	ok = anlegen(client, node, b->akte_id, SOND_VORMERKUNG_KANTE, angelegt, error);
	sond_vormerkung_free(v);
	g_object_unref(node);

	return ok;
}

/* am Server ist der Stand noch der, auf dem die Eingabe beruht */
static gboolean stand_pruefen(SondClient *client, const SondKonto *konto, const SondAuszug *auszug,
		GPtrArray *zeilen, GPtrArray *konten, GError **error) {
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) auszuege = NULL;
	const SondKonto *jetzt = NULL;

	if (!konten || !sond_buchung_laden(client, &buchungen, &auszuege, error))
		return FALSE;
	for (guint i = 0; i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);

		if (k->id == konto->id)
			jetzt = k;
	}
	if (jetzt && sond_konto_ist_geld(jetzt)
			&& sond_buchung_saldo(jetzt, buchungen) != auszug->anfang) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Auf das Konto wurde inzwischen gebucht; der Anfangssaldo stimmt nicht mehr.");

		return FALSE;
	}
	for (guint i = 0; jetzt && g_strcmp0(jetzt->art, SOND_KONTO_BANK) == 0
			&& i < auszuege->len; i++) {
		const SondAuszug *a = g_ptr_array_index(auszuege, i);

		/* dieselbe Nummer im selben Jahr */
		if (g_strcmp0(a->konto, jetzt->nummer) == 0
				&& g_strcmp0(a->nummer, auszug->nummer) == 0 && a->datum && auszug->datum
				&& strncmp(a->datum, auszug->datum, 4) == 0) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"Der Auszug %s ist schon gebucht.", auszug->nummer);

			return FALSE;
		}
	}

	return sond_buchung_pruefen(jetzt, auszug, zeilen, konten, error);
}

guint sond_buchung_buchen(SondClient *client, const SondKonto *konto, SondAuszug *auszug,
		GPtrArray *zeilen, GError **error) {
	g_autoptr(GArray) angelegt = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *am = g_date_time_format(jetzt, "%Y-%m-%d %H:%M:%S");
	guint erste = 0, anzahl = 0;
	g_autoptr(GPtrArray) konten = NULL;
	gboolean ok = TRUE;

	if (!sperren(client, konto->id, "Buchen", error))
		return 0;
	konten = sond_konto_liste(client, error);
	ok = konten && stand_pruefen(client, konto, auszug, zeilen, konten, error);
	if (ok) {
		anzahl = sond_buchung_nummerieren(zeilen, 1);
		erste = nummern(client, anzahl, error);
		ok = erste > 0;
	}
	if (ok)
		sond_buchung_nummerieren(zeilen, erste);
	for (guint i = 0; ok && i < zeilen->len; i++) {
		SondBuchung *b = g_ptr_array_index(zeilen, i);
		SondGraphNode *node = sond_graph_node_new();

		g_free(b->konto);
		b->konto = g_strdup(konto->nummer);
		g_free(b->auszug);
		b->auszug = g_strdup(auszug->kennung);
		g_free(b->erfasst_am);
		b->erfasst_am = g_strdup(am);
		g_free(b->erfasst_von);
		b->erfasst_von = g_strdup(sond_client_get_user_id(client));
		sond_buchung_in_knoten(b, node);
		ok = anlegen(client, node, b->akte_id, SOND_BUCHUNG_KANTE, angelegt, error);
		g_object_unref(node);
		if (ok && b->rechnung_id)
			ok = kante(client, b->rechnung_id, g_array_index(angelegt, gint64, angelegt->len - 1),
					SOND_BUCHUNG_BEZAHLT, error);
		if (ok && sond_buchung_ist_auslage(b, konten))
			ok = vormerken(client, b, angelegt, error);
	}
	if (ok) {    /* erst jetzt gelten die Buchungen */
		SondGraphNode *node = sond_graph_node_new();

		sond_auszug_in_knoten(auszug, node);
		ok = anlegen(client, node, 0, NULL, angelegt, error);
		g_object_unref(node);
	}
	if (!ok)
		zuruecknehmen(client, angelegt);
	sond_client_unlock_node(client, konto->id, NULL);

	return ok ? erste : 0;
}
