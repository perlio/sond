/*
 sond (sond_rvg_konto.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_rvg_konto.h"

void sond_rechnung_free(SondRechnung *r) {
	if (!r)
		return;
	g_free(r->nummer);
	g_free(r->datum);
	g_free(r->empfaenger);
	g_free(r->eingaben);
	g_free(r->datei);
	g_free(r->bezug);
	g_free(r->storniert);
	g_free(r->abgezogen);
	g_free(r);
}

gint64 sond_rechnung_brutto(const SondRechnung *r) {
	return r->netto + r->ust + r->durchlaufend;
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert && wert[0])
		sond_graph_node_set_property_string(node, key, wert);
	else
		sond_graph_node_remove_property(node, key);
}

static void setzen_zahl(SondGraphNode *node, const gchar *key, gint64 wert) {
	g_autofree gchar *text = g_strdup_printf("%" G_GINT64_FORMAT, wert);

	setzen(node, key, text);
}

static gint64 zahl(SondGraphNode *node, const gchar *key) {
	g_autofree gchar *text = sond_graph_node_get_property_string(node, key);

	return text ? g_ascii_strtoll(text, NULL, 10) : 0;
}

void sond_rechnung_in_knoten(const SondRechnung *r, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_RECHNUNG_LABEL);
	setzen(node, "nummer", r->nummer);
	setzen(node, "datum", r->datum);
	setzen(node, "empfaenger", r->empfaenger);
	setzen_zahl(node, "an_id", r->an_id);
	setzen(node, "eingaben", r->eingaben);
	setzen(node, "datei", r->datei);
	setzen(node, "bezug", r->bezug);
	setzen(node, "storniert", r->storniert);
	setzen(node, "abgezogen", r->abgezogen);
	setzen_zahl(node, "netto", r->netto);
	setzen_zahl(node, "ust", r->ust);
	setzen_zahl(node, "durchlaufend", r->durchlaufend);
	setzen_zahl(node, "akonto", r->akonto);
	setzen_zahl(node, "ust_prozent", r->ust_prozent);
}

SondRechnung* sond_rechnung_aus_knoten(SondGraphNode *node) {
	SondRechnung *r = g_new0(SondRechnung, 1);

	r->id = sond_graph_node_get_id(node);
	r->nummer = sond_graph_node_get_property_string(node, "nummer");
	r->datum = sond_graph_node_get_property_string(node, "datum");
	r->empfaenger = sond_graph_node_get_property_string(node, "empfaenger");
	r->an_id = zahl(node, "an_id");
	r->eingaben = sond_graph_node_get_property_string(node, "eingaben");
	r->datei = sond_graph_node_get_property_string(node, "datei");
	r->bezug = sond_graph_node_get_property_string(node, "bezug");
	r->storniert = sond_graph_node_get_property_string(node, "storniert");
	r->abgezogen = sond_graph_node_get_property_string(node, "abgezogen");
	r->netto = zahl(node, "netto");
	r->ust = zahl(node, "ust");
	r->durchlaufend = zahl(node, "durchlaufend");
	r->akonto = zahl(node, "akonto");
	r->ust_prozent = (gint) zahl(node, "ust_prozent");

	return r;
}

gboolean sond_rechnung_abziehbar(const SondRechnung *r) {
	return !r->bezug && !r->storniert;
}

gchar* sond_rechnung_storno_hindernis(const SondRechnung *r, GPtrArray *alle) {
	if (r->bezug)
		return g_strdup("Eine Stornorechnung wird nicht storniert.");
	if (r->storniert)
		return g_strdup_printf("Die Rechnung ist schon mit %s storniert.", r->storniert);
	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *s = g_ptr_array_index(alle, i);
		g_auto(GStrv) nummern = NULL;

		if (!sond_rechnung_abziehbar(s) || !s->abgezogen)
			continue;
		nummern = g_strsplit(s->abgezogen, "\n", -1);
		if (g_strv_contains((const gchar* const*) nummern, r->nummer))
			return g_strdup_printf("Rechnung %s zieht diese ab. Bitte zuerst jene stornieren.",
					s->nummer);
	}

	return NULL;
}

static gint nach_text(gconstpointer a, gconstpointer b) {
	return g_strcmp0(*(const gchar* const*) a, *(const gchar* const*) b);
}

gchar* sond_rechnung_stand(GPtrArray *alle, const gchar *ohne) {
	g_autoptr(GPtrArray) nummern = g_ptr_array_new();
	GString *s = g_string_new(NULL);

	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *r = g_ptr_array_index(alle, i);

		if (r->nummer && g_strcmp0(r->nummer, ohne) != 0)
			g_ptr_array_add(nummern, r->nummer);
	}
	g_ptr_array_sort(nummern, nach_text);
	for (guint i = 0; i < nummern->len; i++)
		g_string_append_printf(s, "%s\n", (const gchar*) g_ptr_array_index(nummern, i));

	return g_string_free(s, FALSE);
}

#define GRUPPE "Rechnung"

gchar* sond_rechnung_entwurf_text(const SondRechnung *r, const gchar *stand) {
	g_autoptr(GKeyFile) kf = g_key_file_new();

	g_key_file_set_int64(kf, GRUPPE, "netto", r->netto);
	g_key_file_set_int64(kf, GRUPPE, "ust", r->ust);
	g_key_file_set_int64(kf, GRUPPE, "durchlaufend", r->durchlaufend);
	g_key_file_set_int64(kf, GRUPPE, "akonto", r->akonto);
	g_key_file_set_integer(kf, GRUPPE, "ust_prozent", r->ust_prozent);
	g_key_file_set_string(kf, GRUPPE, "bezug", r->bezug ? r->bezug : "");
	g_key_file_set_string(kf, GRUPPE, "abgezogen", r->abgezogen ? r->abgezogen : "");
	g_key_file_set_string(kf, GRUPPE, "stand", stand ? stand : "");

	return g_key_file_to_data(kf, NULL, NULL);
}

SondRechnung* sond_rechnung_aus_entwurf(const gchar *text, gchar **stand) {
	g_autoptr(GKeyFile) kf = g_key_file_new();
	SondRechnung *r = NULL;

	if (!text || !g_key_file_load_from_data(kf, text, (gsize) -1, G_KEY_FILE_NONE, NULL)
			|| !g_key_file_has_key(kf, GRUPPE, "netto", NULL))
		return NULL;
	r = g_new0(SondRechnung, 1);
	r->netto = g_key_file_get_int64(kf, GRUPPE, "netto", NULL);
	r->ust = g_key_file_get_int64(kf, GRUPPE, "ust", NULL);
	r->durchlaufend = g_key_file_get_int64(kf, GRUPPE, "durchlaufend", NULL);
	r->akonto = g_key_file_get_int64(kf, GRUPPE, "akonto", NULL);
	r->ust_prozent = g_key_file_get_integer(kf, GRUPPE, "ust_prozent", NULL);
	r->bezug = g_key_file_get_string(kf, GRUPPE, "bezug", NULL);
	r->abgezogen = g_key_file_get_string(kf, GRUPPE, "abgezogen", NULL);
	if (r->bezug && !r->bezug[0])
		g_clear_pointer(&r->bezug, g_free);
	if (stand)
		*stand = g_key_file_get_string(kf, GRUPPE, "stand", NULL);

	return r;
}
