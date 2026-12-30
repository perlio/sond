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
		SOND_VORMERKUNG_ABWESENHEIT, SOND_VORMERKUNG_KOPIEN, SOND_VORMERKUNG_AUSLAGE, NULL };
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

void sond_vormerkung_in_knoten(const SondVormerkung *v, SondGraphNode *node) {
	gboolean zeit = g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0;
	gboolean auslage = g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) == 0;

	sond_graph_node_set_label(node, SOND_VORMERKUNG_LABEL);
	setzen(node, "art", v->art);
	setzen(node, "datum", v->datum);
	setzen(node, "bearbeiter", v->bearbeiter);
	setzen(node, "text", v->text);
	setzen(node, "zeit_von", zeit ? v->von : NULL);
	setzen(node, "zeit_bis", zeit ? v->bis : NULL);
	setzen_zahl(node, "satz", zeit ? v->satz : 0);
	setzen_zahl(node, "menge", zeit || auslage ? 0 : v->menge);
	setzen_zahl(node, "betrag", auslage ? v->betrag : 0);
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
	v->satz = zahl(node, "satz");
	v->menge = zahl(node, "menge");
	v->betrag = zahl(node, "betrag");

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

static gboolean fehlt(GError **error, const gchar *text) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, text);

	return FALSE;
}

gboolean sond_vormerkung_pruefen(const SondVormerkung *v, GError **error) {
	if (!v->art || !g_strv_contains(sond_vormerkung_arten, v->art))
		return fehlt(error, "Die Art fehlt.");
	if (!v->datum || !v->datum[0])
		return fehlt(error, "Bitte ein gültiges Datum angeben.");
	if (g_str_equal(v->art, SOND_VORMERKUNG_ZEIT)) {
		if (sond_vormerkung_minuten(v) < 0)
			return fehlt(error, "Bitte von und bis als Uhrzeit angeben, bis nach von.");
		if (v->satz <= 0)
			return fehlt(error, "Bitte den Stundensatz angeben.");
	} else if (g_str_equal(v->art, SOND_VORMERKUNG_AUSLAGE)) {
		if (v->betrag <= 0)
			return fehlt(error, "Bitte den Betrag angeben.");
		if (!v->text || !v->text[0])
			return fehlt(error, "Bitte angeben, wofür die Auslage war.");
	} else if (g_str_equal(v->art, SOND_VORMERKUNG_ABWESENHEIT)) {
		if (v->menge < 1 || v->menge > 3)
			return fehlt(error, "Bitte die Stufe wählen.");
	} else if (v->menge <= 0)
		return fehlt(error, g_str_equal(v->art, SOND_VORMERKUNG_KOPIEN) ?
				"Bitte die Seitenzahl angeben." : "Bitte die Kilometer angeben.");

	return TRUE;
}

gchar* sond_vormerkung_angabe(const SondVormerkung *v) {
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0) {
		gint min = sond_vormerkung_minuten(v);
		g_autofree gchar *satz = sond_rvg_betrag_text(v->satz);

		return g_strdup_printf("%s–%s (%d:%02d Std.) zu %s €", v->von ? v->von : "?",
				v->bis ? v->bis : "?", MAX(min, 0) / 60, MAX(min, 0) % 60, satz);
	}
	if (g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) == 0) {
		g_autofree gchar *betrag = sond_rvg_betrag_text(v->betrag);

		return g_strdup_printf("%s € netto", betrag);
	}
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ABWESENHEIT) == 0)
		return g_strdup(v->menge >= 1 && v->menge <= 3 ?
				sond_vormerkung_stufen[v->menge - 1] : "?");

	return g_strdup_printf("%" G_GINT64_FORMAT " %s", v->menge,
			g_strcmp0(v->art, SOND_VORMERKUNG_KOPIEN) == 0 ? "Seiten" : "km");
}
