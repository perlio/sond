/*
 sond (sond_buchung.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_buchung.h"

#include <gio/gio.h>
#include <string.h>

SondBuchung* sond_buchung_new(void) {
	SondBuchung *b = g_new0(SondBuchung, 1);

	b->unter = 1;

	return b;
}

SondBuchung* sond_buchung_kopie(const SondBuchung *b) {
	SondBuchung *k = g_new(SondBuchung, 1);

	*k = *b;
	k->datum = g_strdup(b->datum);
	k->konto = g_strdup(b->konto);
	k->gegenkonto = g_strdup(b->gegenkonto);
	k->akte = g_strdup(b->akte);
	k->sb = g_strdup(b->sb);
	k->rechnung = g_strdup(b->rechnung);
	k->text = g_strdup(b->text);
	k->auszug = g_strdup(b->auszug);
	k->erfasst_am = g_strdup(b->erfasst_am);
	k->erfasst_von = g_strdup(b->erfasst_von);

	return k;
}

void sond_buchung_free(SondBuchung *b) {
	if (!b)
		return;
	g_free(b->datum);
	g_free(b->konto);
	g_free(b->gegenkonto);
	g_free(b->akte);
	g_free(b->sb);
	g_free(b->rechnung);
	g_free(b->text);
	g_free(b->auszug);
	g_free(b->erfasst_am);
	g_free(b->erfasst_von);
	g_free(b);
}

SondAuszug* sond_auszug_new(const gchar *konto) {
	SondAuszug *a = g_new0(SondAuszug, 1);

	a->konto = g_strdup(konto);
	a->kennung = g_uuid_string_random();

	return a;
}

void sond_auszug_free(SondAuszug *a) {
	if (!a)
		return;
	g_free(a->kennung);
	g_free(a->konto);
	g_free(a->datum);
	g_free(a);
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert && wert[0])
		sond_graph_node_set_property_string(node, key, wert);
	else
		sond_graph_node_remove_property(node, key);
}

static void setzen_zahl(SondGraphNode *node, const gchar *key, gint64 wert) {
	g_autofree gchar *text = wert ? g_strdup_printf("%" G_GINT64_FORMAT, wert) : NULL;

	setzen(node, key, text);
}

static gint64 zahl(SondGraphNode *node, const gchar *key) {
	g_autofree gchar *text = sond_graph_node_get_property_string(node, key);

	return text ? g_ascii_strtoll(text, NULL, 10) : 0;
}

void sond_buchung_in_knoten(const SondBuchung *b, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_BUCHUNG_LABEL);
	setzen_zahl(node, "nummer", b->nummer);
	setzen_zahl(node, "unter", b->unter);
	if (b->geteilt)
		setzen_zahl(node, "geteilt", 1);
	setzen(node, "datum", b->datum);
	setzen(node, "konto", b->konto);
	setzen(node, "gegenkonto", b->gegenkonto);
	setzen_zahl(node, "betrag", b->betrag);
	setzen_zahl(node, "ust", b->ust);
	setzen(node, "sb", b->sb);
	setzen(node, "text", b->text);
	setzen(node, "auszug", b->auszug);
	setzen(node, "erfasst_am", b->erfasst_am);
	setzen(node, "erfasst_von", b->erfasst_von);
}

SondBuchung* sond_buchung_aus_knoten(SondGraphNode *node) {
	SondBuchung *b = g_new0(SondBuchung, 1);

	b->id = sond_graph_node_get_id(node);
	b->nummer = (guint) zahl(node, "nummer");
	b->unter = (guint) zahl(node, "unter");
	b->geteilt = b->unter > 1 || zahl(node, "geteilt") != 0;
	b->datum = sond_graph_node_get_property_string(node, "datum");
	b->konto = sond_graph_node_get_property_string(node, "konto");
	b->gegenkonto = sond_graph_node_get_property_string(node, "gegenkonto");
	b->betrag = zahl(node, "betrag");
	b->ust = (gint) zahl(node, "ust");
	b->sb = sond_graph_node_get_property_string(node, "sb");
	b->text = sond_graph_node_get_property_string(node, "text");
	b->auszug = sond_graph_node_get_property_string(node, "auszug");
	b->erfasst_am = sond_graph_node_get_property_string(node, "erfasst_am");
	b->erfasst_von = sond_graph_node_get_property_string(node, "erfasst_von");

	return b;
}

void sond_auszug_in_knoten(const SondAuszug *a, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_AUSZUG_LABEL);
	setzen(node, "kennung", a->kennung);
	setzen(node, "konto", a->konto);
	setzen(node, "datum", a->datum);
	setzen_zahl(node, "anfang", a->anfang);
	setzen_zahl(node, "ende", a->ende);
}

SondAuszug* sond_auszug_aus_knoten(SondGraphNode *node) {
	SondAuszug *a = g_new0(SondAuszug, 1);

	a->id = sond_graph_node_get_id(node);
	a->kennung = sond_graph_node_get_property_string(node, "kennung");
	a->konto = sond_graph_node_get_property_string(node, "konto");
	a->datum = sond_graph_node_get_property_string(node, "datum");
	a->anfang = zahl(node, "anfang");
	a->ende = zahl(node, "ende");

	return a;
}

static const SondKonto* konto_mit(GPtrArray *konten, const gchar *nummer) {
	for (guint i = 0; konten && i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}

	return NULL;
}

gboolean sond_buchung_gilt(const SondBuchung *b) {
	return !b->storniert && !b->storno_zu;
}

static gint nach_nummer(gconstpointer a, gconstpointer b) {
	const SondBuchung *x = *(SondBuchung* const*) a, *y = *(SondBuchung* const*) b;

	if (x->nummer != y->nummer)
		return x->nummer < y->nummer ? -1 : 1;

	return (x->unter > y->unter) - (x->unter < y->unter);
}

GPtrArray* sond_buchung_gruppe(GPtrArray *buchungen, const SondBuchung *b, GPtrArray *konten) {
	const SondKonto *konto = konto_mit(konten, b->konto);
	gboolean beleg = konto && g_strcmp0(konto->finanz, SOND_KONTO_UMBUCHUNG) == 0;
	GPtrArray *gruppe = g_ptr_array_new();

	for (guint i = 0; i < buchungen->len; i++) {
		SondBuchung *x = g_ptr_array_index(buchungen, i);

		if (sond_buchung_gilt(x) && g_strcmp0(x->auszug, b->auszug) == 0
				&& (beleg || x->nummer == b->nummer))
			g_ptr_array_add(gruppe, x);
	}
	g_ptr_array_sort(gruppe, nach_nummer);

	return gruppe;
}

GPtrArray* sond_buchung_gegenbuchungen(GPtrArray *originale) {
	GPtrArray *gegen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);

	for (guint i = 0; i < originale->len; i++) {
		const SondBuchung *o = g_ptr_array_index(originale, i);
		SondBuchung *b = sond_buchung_kopie(o);

		b->id = 0;
		b->betrag = -o->betrag;
		b->storno_zu = o->id;
		b->rechnung_id = 0;
		g_clear_pointer(&b->rechnung, g_free);
		g_free(b->text);
		b->text = g_strdup_printf("Storno Nr. %u: %s", o->nummer, o->text ? o->text : "");
		g_ptr_array_add(gegen, b);
	}

	return gegen;
}

gboolean sond_buchung_betrag_lesen(const gchar *text, gint64 *cent) {
	gint64 euro = 0, rest = 0;
	gint stellen = -1;    /* Nachkommastellen; -1 = noch kein Komma */
	gboolean minus = FALSE, ziffer = FALSE;

	while (text && g_ascii_isspace(*text))
		text++;
	if (text && (*text == '-' || *text == '+'))
		minus = *text++ == '-';
	for (; text && *text; text++) {
		if (g_ascii_isdigit(*text)) {
			ziffer = TRUE;
			if (stellen < 0) {
				euro = euro * 10 + (*text - '0');
				if (euro > G_GINT64_CONSTANT(1000000000000))
					return FALSE;
			} else if (stellen < 2) {
				rest = rest * 10 + (*text - '0');
				stellen++;
			} else
				return FALSE;
		} else if (*text == ',' && stellen < 0)
			stellen = 0;
		else if (!(*text == '.' && stellen < 0) && !g_ascii_isspace(*text))
			return FALSE;
	}
	if (!ziffer)
		return FALSE;
	if (stellen == 1)
		rest *= 10;
	*cent = (minus ? -1 : 1) * (euro * 100 + rest);

	return TRUE;
}

gint64 sond_buchung_steuer(gint64 brutto, gint ust) {
	gint64 betrag = ABS(brutto);
	gint64 steuer = (betrag * ust + (100 + ust) / 2) / (100 + ust);

	return brutto < 0 ? -steuer : steuer;
}

static guint jahr_von(const gchar *datum) {
	return datum ? (guint) g_ascii_strtoull(datum, NULL, 10) : 0;
}

gint64 sond_buchung_saldo(const SondKonto *k, const SondAbschluss *abschluss, guint jahr,
		GPtrArray *buchungen) {
	gboolean geld = sond_konto_ist_geld(k);
	gboolean umbuchung = g_strcmp0(k->finanz, SOND_KONTO_UMBUCHUNG) == 0;
	gboolean bestand = g_strcmp0(k->art, SOND_KONTO_BESTAND) == 0;
	/* Anlagen stehen netto im Konto; ohne Steuersatz ist netto der volle Betrag */
	gboolean netto = bestand && !k->finanz;
	gint64 saldo = bestand ? k->anfang : 0;
	guint nach = 0;             /* nur Jahre danach zählen */

	if (!bestand)
		nach = jahr ? jahr - 1 : 0;
	else if (abschluss) {
		const gint64 *fest = g_hash_table_lookup(abschluss->salden, k->nummer);

		/* ein später angelegtes Konto beginnt mit seinem Anfangsbestand */
		if (fest)
			saldo = *fest;
		nach = abschluss->jahr;
	}
	for (guint i = 0; buchungen && i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);
		guint j = jahr_von(b->datum);

		if ((nach && j <= nach) || (jahr && j > jahr))
			continue;
		if (g_strcmp0(geld ? b->konto : b->gegenkonto, k->nummer) == 0)
			saldo += netto ? b->betrag - sond_buchung_steuer(b->betrag, b->ust) : b->betrag;
		/* auf das Umbuchungskonto wird auch gebucht; dort zählt die Gegenseite */
		if (umbuchung && g_strcmp0(b->konto, k->nummer) == 0)
			saldo -= b->betrag;
	}

	return saldo;
}

SondAbschluss* sond_abschluss_new(guint jahr) {
	SondAbschluss *a = g_new0(SondAbschluss, 1);

	a->jahr = jahr;
	a->salden = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);

	return a;
}

void sond_abschluss_free(SondAbschluss *a) {
	if (!a)
		return;
	g_free(a->am);
	g_free(a->von);
	g_hash_table_unref(a->salden);
	g_free(a);
}

void sond_abschluss_setzen(SondAbschluss *a, const gchar *nummer, gint64 saldo) {
	g_hash_table_insert(a->salden, g_strdup(nummer), g_memdup2(&saldo, sizeof(saldo)));
}

static void eigenschaft(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert)
		sond_graph_node_set_property_string(node, key, wert);
}

void sond_abschluss_in_knoten(const SondAbschluss *a, SondGraphNode *node) {
	g_autofree gchar *jahr = g_strdup_printf("%u", a->jahr);
	GHashTableIter iter;
	gpointer nummer = NULL, saldo = NULL;

	sond_graph_node_set_label(node, SOND_ABSCHLUSS_LABEL);
	eigenschaft(node, "jahr", jahr);
	eigenschaft(node, "am", a->am);
	eigenschaft(node, "von", a->von);
	g_hash_table_iter_init(&iter, a->salden);
	while (g_hash_table_iter_next(&iter, &nummer, &saldo)) {
		g_autofree gchar *key = g_strconcat("saldo_", (const gchar*) nummer, NULL);
		g_autofree gchar *wert = g_strdup_printf("%" G_GINT64_FORMAT, *(gint64*) saldo);

		eigenschaft(node, key, wert);
	}
}

SondAbschluss* sond_abschluss_aus_knoten(SondGraphNode *node, GPtrArray *konten) {
	g_autofree gchar *jahr = sond_graph_node_get_property_string(node, "jahr");
	SondAbschluss *a = sond_abschluss_new(jahr_von(jahr));

	a->id = sond_graph_node_get_id(node);
	a->am = sond_graph_node_get_property_string(node, "am");
	a->von = sond_graph_node_get_property_string(node, "von");
	for (guint i = 0; konten && i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);
		g_autofree gchar *key = g_strconcat("saldo_", k->nummer, NULL);
		g_autofree gchar *wert = sond_graph_node_get_property_string(node, key);

		if (wert)
			sond_abschluss_setzen(a, k->nummer, g_ascii_strtoll(wert, NULL, 10));
	}

	return a;
}

const SondAbschluss* sond_abschluss_vor(GPtrArray *abschluesse, guint jahr) {
	const SondAbschluss *treffer = NULL;

	for (guint i = 0; abschluesse && i < abschluesse->len; i++) {
		const SondAbschluss *a = g_ptr_array_index(abschluesse, i);

		if ((!jahr || a->jahr < jahr) && (!treffer || a->jahr > treffer->jahr))
			treffer = a;
	}

	return treffer;
}

guint sond_abschluss_bis(GPtrArray *abschluesse) {
	const SondAbschluss *a = sond_abschluss_vor(abschluesse, 0);

	return a ? a->jahr : 0;
}

gchar* sond_abschluss_ab(const SondAbschluss *a) {
	return a ? g_strdup_printf("%u-01-01", a->jahr + 1) : NULL;
}

SondAbschluss* sond_abschluss_bilden(guint jahr, GPtrArray *konten, const SondAbschluss *basis,
		GPtrArray *buchungen) {
	SondAbschluss *a = sond_abschluss_new(jahr);

	for (guint i = 0; konten && i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);

		if (g_strcmp0(k->art, SOND_KONTO_BESTAND) == 0)
			sond_abschluss_setzen(a, k->nummer,
					sond_buchung_saldo(k, basis, jahr, buchungen));
	}

	return a;
}

guint sond_abschluss_erstes(GPtrArray *abschluesse, GPtrArray *konten, GPtrArray *buchungen,
		guint jahr) {
	guint bis = sond_abschluss_bis(abschluesse), erstes = jahr;

	if (bis)
		return MIN(bis + 1, jahr);
	for (guint i = 0; buchungen && i < buchungen->len; i++) {
		guint j = jahr_von(((SondBuchung*) g_ptr_array_index(buchungen, i))->datum);

		if (j > 2000)
			erstes = MIN(erstes, j);
	}
	for (guint i = 0; konten && i < konten->len; i++) {
		guint j = jahr_von(((SondKonto*) g_ptr_array_index(konten, i))->anfang_datum);

		if (j > 2000)
			erstes = MIN(erstes, j);
	}

	return erstes;
}

gboolean sond_abschluss_pruefen(GPtrArray *zeilen, guint bis, GError **error) {
	for (guint i = 0; bis && i < zeilen->len; i++) {
		guint jahr = jahr_von(((SondBuchung*) g_ptr_array_index(zeilen, i))->datum);

		if (jahr && jahr <= bis) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Das Jahr %u ist "
					"abgeschlossen. Erst den Abschluss auf der Seite Konten aufheben.", jahr);

			return FALSE;
		}
	}

	return TRUE;
}

gboolean sond_buchung_bebucht(GPtrArray *buchungen, const gchar *nummer) {
	for (guint i = 0; buchungen && i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);

		if (g_strcmp0(b->konto, nummer) == 0 || g_strcmp0(b->gegenkonto, nummer) == 0)
			return TRUE;
	}

	return FALSE;
}

static gboolean fehlt(GError **error, const gchar *text) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, text);

	return FALSE;
}

gboolean sond_buchung_konto_aenderbar(const SondKonto *alt, const SondKonto *neu, GError **error) {
	if (g_strcmp0(alt->nummer, neu->nummer) != 0 || g_strcmp0(alt->art, neu->art) != 0
			|| g_strcmp0(alt->finanz, neu->finanz) != 0
			|| g_strcmp0(alt->spalte, neu->spalte) != 0 || alt->anfang != neu->anfang
			|| g_strcmp0(alt->anfang_datum, neu->anfang_datum) != 0)
		return fehlt(error, "Auf das Konto ist gebucht: Nummer, Art, Aktenkonto und "
				"Anfangsbestand bleiben.");

	return TRUE;
}

guint sond_buchung_erloese_ohne_akte(GPtrArray *zeilen, GPtrArray *konten) {
	guint n = 0;

	for (guint i = 0; zeilen && i < zeilen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(zeilen, i);
		const SondKonto *k = konto_mit(konten, b->gegenkonto);

		n += k && !b->akte_id && g_strcmp0(k->art, SOND_KONTO_ERLOES) == 0;
	}

	return n;
}

gboolean sond_buchung_ist_auslage(const SondBuchung *b, GPtrArray *konten) {
	const SondKonto *k = konto_mit(konten, b->gegenkonto);

	return k && g_strcmp0(k->art, SOND_KONTO_AUFWAND) == 0 && b->akte_id > 0 && b->betrag;
}

gint sond_buchung_passende_zeile(GPtrArray *neu, GPtrArray *konten, gint64 akte_id,
		gint64 netto, gboolean *vergeben) {
	for (guint i = 0; neu && i < neu->len; i++) {
		const SondBuchung *b = g_ptr_array_index(neu, i);

		if (!vergeben[i] && b->akte_id == akte_id && sond_buchung_ist_auslage(b, konten)
				&& sond_buchung_steuer(b->betrag, b->ust) - b->betrag == netto) {
			vergeben[i] = TRUE;

			return (gint) i;
		}
	}

	return -1;
}

static gboolean zeile_falsch(GError **error, guint nr, const gchar *text) {
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Zeile %u: %s", nr, text);

	return FALSE;
}

static gint nach_datum(gconstpointer a, gconstpointer b) {
	const SondBuchung *x = *(SondBuchung* const*) a, *y = *(SondBuchung* const*) b;
	gint c = g_strcmp0(x->datum, y->datum);

	/* am selben Tag erst die Eingänge */
	return c ? c : (y->betrag > x->betrag) - (y->betrag < x->betrag);
}

gboolean sond_buchung_pruefen(const SondKonto *konto, const SondAuszug *auszug, GPtrArray *zeilen,
		GPtrArray *konten, GError **error) {
	gboolean geld = konto && sond_konto_ist_geld(konto);
	gint64 summe = 0;

	if (!konto || (!geld && g_strcmp0(konto->finanz, SOND_KONTO_UMBUCHUNG) != 0))
		return fehlt(error, "Gebucht wird auf Bank, Kasse oder Umbuchungen.");
	if (!auszug->datum)
		return fehlt(error, "Das Datum fehlt.");
	if (!zeilen->len)
		return fehlt(error, "Es ist keine Zeile erfasst.");
	for (guint i = 0; i < zeilen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(zeilen, i);
		const SondKonto *gegen = konto_mit(konten, b->gegenkonto);

		if (!b->datum)
			return zeile_falsch(error, i + 1, "Das Datum fehlt.");
		if (geld && konto->anfang_datum && g_strcmp0(b->datum, konto->anfang_datum) < 0)
			return zeile_falsch(error, i + 1, "Das Datum liegt vor dem Anfangsbestand.");
		if (!b->betrag)
			return zeile_falsch(error, i + 1, "Der Betrag fehlt.");
		if (!gegen)
			return zeile_falsch(error, i + 1, "Das Gegenkonto fehlt.");
		/* sonst bliebe der Saldo des anderen Geldkontos stehen; dazwischen Geldtransit */
		if (sond_konto_ist_geld(gegen))
			return zeile_falsch(error, i + 1,
					"Bank und Kasse sind kein Gegenkonto; dazwischen Geldtransit.");
		if (g_strcmp0(gegen->nummer, konto->nummer) == 0)
			return zeile_falsch(error, i + 1, "Konto und Gegenkonto sind dasselbe.");
		/* ein Erlös geht auch ohne Akte, mit Rückfrage */
		if (gegen->spalte && !b->akte_id
				&& g_strcmp0(gegen->art, SOND_KONTO_ERLOES) != 0)
			return zeile_falsch(error, i + 1, "Bei diesem Gegenkonto gehört eine Akte dazu.");
		if (!b->text || !b->text[0])
			return zeile_falsch(error, i + 1, "Der Text fehlt.");
		summe += b->betrag;
	}
	if (!geld) {
		/* anfang = was auf dem Umbuchungskonto liegt; das darf ganz oder teilweise weg */
		if (summe < MIN(auszug->anfang, 0) || summe > MAX(auszug->anfang, 0))
			return fehlt(error, "Umbuchungen müssen zusammen 0 ergeben oder räumen, was "
					"auf dem Umbuchungskonto liegt.");

		return TRUE;
	}
	if (auszug->anfang + summe != auszug->ende)
		return fehlt(error, "Der Endsaldo stimmt nicht mit den Zeilen überein.");
	if (g_strcmp0(konto->finanz, SOND_KONTO_KASSE) == 0) {
		g_autoptr(GPtrArray) folge = g_ptr_array_new();
		gint64 bestand = auszug->anfang;

		for (guint i = 0; i < zeilen->len; i++)
			g_ptr_array_add(folge, g_ptr_array_index(zeilen, i));
		g_ptr_array_sort(folge, nach_datum);
		for (guint i = 0; i < folge->len; i++) {
			bestand += ((SondBuchung*) g_ptr_array_index(folge, i))->betrag;
			if (bestand < 0)
				return fehlt(error, "Die Kasse wäre zwischendurch im Minus.");
		}
	}

	return TRUE;
}

gchar* sond_buchung_nummer_text(const SondBuchung *b) {
	return b->geteilt || b->unter > 1 ? g_strdup_printf("%u.%u", b->nummer, b->unter) :
			g_strdup_printf("%u", b->nummer);
}

guint sond_buchung_nummerieren(GPtrArray *zeilen, guint erste) {
	guint nummer = erste, unter = 0;

	for (guint i = 0; i < zeilen->len; i++) {
		SondBuchung *b = g_ptr_array_index(zeilen, i);

		if (i && b->unter > 1)
			unter++;
		else {
			if (i)
				nummer++;
			unter = 1;
		}
		b->nummer = nummer;
		b->unter = unter;
		b->geteilt = unter > 1;
		if (unter == 2)
			((SondBuchung*) g_ptr_array_index(zeilen, i - 1))->geteilt = TRUE;
	}

	return zeilen->len ? nummer - erste + 1 : 0;
}
