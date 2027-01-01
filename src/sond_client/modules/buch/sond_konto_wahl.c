/*
 sond (sond_konto_wahl.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_konto_wahl.h"

typedef struct {
	gboolean geld;
	SondKontoWahlGeaendert geaendert;
	gpointer user_data;
	GtkWidget *knopf, *box;
	GHashTable *ab;             /* abgewählte Nummern */
	GPtrArray *haken;           /* je Konto, mit "nummer" */
	GPtrArray *gruppen;         /* mit "klasse" */
	gboolean fuellt;
} Wahl;

static void wahl_free(gpointer data) {
	Wahl *w = data;

	g_hash_table_destroy(w->ab);
	g_ptr_array_unref(w->haken);
	g_ptr_array_unref(w->gruppen);
	g_free(w);
}

static const gchar* nummer_von(GtkWidget *haken) {
	return g_object_get_data(G_OBJECT(haken), "nummer");
}

/* Haken, Gruppen und Beschriftung nach der Auswahl */
static void anzeigen(Wahl *w) {
	guint an = 0;
	const gchar *einzige = NULL;
	g_autofree gchar *text = NULL;

	w->fuellt = TRUE;
	for (guint i = 0; i < w->haken->len; i++) {
		GtkWidget *haken = g_ptr_array_index(w->haken, i);
		gboolean da = !g_hash_table_contains(w->ab, nummer_von(haken));

		gtk_check_button_set_active(GTK_CHECK_BUTTON(haken), da);
		if (da) {
			an++;
			einzige = gtk_check_button_get_label(GTK_CHECK_BUTTON(haken));
		}
	}
	for (guint i = 0; i < w->gruppen->len; i++) {
		GtkWidget *gruppe = g_ptr_array_index(w->gruppen, i);
		gchar klasse = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(gruppe), "klasse"));
		guint alle = 0, davon = 0;

		for (guint k = 0; k < w->haken->len; k++) {
			const gchar *nummer = nummer_von(g_ptr_array_index(w->haken, k));

			if (nummer[0] != klasse)
				continue;
			alle++;
			davon += !g_hash_table_contains(w->ab, nummer);
		}
		gtk_check_button_set_inconsistent(GTK_CHECK_BUTTON(gruppe), davon && davon < alle);
		gtk_check_button_set_active(GTK_CHECK_BUTTON(gruppe), davon == alle);
	}
	w->fuellt = FALSE;

	text = an == w->haken->len ? g_strdup("alle") : !an ? g_strdup("keines") :
			an == 1 ? g_strdup(einzige) : g_strdup_printf("%u von %u", an, w->haken->len);
	gtk_menu_button_set_label(GTK_MENU_BUTTON(w->knopf), text);
}

static void setzen(Wahl *w, const gchar *nummer, gboolean da) {
	if (da)
		g_hash_table_remove(w->ab, nummer);
	else
		g_hash_table_add(w->ab, g_strdup(nummer));
}

static void geaendert(Wahl *w) {
	anzeigen(w);
	if (w->geaendert)
		w->geaendert(w->user_data);
}

static void on_konto(GtkCheckButton *haken, gpointer user_data) {
	Wahl *w = user_data;

	if (w->fuellt)
		return;
	setzen(w, nummer_von(GTK_WIDGET(haken)), gtk_check_button_get_active(haken));
	geaendert(w);
}

static void on_gruppe(GtkCheckButton *gruppe, gpointer user_data) {
	Wahl *w = user_data;
	gchar klasse = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(gruppe), "klasse"));
	gboolean da = gtk_check_button_get_active(gruppe);

	if (w->fuellt)
		return;
	for (guint i = 0; i < w->haken->len; i++) {
		const gchar *nummer = nummer_von(g_ptr_array_index(w->haken, i));

		if (nummer[0] == klasse)
			setzen(w, nummer, da);
	}
	geaendert(w);
}

static void alle_setzen(Wahl *w, gboolean da) {
	for (guint i = 0; i < w->haken->len; i++)
		setzen(w, nummer_von(g_ptr_array_index(w->haken, i)), da);
	geaendert(w);
}

static void on_alle(GtkButton *button, gpointer user_data) {
	alle_setzen(user_data, TRUE);
}

static void on_keines(GtkButton *button, gpointer user_data) {
	alle_setzen(user_data, FALSE);
}

GtkWidget* sond_konto_wahl_new(gboolean geld, SondKontoWahlGeaendert cb, gpointer user_data) {
	Wahl *w = g_new0(Wahl, 1);
	GtkWidget *popover = gtk_popover_new();
	GtkWidget *innen = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	GtkWidget *oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *alle = gtk_button_new_with_label("Alle");
	GtkWidget *keines = gtk_button_new_with_label("Keines");

	w->geld = geld;
	w->geaendert = cb;
	w->user_data = user_data;
	w->ab = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	w->haken = g_ptr_array_new();
	w->gruppen = g_ptr_array_new();
	w->knopf = gtk_menu_button_new();
	w->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

	g_signal_connect(alle, "clicked", G_CALLBACK(on_alle), w);
	g_signal_connect(keines, "clicked", G_CALLBACK(on_keines), w);
	gtk_box_append(GTK_BOX(oben), alle);
	gtk_box_append(GTK_BOX(oben), keines);
	gtk_box_append(GTK_BOX(innen), oben);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 420);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), w->box);
	gtk_box_append(GTK_BOX(innen), scroll);
	gtk_popover_set_child(GTK_POPOVER(popover), innen);
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(w->knopf), popover);
	gtk_menu_button_set_label(GTK_MENU_BUTTON(w->knopf), "alle");
	g_object_set_data_full(G_OBJECT(w->knopf), "wahl", w, wahl_free);

	return w->knopf;
}

void sond_konto_wahl_fuellen(GtkWidget *wahl, GPtrArray *konten) {
	Wahl *w = g_object_get_data(G_OBJECT(wahl), "wahl");
	GtkWidget *kind = NULL;
	gchar klasse = 0;

	while ((kind = gtk_widget_get_first_child(w->box)))
		gtk_box_remove(GTK_BOX(w->box), kind);
	g_ptr_array_set_size(w->haken, 0);
	g_ptr_array_set_size(w->gruppen, 0);
	for (guint i = 0; i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);
		g_autofree gchar *name = NULL;
		GtkWidget *haken = NULL;

		if (!k->nummer || (w->geld && g_strcmp0(k->art, SOND_KONTO_SACH) == 0))
			continue;
		if (!w->geld && k->nummer[0] != klasse) {
			g_autofree gchar *titel = g_strdup_printf("%c000er", k->nummer[0]);
			GtkWidget *gruppe = gtk_check_button_new_with_label(titel);

			klasse = k->nummer[0];
			gtk_widget_add_css_class(gruppe, "heading");
			g_object_set_data(G_OBJECT(gruppe), "klasse", GINT_TO_POINTER((gint) klasse));
			g_signal_connect(gruppe, "toggled", G_CALLBACK(on_gruppe), w);
			g_ptr_array_add(w->gruppen, gruppe);
			gtk_box_append(GTK_BOX(w->box), gruppe);
		}
		name = g_strdup_printf("%s %s", k->nummer, k->name ? k->name : "");
		haken = gtk_check_button_new_with_label(name);
		if (!w->geld)
			gtk_widget_set_margin_start(haken, 18);
		g_object_set_data_full(G_OBJECT(haken), "nummer", g_strdup(k->nummer), g_free);
		g_signal_connect(haken, "toggled", G_CALLBACK(on_konto), w);
		g_ptr_array_add(w->haken, haken);
		gtk_box_append(GTK_BOX(w->box), haken);
	}
	anzeigen(w);
}

gboolean sond_konto_wahl_hat(GtkWidget *wahl, const gchar *nummer) {
	Wahl *w = g_object_get_data(G_OBJECT(wahl), "wahl");

	return !nummer || !g_hash_table_contains(w->ab, nummer);
}
