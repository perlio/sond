/*
 sond (sond_nachricht.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

#include "sond_nachricht.h"

#include <string.h>

void sond_nachricht_free(SondNachricht *n) {
	if (!n)
		return;
	g_free(n->text);
	g_free(n->von);
	g_free(n->an);
	g_free(n->zeit);
	g_free(n->az);
	g_free(n);
}

gboolean sond_nachricht_ist_gruppe(const gchar *an) {
	return !g_strcmp0(an, SOND_NACHRICHT_ALLE) || !g_strcmp0(an, SOND_NACHRICHT_ANWAELTE) ||
			!g_strcmp0(an, SOND_NACHRICHT_SEKRETARIAT);
}

const gchar* sond_nachricht_gespraech(const SondNachricht *n, const gchar *ich) {
	if (sond_nachricht_ist_gruppe(n->an) || !g_strcmp0(n->von, ich))
		return n->an;

	return n->von;
}

GPtrArray* sond_nachricht_empfaenger(const gchar *an, const GPtrArray *sb, const gchar *ich) {
	GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);

	for (guint i = 0; i < sb->len; i++) {
		const SondNachrichtSb *s = g_ptr_array_index((GPtrArray*) sb, i);
		gboolean dabei = !g_strcmp0(an, SOND_NACHRICHT_ALLE) ||
				(!g_strcmp0(an, SOND_NACHRICHT_ANWAELTE) && !s->sekretariat) ||
				(!g_strcmp0(an, SOND_NACHRICHT_SEKRETARIAT) && s->sekretariat) ||
				!g_strcmp0(an, s->kuerzel);

		if (dabei && g_strcmp0(s->kuerzel, ich))
			g_ptr_array_add(liste, g_strdup(s->kuerzel));
	}

	return liste;
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert && *wert)
		sond_graph_node_set_property_string(node, key, wert);
}

void sond_nachricht_in_knoten(const SondNachricht *n, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_NACHRICHT_LABEL);
	setzen(node, "text", n->text);
	setzen(node, "von", n->von);
	setzen(node, "an", n->an);
	setzen(node, "zeit", n->zeit);
	if (n->akte_id > 0) {
		g_autofree gchar *id = g_strdup_printf("%" G_GINT64_FORMAT, n->akte_id);

		setzen(node, "akte", id);
		setzen(node, "az", n->az);
	}
}

SondNachricht* sond_nachricht_aus_knoten(SondGraphNode *node) {
	SondNachricht *n = g_new0(SondNachricht, 1);
	g_autofree gchar *akte = sond_graph_node_get_property_string(node, "akte");

	n->id = sond_graph_node_get_id(node);
	n->text = sond_graph_node_get_property_string(node, "text");
	n->von = sond_graph_node_get_property_string(node, "von");
	n->an = sond_graph_node_get_property_string(node, "an");
	n->zeit = sond_graph_node_get_property_string(node, "zeit");
	n->az = sond_graph_node_get_property_string(node, "az");
	n->akte_id = akte ? g_ascii_strtoll(akte, NULL, 10) : 0;

	return n;
}

gint sond_nachricht_vergleichen(gconstpointer a, gconstpointer b) {
	const SondNachricht *x = *(SondNachricht* const*) a;
	const SondNachricht *y = *(SondNachricht* const*) b;
	gint c = g_strcmp0(x->zeit, y->zeit);

	return c ? c : (x->id > y->id) - (x->id < y->id);
}

guint sond_nachricht_ungelesen(const GPtrArray *nachrichten, const gchar *ich,
		const gchar *gespraech) {
	guint anzahl = 0;

	for (guint i = 0; nachrichten && i < nachrichten->len; i++) {
		const SondNachricht *n = g_ptr_array_index((GPtrArray*) nachrichten, i);

		if (n->ungelesen &&
				(!gespraech || !g_strcmp0(sond_nachricht_gespraech(n, ich), gespraech)))
			anzahl++;
	}

	return anzahl;
}

gchar* sond_nachricht_zeit_text(const gchar *zeit, const gchar *heute) {
	if (!zeit || strlen(zeit) < 16 || zeit[10] != 'T')
		return g_strdup("");
	if (heute && !strncmp(zeit, heute, 10))
		return g_strndup(zeit + 11, 5);
	if (heute && !strncmp(zeit, heute, 4))
		return g_strdup_printf("%.2s.%.2s. %.5s", zeit + 8, zeit + 5, zeit + 11);

	return g_strdup_printf("%.2s.%.2s.%.4s %.5s", zeit + 8, zeit + 5, zeit, zeit + 11);
}
