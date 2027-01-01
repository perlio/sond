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

static gboolean stornos_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error);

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
	if (!stornos_zuordnen(client, *buchungen, error)) {
		g_clear_pointer(buchungen, g_ptr_array_unref);
		g_clear_pointer(auszuege, g_ptr_array_unref);

		return FALSE;
	}

	return TRUE;
}

static SondBuchung* mit_id(GPtrArray *buchungen, gint64 id) {
	for (guint i = 0; i < buchungen->len; i++) {
		SondBuchung *b = g_ptr_array_index(buchungen, i);

		if (b->id == id)
			return b;
	}

	return NULL;
}

/* die eingehenden Kanten @label aller @buchungen; NULL bei Fehler */
static GPtrArray* kanten_zu(SondClient *client, GPtrArray *buchungen, const gchar *label,
		GError **error) {
	g_autofree gint64 *ids = g_new(gint64, buchungen->len);
	GError *local = NULL;
	GPtrArray *kanten = NULL;

	for (guint i = 0; i < buchungen->len; i++)
		ids[i] = ((SondBuchung*) g_ptr_array_index(buchungen, i))->id;
	kanten = sond_client_load_edges_multi(client, ids, buchungen->len, label, TRUE, &local);
	if (!kanten)
		g_propagate_error(error, local);

	return kanten;
}

/* storniert und Gegenbuchung; beide Enden müssen gültige Buchungen sein */
static gboolean stornos_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error) {
	g_autoptr(GPtrArray) kanten = NULL;

	if (!buchungen->len)
		return TRUE;
	kanten = kanten_zu(client, buchungen, SOND_BUCHUNG_STORNIERT, error);
	if (!kanten)
		return FALSE;
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondBuchung *alt = mit_id(buchungen, sond_graph_edge_get_target_id(en->edge));
		SondBuchung *gegen = mit_id(buchungen, sond_graph_edge_get_source_id(en->edge));

		if (alt && gegen) {
			alt->storniert = TRUE;
			gegen->storno_zu = alt->id;
		}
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

	if (!sond_buchung_zuordnen(client, alle, error)) {
		g_ptr_array_unref(alle);

		return NULL;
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
				&& strncmp(a->datum, auszug->datum, 4) == 0
				&& sond_buchung_auszug_gilt(a, buchungen)) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"Der Auszug %s ist schon gebucht.", auszug->nummer);

			return FALSE;
		}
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
	ok = konten && sond_buchung_laden(client, &buchungen, &auszuege, error);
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
		saldo = sond_konto_ist_geld(k) ? sond_buchung_saldo(k, buchungen) : 0;
		auszug->datum = g_strdup(heute);
		if (neu) {
			/* geprüft wie ein Auszug ohne die alten Zeilen */
			((SondBuchung*) g_ptr_array_index(neu, 0))->unter = 1;
			auszug->nummer = g_strdup("-");
			auszug->anfang = saldo - alt;
			auszug->ende = saldo - alt + dazu;
			ok = sond_buchung_pruefen(k, auszug, neu, konten, error);
			g_clear_pointer(&auszug->nummer, g_free);
			if (ok && alt != dazu) {
				g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
						"Beim Berichtigen bleibt die Summe gleich.");
				ok = FALSE;
			}
		} else if (g_strcmp0(k->art, SOND_KONTO_KASSE) == 0 && saldo - alt < 0) {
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
