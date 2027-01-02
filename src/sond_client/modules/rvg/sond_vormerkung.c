/*
 sond (sond_vormerkung.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_vormerkung.h"

#include <stdio.h>
#include <gio/gio.h>

#include "sond_rvg.h"

const gchar *const sond_vormerkung_arten[] = { SOND_VORMERKUNG_ZEIT, SOND_VORMERKUNG_KILOMETER,
		SOND_VORMERKUNG_ABWESENHEIT, SOND_VORMERKUNG_KOPIEN, NULL };
const gchar *const sond_vormerkung_stufen[] = { "bis 4 Stunden", "mehr als 4 bis 8 Stunden",
		"mehr als 8 Stunden", NULL };

SondVormerkung* sond_vormerkung_new(const gchar *art) {
	SondVormerkung *v = g_new0(SondVormerkung, 1);

	v->art = g_strdup(art);

	return v;
}

void sond_vormerkung_free(SondVormerkung *v) {
	if (!v)
		return;
	g_free(v->art);
	g_free(v->datum);
	g_free(v->bearbeiter);
	g_free(v->text);
	g_free(v->rechnung);
	g_free(v->vv);
	g_free(v->von);
	g_free(v->bis);
	g_free(v);
}

/* leer = Eigenschaft weg */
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

SondVormerkung* sond_vormerkung_aus_buchung(const SondBuchung *b) {
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_AUSLAGE);

	v->id = b->id;
	v->datum = g_strdup(b->datum);
	v->text = g_strdup(b->text);
	v->betrag = sond_buchung_steuer(b->betrag, b->ust) - b->betrag;
	v->bearbeiter = g_strdup(b->sb);
	v->buchung = b->nummer;
	v->aus_journal = TRUE;
	v->grau = !sond_buchung_gilt(b);
	v->storno_zu = b->storno_zu;

	return v;
}

void sond_vormerkung_vorwahl(GPtrArray *liste) {
	for (guint i = 0; i < liste->len; i++) {
		SondVormerkung *gegen = g_ptr_array_index(liste, i);

		if (!gegen->storno_zu || gegen->rechnung)
			continue;
		for (guint k = 0; k < liste->len; k++) {
			SondVormerkung *alt = g_ptr_array_index(liste, k);

			if (alt->id == gegen->storno_zu && !alt->rechnung)
				alt->ohne_haken = gegen->ohne_haken = TRUE;
		}
	}
}

void sond_vormerkung_in_knoten(const SondVormerkung *v, SondGraphNode *node) {
	gboolean zeit = g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0;

	sond_graph_node_set_label(node, SOND_VORMERKUNG_LABEL);
	setzen(node, "art", v->art);
	setzen(node, "datum", v->datum);
	setzen(node, "bearbeiter", v->bearbeiter);
	setzen(node, "text", v->text);
	setzen(node, "zeit_von", zeit ? v->von : NULL);
	setzen(node, "zeit_bis", zeit ? v->bis : NULL);
	setzen(node, "laeuft", zeit && v->laeuft ? "1" : NULL);
	setzen_zahl(node, "satz", zeit ? v->satz : 0);
	setzen_zahl(node, "menge", zeit ? 0 : v->menge);
	setzen_zahl(node, "betrag", v->betrag);
	setzen_zahl(node, "buchung", v->buchung);
}

SondVormerkung* sond_vormerkung_aus_knoten(SondGraphNode *node) {
	SondVormerkung *v = g_new0(SondVormerkung, 1);

	v->id = sond_graph_node_get_id(node);
	v->art = sond_graph_node_get_property_string(node, "art");
	v->datum = sond_graph_node_get_property_string(node, "datum");
	v->bearbeiter = sond_graph_node_get_property_string(node, "bearbeiter");
	v->text = sond_graph_node_get_property_string(node, "text");
	v->von = sond_graph_node_get_property_string(node, "zeit_von");
	v->bis = sond_graph_node_get_property_string(node, "zeit_bis");

	g_autofree gchar *laeuft = sond_graph_node_get_property_string(node, "laeuft");

	v->laeuft = g_strcmp0(laeuft, "1") == 0;
	v->satz = zahl(node, "satz");
	v->menge = zahl(node, "menge");
	v->betrag = zahl(node, "betrag");
	v->buchung = zahl(node, "buchung");

	return v;
}

static gint uhr(const gchar *text) {
	guint h = 0, m = 0;

	if (!text || sscanf(text, "%2u:%2u", &h, &m) != 2 || m > 59 || h > 24 || (h == 24 && m))
		return -1;

	return (gint) (h * 60 + m);
}

gint sond_vormerkung_minuten(const SondVormerkung *v) {
	gint von = uhr(v->von), bis = uhr(v->bis);

	return von >= 0 && bis > von ? bis - von : -1;
}

static gboolean tag_lesen(const gchar *iso, GDate *tag) {
	guint j = 0, m = 0, t = 0;

	if (!iso || sscanf(iso, "%4u-%2u-%2u", &j, &m, &t) != 3 || !g_date_valid_dmy(t, m, j))
		return FALSE;
	g_date_clear(tag, 1);
	g_date_set_dmy(tag, t, m, j);

	return TRUE;
}

gint sond_vormerkung_laufzeit(const SondVormerkung *v, const gchar *heute, const gchar *jetzt) {
	gint von = uhr(v->von), bis = uhr(jetzt);
	GDate a, b;

	if (von < 0 || bis < 0 || !tag_lesen(v->datum, &a) || !tag_lesen(heute, &b))
		return 0;

	return MAX(g_date_days_between(&a, &b) * 24 * 60 + bis - von, 0);
}

gchar* sond_vormerkung_ende(const SondVormerkung *v, const gchar *heute, const gchar *jetzt) {
	gint von = uhr(v->von), bis = uhr(jetzt);

	if (von < 0 || bis < 0 || g_strcmp0(v->datum, heute) != 0)
		return NULL;
	bis = MIN(MAX(bis, von + 1), 24 * 60);

	return g_strdup_printf("%02d:%02d", bis / 60, bis % 60);
}

static gboolean fehlt(GError **error, const gchar *text) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, text);

	return FALSE;
}

gboolean sond_vormerkung_pruefen(const SondVormerkung *v, GError **error) {
	if (!v->art || (!g_strv_contains(sond_vormerkung_arten, v->art)
			&& !g_str_equal(v->art, SOND_VORMERKUNG_AUSLAGE)))
		return fehlt(error, "Die Art fehlt.");
	if (!v->datum || !v->datum[0])
		return fehlt(error, "Bitte ein gültiges Datum angeben.");
	if (g_str_equal(v->art, SOND_VORMERKUNG_AUSLAGE)) {
		if (!v->betrag)
			return fehlt(error, "Der Betrag fehlt.");
	} else if (g_str_equal(v->art, SOND_VORMERKUNG_ZEIT)) {
		if (sond_vormerkung_minuten(v) < 0)
			return fehlt(error, "Bitte von und bis als Uhrzeit angeben, bis nach von.");
		if (v->satz <= 0)
			return fehlt(error, "Bitte den Stundensatz angeben.");
	} else if (g_str_equal(v->art, SOND_VORMERKUNG_ABWESENHEIT)) {
		if (v->menge < 1 || v->menge > 3)
			return fehlt(error, "Bitte die Stufe wählen.");
	} else if (v->menge <= 0)
		return fehlt(error, g_str_equal(v->art, SOND_VORMERKUNG_KOPIEN) ?
				"Bitte die Seitenzahl angeben." : "Bitte die Kilometer angeben.");

	return TRUE;
}

gchar* sond_vormerkung_angabe(const SondVormerkung *v) {
	if (g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) == 0) {
		g_autofree gchar *betrag = sond_rvg_betrag_text(v->betrag);

		return g_strdup_printf("%s € netto (Buchung Nr. %" G_GINT64_FORMAT ")", betrag,
				v->buchung);
	}
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0 && v->laeuft)
		return g_strdup_printf("%s – läuft", v->von ? v->von : "?");
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0) {
		gint min = sond_vormerkung_minuten(v);
		g_autofree gchar *satz = sond_rvg_betrag_text(v->satz);

		return g_strdup_printf("%s–%s (%d:%02d Std.) zu %s €", v->von ? v->von : "?",
				v->bis ? v->bis : "?", MAX(min, 0) / 60, MAX(min, 0) % 60, satz);
	}
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ABWESENHEIT) == 0)
		return g_strdup(v->menge >= 1 && v->menge <= 3 ?
				sond_vormerkung_stufen[v->menge - 1] : "?");

	return g_strdup_printf("%" G_GINT64_FORMAT " %s", v->menge,
			g_strcmp0(v->art, SOND_VORMERKUNG_KOPIEN) == 0 ? "Seiten" : "km");
}
