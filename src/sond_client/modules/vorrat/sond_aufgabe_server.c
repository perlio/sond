/*
 sond (sond_aufgabe_server.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_aufgabe_server.h"

#include <gio/gio.h>

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

#define JE_ANFRAGE 1000

static gboolean kante(SondClient *client, const gchar *label, gint64 von, gint64 nach,
		GError **error) {
	SondGraphEdge *edge = sond_graph_edge_new();
	gboolean ok = FALSE;

	sond_graph_edge_set_label(edge, label);
	sond_graph_edge_set_source_id(edge, von);
	sond_graph_edge_set_target_id(edge, nach);
	ok = sond_client_save_edge(client, edge, error);
	g_object_unref(edge);

	return ok;
}

gboolean sond_aufgabe_anlegen(SondClient *client, SondAufgabe *a, GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (a->akte_id <= 0 || !a->art || !a->art[0] || !a->fuer || !a->fuer[0]) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
				"Eine Aufgabe braucht Akte, Art und Empfänger.");

		return FALSE;
	}
	g_free(a->angelegt_am);
	a->angelegt_am = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
	g_free(a->angelegt_von);
	a->angelegt_von = g_strdup(sond_client_get_user_id(client));

	node = sond_graph_node_new();
	sond_aufgabe_in_knoten(a, node);
	if (!sond_client_create_and_lock_node(client, node, "Aufgabe anlegen", error)) {
		g_object_unref(node);

		return FALSE;
	}
	a->id = sond_graph_node_get_id(node);
	ok = kante(client, SOND_AUFGABE_KANTE_AKTE, a->akte_id, a->id, error)
			&& (a->dokument_id <= 0 || kante(client, SOND_AUFGABE_KANTE_ANLASS,
					a->id, a->dokument_id, error));
	for (guint i = 0; ok && a->gruende && a->gruende[i]; i++)
		ok = kante(client, SOND_AUFGABE_KANTE_WAHRT, a->id,
				g_ascii_strtoll(a->gruende[i], NULL, 10), error);
	if (ok)
		sond_client_unlock_node(client, a->id, NULL);
	else {
		sond_client_delete_node(client, node, NULL);
		a->id = 0;
	}
	g_object_unref(node);

	return ok;
}

gboolean sond_aufgabe_server_loeschen(SondClient *client, gint64 id, GError **error) {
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

gboolean sond_aufgabe_server_aendern(SondClient *client, gint64 id, const gchar *fuer,
		const gchar *text, GError **error) {
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, id, "Ändern", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	if (node) {
		SondAufgabe *stand = sond_aufgabe_aus_knoten(node);

		if (g_strcmp0(stand->stand, SOND_AUFGABE_OFFEN) != 0)
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"Die Aufgabe ist nicht mehr offen.");
		else {
			sond_graph_node_set_property_string(node, "fuer", fuer);
			if (text && text[0])
				sond_graph_node_set_property_string(node, "text", text);
			else
				sond_graph_node_remove_property(node, "text");
			ok = sond_client_save_node(client, node, error);
		}
		sond_aufgabe_free(stand);
	}
	g_clear_object(&node);
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

gboolean sond_aufgabe_server_erledigen(SondClient *client, SondAufgabe *a, GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *wann = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
	SondGraphNode *node = NULL;
	SondAufgabe *stand = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, a->id, "Erledigen", error))
		return FALSE;
	node = sond_client_load_node(client, a->id, error);
	if (node) {
		stand = sond_aufgabe_aus_knoten(node);
		if (!sond_aufgabe_erledigen(stand, wann, sond_client_get_user_id(client)))
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"Die Aufgabe ist schon erledigt.");
		else {
			sond_aufgabe_in_knoten(stand, node);
			ok = sond_client_save_node(client, node, error);
		}
	}
	if (ok)
		sond_aufgabe_erledigen(a, wann, stand->erledigt_von);
	sond_aufgabe_free(stand);
	g_clear_object(&node);
	sond_client_unlock_node(client, a->id, NULL);

	return ok;
}

gboolean sond_aufgabe_server_grund_erledigen(SondClient *client, gint64 id, GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *wann = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
	GError *local = NULL;
	SondGraphNode *node = sond_client_load_node(client, id, &local);
	gboolean ok = TRUE;

	if (!node) {
		/* inzwischen gelöscht */
		g_clear_error(&local);

		return TRUE;
	}
	g_object_unref(node);
	if (!sond_client_lock_node(client, id, "Erledigen", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	ok = node != NULL;
	if (node) {
		g_autofree gchar *typ = sond_graph_node_get_property_string(node, "typ");
		g_autofree gchar *am = sond_graph_node_get_property_string(node, "erledigt_am");

		if (!am && typ) {
			sond_graph_node_set_property_string(node, "erledigt_am", wann);
			sond_graph_node_set_property_string(node, "erledigt_von",
					sond_client_get_user_id(client));
			ok = sond_client_save_node(client, node, error);
		}
		g_object_unref(node);
	}
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

gboolean sond_aufgabe_server_wv_loeschen(SondClient *client, gint64 id, GError **error) {
	GError *local = NULL;
	SondGraphNode *node = sond_client_load_node(client, id, &local);
	gboolean ok = FALSE;

	if (!node) {
		/* inzwischen gelöscht */
		g_clear_error(&local);

		return TRUE;
	}
	g_object_unref(node);
	if (!sond_client_lock_node(client, id, "Löschen", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	if (node) {
		ok = sond_client_delete_node(client, node, error);
		g_object_unref(node);
	}
	if (!ok)
		sond_client_unlock_node(client, id, NULL);

	return ok;
}

gboolean sond_aufgabe_server_frist_weglegen(SondClient *client, gint64 id, GError **error) {
	SondGraphNode *node = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, id, "Vom Stapel", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	if (node) {
		g_autofree gchar *ende = sond_graph_node_get_property_string(node, "ende");
		g_autofree gchar *tag = ende ? g_strndup(ende, 10) : NULL;

		if (tag) {
			sond_graph_node_set_property_string(node, "weggelegt_fuer", tag);
			ok = sond_client_save_node(client, node, error);
		} else
			ok = TRUE;
		g_object_unref(node);
	}
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

gchar* sond_aufgabe_server_wahrende(SondClient *client, gint64 frist_id, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, frist_id, SOND_AUFGABE_KANTE_WAHRT, TRUE,
			error);
	GString *text = g_string_new(NULL);

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondAufgabe *a = en->node ? sond_aufgabe_aus_knoten(en->node) : NULL;

		if (a && sond_aufgabe_offen(a))
			g_string_append_printf(text, "%s%s%s%s \342\200\223 %s", text->len ? "\n" : "",
					a->art,
					a->text ? ": " : "", a->text ? a->text : "", a->fuer ? a->fuer : "?");
		sond_aufgabe_free(a);
	}
	if (kanten)
		g_ptr_array_unref(kanten);

	return g_string_free(text, !text->len);
}

gboolean sond_aufgabe_server_ausfuehren(SondClient *client, SondAufgabe *a, GError **error) {
	for (guint i = 0; a->gruende && a->gruende[i]; i++) {
		gint64 id = g_ascii_strtoll(a->gruende[i], NULL, 10);

		if (id > 0 && !sond_aufgabe_server_grund_erledigen(client, id, error))
			return FALSE;
	}

	return sond_aufgabe_server_erledigen(client, a, error);
}

/* akte_id bzw. dokument_id aus den eingehenden Kanten @label */
static gboolean quellen_zuordnen(SondClient *client, GPtrArray *aufgaben, const gchar *label,
		gsize offset, GError **error) {
	GHashTable *nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	for (guint i = 0; i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		g_hash_table_insert(nach_id, &a->id, a);
		g_array_append_val(ids, a->id);
	}
	for (guint i = 0; ok && i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), label, TRUE, error);

		if (!kanten) {
			ok = FALSE;
			break;
		}
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 ziel = sond_graph_edge_get_target_id(en->edge);
			SondAufgabe *a = g_hash_table_lookup(nach_id, &ziel);

			if (a)
				G_STRUCT_MEMBER(gint64, a, offset) = sond_graph_edge_get_source_id(en->edge);
		}
		g_ptr_array_unref(kanten);
	}
	g_hash_table_destroy(nach_id);
	g_array_unref(ids);

	return ok;
}

static void id_anhaengen(gchar ***ids, gint64 id) {
	guint n = *ids ? g_strv_length(*ids) : 0;

	*ids = g_renew(gchar*, *ids, n + 2);
	(*ids)[n] = g_strdup_printf("%" G_GINT64_FORMAT, id);
	(*ids)[n + 1] = NULL;
}

/* Fristen, Ergebnis und Anlass aus den ausgehenden Kanten */
static gboolean ziele_zuordnen(SondClient *client, GPtrArray *aufgaben, GError **error) {
	static const gchar *const LABELS[] = { SOND_AUFGABE_KANTE_WAHRT, SOND_AUFGABE_KANTE_ERGEBNIS,
			SOND_AUFGABE_KANTE_ANLASS };
	GHashTable *nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	for (guint i = 0; i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		g_hash_table_insert(nach_id, &a->id, a);
		g_array_append_val(ids, a->id);
	}
	for (guint l = 0; ok && l < G_N_ELEMENTS(LABELS); l++)
		for (guint i = 0; ok && i < ids->len; i += JE_ANFRAGE) {
			GPtrArray *kanten = sond_client_load_edges_multi(client,
					&g_array_index(ids, gint64, i), MIN(JE_ANFRAGE, ids->len - i), LABELS[l],
					FALSE, error);

			if (!kanten) {
				ok = FALSE;
				break;
			}
			for (guint k = 0; k < kanten->len; k++) {
				SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
				gint64 von = sond_graph_edge_get_source_id(en->edge);
				gint64 nach = sond_graph_edge_get_target_id(en->edge);
				SondAufgabe *a = g_hash_table_lookup(nach_id, &von);

				if (!a)
					continue;
				if (l == 2)
					a->dokument_id = nach;
				else
					id_anhaengen(l == 0 ? &a->gruende : &a->ergebnisse, nach);
			}
			g_ptr_array_unref(kanten);
		}
	g_hash_table_destroy(nach_id);
	g_array_unref(ids);

	return ok;
}

GPtrArray* sond_aufgabe_offene(SondClient *client, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GPtrArray *liste = NULL;
	GPtrArray *knoten = NULL;
	GError *local = NULL;

	criteria->label = g_strdup(SOND_AUFGABE_LABEL);
	criteria->limit = 0;
	sond_graph_node_search_criteria_add_property_filter(criteria, "stand", SOND_AUFGABE_OFFEN);
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	for (guint i = 0; knoten && i < knoten->len; i++)
		g_ptr_array_add(liste, sond_aufgabe_aus_knoten(g_ptr_array_index(knoten, i)));
	if (knoten)
		g_ptr_array_unref(knoten);
	if (!quellen_zuordnen(client, liste, SOND_AUFGABE_KANTE_AKTE,
					G_STRUCT_OFFSET(SondAufgabe, akte_id), error)
			|| !ziele_zuordnen(client, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}
	g_ptr_array_sort(liste, sond_aufgabe_vergleich);

	return liste;
}


/* nach dem Abschlussdatum lässt sich nicht suchen: alle laden, dann aussieben */
GPtrArray* sond_aufgabe_abgeschlossene(SondClient *client, const gchar *seit, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GPtrArray *liste = NULL;
	GPtrArray *knoten = NULL;
	GError *local = NULL;

	criteria->label = g_strdup(SOND_AUFGABE_LABEL);
	criteria->limit = 0;
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	for (guint i = 0; knoten && i < knoten->len; i++) {
		SondAufgabe *a = sond_aufgabe_aus_knoten(g_ptr_array_index(knoten, i));

		if (g_strcmp0(a->stand, SOND_AUFGABE_OFFEN) != 0 && g_strcmp0(a->erledigt_am, seit) >= 0)
			g_ptr_array_add(liste, a);
		else
			sond_aufgabe_free(a);
	}
	if (knoten)
		g_ptr_array_unref(knoten);
	if (!quellen_zuordnen(client, liste, SOND_AUFGABE_KANTE_AKTE,
					G_STRUCT_OFFSET(SondAufgabe, akte_id), error)
			|| !ziele_zuordnen(client, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}

	return liste;
}
GPtrArray* sond_aufgabe_der_akte(SondClient *client, gint64 akte_id, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, akte_id, SOND_AUFGABE_KANTE_AKTE, FALSE,
			error);
	GPtrArray *liste = NULL;

	if (!kanten)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondAufgabe *a = sond_aufgabe_aus_knoten(en->node);

		a->akte_id = akte_id;
		g_ptr_array_add(liste, a);
	}
	g_ptr_array_unref(kanten);
	if (!ziele_zuordnen(client, liste, error)) {
		g_ptr_array_unref(liste);

		return NULL;
	}
	g_ptr_array_sort(liste, sond_aufgabe_vergleich);

	return liste;
}

SondAufgabe* sond_aufgabe_server_laden(SondClient *client, gint64 id, GError **error) {
	SondGraphNode *node = sond_client_load_node(client, id, error);
	GPtrArray *liste = NULL;
	SondAufgabe *a = NULL;

	if (!node)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	g_ptr_array_add(liste, sond_aufgabe_aus_knoten(node));
	g_object_unref(node);
	if (quellen_zuordnen(client, liste, SOND_AUFGABE_KANTE_AKTE,
					G_STRUCT_OFFSET(SondAufgabe, akte_id), error)
			&& ziele_zuordnen(client, liste, error))
		a = g_ptr_array_steal_index(liste, 0);
	g_ptr_array_unref(liste);

	return a;
}

gboolean sond_aufgabe_server_weitergeben(SondClient *client, gint64 id, const gchar *stand,
		SondAufgabe *folge, GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *wann = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
	SondGraphNode *node = NULL;
	SondAufgabe *alt = NULL;
	gboolean angelegt = FALSE, ok = FALSE;

	if (!sond_client_lock_node(client, id, "Weitergeben", error))
		return FALSE;
	node = sond_client_load_node(client, id, error);
	if (node) {
		alt = sond_aufgabe_aus_knoten(node);
		if (!sond_aufgabe_abschliessen(alt, stand, wann, sond_client_get_user_id(client)))
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"Die Aufgabe ist nicht mehr offen.");
		else {
			angelegt = folge && sond_aufgabe_anlegen(client, folge, error);
			ok = !folge || (angelegt
					&& kante(client, SOND_AUFGABE_KANTE_FOLGE, id, folge->id, error));
			if (ok) {
				sond_aufgabe_in_knoten(alt, node);
				ok = sond_client_save_node(client, node, error);
			}
		}
	}
	if (!ok && angelegt)
		sond_aufgabe_server_loeschen(client, folge->id, NULL);
	sond_aufgabe_free(alt);
	g_clear_object(&node);
	sond_client_unlock_node(client, id, NULL);

	return ok;
}

/* eine Wiedervorlage heute: die Akte liegt bei @kuerzel */
gboolean sond_aufgabe_server_vorlegen(SondClient *client, gint64 akte_id, const gchar *kuerzel,
		const gchar *grund, gint64 dokument_id, GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *heute = g_date_time_format(jetzt, "%Y-%m-%d");
	g_autofree gchar *beginn = g_strconcat(heute, "T00:00", NULL);
	g_autofree gchar *ende = g_strconcat(heute, "T23:59", NULL);
	g_autoptr(SondGraphNode) node = sond_graph_node_new();
	gint64 id = 0;
	gboolean ok = FALSE;

	sond_graph_node_set_label(node, "Termin");
	sond_graph_node_set_property_string(node, "typ", "Wiedervorlage");
	sond_graph_node_set_property_string(node, "beginn", beginn);
	sond_graph_node_set_property_string(node, "ende", ende);
	sond_graph_node_set_property_string(node, "grund", grund);
	sond_graph_node_set_property(node, "sb", &kuerzel, 1);
	sond_graph_node_set_property_string(node, "angelegt_von", sond_client_get_user_id(client));
	if (!sond_client_create_and_lock_node(client, node, "Vorlegen", error))
		return FALSE;
	id = sond_graph_node_get_id(node);
	ok = kante(client, "Termin", akte_id, id, error)
			&& (dokument_id <= 0
					|| kante(client, SOND_AUFGABE_KANTE_ANLASS, id, dokument_id, error));
	if (ok)
		sond_client_unlock_node(client, id, NULL);
	else
		sond_client_delete_node(client, node, NULL);

	return ok;
}

gboolean sond_aufgabe_server_ergebnis(SondClient *client, gint64 id, gint64 dokument_id,
		GError **error) {
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, id, "Ergebnis", error))
		return FALSE;
	ok = kante(client, SOND_AUFGABE_KANTE_ERGEBNIS, id, dokument_id, error);
	sond_client_unlock_node(client, id, NULL);

	return ok;
}
