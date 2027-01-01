/*
 sond (sond_client_auffrischen.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_client_auffrischen.h"

#include "sond_client_ereignisse.h"

#define WARTEN_MS 1000          /* mehrere Meldungen zu einem Vorgang: einmal laden */

struct _SondAuffrischen {
	SondClient *client;
	SondEreignisse *ereignisse;
	GtkWidget *seiten[2], *listen[2];   /* ohne Referenz: die Seite besitzt @a */
	void (*laden)(gpointer);
	gpointer data;
	guint quelle;
};

typedef struct {
	GtkWidget *rollbar;
	double wert;
} Rollstand;

static void rollstand_free(gpointer p) {
	Rollstand *r = p;

	g_object_unref(r->rollbar);
	g_free(r);
}

/* erst nach dem Anordnen der neuen Zeilen */
static gboolean rollen(gpointer p) {
	Rollstand *r = p;

	gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(
			GTK_SCROLLED_WINDOW(r->rollbar)), r->wert);

	return G_SOURCE_REMOVE;
}

static gpointer schluessel(GtkListBoxRow *row) {
	GtkWidget *kind = row ? gtk_list_box_row_get_child(row) : NULL;

	return kind ? g_object_get_data(G_OBJECT(kind), SOND_AUFFRISCHEN_SCHLUESSEL) : NULL;
}

static void auswaehlen(GtkWidget *liste, gpointer gesucht) {
	GtkListBoxRow *row = NULL;

	for (gint i = 0; gesucht && (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(liste), i));
			i++)
		if (schluessel(row) == gesucht) {
			gtk_list_box_select_row(GTK_LIST_BOX(liste), row);

			return;
		}
}

static gboolean sichtbar(const SondAuffrischen *a) {
	return gtk_widget_get_mapped(a->seiten[0]) ||
			(a->seiten[1] && gtk_widget_get_mapped(a->seiten[1]));
}

/* offene Fenster halten Zeiger in die Listen und sollen nicht unter sich weggeladen werden */
static gboolean fenster_davor(GtkWidget *seite) {
	GtkRoot *haupt = gtk_widget_get_root(seite);
	GListModel *fenster = gtk_window_get_toplevels();

	for (guint i = 0; i < g_list_model_get_n_items(fenster); i++) {
		g_autoptr(GtkWindow) w = g_list_model_get_item(fenster, i);

		if (gtk_widget_get_visible(GTK_WIDGET(w)) && haupt &&
				gtk_window_get_transient_for(w) == (GtkWindow*) haupt)
			return TRUE;
	}

	return FALSE;
}

static gboolean neu_laden(gpointer user_data) {
	SondAuffrischen *a = user_data;
	gpointer gewaehlt[2] = { NULL, NULL };
	Rollstand *stand[2] = { NULL, NULL };

	/* verdeckte Seiten laden ohnehin beim Anzeigen */
	if (!sichtbar(a) || !sond_client_is_logged_in(a->client)) {
		a->quelle = 0;

		return G_SOURCE_REMOVE;
	}
	if (fenster_davor(gtk_widget_get_mapped(a->seiten[0]) ? a->seiten[0] : a->seiten[1]))
		return G_SOURCE_CONTINUE;
	a->quelle = 0;
	for (guint i = 0; i < 2; i++) {
		GtkWidget *rollbar = NULL;

		if (!a->listen[i])
			continue;
		if (GTK_IS_LIST_BOX(a->listen[i]))
			gewaehlt[i] = schluessel(
					gtk_list_box_get_selected_row(GTK_LIST_BOX(a->listen[i])));
		/* eine Rollbar ist ihr eigener Vorfahr */
		rollbar = gtk_widget_get_ancestor(a->listen[i], GTK_TYPE_SCROLLED_WINDOW);
		if (!rollbar)
			continue;
		stand[i] = g_new0(Rollstand, 1);
		stand[i]->rollbar = g_object_ref(rollbar);
		stand[i]->wert = gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(
				GTK_SCROLLED_WINDOW(rollbar)));
	}

	sond_client_hintergrund_beginn(a->client);
	a->laden(a->data);
	sond_client_hintergrund_ende(a->client);

	for (guint i = 0; i < 2; i++) {
		if (a->listen[i] && GTK_IS_LIST_BOX(a->listen[i]))
			auswaehlen(a->listen[i], gewaehlt[i]);
		if (stand[i])
			g_timeout_add_full(G_PRIORITY_DEFAULT, 50, rollen, stand[i], rollstand_free);
	}

	return G_SOURCE_REMOVE;
}

static void on_ereignis(const SondEreignis *e, gpointer user_data) {
	SondAuffrischen *a = user_data;

	/* Nachrichten betreffen nur die Leiste */
	if (e && g_str_has_prefix(e->label, "Nachricht"))
		return;
	if (!a->quelle && sichtbar(a))
		a->quelle = g_timeout_add(WARTEN_MS, neu_laden, a);
}

SondAuffrischen* sond_auffrischen_new(SondClient *client, GtkWidget *seite, GtkWidget *seite2,
		GtkWidget *liste, GtkWidget *liste2, void (*laden)(gpointer), gpointer data) {
	SondAuffrischen *a = g_new0(SondAuffrischen, 1);

	a->client = g_object_ref(client);
	a->seiten[0] = seite;
	a->seiten[1] = seite2;
	a->listen[0] = liste;
	a->listen[1] = liste2;
	a->laden = laden;
	a->data = data;
	a->ereignisse = sond_ereignisse_new(client, on_ereignis, a);

	return a;
}

void sond_auffrischen_free(SondAuffrischen *a) {
	if (!a)
		return;
	sond_ereignisse_free(a->ereignisse);
	g_clear_handle_id(&a->quelle, g_source_remove);
	g_object_unref(a->client);
	g_free(a);
}
