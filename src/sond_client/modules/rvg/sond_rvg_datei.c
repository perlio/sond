/*
 sond (sond_rvg_datei.c) - Akten, Beweisstücke, Unterlagen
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

/*
 * Gespeichert werden nur die Eingaben, keine berechneten Werte. Die Quelle einer Anrechnung steht
 * als [Angelegenheit, Position] (ab 0) in der Datei.
 */

#include "sond_rvg_datei.h"

#include <json-glib/json-glib.h>

#define VERSION_DATEI 1

static void zahl(JsonBuilder *b, const gchar *name, gint64 wert) {
	json_builder_set_member_name(b, name);
	json_builder_add_int_value(b, wert);
}

static void text(JsonBuilder *b, const gchar *name, const gchar *wert) {
	if (!wert)
		return;
	json_builder_set_member_name(b, name);
	json_builder_add_string_value(b, wert);
}

static void ja(JsonBuilder *b, const gchar *name, gboolean wert) {
	json_builder_set_member_name(b, name);
	json_builder_add_boolean_value(b, wert);
}

static void quelle_schreiben(JsonBuilder *b, const SondRvgAbrechnung *abr,
		const SondRvgPosition *quelle) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);
		guint k = 0;

		if (!g_ptr_array_find(a->positionen, quelle, &k))
			continue;
		json_builder_set_member_name(b, "quelle");
		json_builder_begin_array(b);
		json_builder_add_int_value(b, i);
		json_builder_add_int_value(b, k);
		json_builder_end_array(b);

		return;
	}
}

static void position_schreiben(JsonBuilder *b, const SondRvgAbrechnung *abr,
		const SondRvgPosition *p, GHashTable *abgewaehlt) {
	json_builder_begin_object(b);
	text(b, "vv", p->vv ? p->vv->nummer : NULL);
	zahl(b, "wert", p->wert);
	zahl(b, "satz", p->satz);
	zahl(b, "betrag", p->betrag);
	zahl(b, "menge", p->menge);
	zahl(b, "menge_farbe", p->menge_farbe);
	ja(b, "ausland", p->ausland);
	zahl(b, "weitere_auftraggeber", p->weitere_auftraggeber);
	zahl(b, "erhoehung_wert", p->erhoehung_wert);
	text(b, "text", p->text);
	text(b, "posten", p->posten);
	zahl(b, "minuten", p->minuten);
	zahl(b, "stundensatz", p->stundensatz);
	text(b, "tag", p->tag);
	text(b, "bearbeiter", p->bearbeiter);
	ja(b, "ohne_ust", p->ohne_ust);
	ja(b, "auslage", p->auslage);
	text(b, "gruppe", p->gruppe);
	ja(b, "abgewaehlt", abgewaehlt && g_hash_table_contains(abgewaehlt, p));

	json_builder_set_member_name(b, "anrechnungen");
	json_builder_begin_array(b);
	for (guint i = 0; i < p->anrechnungen->len; i++) {
		const SondRvgAnrechnung *a = g_ptr_array_index(p->anrechnungen, i);

		json_builder_begin_object(b);
		if (a->quelle)
			quelle_schreiben(b, abr, a->quelle);
		text(b, "quelle_vv", a->quelle_vv);
		zahl(b, "quelle_wert", a->quelle_wert);
		zahl(b, "quelle_satz", a->quelle_satz);
		zahl(b, "quelle_betrag", a->quelle_betrag);
		text(b, "quelle_hinweis", a->quelle_hinweis);
		zahl(b, "wert_uebergegangen", a->wert_uebergegangen);
		zahl(b, "betrag_fest", a->betrag_fest);
		zahl(b, "quelle_erledigt_jahr", a->quelle_erledigt_jahr);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
	json_builder_end_object(b);
}

gchar* sond_rvg_datei_text(const SondRvgAbrechnung *abr, GHashTable *abgewaehlt,
		const SondRvgRechnung *r) {
	JsonBuilder *b = NULL;
	JsonGenerator *gen = NULL;
	JsonNode *wurzel = NULL;
	gchar *json = NULL;

	b = json_builder_new();
	json_builder_begin_object(b);
	zahl(b, "version", VERSION_DATEI);
	if (r) {
		json_builder_set_member_name(b, "rechnung");
		json_builder_begin_object(b);
		text(b, "nummer", r->nummer);
		text(b, "datum", r->datum);
		text(b, "empfaenger", r->empfaenger);
		text(b, "akte", r->akte);
		text(b, "zeitraum", r->zeitraum);
		json_builder_end_object(b);
	}
	zahl(b, "ust_prozent", abr->ust_prozent);
	zahl(b, "vorschuss", abr->vorschuss);
	zahl(b, "entgelte", abr->entgelte);
	ja(b, "zeiten_einzeln", abr->zeiten_einzeln);
	json_builder_set_member_name(b, "angelegenheiten");
	json_builder_begin_array(b);
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		const SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

		json_builder_begin_object(b);
		text(b, "bezeichnung", a->bezeichnung);
		zahl(b, "auftrag", a->auftrag);
		ja(b, "pauschale", a->pauschale);
		ja(b, "pkh", a->pkh);
		ja(b, "anlage", a->anlage);
		json_builder_set_member_name(b, "positionen");
		json_builder_begin_array(b);
		for (guint k = 0; k < a->positionen->len; k++)
			position_schreiben(b, abr, g_ptr_array_index(a->positionen, k), abgewaehlt);
		json_builder_end_array(b);
		json_builder_end_object(b);
	}
	json_builder_end_array(b);
	json_builder_end_object(b);

	wurzel = json_builder_get_root(b);
	gen = json_generator_new();
	json_generator_set_root(gen, wurzel);
	json = json_generator_to_data(gen, NULL);
	g_object_unref(gen);
	json_node_unref(wurzel);
	g_object_unref(b);

	return json;
}

static gint64 zahl_lesen(JsonObject *o, const gchar *name) {
	return json_object_get_int_member_with_default(o, name, 0);
}

static gboolean ja_lesen(JsonObject *o, const gchar *name) {
	return json_object_get_boolean_member_with_default(o, name, FALSE);
}

static gchar* text_lesen(JsonObject *o, const gchar *name) {
	return g_strdup(json_object_get_string_member_with_default(o, name, NULL));
}

/* Feld als Array von Objekten; NULL, wenn es fehlt oder etwas anderes enthält */
static JsonArray* liste_lesen(JsonObject *o, const gchar *name) {
	JsonNode *n = json_object_get_member(o, name);
	JsonArray *liste = NULL;

	if (!n || !JSON_NODE_HOLDS_ARRAY(n))
		return NULL;
	liste = json_node_get_array(n);
	for (guint i = 0; i < json_array_get_length(liste); i++) {
		if (!JSON_NODE_HOLDS_OBJECT(json_array_get_element(liste, i)))
			return NULL;
	}

	return liste;
}

static gboolean position_lesen(SondRvgDatei *d, SondRvgAngelegenheit *ang, JsonObject *o) {
	const gchar *vv = json_object_get_string_member_with_default(o, "vv", NULL);
	SondRvgPosition *p = sond_rvg_position_new(ang, vv);

	if (!p)
		return FALSE;
	p->wert = zahl_lesen(o, "wert");
	p->satz = zahl_lesen(o, "satz");
	p->betrag = zahl_lesen(o, "betrag");
	p->menge = zahl_lesen(o, "menge");
	p->menge_farbe = zahl_lesen(o, "menge_farbe");
	p->ausland = ja_lesen(o, "ausland");
	p->weitere_auftraggeber = zahl_lesen(o, "weitere_auftraggeber");
	p->erhoehung_wert = zahl_lesen(o, "erhoehung_wert");
	g_free(p->text);
	p->text = text_lesen(o, "text");
	p->ohne_ust = ja_lesen(o, "ohne_ust");
	p->auslage = ja_lesen(o, "auslage");
	p->gruppe = text_lesen(o, "gruppe");
	p->posten = text_lesen(o, "posten");
	p->minuten = zahl_lesen(o, "minuten");
	p->stundensatz = zahl_lesen(o, "stundensatz");
	p->tag = text_lesen(o, "tag");
	p->bearbeiter = text_lesen(o, "bearbeiter");
	if (ja_lesen(o, "abgewaehlt"))
		g_hash_table_add(d->abgewaehlt, p);

	return TRUE;
}

/* erst wenn alle Positionen da sind: eine Quelle kann auch weiter hinten stehen */
static gboolean anrechnungen_lesen(SondRvgDatei *d, SondRvgPosition *ziel, JsonObject *o) {
	JsonArray *liste = liste_lesen(o, "anrechnungen");

	for (guint i = 0; liste && i < json_array_get_length(liste); i++) {
		JsonObject *e = json_array_get_object_element(liste, i);
		SondRvgPosition *quelle = NULL;
		SondRvgAnrechnung *a = NULL;

		if (json_object_has_member(e, "quelle")) {
			JsonArray *wo = json_object_get_array_member(e, "quelle");
			SondRvgAngelegenheit *ang = NULL;
			gint64 n = 0, k = 0;

			if (!wo || json_array_get_length(wo) != 2)
				return FALSE;
			n = json_array_get_int_element(wo, 0);
			k = json_array_get_int_element(wo, 1);
			if (n < 0 || n >= d->abr->angelegenheiten->len)
				return FALSE;
			ang = g_ptr_array_index(d->abr->angelegenheiten, n);
			if (k < 0 || k >= ang->positionen->len)
				return FALSE;
			quelle = g_ptr_array_index(ang->positionen, k);
		}

		a = sond_rvg_anrechnung_new(ziel, quelle);
		g_free(a->quelle_vv);
		a->quelle_vv = text_lesen(e, "quelle_vv");
		a->quelle_wert = zahl_lesen(e, "quelle_wert");
		a->quelle_satz = zahl_lesen(e, "quelle_satz");
		a->quelle_betrag = zahl_lesen(e, "quelle_betrag");
		g_free(a->quelle_hinweis);
		a->quelle_hinweis = text_lesen(e, "quelle_hinweis");
		a->wert_uebergegangen = zahl_lesen(e, "wert_uebergegangen");
		a->betrag_fest = zahl_lesen(e, "betrag_fest");
		a->quelle_erledigt_jahr = zahl_lesen(e, "quelle_erledigt_jahr");
	}

	return TRUE;
}

static gboolean inhalt_lesen(SondRvgDatei *d, JsonObject *o) {
	JsonArray *angelegenheiten = liste_lesen(o, "angelegenheiten");
	JsonNode *r = json_object_get_member(o, "rechnung");

	if (zahl_lesen(o, "version") != VERSION_DATEI || !angelegenheiten)
		return FALSE;

	if (r && JSON_NODE_HOLDS_OBJECT(r)) {
		JsonObject *rechnung = json_node_get_object(r);

		d->nummer = text_lesen(rechnung, "nummer");
		d->datum = text_lesen(rechnung, "datum");
		d->empfaenger = text_lesen(rechnung, "empfaenger");
		d->akte = text_lesen(rechnung, "akte");
		d->zeitraum = text_lesen(rechnung, "zeitraum");
	}
	d->abr->ust_prozent = zahl_lesen(o, "ust_prozent");
	d->abr->vorschuss = zahl_lesen(o, "vorschuss");
	d->abr->entgelte = zahl_lesen(o, "entgelte");
	d->abr->zeiten_einzeln = ja_lesen(o, "zeiten_einzeln");

	for (guint i = 0; i < json_array_get_length(angelegenheiten); i++) {
		JsonObject *a = json_array_get_object_element(angelegenheiten, i);
		SondRvgAngelegenheit *ang = sond_rvg_angelegenheit_new(d->abr, NULL);
		JsonArray *positionen = liste_lesen(a, "positionen");

		g_free(ang->bezeichnung);
		ang->bezeichnung = text_lesen(a, "bezeichnung");
		ang->auftrag = zahl_lesen(a, "auftrag");
		ang->pauschale = ja_lesen(a, "pauschale");
		ang->pkh = ja_lesen(a, "pkh");
		ang->anlage = ja_lesen(a, "anlage");
		if (!positionen)
			return FALSE;
		for (guint k = 0; k < json_array_get_length(positionen); k++) {
			if (!position_lesen(d, ang, json_array_get_object_element(positionen, k)))
				return FALSE;
		}
	}

	for (guint i = 0; i < json_array_get_length(angelegenheiten); i++) {
		JsonArray *positionen = liste_lesen(json_array_get_object_element(angelegenheiten, i),
				"positionen");
		SondRvgAngelegenheit *ang = g_ptr_array_index(d->abr->angelegenheiten, i);

		for (guint k = 0; k < json_array_get_length(positionen); k++) {
			if (!anrechnungen_lesen(d, g_ptr_array_index(ang->positionen, k),
					json_array_get_object_element(positionen, k)))
				return FALSE;
		}
	}

	return TRUE;
}

SondRvgDatei* sond_rvg_datei_aus_text(const gchar *json, GError **error) {
	JsonParser *parser = json_parser_new();
	SondRvgDatei *d = NULL;
	JsonNode *wurzel = NULL;

	if (!json || !json_parser_load_from_data(parser, json, -1, NULL)) {
		g_set_error_literal(error, SOND_RVG_ERROR, SOND_RVG_ERROR_EINGABE,
				"Die gespeicherten Eingaben sind nicht lesbar");
		g_object_unref(parser);

		return NULL;
	}

	d = g_new0(SondRvgDatei, 1);
	d->abr = sond_rvg_abrechnung_new();
	d->abgewaehlt = g_hash_table_new(NULL, NULL);
	wurzel = json_parser_get_root(parser);
	if (!wurzel || !JSON_NODE_HOLDS_OBJECT(wurzel)
			|| !inhalt_lesen(d, json_node_get_object(wurzel))) {
		g_set_error_literal(error, SOND_RVG_ERROR, SOND_RVG_ERROR_EINGABE,
				"Die gespeicherten Eingaben sind nicht lesbar");
		sond_rvg_datei_free(d);
		d = NULL;
	}
	g_object_unref(parser);

	return d;
}

void sond_rvg_datei_free(SondRvgDatei *d) {
	if (!d)
		return;
	sond_rvg_abrechnung_free(d->abr);
	g_hash_table_unref(d->abgewaehlt);
	g_free(d->nummer);
	g_free(d->datum);
	g_free(d->empfaenger);
	g_free(d->akte);
	g_free(d->zeitraum);
	g_free(d);
}
