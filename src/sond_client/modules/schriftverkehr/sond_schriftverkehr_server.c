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

static gboolean empfaenger_speichern(SondClient *client, gint64 dokument_id, SondEmpfaenger *e,
		GError **error) {
	SondGraphEdge *edge = sond_empfaenger_in_kante(e, dokument_id);
	gboolean ok = sond_client_save_edge(client, edge, error);

	if (ok)
		e->kante_id = sond_graph_edge_get_id(edge);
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
	ok = kante(client, SOND_DOKUMENT_KANTE_AKTE, akte_id, d->id, NULL, NULL, error);
	if (ok && d->empfaenger && d->empfaenger->len)   /* mit Weg schon vorgesehen */
		for (guint i = 0; ok && i < d->empfaenger->len; i++)
			ok = empfaenger_speichern(client, d->id, g_ptr_array_index(d->empfaenger, i),
					error);
	else if (ok && d->an_id > 0)
		ok = kante(client, SOND_DOKUMENT_KANTE_AN, d->id, d->an_id, d->an_name, d->anschrift,
				error);
	for (guint i = 0; ok && d->anlagen && i < d->anlagen->len; i++)
		ok = kante(client, SOND_DOKUMENT_KANTE_ANLAGE, d->id,
				((SondAnlage*) g_ptr_array_index(d->anlagen, i))->id, NULL, NULL, error);
	if (ok)
		sond_client_unlock_node(client, d->id, NULL);
	else {
		sond_client_delete_node(client, node, NULL);
		d->id = 0;
	}
	g_object_unref(node);

	return ok;
}

/* die ausgehenden Kanten eines Labels löschen */
static gboolean kanten_loeschen(SondClient *client, gint64 von, const gchar *label,
		GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, von, label, FALSE, error);
	gboolean ok = kanten != NULL;

	for (guint i = 0; ok && i < kanten->len; i++)
		ok = sond_client_delete_edge(client, sond_graph_edge_get_id(
				((SondClientEdgeNode*) g_ptr_array_index(kanten, i))->edge), error);
	g_clear_pointer(&kanten, g_ptr_array_unref);

	return ok;
}

gboolean sond_schriftverkehr_mail_speichern(SondClient *client, gint64 akte_id, SondDokument *d,
		GError **error) {
	static const gchar *weg[] = { "datei", "betreff", "ausgefertigt_am", "ausgefertigt_von" };
	SondGraphNode *node = NULL;
	SondDokument *alt = NULL;
	gboolean ok = FALSE;

	if (d->id <= 0)
		return sond_schriftverkehr_eintragen(client, akte_id, d, error);
	if (!sond_client_lock_node(client, d->id, "E-Mail", error))
		return FALSE;
	node = sond_client_load_node(client, d->id, error);
	if (!node)
		goto ende;
	alt = sond_dokument_aus_knoten(node);
	if (g_strcmp0(alt->stand, SOND_DOKUMENT_ENTWURF) != 0) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Die E-Mail ist kein Entwurf mehr.");
		goto ende;
	}
	ok = kanten_loeschen(client, d->id, SOND_DOKUMENT_KANTE_AN, error)
			&& kanten_loeschen(client, d->id, SOND_DOKUMENT_KANTE_ANLAGE, error);
	for (guint i = 0; ok && d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		e->kante_id = 0;
		ok = empfaenger_speichern(client, d->id, e, error);
	}
	for (guint i = 0; ok && d->anlagen && i < d->anlagen->len; i++)
		ok = kante(client, SOND_DOKUMENT_KANTE_ANLAGE, d->id,
				((SondAnlage*) g_ptr_array_index(d->anlagen, i))->id, NULL, NULL, error);
	if (ok) {
		for (guint i = 0; i < G_N_ELEMENTS(weg); i++)
			sond_graph_node_remove_property(node, weg[i]);
		sond_dokument_in_knoten(d, node);
		ok = sond_client_save_node(client, node, error);
	}

ende:
	sond_dokument_free(alt);
	g_clear_object(&node);
	sond_client_unlock_node(client, d->id, NULL);

	return ok;
}

static gint neueste_zuerst(gconstpointer a, gconstpointer b) {
	const SondDokument *x = *(SondDokument* const*) a;
	const SondDokument *y = *(SondDokument* const*) b;
	gint cmp = g_strcmp0(y->datum, x->datum);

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

/* Anlagen von den Kanten "Anlage" */
static gboolean anlagen_laden(SondClient *client, GPtrArray *liste, GError **error) {
	GHashTable *nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);

		g_clear_pointer(&d->anlagen, g_ptr_array_unref);
		g_hash_table_insert(nach_id, &d->id, d);
		g_array_append_val(ids, d->id);
	}
	for (guint i = 0; ok && i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), SOND_DOKUMENT_KANTE_ANLAGE, FALSE, error);

		if (!kanten) {
			ok = FALSE;
			break;
		}
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 von = sond_graph_edge_get_source_id(en->edge);
			SondDokument *d = g_hash_table_lookup(nach_id, &von);
			SondDokument *anlage = NULL;
			const gchar *datei = NULL;

			if (!d)
				continue;
			anlage = sond_dokument_aus_knoten(en->node);
			datei = sond_dokument_pdf(anlage);
			if (!datei && anlage->dateien)
				datei = anlage->dateien[0];
			sond_dokument_anlage_anhaengen(d, sond_graph_node_get_id(en->node), datei);
			sond_dokument_free(anlage);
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
	if (liste->len && (!empfaenger_laden(client, liste, error)
			|| !anlagen_laden(client, liste, error)))
		g_clear_pointer(&liste, g_ptr_array_unref);
	if (liste)
		g_ptr_array_sort(liste, neueste_zuerst);

	return liste;
}

/* die Aufgaben und Termine einsammeln, die mit "Anlass" auf die Dokumente zeigen */
static gboolean punkte_laden(SondClient *client, GArray *ids,
		GHashTable *nach_id, GError **error) {
	for (guint i = 0; i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), SOND_AUFGABE_KANTE_ANLASS, TRUE, error);

		if (!kanten)
			return FALSE;
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);
			gint64 dokument = sond_graph_edge_get_target_id(en->edge);
			GPtrArray *punkte = g_hash_table_lookup(nach_id, &dokument);
			SondVerfuegung *v = NULL;

			if (!punkte) {
				gint64 *key = g_new(gint64, 1);

				*key = dokument;
				punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
				g_hash_table_insert(nach_id, key, punkte);
			}
			if (g_strcmp0(sond_graph_node_get_label(en->node), SOND_AUFGABE_LABEL) == 0) {
				SondAufgabe *a = sond_aufgabe_aus_knoten(en->node);

				v = sond_verfuegung_aus_aufgabe(a);
				sond_aufgabe_free(a);
			} else
				v = sond_verfuegung_aus_termin(en->node);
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
	if (!punkte_laden(client, ids, nach_id, error))
		g_clear_pointer(&nach_id, g_hash_table_destroy);
	g_array_unref(ids);

	return nach_id;
}

gboolean sond_schriftverkehr_zugestellt(SondClient *client, SondDokument *d,
		const gchar *datum, GError **error) {
	SondGraphNode *dokument = NULL;
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, d->id, "Zustellung", error))
		return FALSE;
	dokument = sond_client_load_node(client, d->id, error);
	if (dokument) {
		sond_graph_node_set_property_string(dokument, "zugestellt_am", datum);
		ok = sond_client_save_node(client, dokument, error);
	}
	if (ok) {
		g_free(d->zugestellt_am);
		d->zugestellt_am = g_strdup(datum);
	}
	g_clear_object(&dokument);
	sond_client_unlock_node(client, d->id, NULL);

	return ok;
}

gboolean sond_schriftverkehr_verfuegen(SondClient *client, SondDokument *d,
		GPtrArray *aufgaben, GError **error) {
	SondGraphNode *dokument = NULL;
	g_autofree gchar *neu = NULL;
	g_autofree gchar *jetzt = sond_zeitpunkt_jetzt();
	gboolean ok = FALSE;
	guint neue = 0;         /* angelegte Aufgaben */

	if (!sond_client_lock_node(client, d->id, "Verfügen", error))
		return FALSE;
	/* frisch laden: ein anderer kann schon verfügt haben */
	dokument = sond_client_load_node(client, d->id, error);
	if (!dokument)
		goto ende;
	neu = sond_graph_node_get_property_string(dokument, "neu");
	if (g_strcmp0(neu, SOND_DOKUMENT_NEU) != 0) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Der Eingang ist schon verfügt.");
		goto ende;
	}
	for (; neue < aufgaben->len; neue++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, neue);

		a->dokument_id = d->id;
		if (!sond_aufgabe_anlegen(client, a, error))
			goto ende;
	}
	sond_graph_node_remove_property(dokument, "neu");
	if (d->zugestellt_am)
		sond_graph_node_set_property_string(dokument, "zugestellt_am", d->zugestellt_am);
	sond_graph_node_set_property_string(dokument, "verfuegt_am", jetzt);
	sond_graph_node_set_property_string(dokument, "verfuegt_von", sond_client_get_user_id(client));
	ok = sond_client_save_node(client, dokument, error);

ende:
	for (guint i = 0; !ok && i < neue; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		sond_aufgabe_server_loeschen(client, a->id, NULL);
		a->id = 0;
	}
	if (ok) {
		g_clear_pointer(&d->neu, g_free);
		g_free(d->verfuegt_am);
		d->verfuegt_am = g_strdup(jetzt);
		g_free(d->verfuegt_von);
		d->verfuegt_von = g_strdup(sond_client_get_user_id(client));
	}
	g_clear_object(&dokument);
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

/* was der Eingang in der alten Akte ausgelöst hat: offene Aufgaben werden aufgehoben, offene
 * Fristen und Wiedervorlagen ziehen mit */
static void anlass_umziehen(SondClient *client, gint64 dokument_id, gint64 alte_akte,
		gint64 neue_akte) {
	GPtrArray *kanten = sond_client_load_edges(client, dokument_id, SOND_AUFGABE_KANTE_ANLASS,
			TRUE, NULL);

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		gint64 id = sond_graph_node_get_id(en->node);

		if (g_strcmp0(sond_graph_node_get_label(en->node), SOND_AUFGABE_LABEL) == 0)
			/* schon abgeschlossene lehnen das ab */
			sond_aufgabe_server_weitergeben(client, id, SOND_AUFGABE_AUFGEHOBEN, NULL, NULL);
		else {
			g_autofree gchar *am = sond_graph_node_get_property_string(en->node, "erledigt_am");
			GPtrArray *alt = NULL;

			if (am || !sond_client_lock_node(client, id, "Verschieben", NULL))
				continue;
			alt = sond_client_load_edges(client, id, "Termin", TRUE, NULL);
			if (alt && kante(client, "Termin", neue_akte, id, NULL, NULL, NULL))
				for (guint k = 0; k < alt->len; k++) {
					SondClientEdgeNode *a = g_ptr_array_index(alt, k);

					if (sond_graph_node_get_id(a->node) == alte_akte)
						sond_client_delete_edge(client, sond_graph_edge_get_id(a->edge), NULL);
				}
			if (alt)
				g_ptr_array_unref(alt);
			sond_client_unlock_node(client, id, NULL);
		}
	}
	if (kanten)
		g_ptr_array_unref(kanten);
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
		g_free(d->neu);
		d->neu = g_strdup(SOND_DOKUMENT_NEU);
		g_clear_pointer(&d->verfuegt_am, g_free);
		g_clear_pointer(&d->verfuegt_von, g_free);
		gchar *verlauf = d->verschoben ?
				g_strconcat(d->verschoben, "\n", vermerk, NULL) : g_strdup(vermerk);

		g_free(d->verschoben);
		d->verschoben = verlauf;
		sond_graph_node_remove_property(node, "neu");
		sond_graph_node_remove_property(node, "verfuegt_am");
		sond_graph_node_remove_property(node, "verfuegt_von");
		sond_dokument_in_knoten(d, node);
		ok = sond_client_save_node(client, node, error);
		if (!ok)    /* zurück, die Dateien bleiben in der alten Akte */
			akte_umhaengen(client, dokument_id, neue_akte, alte_akte, NULL);
	}
	/* der Eintrag ist umgezogen; misslingt hier etwas, schadet das weniger als ein halber
	 * Umzug */
	if (ok)
		anlass_umziehen(client, dokument_id, alte_akte, neue_akte);
	sond_dokument_free(d);
	g_clear_object(&node);
	sond_client_unlock_node(client, dokument_id, NULL);

	return ok;
}

gboolean sond_schriftverkehr_ausgefuehrt(SondClient *client, SondVerfuegung *v, GError **error) {
	SondAufgabe *a = sond_aufgabe_server_laden(client, v->id, error);
	/* der Versand kann ihn schon erledigt haben */
	gboolean ok = a && (!sond_aufgabe_offen(a)
			|| sond_aufgabe_server_erledigen(client, a, error));

	if (ok) {
		g_free(v->stand);
		v->stand = g_strdup(SOND_VERFUEGUNG_AUSGEFUEHRT);
	}
	sond_aufgabe_free(a);

	return ok;
}

/* offene Durchschriften, deren Ergebnis das Schreiben @dokument_id ist, sind ausgeführt */
gboolean sond_schriftverkehr_durchschrift_erledigen(SondClient *client, gint64 dokument_id,
		GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, dokument_id, SOND_AUFGABE_KANTE_ERGEBNIS,
			TRUE, error);
	gboolean ok = TRUE;

	if (!kanten)
		return FALSE;
	for (guint i = 0; ok && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondAufgabe *a = sond_aufgabe_server_laden(client,
				sond_graph_edge_get_source_id(en->edge), error);

		ok = a != NULL;
		if (a && g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) == 0 && sond_aufgabe_offen(a))
			ok = sond_aufgabe_server_ausfuehren(client, a, error);
		sond_aufgabe_free(a);
	}
	g_ptr_array_unref(kanten);

	return ok;
}

void sond_korb_eintrag_free(SondKorbEintrag *e) {
	if (!e)
		return;
	sond_dokument_free(e->dokument);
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
	gint cmp = g_strcmp0(x->dokument->datum, y->dokument->datum);

	return cmp ? cmp : (x->dokument->id > y->dokument->id) - (x->dokument->id < y->dokument->id);
}

GPtrArray* sond_schriftverkehr_zu_verfuegen(SondClient *client, GError **error) {
	GPtrArray *knoten = suchen(client, SOND_DOKUMENT_LABEL, "neu", SOND_DOKUMENT_NEU,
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
	if (!empfaenger_laden(client, liste, error) || !anlagen_laden(client, liste, error))
		g_clear_pointer(&d, sond_dokument_free);
	g_ptr_array_unref(liste);

	return d;
}

/* Stand, Dateien und Ausfertigung von @neu in den Knoten und nach @d */
static gboolean stand_speichern(SondClient *client, SondGraphNode *node, SondDokument *d,
		SondDokument *neu, GError **error) {
	static const gchar *weg[] = { "datei", "ausgefertigt_am", "ausgefertigt_von" };

	for (guint i = 0; i < G_N_ELEMENTS(weg); i++)
		sond_graph_node_remove_property(node, weg[i]);
	sond_dokument_in_knoten(neu, node);
	if (!sond_client_save_node(client, node, error))
		return FALSE;
	g_free(d->stand);
	d->stand = g_strdup(neu->stand);
	g_free(d->datum);
	d->datum = g_strdup(neu->datum);
	g_free(d->ausgefertigt_am);
	d->ausgefertigt_am = g_strdup(neu->ausgefertigt_am);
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

/* Empfänger (frisch) mit den Wegen @wege speichern und nach @d übernehmen */
static gboolean wege_speichern(SondClient *client, SondDokument *d, guint wege, GError **error) {
	SondDokument *mit = sond_schriftverkehr_laden_dokument(client, d->id, error);
	g_autoptr(GPtrArray) geplant = NULL;
	gboolean ok = mit != NULL;

	if (!mit)
		return FALSE;
	geplant = sond_empfaenger_planen(mit, wege);
	for (guint i = 0; ok && i < geplant->len; i++)
		ok = empfaenger_speichern(client, d->id, g_ptr_array_index(geplant, i), error);
	if (ok) {
		if (d->empfaenger)
			g_ptr_array_unref(d->empfaenger);
		d->empfaenger = g_steal_pointer(&mit->empfaenger);
	}
	sond_dokument_free(mit);

	return ok;
}

gboolean sond_schriftverkehr_ausfertigen(SondClient *client, SondDokument *d, const gchar *pdf,
		const gchar *eml, const gchar *datum, guint wege, GError **error) {
	SondGraphNode *node = gesperrt_laden(client, d->id, "Ausfertigen", error);
	SondDokument *neu = NULL;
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
		gchar **dateien = g_new0(gchar*, 4);

		dateien[0] = g_strdup(pdf);
		dateien[1] = g_strdup(entwurf);
		dateien[2] = g_strdup(eml);
		g_strfreev(neu->dateien);
		neu->dateien = dateien;
		g_free(neu->stand);
		neu->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
		g_free(neu->datum);
		/* Briefdatum mit der Uhrzeit von jetzt */
		g_autofree gchar *jetzt = sond_zeitpunkt_jetzt();

		neu->datum = sond_zeitpunkt(datum, jetzt + 11);
		g_free(neu->ausgefertigt_am);
		neu->ausgefertigt_am = g_strdup(jetzt);
		g_free(neu->ausgefertigt_von);
		neu->ausgefertigt_von = g_strdup(sond_client_get_user_id(client));
		/* erst die Wege: scheitert das, bleibt es ein Entwurf */
		ok = wege_speichern(client, d, wege, error)
				&& stand_speichern(client, node, d, neu, error);
	}
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

gboolean sond_schriftverkehr_wege(SondClient *client, SondDokument *d, guint wege,
		const gchar *eml, GError **error) {
	SondGraphNode *node = gesperrt_laden(client, d->id, "Versandweg", error);
	SondDokument *neu = NULL;
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	neu = sond_dokument_aus_knoten(node);
	if (g_strcmp0(neu->stand, SOND_DOKUMENT_AUSGEFERTIGT) != 0
			&& g_strcmp0(neu->stand, SOND_DOKUMENT_VERSANDT) != 0)
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Schreiben ist nicht ausgefertigt.");
	else {
		if (eml)
			sond_dokument_datei_anhaengen(neu, eml);
		g_free(neu->stand);
		neu->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
		ok = wege_speichern(client, d, wege, error)
				&& stand_speichern(client, node, d, neu, error);
	}
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

/* je Adressat bleibt eine Kante ohne Weg */
static gboolean wege_entfernen(SondClient *client, gint64 dokument_id, GPtrArray *empfaenger,
		GError **error) {
	for (guint i = 0; empfaenger && i < empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(empfaenger, i);
		gboolean doppelt = FALSE;

		for (guint k = 0; !doppelt && k < i; k++)
			doppelt = ((SondEmpfaenger*) g_ptr_array_index(empfaenger, k))->an_id == e->an_id;
		if (doppelt) {
			if (!sond_client_delete_edge(client, e->kante_id, error))
				return FALSE;
		} else if (e->weg) {
			g_clear_pointer(&e->weg, g_free);
			if (!empfaenger_speichern(client, dokument_id, e, error))
				return FALSE;
		}
	}

	return TRUE;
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
	g_clear_pointer(&neu->ausgefertigt_von, g_free);
	ok = wege_entfernen(client, d->id, mit->empfaenger, error)
			&& stand_speichern(client, node, d, neu, error);

ende:
	sond_dokument_free(mit);
	sond_dokument_free(neu);
	freigeben(client, node);

	return ok;
}

gboolean sond_schriftverkehr_loeschen(SondClient *client, gint64 dokument_id, GError **error) {
	SondGraphNode *node = gesperrt_laden(client, dokument_id, "Verwerfen", error);

	if (!node)
		return FALSE;
	if (!sond_client_delete_node(client, node, error)) {
		freigeben(client, node);

		return FALSE;
	}
	g_object_unref(node);

	return TRUE;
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
	if (ok && g_strcmp0(neu->stand, SOND_DOKUMENT_VERSANDT) == 0
			&& !sond_schriftverkehr_durchschrift_erledigen(client, d->id, error)) {
		g_prefix_error(error, "Versand vermerkt, aber der Auftrag ist noch offen: ");
		ok = FALSE;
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
	ok = empfaenger_laden(client, dokumente, error) && anlagen_laden(client, dokumente, error)
			&& akten_zuordnen(client, liste, error);
	g_ptr_array_unref(dokumente);

	return ok;
}

static gint ausfertigung_aelteste_zuerst(gconstpointer a, gconstpointer b) {
	const SondDokument *x = (*(SondKorbEintrag* const*) a)->dokument;
	const SondDokument *y = (*(SondKorbEintrag* const*) b)->dokument;
	gint cmp = g_strcmp0(x->ausgefertigt_am, y->ausgefertigt_am);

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
	gint cmp = g_strcmp0(y->empfaenger->datum, x->empfaenger->datum);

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

			g_autofree gchar *am = sond_zeitpunkt_tag(an->datum);

			if (!am || g_strcmp0(am, von) < 0 || g_strcmp0(am, bis) > 0)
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

gboolean sond_schriftverkehr_anlass(SondClient *client, gint64 dokument_id, gint64 termin_id,
		GError **error) {
	gboolean ok = FALSE;

	if (!sond_client_lock_node(client, dokument_id, "Anlass", error))
		return FALSE;
	ok = kante(client, SOND_AUFGABE_KANTE_ANLASS, termin_id, dokument_id, NULL, NULL, error);
	sond_client_unlock_node(client, dokument_id, NULL);

	return ok;
}

gboolean sond_schriftverkehr_anlass_setzen(SondClient *client, gint64 termin_id,
		gint64 dokument_id, GError **error) {
	GPtrArray *kanten = sond_client_load_edges(client, termin_id, SOND_AUFGABE_KANTE_ANLASS,
			FALSE, error);
	gboolean ok = TRUE;

	if (!kanten)
		return FALSE;
	for (guint i = 0; ok && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		ok = sond_client_delete_edge(client, sond_graph_edge_get_id(en->edge), error);
	}
	g_ptr_array_unref(kanten);
	if (ok && dokument_id > 0)
		ok = kante(client, SOND_AUFGABE_KANTE_ANLASS, termin_id, dokument_id, NULL, NULL,
				error);

	return ok;
}
