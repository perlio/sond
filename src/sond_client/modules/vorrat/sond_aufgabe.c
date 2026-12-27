/*
 sond (sond_aufgabe.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_aufgabe.h"

/* Name im Knoten, Lage in SondAufgabe */
static const struct {
	const gchar *name;
	gsize offset;
} FELDER[] = {
		{ "kennung", G_STRUCT_OFFSET(SondAufgabe, kennung) },
		{ "art", G_STRUCT_OFFSET(SondAufgabe, art) },
		{ "text", G_STRUCT_OFFSET(SondAufgabe, text) },
		{ "fuer", G_STRUCT_OFFSET(SondAufgabe, fuer) },
		{ "faellig", G_STRUCT_OFFSET(SondAufgabe, faellig) },
		{ "stand", G_STRUCT_OFFSET(SondAufgabe, stand) },
		{ "angelegt_am", G_STRUCT_OFFSET(SondAufgabe, angelegt_am) },
		{ "angelegt_zeit", G_STRUCT_OFFSET(SondAufgabe, angelegt_zeit) },
		{ "angelegt_von", G_STRUCT_OFFSET(SondAufgabe, angelegt_von) },
		{ "erledigt_am", G_STRUCT_OFFSET(SondAufgabe, erledigt_am) },
		{ "erledigt_zeit", G_STRUCT_OFFSET(SondAufgabe, erledigt_zeit) },
		{ "erledigt_von", G_STRUCT_OFFSET(SondAufgabe, erledigt_von) } };

static gchar** feld(const SondAufgabe *a, guint i) {
	return &G_STRUCT_MEMBER(gchar*, (gpointer) a, FELDER[i].offset);
}

SondAufgabe* sond_aufgabe_new(const gchar *art, const gchar *fuer) {
	SondAufgabe *a = g_new0(SondAufgabe, 1);

	a->kennung = g_uuid_string_random();
	a->art = g_strdup(art);
	a->fuer = g_strdup(fuer);
	a->stand = g_strdup(SOND_AUFGABE_OFFEN);

	return a;
}

void sond_aufgabe_free(SondAufgabe *a) {
	if (!a)
		return;
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		g_free(*feld(a, i));
	g_free(a);
}

gboolean sond_aufgabe_offen(const SondAufgabe *a) {
	return g_strcmp0(a->stand, SOND_AUFGABE_ERLEDIGT) != 0;
}

gboolean sond_aufgabe_erledigen(SondAufgabe *a, const gchar *datum, const gchar *zeit,
		const gchar *von) {
	if (!sond_aufgabe_offen(a))
		return FALSE;
	g_free(a->stand);
	a->stand = g_strdup(SOND_AUFGABE_ERLEDIGT);
	g_free(a->erledigt_am);
	a->erledigt_am = g_strdup(datum);
	g_free(a->erledigt_zeit);
	a->erledigt_zeit = g_strdup(zeit);
	g_free(a->erledigt_von);
	a->erledigt_von = g_strdup(von);

	return TRUE;
}

void sond_aufgabe_in_knoten(const SondAufgabe *a, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_AUFGABE_LABEL);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
		const gchar *wert = *feld(a, i);

		if (wert && wert[0])
			sond_graph_node_set_property_string(node, FELDER[i].name, wert);
	}
}

SondAufgabe* sond_aufgabe_aus_knoten(SondGraphNode *node) {
	SondAufgabe *a = g_new0(SondAufgabe, 1);

	a->id = sond_graph_node_get_id(node);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		*feld(a, i) = sond_graph_node_get_property_string(node, FELDER[i].name);

	return a;
}

gint sond_aufgabe_vergleich(gconstpointer a, gconstpointer b) {
	const SondAufgabe *x = *(SondAufgabe* const*) a;
	const SondAufgabe *y = *(SondAufgabe* const*) b;
	gint cmp = g_strcmp0(x->faellig ? x->faellig : x->angelegt_am,
			y->faellig ? y->faellig : y->angelegt_am);

	if (!cmp)
		cmp = g_strcmp0(x->angelegt_am, y->angelegt_am);
	if (!cmp)
		cmp = g_strcmp0(x->angelegt_zeit, y->angelegt_zeit);

	return cmp ? cmp : (x->id > y->id) - (x->id < y->id);
}
