/*
 sond (sond_dokument.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_dokument.h"

#include <string.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "../../../sond_file_helper.h"

#define BETREFF_MAX 60      /* Zeichen je Teil des Dateinamens */

SondDokument* sond_dokument_new(void) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->kennung = g_uuid_string_random();
	d->richtung = g_strdup("ausgang");
	d->stand = g_strdup("entwurf");

	return d;
}

void sond_dokument_free(SondDokument *d) {
	if (!d)
		return;
	g_free(d->kennung);
	g_free(d->richtung);
	g_free(d->art);
	g_free(d->datum);
	g_free(d->betreff);
	g_free(d->stand);
	g_free(d->datei);
	g_free(d->an_name);
	g_free(d->anschrift);
	g_free(d);
}

typedef struct {
	const gchar *name;
	gsize offset;
} Feld;

/* Name im Knoten und im Zettel, Lage in SondDokument */
static const Feld FELDER[] = {
		{ "kennung", G_STRUCT_OFFSET(SondDokument, kennung) },
		{ "richtung", G_STRUCT_OFFSET(SondDokument, richtung) },
		{ "art", G_STRUCT_OFFSET(SondDokument, art) },
		{ "datum", G_STRUCT_OFFSET(SondDokument, datum) },
		{ "betreff", G_STRUCT_OFFSET(SondDokument, betreff) },
		{ "stand", G_STRUCT_OFFSET(SondDokument, stand) },
		{ "datei", G_STRUCT_OFFSET(SondDokument, datei) } };

static gchar** feld(const SondDokument *d, const Feld *f) {
	return &G_STRUCT_MEMBER(gchar*, (gpointer) d, f->offset);
}

void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_DOKUMENT_LABEL);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
		const gchar *wert = *feld(d, &FELDER[i]);

		if (wert && wert[0])
			sond_graph_node_set_property_string(node, FELDER[i].name, wert);
	}
}

SondDokument* sond_dokument_aus_knoten(SondGraphNode *node) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->id = sond_graph_node_get_id(node);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		*feld(d, &FELDER[i]) = sond_graph_node_get_property_string(node, FELDER[i].name);

	return d;
}

static gchar* gekuerzt(const gchar *text) {
	glong laenge = text ? g_utf8_strlen(text, -1) : 0;

	return g_strstrip(g_utf8_substring(text ? text : "", 0, MIN(laenge, BETREFF_MAX)));
}

gchar* sond_dokument_dateiname(const gchar *datum, const gchar *name, const gchar *betreff) {
	g_autofree gchar *n = gekuerzt(name);
	g_autofree gchar *b = gekuerzt(betreff);
	g_autofree gchar *roh = g_strconcat(datum, n[0] ? " " : "", n, b[0] ? " - " : "", b, NULL);
	g_autofree gchar *mit = NULL;

	g_strdelimit(roh, "\n\r\t", ' ');
	mit = g_strconcat(roh, ".odt", NULL);

	return sond_sanitize_filename(mit);
}

static void text_setzen(JsonObject *o, const gchar *name, const gchar *wert) {
	if (wert && wert[0])
		json_object_set_string_member(o, name, wert);
}

gchar* sond_dokument_zettel_schreiben(const SondDokument *d, const gchar *bibliothek_dir,
		const gchar *vorgang, const gchar *benutzer, GError **error) {
	g_autofree gchar *dir = g_build_filename(bibliothek_dir, ".sond", "schriftverkehr", NULL);
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_utc();
	g_autofree gchar *angelegt = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M:%SZ");
	g_autofree gchar *stempel = g_date_time_format(jetzt, "%Y%m%dT%H%M%SZ");
	g_autofree gchar *id = g_uuid_string_random();
	g_autofree gchar *name = NULL;
	g_autofree gchar *json = NULL;
	gchar *pfad = NULL;
	JsonObject *o = json_object_new();
	JsonNode *wurzel = json_node_new(JSON_NODE_OBJECT);
	JsonGenerator *gen = json_generator_new();

	json_object_set_int_member(o, "format", 1);
	text_setzen(o, "id", id);
	text_setzen(o, "vorgang", vorgang);
	text_setzen(o, "angelegt", angelegt);
	text_setzen(o, "von", benutzer);
	text_setzen(o, "rechner", g_get_host_name());
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		text_setzen(o, FELDER[i].name, *feld(d, &FELDER[i]));
	if (d->an_id > 0)
		json_object_set_int_member(o, "an_id", d->an_id);
	text_setzen(o, "an_name", d->an_name);
	text_setzen(o, "anschrift", d->anschrift);

	json_node_take_object(wurzel, o);
	json_generator_set_root(gen, wurzel);
	json_generator_set_pretty(gen, TRUE);
	json = json_generator_to_data(gen, NULL);
	json_node_unref(wurzel);
	g_object_unref(gen);

	if (!sond_mkdir_with_parents(dir, error))
		return NULL;
	name = g_strdup_printf("%s_%.8s.json", stempel, id);
	pfad = g_build_filename(dir, name, NULL);
	/* schreibt unter einem Hilfsnamen und benennt um */
	if (!g_file_set_contents(pfad, json, -1, error))
		g_clear_pointer(&pfad, g_free);

	return pfad;
}

SondDokument* sond_dokument_zettel_lesen(const gchar *pfad, gchar **vorgang, GError **error) {
	g_autoptr(JsonParser) parser = json_parser_new();
	SondDokument *d = NULL;
	JsonNode *wurzel = NULL;
	JsonObject *o = NULL;

	if (!json_parser_load_from_file(parser, pfad, error))
		return NULL;
	wurzel = json_parser_get_root(parser);
	if (!wurzel || !JSON_NODE_HOLDS_OBJECT(wurzel)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "'%s' ist kein Zettel", pfad);

		return NULL;
	}
	o = json_node_get_object(wurzel);
	d = g_new0(SondDokument, 1);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		*feld(d, &FELDER[i]) = g_strdup(
				json_object_get_string_member_with_default(o, FELDER[i].name, NULL));
	d->an_id = json_object_get_int_member_with_default(o, "an_id", 0);
	d->an_name = g_strdup(json_object_get_string_member_with_default(o, "an_name", NULL));
	d->anschrift = g_strdup(json_object_get_string_member_with_default(o, "anschrift", NULL));
	if (vorgang)
		*vorgang = g_strdup(json_object_get_string_member_with_default(o, "vorgang", NULL));

	return d;
}
