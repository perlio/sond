/*
 sond (sond_rvg_nummer.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_rvg_nummer.h"

#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "sond_rvg.h"

#define LABEL "Rechnungszaehler"
#define LOCK_GRUND "Rechnungsnummer"
#define VERSUCHE 10

void sond_rvg_einstellungen_leeren(SondRvgEinstellungen *e) {
	g_clear_pointer(&e->format, g_free);
	e->letzte = 0;
}

/* der älteste Zähler gilt; 0 = keiner, -1 = Fehler */
static gint64 suchen(SondClient *client, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;
	gint64 id = 0;

	criteria->label = g_strdup(LABEL);
	criteria->limit = 0;
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten) {
		if (local) {
			g_propagate_error(error, local);

			return -1;
		}

		return 0;
	}

	for (guint i = 0; i < knoten->len; i++) {
		gint64 k = sond_graph_node_get_id(g_ptr_array_index(knoten, i));

		if (!id || k < id)
			id = k;
	}
	g_ptr_array_unref(knoten);

	return id;
}

static gint64 suchen_oder_anlegen(SondClient *client, GError **error) {
	SondGraphNode *neu = NULL;
	gint64 id = suchen(client, error);
	gint64 eigen = 0;

	if (id)
		return id;

	neu = sond_graph_node_new();
	sond_graph_node_set_label(neu, LABEL);
	sond_graph_node_set_property_string(neu, "format", SOND_RVG_FORMAT_STANDARD);
	if (!sond_client_create_and_lock_node(client, neu, LOCK_GRUND, error)) {
		g_object_unref(neu);

		return -1;
	}
	eigen = sond_graph_node_get_id(neu);

	/* hat ein anderer Arbeitsplatz gleichzeitig angelegt, gilt der ältere */
	id = suchen(client, error);
	if (id > 0 && id != eigen)
		sond_client_delete_node(client, neu, NULL);
	else
		sond_client_unlock_node(client, eigen, NULL);
	g_object_unref(neu);

	return id;
}

/* sperren (mit Warten, falls gerade ein anderer vergibt) und frisch laden */
static SondGraphNode* oeffnen(SondClient *client, gint64 *id, GError **error) {
	SondGraphNode *node = NULL;

	*id = suchen_oder_anlegen(client, error);
	if (*id <= 0)
		return NULL;

	for (guint i = 0; ; i++) {
		gchar *von = NULL;
		GError *local = NULL;

		if (sond_client_lock_node_ex(client, *id, LOCK_GRUND, &von, NULL, NULL, &local))
			break;
		if (!von || !von[0] || i + 1 >= VERSUCHE) {
			g_propagate_error(error, local);
			g_free(von);

			return NULL;
		}
		g_free(von);
		g_clear_error(&local);
		g_usleep(300000);
	}

	node = sond_client_load_node(client, *id, error);
	if (!node)
		sond_client_unlock_node(client, *id, NULL);

	return node;
}

static void schliessen(SondClient *client, gint64 id, SondGraphNode *node) {
	GError *error = NULL;

	if (!sond_client_unlock_node(client, id, &error))
		g_warning("Rechnungszähler nicht entsperrt: %s", error ? error->message : "?");
	g_clear_error(&error);
	g_object_unref(node);
}

static void auslesen(SondGraphNode *node, guint jahr, SondRvgEinstellungen *e) {
	gchar *key = g_strdup_printf("j%u", jahr);
	gchar *letzte = node ? sond_graph_node_get_property_string(node, key) : NULL;

	e->format = node ? sond_graph_node_get_property_string(node, "format") : NULL;
	if (!e->format)
		e->format = g_strdup(SOND_RVG_FORMAT_STANDARD);
	e->letzte = letzte ? (guint) g_ascii_strtoull(letzte, NULL, 10) : 0;
	g_free(letzte);
	g_free(key);
}

static void zaehler_setzen(SondGraphNode *node, guint jahr, guint letzte) {
	gchar *key = g_strdup_printf("j%u", jahr);
	gchar *wert = g_strdup_printf("%u", letzte);

	sond_graph_node_set_property_string(node, key, wert);
	g_free(wert);
	g_free(key);
}

gboolean sond_rvg_einstellungen_laden(SondClient *client, guint jahr, SondRvgEinstellungen *e,
		GError **error) {
	SondGraphNode *node = NULL;
	gint64 id = suchen(client, error);

	if (id < 0)
		return FALSE;
	if (id > 0) {
		node = sond_client_load_node(client, id, error);
		if (!node)
			return FALSE;
	}
	auslesen(node, jahr, e);
	g_clear_object(&node);

	return TRUE;
}

gboolean sond_rvg_einstellungen_speichern(SondClient *client, guint jahr,
		const SondRvgEinstellungen *e, GError **error) {
	gint64 id = 0;
	SondGraphNode *node = oeffnen(client, &id, error);
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	sond_graph_node_set_property_string(node, "format", e->format);
	zaehler_setzen(node, jahr, e->letzte);
	ok = sond_client_save_node(client, node, error);
	schliessen(client, id, node);

	return ok;
}

gchar* sond_rvg_nummer_vergeben(SondClient *client, guint jahr, GError **error) {
	SondRvgEinstellungen e = { 0 };
	gint64 id = 0;
	SondGraphNode *node = oeffnen(client, &id, error);
	gchar *nummer = NULL;

	if (!node)
		return NULL;
	auslesen(node, jahr, &e);
	zaehler_setzen(node, jahr, e.letzte + 1);
	if (sond_client_save_node(client, node, error))
		nummer = sond_rvg_nummer_text(e.format, jahr, e.letzte + 1);
	sond_rvg_einstellungen_leeren(&e);
	schliessen(client, id, node);

	return nummer;
}

gboolean sond_rvg_nummer_zurueckgeben(SondClient *client, guint jahr, const gchar *nummer) {
	SondRvgEinstellungen e = { 0 };
	gint64 id = 0;
	SondGraphNode *node = oeffnen(client, &id, NULL);
	gboolean ok = FALSE;

	if (!node)
		return FALSE;
	auslesen(node, jahr, &e);
	if (e.letzte) {
		g_autofree gchar *letzte = sond_rvg_nummer_text(e.format, jahr, e.letzte);

		if (g_strcmp0(letzte, nummer) == 0) {
			zaehler_setzen(node, jahr, e.letzte - 1);
			ok = sond_client_save_node(client, node, NULL);
		}
	}
	sond_rvg_einstellungen_leeren(&e);
	schliessen(client, id, node);

	return ok;
}
