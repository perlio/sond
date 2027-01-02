/*
 sond (sond_akten_kopie.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akten_kopie.h"

#include "sond_akten_db.h"
#include "sond_archiv_kandidaten.h"
#include "akte/sond_module_akte.h"
#include "../../sond_graph/sond_graph_property.h"
#include "../../sond_log_and_error.h"

static gchar* sachbearbeiter(SondGraphNode *node) {
	GPtrArray *werte = sond_graph_node_get_property(node, "sb");
	GString *sb = g_string_new(NULL);

	for (guint i = 0; werte && i < werte->len; i++)
		g_string_append_printf(sb, "%s%s", sb->len ? ", " : "",
				(const gchar*) g_ptr_array_index(werte, i));
	if (werte)
		g_ptr_array_unref(werte);

	return g_string_free(sb, sb->len == 0);
}

/* "ablnr" unter dem letzten "bis" */
static gchar* ablagenummer(SondGraphNode *node) {
	GPtrArray *props = sond_graph_node_get_properties(node);
	SondGraphProperty *bis = NULL, *ablnr = NULL;
	GPtrArray *unter = NULL;

	for (guint i = 0; props && i < props->len; i++) {
		SondGraphProperty *prop = g_ptr_array_index(props, i);

		if (g_strcmp0(sond_graph_property_get_key(prop), "bis") == 0)
			bis = prop;
	}
	unter = bis ? sond_graph_property_get_properties(bis) : NULL;
	ablnr = unter ? sond_graph_property_find(unter, "ablnr") : NULL;

	return ablnr ? g_strdup(sond_graph_property_get_first_value(ablnr)) : NULL;
}

SondAkteEintrag* sond_akten_kopie_eintrag(SondGraphNode *node) {
	GPtrArray *regnr = sond_graph_node_get_property(node, "regnr");
	SondAkteEintrag *a = NULL;
	SondAkteStatus status = 0;

	if (regnr && regnr->len == 2) {
		a = g_new0(SondAkteEintrag, 1);
		a->id = sond_graph_node_get_id(node);
		a->year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
		a->lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
		a->library_name = sond_akten_library_name(a->lfd_nr, a->year);
		a->bezeichnung = sond_graph_node_get_property_string(node, "kurzb");
		a->gegenstand = sond_graph_node_get_property_string(node, "ggstd");
		a->sb = sachbearbeiter(node);
		a->ablnr = ablagenummer(node);
		status = sond_module_akte_get_status(node);
		if (status == SOND_AKTE_STATUS_NICHT_ANGELEGT)
			a->zustand = SOND_AKTE_ZUSTAND_NICHT_ANGELEGT;
		else if (sond_archiv_ist_archiviert(node, &a->archiv))
			a->zustand = SOND_AKTE_ZUSTAND_ARCHIVIERT;
		else
			a->zustand = status == SOND_AKTE_STATUS_ABGELEGT ?
					SOND_AKTE_ZUSTAND_ABGELEGT : SOND_AKTE_ZUSTAND_AKTIV;
	}
	if (regnr)
		g_ptr_array_unref(regnr);

	return a;
}

static void melden(GError **error) {
	if (*error)
		LOG_ERROR("%s\n", (*error)->message);
	g_clear_error(error);
}

void sond_akten_kopie_merken(SondGraphNode *node) {
	g_autofree gchar *pfad = sond_akten_db_pfad();
	SondAkteEintrag *a = sond_akten_kopie_eintrag(node);
	GError *error = NULL;

	if (a && !sond_akten_db_setzen(pfad, a, &error))
		melden(&error);
	sond_akte_eintrag_free(a);
}

void sond_akten_kopie_vergessen(gint64 id) {
	g_autofree gchar *pfad = sond_akten_db_pfad();
	GError *error = NULL;

	if (!sond_akten_db_loeschen(pfad, id, &error))
		melden(&error);
}

static void alles_laden(SondClient *client) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	g_autofree gchar *pfad = sond_akten_db_pfad();
	g_autoptr(GPtrArray) akten = NULL;
	GPtrArray *nodes = NULL;
	GError *error = NULL;

	criteria->label = g_strdup("Akte");
	criteria->limit = 0;
	nodes = sond_client_search_nodes(client, criteria, &error);
	sond_graph_node_search_criteria_free(criteria);
	/* ohne Antwort bleibt der alte Stand stehen */
	if (!nodes) {
		melden(&error);

		return;
	}
	akten = g_ptr_array_new_with_free_func((GDestroyNotify) sond_akte_eintrag_free);
	for (guint i = 0; i < nodes->len; i++) {
		SondAkteEintrag *a = sond_akten_kopie_eintrag(g_ptr_array_index(nodes, i));

		if (a)
			g_ptr_array_add(akten, a);
	}
	g_ptr_array_unref(nodes);
	if (!sond_akten_db_ersetzen(pfad, akten, &error))
		melden(&error);
}

static void on_ereignis(const SondEreignis *e, gpointer user_data) {
	SondClient *client = user_data;

	if (!e)
		alles_laden(client);
	else if (g_strcmp0(e->art, "node") != 0)
		return;
	/* beim Löschen kommt kein Label mit; eine fremde ID trifft nichts */
	else if (g_strcmp0(e->aktion, "delete") == 0)
		sond_akten_kopie_vergessen(e->id);
	else if (g_strcmp0(e->label, "Akte") == 0) {
		GError *error = NULL;
		SondGraphNode *node = sond_client_load_node(client, e->id, &error);

		if (node) {
			sond_akten_kopie_merken(node);
			g_object_unref(node);
		} else
			melden(&error);
	}
}

SondEreignisse* sond_akten_kopie_starten(SondClient *client) {
	return sond_ereignisse_new(client, on_ereignis, client);
}
