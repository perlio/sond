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

#include <stdio.h>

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
	g_strfreev(d->dateien);
	g_free(d->weg);
	g_free(d->korb);
	g_free(d->verfuegt_am);
	g_free(d->verfuegt_von);
	g_free(d->von_name);
	g_free(d->an_name);
	g_free(d->anschrift);
	g_free(d);
}

SondDokument* sond_dokument_eingang_new(void) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->kennung = g_uuid_string_random();
	d->richtung = g_strdup("eingang");
	d->korb = g_strdup(SOND_DOKUMENT_ZU_VERFUEGEN);

	return d;
}

void sond_dokument_datei_anhaengen(SondDokument *d, const gchar *pfad) {
	guint n = d->dateien ? g_strv_length(d->dateien) : 0;

	d->dateien = g_renew(gchar*, d->dateien, n + 2);
	d->dateien[n] = g_strdup(pfad);
	d->dateien[n + 1] = NULL;
}

SondVerfuegung* sond_verfuegung_new(const gchar *art, const gchar *fuer) {
	SondVerfuegung *v = g_new0(SondVerfuegung, 1);

	v->kennung = g_uuid_string_random();
	v->art = g_strdup(art);
	v->fuer = (fuer && fuer[0]) ? g_strdup(fuer) : NULL;
	v->stand = g_strdup(v->fuer ? SOND_VERFUEGUNG_OFFEN : SOND_VERFUEGUNG_AUSGEFUEHRT);

	return v;
}

void sond_verfuegung_free(SondVerfuegung *v) {
	if (!v)
		return;
	g_free(v->kennung);
	g_free(v->art);
	g_free(v->text);
	g_free(v->fuer);
	g_free(v->faellig);
	g_free(v->stand);
	g_free(v->ausgefuehrt_am);
	g_free(v->ausgefuehrt_von);
	g_free(v);
}

/* "JJJJ-MM-TT" -> "TT.MM.JJJJ"; sonst unverändert */
static gchar* datum_deutsch(const gchar *iso) {
	guint j = 0, m = 0, t = 0;

	if (iso && sscanf(iso, "%4u-%2u-%2u", &j, &m, &t) == 3)
		return g_strdup_printf("%02u.%02u.%04u", t, m, j);

	return g_strdup(iso ? iso : "");
}

gchar* sond_verfuegung_text(const SondVerfuegung *v) {
	GString *s = g_string_new(v->art ? v->art : "");

	if (v->text)
		g_string_append_printf(s, ": %s", v->text);
	if (v->fuer)
		g_string_append_printf(s, ", %s", v->fuer);
	if (v->faellig) {
		g_autofree gchar *tag = datum_deutsch(v->faellig);

		g_string_append_printf(s, ", bis %s", tag);
	}
	/* ohne Empfänger gibt es nichts auszuführen */
	if (v->fuer) {
		if (g_strcmp0(v->stand, SOND_VERFUEGUNG_AUSGEFUEHRT) == 0) {
			g_autofree gchar *tag = datum_deutsch(v->ausgefuehrt_am);

			g_string_append_printf(s, " (ausgeführt %s%s%s)", tag,
					v->ausgefuehrt_von ? " von " : "",
					v->ausgefuehrt_von ? v->ausgefuehrt_von : "");
		} else
			g_string_append(s, " (offen)");
	}

	return g_string_free(s, FALSE);
}

gchar* sond_dokument_offen_text(const SondDokument *d, const GPtrArray *punkte,
		const gchar *heute, gboolean *ueberfaellig) {
	GString *s = NULL;

	if (ueberfaellig)
		*ueberfaellig = FALSE;
	if (d->korb)
		return g_strdup("zu verfügen");
	if (g_strcmp0(d->stand, "entwurf") == 0)
		return g_strdup("Entwurf");
	for (guint i = 0; punkte && i < punkte->len; i++) {
		const SondVerfuegung *v = g_ptr_array_index(punkte, i);

		if (g_strcmp0(v->stand, SOND_VERFUEGUNG_OFFEN) != 0)
			continue;
		if (!s)
			s = g_string_new("offen: ");
		else
			g_string_append(s, "; ");
		g_string_append(s, v->art ? v->art : "");
		if (v->fuer || v->faellig) {
			g_autofree gchar *tag = v->faellig ? datum_deutsch(v->faellig) : NULL;

			g_string_append_printf(s, " (%s%s%s%s)", v->fuer ? v->fuer : "",
					v->fuer && tag ? ", " : "", tag ? "bis " : "", tag ? tag : "");
		}
		if (ueberfaellig && heute && v->faellig && g_strcmp0(v->faellig, heute) < 0)
			*ueberfaellig = TRUE;
	}

	return s ? g_string_free(s, FALSE) : NULL;
}

static const gchar* kuerzel_fuer(GHashTable *kuerzel, const gchar *benutzer) {
	const gchar *k = (kuerzel && benutzer) ? g_hash_table_lookup(kuerzel, benutzer) : NULL;

	return k ? k : benutzer;
}

gchar* sond_dokument_verlauf(const SondDokument *d, const GPtrArray *punkte,
		GHashTable *kuerzel) {
	GString *s = g_string_new(NULL);
	g_autofree gchar *datum = datum_deutsch(d->datum);

	if (g_strcmp0(d->richtung, "eingang") == 0)
		g_string_append_printf(s, "Eingegangen %s%s%s", datum, d->weg ? " per " : "",
				d->weg ? d->weg : "");
	else
		g_string_append_printf(s, "%s vom %s", d->art ? d->art : "Schreiben", datum);
	if (d->verfuegt_am) {
		g_autofree gchar *tag = datum_deutsch(d->verfuegt_am);
		const gchar *wer = kuerzel_fuer(kuerzel, d->verfuegt_von);

		g_string_append_printf(s, "\nVerfügt %s%s%s:", tag, wer ? " von " : "",
				wer ? wer : "");
	}
	for (guint i = 0; punkte && i < punkte->len; i++) {
		SondVerfuegung v = *(SondVerfuegung*) g_ptr_array_index(punkte, i);
		g_autofree gchar *zeile = NULL;

		/* flache Kopie, nur für den Namen in der Zeile */
		v.ausgefuehrt_von = (gchar*) kuerzel_fuer(kuerzel, v.ausgefuehrt_von);
		zeile = sond_verfuegung_text(&v);
		g_string_append_printf(s, "\n  %s", zeile);
	}
	if (d->dateien && d->dateien[0]) {
		g_autofree gchar *alle = g_strjoinv(", ", d->dateien);

		g_string_append_printf(s, "\nDateien: %s", alle);
	}

	return g_string_free(s, FALSE);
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
		{ "weg", G_STRUCT_OFFSET(SondDokument, weg) },
		{ "korb", G_STRUCT_OFFSET(SondDokument, korb) },
		{ "verfuegt_am", G_STRUCT_OFFSET(SondDokument, verfuegt_am) },
		{ "verfuegt_von", G_STRUCT_OFFSET(SondDokument, verfuegt_von) },
		{ "von_name", G_STRUCT_OFFSET(SondDokument, von_name) } };

static const Feld VERFUEGUNG[] = {
		{ "kennung", G_STRUCT_OFFSET(SondVerfuegung, kennung) },
		{ "art", G_STRUCT_OFFSET(SondVerfuegung, art) },
		{ "text", G_STRUCT_OFFSET(SondVerfuegung, text) },
		{ "fuer", G_STRUCT_OFFSET(SondVerfuegung, fuer) },
		{ "faellig", G_STRUCT_OFFSET(SondVerfuegung, faellig) },
		{ "stand", G_STRUCT_OFFSET(SondVerfuegung, stand) },
		{ "ausgefuehrt_am", G_STRUCT_OFFSET(SondVerfuegung, ausgefuehrt_am) },
		{ "ausgefuehrt_von", G_STRUCT_OFFSET(SondVerfuegung, ausgefuehrt_von) } };

static gchar** feld(gconstpointer d, const Feld *f) {
	return &G_STRUCT_MEMBER(gchar*, (gpointer) d, f->offset);
}

void sond_verfuegung_in_knoten(const SondVerfuegung *v, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_VERFUEGUNG_LABEL);
	for (guint i = 0; i < G_N_ELEMENTS(VERFUEGUNG); i++) {
		const gchar *wert = *feld(v, &VERFUEGUNG[i]);

		if (wert && wert[0])
			sond_graph_node_set_property_string(node, VERFUEGUNG[i].name, wert);
	}
}

SondVerfuegung* sond_verfuegung_aus_knoten(SondGraphNode *node) {
	SondVerfuegung *v = g_new0(SondVerfuegung, 1);

	v->id = sond_graph_node_get_id(node);
	for (guint i = 0; i < G_N_ELEMENTS(VERFUEGUNG); i++)
		*feld(v, &VERFUEGUNG[i]) = sond_graph_node_get_property_string(node, VERFUEGUNG[i].name);

	return v;
}

void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_DOKUMENT_LABEL);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
		const gchar *wert = *feld(d, &FELDER[i]);

		if (wert && wert[0])
			sond_graph_node_set_property_string(node, FELDER[i].name, wert);
	}
	if (d->dateien && d->dateien[0])
		sond_graph_node_set_property(node, "datei", (const gchar**) d->dateien,
				g_strv_length(d->dateien));
}

SondDokument* sond_dokument_aus_knoten(SondGraphNode *node) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->id = sond_graph_node_get_id(node);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		*feld(d, &FELDER[i]) = sond_graph_node_get_property_string(node, FELDER[i].name);

	GPtrArray *dateien = sond_graph_node_get_property(node, "datei");

	for (guint i = 0; dateien && i < dateien->len; i++)
		sond_dokument_datei_anhaengen(d, g_ptr_array_index(dateien, i));
	if (dateien)
		g_ptr_array_unref(dateien);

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
		const gchar *vorgang, const gchar *benutzer, const GPtrArray *verfuegungen,
		GError **error) {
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
	text_setzen(o, "benutzer", benutzer);
	text_setzen(o, "rechner", g_get_host_name());
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		text_setzen(o, FELDER[i].name, *feld(d, &FELDER[i]));
	if (d->an_id > 0)
		json_object_set_int_member(o, "an_id", d->an_id);
	text_setzen(o, "an_name", d->an_name);
	text_setzen(o, "anschrift", d->anschrift);
	if (d->von_id > 0)
		json_object_set_int_member(o, "von_id", d->von_id);
	if (d->dateien && d->dateien[0]) {
		JsonArray *a = json_array_new();

		for (guint i = 0; d->dateien[i]; i++)
			json_array_add_string_element(a, d->dateien[i]);
		json_object_set_array_member(o, "dateien", a);
	}
	if (verfuegungen && verfuegungen->len) {
		JsonArray *a = json_array_new();

		for (guint i = 0; i < verfuegungen->len; i++) {
			const SondVerfuegung *v = g_ptr_array_index(verfuegungen, i);
			JsonObject *p = json_object_new();

			for (guint k = 0; k < G_N_ELEMENTS(VERFUEGUNG); k++)
				text_setzen(p, VERFUEGUNG[k].name, *feld(v, &VERFUEGUNG[k]));
			json_array_add_object_element(a, p);
		}
		json_object_set_array_member(o, "verfuegungen", a);
	}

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

SondDokument* sond_dokument_zettel_lesen(const gchar *pfad, gchar **vorgang,
		GPtrArray **verfuegungen, GError **error) {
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
	d->von_id = json_object_get_int_member_with_default(o, "von_id", 0);
	if (json_object_has_member(o, "dateien")) {
		JsonArray *a = json_object_get_array_member(o, "dateien");

		for (guint i = 0; a && i < json_array_get_length(a); i++)
			sond_dokument_datei_anhaengen(d, json_array_get_string_element(a, i));
	} else if (json_object_has_member(o, "datei"))  /* ältere Zettel */
		sond_dokument_datei_anhaengen(d, json_object_get_string_member(o, "datei"));
	if (verfuegungen) {
		JsonArray *a = json_object_has_member(o, "verfuegungen") ?
				json_object_get_array_member(o, "verfuegungen") : NULL;

		*verfuegungen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
		for (guint i = 0; a && i < json_array_get_length(a); i++) {
			JsonObject *p = json_array_get_object_element(a, i);
			SondVerfuegung *v = g_new0(SondVerfuegung, 1);

			for (guint k = 0; k < G_N_ELEMENTS(VERFUEGUNG); k++)
				*feld(v, &VERFUEGUNG[k]) = g_strdup(
						json_object_get_string_member_with_default(p, VERFUEGUNG[k].name, NULL));
			g_ptr_array_add(*verfuegungen, v);
		}
	}
	if (vorgang)
		*vorgang = g_strdup(json_object_get_string_member_with_default(o, "vorgang", NULL));

	return d;
}
