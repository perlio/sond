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
#include "../kalender/sond_kalender_hilfen.h"
#include "../rvg/sond_rvg.h"
#include "../rvg/sond_rvg_konto.h"
#include "../rvg/sond_rvg_konto_server.h"
#include "../rvg/sond_vormerkung.h"
#include "../rvg/sond_vormerkung_server.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"
#include "sond_konto_server.h"

#define ZAEHLER "Buchungszaehler"

/* alle Knoten @label; mit @key nur die, deren Wert passt (@op) */
static GPtrArray* suchen_wo(SondClient *client, const gchar *label, const gchar *key,
		const gchar *wert, SondFilterOp op, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;

	criteria->label = g_strdup(label);
	criteria->limit = 0;
	if (key)
		sond_graph_node_search_criteria_add_property_filter_op(criteria, key, wert, op);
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

static GPtrArray* suchen(SondClient *client, const gchar *label, GError **error) {
	return suchen_wo(client, label, NULL, NULL, SOND_FILTER_OP_EQ, error);
}

static gboolean stornos_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error);

/* die gültigen aus @knoten (Buchung) anhand der Auszüge @auszuege; die übrigen kommen, wenn
 * gewünscht, nach @ruempfe */
static GPtrArray* gueltige(GPtrArray *knoten, GPtrArray *auszuege, GPtrArray *ruempfe) {
	g_autoptr(GHashTable) kennungen = g_hash_table_new(g_str_hash, g_str_equal);
	GPtrArray *buchungen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);

	for (guint i = 0; i < auszuege->len; i++) {
		const SondAuszug *a = g_ptr_array_index(auszuege, i);

		if (a->kennung)
			g_hash_table_add(kennungen, a->kennung);
	}
	for (guint i = 0; i < knoten->len; i++) {
		SondBuchung *b = sond_buchung_aus_knoten(g_ptr_array_index(knoten, i));

		if (b->auszug && g_hash_table_contains(kennungen, b->auszug))
			g_ptr_array_add(buchungen, b);
		else if (ruempfe)
			g_ptr_array_add(ruempfe, b);
		else
			sond_buchung_free(b);
	}

	return buchungen;
}

static GPtrArray* auszuege_aus(GPtrArray *knoten) {
	GPtrArray *auszuege = g_ptr_array_new_with_free_func((GDestroyNotify) sond_auszug_free);

	for (guint i = 0; i < knoten->len; i++)
		g_ptr_array_add(auszuege, sond_auszug_aus_knoten(g_ptr_array_index(knoten, i)));

	return auszuege;
}

static gboolean laden(SondClient *client, const gchar *ab, gboolean stornos,
		GPtrArray **buchungen, GPtrArray **auszuege, GPtrArray *ruempfe, GError **error) {
	/* ein Auszug ist nie ein Jahr älter als seine Zeilen */
	g_autofree gchar *auszug_ab = ab ? g_strdup_printf("%u-01-01",
			(guint) g_ascii_strtoull(ab, NULL, 10) - 1) : NULL;
	g_autoptr(GPtrArray) a = suchen_wo(client, SOND_AUSZUG_LABEL, ab ? "datum" : NULL,
			auszug_ab, SOND_FILTER_OP_GE, error);
	g_autoptr(GPtrArray) b = a ? suchen_wo(client, SOND_BUCHUNG_LABEL, ab ? "datum" : NULL,
			ab, SOND_FILTER_OP_GE, error) : NULL;

	if (!b)
		return FALSE;
	*auszuege = auszuege_aus(a);
	*buchungen = gueltige(b, *auszuege, ruempfe);
	if (stornos && !stornos_zuordnen(client, *buchungen, error)) {
		g_clear_pointer(buchungen, g_ptr_array_unref);
		g_clear_pointer(auszuege, g_ptr_array_unref);

		return FALSE;
	}

	return TRUE;
}

gboolean sond_buchung_laden(SondClient *client, const gchar *ab, gboolean stornos,
		GPtrArray **buchungen, GPtrArray **auszuege, GError **error) {
	return laden(client, ab, stornos, buchungen, auszuege, NULL, error);
}

gboolean sond_buchung_konto_bebucht(SondClient *client, const gchar *nummer, gboolean *bebucht,
		GError **error) {
	const gchar *keys[] = { "konto", "gegenkonto" };

	*bebucht = FALSE;
	for (guint i = 0; i < G_N_ELEMENTS(keys) && !*bebucht; i++) {
		g_autoptr(GPtrArray) knoten = suchen_wo(client, SOND_BUCHUNG_LABEL, keys[i], nummer,
				SOND_FILTER_OP_EQ, error);

		if (!knoten)
			return FALSE;
		*bebucht = knoten->len > 0;
	}

	return TRUE;
}

GPtrArray* sond_abschluss_liste(SondClient *client, GPtrArray *konten, GError **error) {
	g_autoptr(GPtrArray) knoten = suchen(client, SOND_ABSCHLUSS_LABEL, error);
	GPtrArray *liste = NULL;

	if (!knoten)
		return NULL;
	liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_abschluss_free);
	for (guint i = 0; i < knoten->len; i++)
		g_ptr_array_add(liste,
				sond_abschluss_aus_knoten(g_ptr_array_index(knoten, i), konten));

	return liste;
}

/* die Abschlüsse und die Buchungen seit dem letzten vor @jahr (0 = überhaupt); mit @frueh
 * zusätzlich ab diesem Datum */
static gboolean stand_laden(SondClient *client, GPtrArray *konten, guint jahr, const gchar *frueh,
		GPtrArray **abschluesse, GPtrArray **buchungen, GPtrArray **auszuege, GPtrArray *ruempfe,
		GError **error) {
	g_autofree gchar *ab = NULL;

	*abschluesse = sond_abschluss_liste(client, konten, error);
	if (!*abschluesse)
		return FALSE;
	ab = sond_abschluss_ab(sond_abschluss_vor(*abschluesse, jahr));
	if (ab && frueh && strcmp(frueh, ab) < 0) {
		g_free(ab);
		ab = g_strdup(frueh);
	}

	return laden(client, ab, TRUE, buchungen, auszuege, ruempfe, error);
}

static SondBuchung* mit_id(GPtrArray *buchungen, gint64 id) {
	for (guint i = 0; i < buchungen->len; i++) {
		SondBuchung *b = g_ptr_array_index(buchungen, i);

		if (b->id == id)
			return b;
	}

	return NULL;
}

/* die Kanten @label aller @buchungen, eingehend oder ausgehend, in Paketen (die IDs stehen in
 * der Adresszeile); NULL bei Fehler */
static GPtrArray* kanten_richtung(SondClient *client, GPtrArray *buchungen, const gchar *label,
		gboolean eingehend, GError **error) {
	GPtrArray *alle = NULL;

	for (guint ab = 0; ab < buchungen->len; ab += 200) {
		gint64 ids[200];
		guint n = MIN(200, buchungen->len - ab);
		GError *local = NULL;
		GPtrArray *kanten = NULL;

		for (guint i = 0; i < n; i++)
			ids[i] = ((SondBuchung*) g_ptr_array_index(buchungen, ab + i))->id;
		kanten = sond_client_load_edges_multi(client, ids, n, label, eingehend, &local);
		if (!kanten) {
			g_propagate_error(error, local);
			g_clear_pointer(&alle, g_ptr_array_unref);

			return NULL;
		}
		if (!alle)
			alle = kanten;
		else {
			g_ptr_array_extend_and_steal(alle, kanten);
		}
	}

	return alle;
}

static GPtrArray* kanten_zu(SondClient *client, GPtrArray *buchungen, const gchar *label,
		GError **error) {
	return kanten_richtung(client, buchungen, label, TRUE, error);
}

/* storniert (eingehend) und Gegenbuchung (ausgehend): beide Richtungen, weil das Storno in einem
 * späteren Jahr liegen kann als das Original und dann nur eines von beiden geladen ist */
static gboolean stornos_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error) {
	g_autoptr(GPtrArray) ein = NULL;
	g_autoptr(GPtrArray) aus = NULL;

	if (!buchungen->len)
		return TRUE;
	ein = kanten_zu(client, buchungen, SOND_BUCHUNG_STORNIERT, error);
	aus = ein ? kanten_richtung(client, buchungen, SOND_BUCHUNG_STORNIERT, FALSE, error) : NULL;
	if (!aus)
		return FALSE;
	for (guint i = 0; i < ein->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(ein, i);
		SondBuchung *alt = mit_id(buchungen, sond_graph_edge_get_target_id(en->edge));

		if (alt)
			alt->storniert = TRUE;
	}
	for (guint i = 0; i < aus->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(aus, i);
		SondBuchung *gegen = mit_id(buchungen, sond_graph_edge_get_source_id(en->edge));

		if (gegen)
			gegen->storno_zu = sond_graph_edge_get_target_id(en->edge);
	}

	return TRUE;
}

gboolean sond_buchung_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error) {
	g_autoptr(GPtrArray) akten = NULL;
	g_autoptr(GPtrArray) bezahlt = NULL;

	if (!buchungen->len)
		return TRUE;
	akten = kanten_zu(client, buchungen, SOND_BUCHUNG_KANTE, error);
	bezahlt = akten ? kanten_zu(client, buchungen, SOND_BUCHUNG_BEZAHLT, error) : NULL;
	if (!bezahlt)
		return FALSE;
	for (guint i = 0; i < akten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(akten, i);
		SondBuchung *b = mit_id(buchungen, sond_graph_edge_get_target_id(en->edge));

		if (b) {
			b->akte_id = sond_graph_edge_get_source_id(en->edge);
			g_free(b->akte);
			b->akte = kal_akte_regnr(en->node);
		}
	}
	for (guint i = 0; i < bezahlt->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(bezahlt, i);
		SondBuchung *b = mit_id(buchungen, sond_graph_edge_get_target_id(en->edge));
		SondRechnung *r = NULL;

		if (!b)
			continue;
		r = sond_rechnung_aus_knoten(en->node);
		b->rechnung_id = r->id;
		g_free(b->rechnung);
		b->rechnung = g_strdup(r->nummer);
		sond_rechnung_free(r);
	}

	return TRUE;
}

GPtrArray* sond_buchung_der_akte(SondClient *client, gint64 akte_id, GError **error) {
	GError *local = NULL;
	g_autoptr(GPtrArray) kanten = sond_client_load_edges(client, akte_id, SOND_BUCHUNG_KANTE,
			FALSE, &local);
	g_autoptr(GPtrArray) knoten = g_ptr_array_new();
	g_autoptr(GPtrArray) a = NULL;
	g_autoptr(GPtrArray) auszuege = NULL;
	GPtrArray *buchungen = NULL;

	if (!kanten) {
		g_propagate_error(error, local);

		return NULL;
	}
	/* die Buchungen hängen an den Kanten; geladen werden nur die dieser Akte */
	for (guint i = 0; i < kanten->len; i++)
		g_ptr_array_add(knoten, ((SondClientEdgeNode*) g_ptr_array_index(kanten, i))->node);
	if (knoten->len) {
		a = suchen(client, SOND_AUSZUG_LABEL, error);
		if (!a)
			return NULL;
		auszuege = auszuege_aus(a);
		buchungen = gueltige(knoten, auszuege, NULL);
	} else
		buchungen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	if (!stornos_zuordnen(client, buchungen, error)
			|| !sond_buchung_zuordnen(client, buchungen, error)) {
		g_ptr_array_unref(buchungen);

		return NULL;
	}

	return buchungen;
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

/* der Zählerknoten, angelegt falls nötig; er sperrt auch das Abschließen. 0 mit @error */
static gint64 zaehler_id(SondClient *client, GError **error) {
	g_autoptr(GPtrArray) knoten = suchen(client, ZAEHLER, error);
	gint64 id = 0;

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
	}

	return id;
}

/* @anzahl Buchungsnummern reservieren; Returns: die erste, 0 mit @error */
static guint nummern(SondClient *client, guint anzahl, GError **error) {
	SondGraphNode *node = NULL;
	g_autofree gchar *letzte = NULL, *neu = NULL;
	gint64 id = zaehler_id(client, error);
	guint erste = 0;

	if (!id || !sperren(client, id, "Buchungsnummer", error))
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

/* nach einem Abbruch die Nummern freigeben, sofern seither niemand gebucht hat */
static void nummern_zurueck(SondClient *client, guint erste, guint anzahl) {
	g_autoptr(GPtrArray) knoten = suchen(client, ZAEHLER, NULL);
	g_autofree gchar *letzte = NULL, *vorher = NULL;
	SondGraphNode *node = NULL;
	gint64 id = 0;

	for (guint i = 0; knoten && i < knoten->len; i++) {
		gint64 k = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		if (!id || k < id)
			id = k;
	}
	if (!id || !sperren(client, id, "Buchungsnummer", NULL))
		return;
	node = sond_client_load_node(client, id, NULL);
	if (node) {
		letzte = sond_graph_node_get_property_string(node, "letzte");
		if (letzte && g_ascii_strtoull(letzte, NULL, 10) == erste + anzahl - 1) {
			vorher = g_strdup_printf("%u", erste - 1);
			sond_graph_node_set_property_string(node, "letzte", vorher);
			sond_client_save_node(client, node, NULL);
		}
		g_object_unref(node);
	}
	sond_client_unlock_node(client, id, NULL);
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

/* anlegen samt Kanten; die ID kommt in @angelegt. Für eine Kante muss eines ihrer Enden gesperrt
 * sein, darum erst danach freigeben. @akte_id, @rechnung_id und @storno_zu: 0 = keine Kante */
static gboolean anlegen(SondClient *client, SondGraphNode *node, gint64 akte_id,
		gint64 rechnung_id, gint64 storno_zu, GArray *angelegt, GError **error) {
	gint64 id = 0;
	gboolean ok = TRUE;

	if (!sond_client_create_and_lock_node(client, node, "Buchen", error))
		return FALSE;
	id = sond_graph_node_get_id(node);
	g_array_append_val(angelegt, id);
	if (akte_id > 0)
		ok = kante(client, akte_id, id, SOND_BUCHUNG_KANTE, error);
	if (ok && rechnung_id > 0)
		ok = kante(client, rechnung_id, id, SOND_BUCHUNG_BEZAHLT, error);
	if (ok && storno_zu > 0)
		ok = kante(client, id, storno_zu, SOND_BUCHUNG_STORNIERT, error);
	sond_client_unlock_node(client, id, NULL);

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

/* Rümpfe eines abgebrochenen Speicherns auf @konto löschen. Nur unter der Sperre des Kontos
 * rufen: sonst könnte es eine Buchung sein, die gerade gespeichert wird. */
static void ruempfe_loeschen(SondClient *client, const gchar *konto, GPtrArray *ruempfe) {
	g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));

	for (guint i = 0; i < ruempfe->len; i++) {
		const SondBuchung *b = g_ptr_array_index(ruempfe, i);

		if (g_strcmp0(b->konto, konto) != 0 || !b->auszug)
			continue;
		/* der Auszug kann beim Laden nach Datum gefehlt haben; ohne Antwort bleibt alles */
		g_autoptr(GPtrArray) a = suchen_wo(client, SOND_AUSZUG_LABEL, "kennung", b->auszug,
				SOND_FILTER_OP_EQ, NULL);

		if (a && !a->len)
			g_array_append_val(ids, b->id);
	}
	zuruecknehmen(client, ids);
}

/* am Server ist der Stand noch der, auf dem die Eingabe beruht */
static gboolean stand_pruefen(SondClient *client, const SondKonto *konto, const SondAuszug *auszug,
		GPtrArray *zeilen, GPtrArray *konten, GError **error) {
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) auszuege = NULL;
	g_autoptr(GPtrArray) abschluesse = NULL;
	g_autoptr(GPtrArray) ruempfe = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_buchung_free);
	const SondKonto *jetzt = NULL;

	if (!konten || !stand_laden(client, konten, 0, NULL, &abschluesse, &buchungen, &auszuege,
			ruempfe, error))
		return FALSE;
	ruempfe_loeschen(client, konto->nummer, ruempfe);
	if (!sond_abschluss_pruefen(zeilen, sond_abschluss_bis(abschluesse), error))
		return FALSE;
	for (guint i = 0; i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);

		if (k->id == konto->id)
			jetzt = k;
	}
	if (jetzt && jetzt->finanz
			&& sond_buchung_saldo(jetzt, sond_abschluss_vor(abschluesse, 0), 0, buchungen)
					!= auszug->anfang) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Auf das Konto wurde inzwischen gebucht; der Anfangssaldo stimmt nicht mehr.");

		return FALSE;
	}
	return sond_buchung_pruefen(jetzt, auszug, zeilen, konten, error);
}

/* die Buchung samt ihren Kanten */
static gboolean schreiben(SondClient *client, SondBuchung *b, const SondKonto *konto,
		const SondAuszug *auszug, const gchar *am, GArray *angelegt, GError **error) {
	SondGraphNode *node = sond_graph_node_new();
	gboolean ok = FALSE;

	g_free(b->konto);
	b->konto = g_strdup(konto->nummer);
	g_free(b->auszug);
	b->auszug = g_strdup(auszug->kennung);
	g_free(b->erfasst_am);
	b->erfasst_am = g_strdup(am);
	g_free(b->erfasst_von);
	b->erfasst_von = g_strdup(sond_client_get_user_id(client));
	sond_buchung_in_knoten(b, node);
	ok = anlegen(client, node, b->akte_id, b->rechnung_id, b->storno_zu, angelegt, error);
	g_object_unref(node);

	return ok;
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

		ok = schreiben(client, b, konto, auszug, am, angelegt, error);
	}
	if (ok) {    /* erst jetzt gelten die Buchungen */
		SondGraphNode *node = sond_graph_node_new();

		sond_auszug_in_knoten(auszug, node);
		ok = anlegen(client, node, 0, 0, 0, angelegt, error);
		g_object_unref(node);
	}
	if (!ok) {
		zuruecknehmen(client, angelegt);
		if (erste)
			nummern_zurueck(client, erste, anzahl);
	}
	sond_client_unlock_node(client, konto->id, NULL);

	return ok ? erste : 0;
}

/* eine der stornierten Buchungen, die als Auslage in Rechnung gestellt ist */
typedef struct {
	SondVormerkung *v;
	gint64 akte_id;
} Posten;

static void posten_free(gpointer data) {
	Posten *p = data;

	sond_vormerkung_free(p->v);
	g_free(p);
}

/* die abgerechneten Auslagen unter @originale nach @posten (nullable), die Nummern der
 * Rechnungen nach @rechnungen */
static gboolean posten_suchen(SondClient *client, GPtrArray *originale, GPtrArray *posten,
		GString *rechnungen, GError **error) {
	g_autoptr(GHashTable) akten = g_hash_table_new(g_int64_hash, g_int64_equal);

	for (guint i = 0; i < originale->len; i++) {
		SondBuchung *o = g_ptr_array_index(originale, i);
		g_autoptr(GPtrArray) liste = NULL;

		if (!o->akte_id || !g_hash_table_add(akten, &o->akte_id))
			continue;
		liste = sond_vormerkung_liste(client, o->akte_id, error);
		if (!liste)
			return FALSE;
		for (guint k = 0; k < liste->len; k++) {
			const SondVormerkung *v = g_ptr_array_index(liste, k);
			gboolean ihr = FALSE;

			for (guint n = 0; n < originale->len; n++)
				ihr |= v->id == ((SondBuchung*) g_ptr_array_index(originale, n))->id;
			if (!ihr || !v->rechnung)
				continue;
			if (!strstr(rechnungen->str, v->rechnung))
				g_string_append_printf(rechnungen, "%s%s", rechnungen->len ? ", " : "",
						v->rechnung);
			if (posten) {
				Posten *p = g_new0(Posten, 1);

				/* aus der Liste herausnehmen */
				p->v = g_ptr_array_steal_index(liste, k--);
				p->akte_id = o->akte_id;
				g_ptr_array_add(posten, p);
			}
		}
	}

	return TRUE;
}

gboolean sond_buchung_abgerechnet(SondClient *client, GPtrArray *originale, gchar **rechnungen,
		GError **error) {
	GString *nummern_text = g_string_new(NULL);
	gboolean ok = posten_suchen(client, originale, NULL, nummern_text, error);

	*rechnungen = ok && nummern_text->len ? g_strdup(nummern_text->str) : NULL;
	g_string_free(nummern_text, TRUE);

	return ok;
}

/* was die gestellten Rechnungen der Akte noch offen haben */
typedef struct {
	gint64 akte_id;
	GPtrArray *rechnungen;      /* SondRechnung* */
	gint64 *offen;
} Stand;

static void stand_free(gpointer data) {
	Stand *s = data;

	g_ptr_array_unref(s->rechnungen);
	g_free(s->offen);
	g_free(s);
}

static gint64* offen_rechnen(SondClient *client, gint64 akte_id, GPtrArray *rechnungen,
		GPtrArray *konten, GError **error) {
	g_autoptr(GPtrArray) buchungen = sond_buchung_der_akte(client, akte_id, error);
	gint64 *offen = NULL;

	if (!buchungen)
		return NULL;
	offen = g_new0(gint64, rechnungen->len + 1);
	sond_konto_offen(rechnungen, buchungen, konten, offen);

	return offen;
}

/* der Stand vor der Korrektur, für alle beteiligten Akten nach @staende */
static gboolean staende_merken(SondClient *client, GPtrArray *alle, GPtrArray *konten,
		GPtrArray *staende, GError **error) {
	g_autoptr(GHashTable) akten = g_hash_table_new(g_int64_hash, g_int64_equal);

	for (guint i = 0; i < alle->len; i++) {
		SondBuchung *b = g_ptr_array_index(alle, i);
		Stand *s = NULL;

		if (!b->akte_id || !g_hash_table_add(akten, &b->akte_id))
			continue;
		s = g_new0(Stand, 1);
		s->akte_id = b->akte_id;
		s->rechnungen = sond_rvg_konto_liste(client, b->akte_id, error);
		if (!s->rechnungen) {
			g_free(s);

			return FALSE;
		}
		g_ptr_array_add(staende, s);
		s->offen = offen_rechnen(client, s->akte_id, s->rechnungen, konten, error);
		if (!s->offen)
			return FALSE;
	}

	return TRUE;
}

/* je betroffener Akte ein Aktenvermerk in den Eingangskorb; Returns: wie viele, -1 wenn eine
 * fehlt */
static gint notizen_schreiben(SondClient *client, const SondBuchung *erste, GPtrArray *neu,
		GPtrArray *posten, GPtrArray *staende, GPtrArray *konten) {
	gboolean berichtigt = neu != NULL;
	g_autofree gboolean *vergeben = g_new0(gboolean, neu ? neu->len + 1 : 1);
	gint geschrieben = 0;
	gboolean fehlt = FALSE;

	for (guint i = 0; i < staende->len; i++) {
		const Stand *s = g_ptr_array_index(staende, i);
		g_autofree gint64 *offen = offen_rechnen(client, s->akte_id, s->rechnungen, konten,
				NULL);
		GString *text = g_string_new(NULL);
		SondDokument *d = NULL;
		g_autofree gchar *betreff = NULL, *betrag = NULL, *ganz = NULL;

		fehlt |= !offen;
		for (guint k = 0; k < posten->len; k++) {
			const Posten *p = g_ptr_array_index(posten, k);
			g_autofree gchar *netto = NULL;

			/* dieselbe Akte und dasselbe Netto neu gebucht: an der Rechnung ändert sich nichts */
			if (p->akte_id != s->akte_id || sond_buchung_passende_zeile(neu, konten,
					p->akte_id, p->v->betrag, vergeben) >= 0)
				continue;
			netto = sond_rvg_betrag_text(p->v->betrag);
			g_string_append_printf(text, "Die Auslage \"%s\" (%s € netto) ist mit Rechnung %s "
					"abgerechnet. Im Kostenblatt steht das Storno als offener Posten.\n",
					p->v->text ? p->v->text : "", netto, p->v->rechnung);
		}
		for (guint k = 0; offen && k < s->rechnungen->len; k++) {
			const SondRechnung *r = g_ptr_array_index(s->rechnungen, k);
			g_autofree gchar *vorher = NULL, *jetzt = NULL;

			if (!sond_rechnung_abziehbar(r) || offen[k] == s->offen[k])
				continue;
			vorher = sond_rvg_betrag_text(s->offen[k]);
			jetzt = sond_rvg_betrag_text(offen[k]);
			g_string_append_printf(text, "Rechnung %s: offen vorher %s €, jetzt %s €.\n",
					r->nummer, vorher, jetzt);
		}
		if (!text->len) {
			g_string_free(text, TRUE);
			continue;
		}
		betrag = sond_rvg_betrag_text(erste->betrag);
		betreff = g_strdup_printf("Rechnung prüfen (Nr. %u %s)", erste->nummer,
				berichtigt ? "berichtigt" : "storniert");
		ganz = g_strdup_printf("Buchung Nr. %u (%s, %s €) wurde %s.\n\n%s\n"
				"Bitte die Abrechnung gegenüber dem Mandanten prüfen.", erste->nummer,
				erste->text ? erste->text : "", betrag,
				berichtigt ? "berichtigt" : "storniert", text->str);
		g_string_free(text, TRUE);
		d = sond_dokument_notiz_new(betreff, ganz);
		d->von_name = g_strdup(sond_client_get_user_id(client));
		if (sond_schriftverkehr_eintragen(client, s->akte_id, d, NULL))
			geschrieben++;
		else
			fehlt = TRUE;
		sond_dokument_free(d);
	}

	return fehlt ? -1 : geschrieben;
}

guint sond_buchung_stornieren(SondClient *client, const SondKonto *konto, GPtrArray *originale,
		GPtrArray *neu, gchar **hinweis, GError **error) {
	g_autoptr(GArray) angelegt = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *am = g_date_time_format(jetzt, "%Y-%m-%d %H:%M:%S");
	g_autofree gchar *heute = g_date_time_format(jetzt, "%Y-%m-%d");
	g_autoptr(GPtrArray) konten = NULL;
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) auszuege = NULL;
	g_autoptr(GPtrArray) abschluesse = NULL;
	g_autoptr(GPtrArray) gegen = sond_buchung_gegenbuchungen(originale);
	g_autoptr(GPtrArray) alle = g_ptr_array_new();
	GString *rechnungen = g_string_new(NULL);
	g_autoptr(GPtrArray) posten = g_ptr_array_new_with_free_func(posten_free);
	g_autoptr(GPtrArray) staende = g_ptr_array_new_with_free_func(stand_free);
	SondAuszug *auszug = sond_auszug_new(konto->nummer);
	const SondKonto *k = NULL;
	gint64 alt = 0, dazu = 0, saldo = 0;
	guint erste = 0, anzahl = 0;
	gint notizen = 0;
	gboolean ok = FALSE;

	if (hinweis)
		*hinweis = NULL;
	if (!sperren(client, konto->id, "Stornieren", error))
		goto fertig;
	konten = sond_konto_liste(client, error);
	{
		const gchar *frueh = NULL;

		for (guint i = 0; i < originale->len; i++) {
			const SondBuchung *o = g_ptr_array_index(originale, i);

			if (o->datum && (!frueh || strcmp(o->datum, frueh) < 0))
				frueh = o->datum;
		}
		g_autoptr(GPtrArray) ruempfe = g_ptr_array_new_with_free_func(
				(GDestroyNotify) sond_buchung_free);

		ok = konten && stand_laden(client, konten, 0, frueh, &abschluesse, &buchungen,
				&auszuege, ruempfe, error);
		if (ok)
			ruempfe_loeschen(client, konto->nummer, ruempfe);
	}
	/* in ein abgeschlossenes Jahr wird auch nicht berichtigt */
	ok = ok && sond_abschluss_pruefen(originale, sond_abschluss_bis(abschluesse), error)
			&& (!neu || sond_abschluss_pruefen(neu, sond_abschluss_bis(abschluesse), error));
	for (guint i = 0; ok && i < konten->len; i++) {
		const SondKonto *x = g_ptr_array_index(konten, i);

		if (x->id == konto->id)
			k = x;
	}
	for (guint i = 0; ok && i < originale->len; i++) {
		const SondBuchung *o = g_ptr_array_index(originale, i);
		const SondBuchung *da = mit_id(buchungen, o->id);

		alt += o->betrag;
		if (!k || !da || !sond_buchung_gilt(da)) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"Die Buchung wurde inzwischen storniert.");
			ok = FALSE;
		}
	}
	for (guint i = 0; ok && neu && i < neu->len; i++)
		dazu += ((SondBuchung*) g_ptr_array_index(neu, i))->betrag;
	if (ok) {
		saldo = k->finanz ?
				sond_buchung_saldo(k, sond_abschluss_vor(abschluesse, 0), 0, buchungen) : 0;
		auszug->datum = g_strdup(heute);
		if (neu) {
			/* geprüft wie ein Auszug ohne die alten Zeilen */
			((SondBuchung*) g_ptr_array_index(neu, 0))->unter = 1;
			/* beim Umbuchungskonto zählt die Buchung darauf mit umgekehrtem Vorzeichen */
			auszug->anfang = sond_konto_ist_geld(k) ? saldo - alt : saldo + alt;
			auszug->ende = saldo - alt + dazu;
			ok = sond_buchung_pruefen(k, auszug, neu, konten, error);
		} else if (g_strcmp0(k->finanz, SOND_KONTO_KASSE) == 0 && saldo - alt < 0) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Die Kasse wäre danach im Minus.");
			ok = FALSE;
		}
		auszug->anfang = saldo;
		auszug->ende = sond_konto_ist_geld(k) ? saldo - alt + dazu : 0;
	}
	if (ok)
		ok = posten_suchen(client, originale, posten, rechnungen, error);
	if (ok) {
		for (guint i = 0; i < gegen->len; i++)
			g_ptr_array_add(alle, g_ptr_array_index(gegen, i));
		for (guint i = 0; neu && i < neu->len; i++)
			g_ptr_array_add(alle, g_ptr_array_index(neu, i));
		anzahl = sond_buchung_nummerieren(alle, 1);
		erste = nummern(client, anzahl, error);
		ok = erste > 0;
	}
	if (ok)
		sond_buchung_nummerieren(alle, erste);
	if (ok) {
		g_autoptr(GPtrArray) beteiligt = g_ptr_array_new();

		for (guint i = 0; i < originale->len; i++)
			g_ptr_array_add(beteiligt, g_ptr_array_index(originale, i));
		for (guint i = 0; neu && i < neu->len; i++)
			g_ptr_array_add(beteiligt, g_ptr_array_index(neu, i));
		ok = staende_merken(client, beteiligt, konten, staende, error);
	}
	for (guint i = 0; ok && i < alle->len; i++) {
		SondBuchung *b = g_ptr_array_index(alle, i);

		ok = schreiben(client, b, k, auszug, am, angelegt, error);
	}
	if (ok) {
		SondGraphNode *node = sond_graph_node_new();

		sond_auszug_in_knoten(auszug, node);
		ok = anlegen(client, node, 0, 0, 0, angelegt, error);
		g_object_unref(node);
	}
	if (!ok) {
		zuruecknehmen(client, angelegt);
		if (erste)
			nummern_zurueck(client, erste, anzahl);
	}
	sond_client_unlock_node(client, konto->id, NULL);
	/* erst wenn das Storno steht */
	if (ok)
		notizen = notizen_schreiben(client, g_ptr_array_index(originale, 0), neu, posten,
				staende, konten);
	if (ok && hinweis) {
		GString *h = g_string_new(NULL);

		if (notizen > 0)
			g_string_append(h, " Rechnung betroffen: Aktenvermerk im Eingangskorb.");
		else if (notizen < 0)
			g_string_append(h, " Der Aktenvermerk zur betroffenen Rechnung ließ sich nicht "
					"anlegen; bitte selbst prüfen.");
		*hinweis = g_string_free(h, FALSE);
	}

fertig:
	sond_auszug_free(auszug);
	g_string_free(rechnungen, TRUE);

	return ok ? erste : 0;
}

/* ein Knoten je Jahr, ein Speichern: ganz da oder gar nicht */
static gboolean abschluss_anlegen(SondClient *client, SondAbschluss *a, GError **error) {
	SondGraphNode *node = sond_graph_node_new();
	gboolean ok = FALSE;

	sond_abschluss_in_knoten(a, node);
	ok = sond_client_create_and_lock_node(client, node, "Jahresabschluss", error);
	if (ok)
		sond_client_unlock_node(client, sond_graph_node_get_id(node), NULL);
	g_object_unref(node);

	return ok;
}

gboolean sond_abschluss_speichern(SondClient *client, guint jahr, GError **error) {
	g_autoptr(GPtrArray) konten = NULL;
	g_autoptr(GPtrArray) abschluesse = NULL;
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) auszuege = NULL;
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *am = g_date_time_format(jetzt, "%Y-%m-%d %H:%M:%S");
	gint64 sperre = zaehler_id(client, error);
	gboolean ok = FALSE;

	if (!sperre || !sperren(client, sperre, "Jahresabschluss", error))
		return FALSE;
	konten = sond_konto_liste(client, error);
	if (konten && stand_laden(client, konten, jahr, NULL, &abschluesse, &buchungen, &auszuege,
			NULL, error)) {
		if (jahr >= (guint) g_date_time_get_year(jetzt))
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Abgeschlossen werden nur vergangene Jahre.");
		else if (jahr <= sond_abschluss_bis(abschluesse))
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"Das Jahr %u ist schon abgeschlossen.", jahr);
		else {
			ok = TRUE;
			/* fehlende Jahre davor gleich mit, das älteste zuerst */
			for (guint j = sond_abschluss_erstes(abschluesse, konten, buchungen, jahr);
					ok && j <= jahr; j++) {
				SondAbschluss *a = sond_abschluss_bilden(j, konten,
						sond_abschluss_vor(abschluesse, j), buchungen);

				a->am = g_strdup(am);
				a->von = g_strdup(sond_client_get_user_id(client));
				ok = abschluss_anlegen(client, a, error);
				g_ptr_array_add(abschluesse, a);
			}
		}
	}
	sond_client_unlock_node(client, sperre, NULL);

	return ok;
}

static gint juengster_zuerst(gconstpointer a, gconstpointer b) {
	const SondAbschluss *x = *(SondAbschluss* const*) a, *y = *(SondAbschluss* const*) b;

	return (y->jahr > x->jahr) - (y->jahr < x->jahr);
}

gboolean sond_abschluss_aufheben(SondClient *client, guint jahr, GError **error) {
	g_autoptr(GPtrArray) abschluesse = NULL;
	gint64 sperre = zaehler_id(client, error);
	gboolean ok = FALSE;

	if (!sperre || !sperren(client, sperre, "Abschluss aufheben", error))
		return FALSE;
	abschluesse = sond_abschluss_liste(client, NULL, error);
	ok = abschluesse != NULL;
	if (ok)
		g_ptr_array_sort(abschluesse, juengster_zuerst);
	/* das jüngste zuerst: bricht es ab, bleibt bis zu einem Jahr alles abgeschlossen */
	for (guint i = 0; ok && i < abschluesse->len; i++) {
		const SondAbschluss *a = g_ptr_array_index(abschluesse, i);
		SondGraphNode *node = NULL;

		if (a->jahr < jahr)
			break;
		if (!sperren(client, a->id, "Abschluss aufheben", error)) {
			ok = FALSE;
			break;
		}
		node = sond_client_load_node(client, a->id, error);
		ok = node && sond_client_delete_node(client, node, error);
		if (!ok)
			sond_client_unlock_node(client, a->id, NULL);
		g_clear_object(&node);
	}
	sond_client_unlock_node(client, sperre, NULL);

	return ok;
}
