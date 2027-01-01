/*
 sond (sond_neu_knopf.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_neu_knopf.h"

typedef struct {
	SondNeuWahl waehlen;
	gpointer user_data;
	GtkWidget *popover;
} Neu;

static void on_wahl(GtkButton *button, gpointer user_data) {
	Neu *n = user_data;
	SondNeuWahl waehlen = n->waehlen;
	gpointer daten = n->user_data;
	SondNeuArt art = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "art"));

	/* erst zu: @waehlen darf das Fenster mit dem Knopf schließen */
	gtk_popover_popdown(GTK_POPOVER(n->popover));
	waehlen(art, daten);
}

GtkWidget* sond_neu_knopf(SondNeuWahl waehlen, gpointer user_data) {
	static const gchar *const texte[] = { "Schreiben …", "E-Mail …", "Aktenvermerk …" };
	Neu *n = g_new0(Neu, 1);
	GtkWidget *knopf = gtk_menu_button_new();
	GtkWidget *wahl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

	n->waehlen = waehlen;
	n->user_data = user_data;
	n->popover = gtk_popover_new();
	for (guint i = 0; i < G_N_ELEMENTS(texte); i++) {
		GtkWidget *eintrag = gtk_button_new_with_label(texte[i]);

		gtk_button_set_has_frame(GTK_BUTTON(eintrag), FALSE);
		g_object_set_data(G_OBJECT(eintrag), "art", GINT_TO_POINTER((gint) i));
		g_signal_connect(eintrag, "clicked", G_CALLBACK(on_wahl), n);
		gtk_box_append(GTK_BOX(wahl), eintrag);
	}
	gtk_popover_set_child(GTK_POPOVER(n->popover), wahl);
	gtk_menu_button_set_label(GTK_MENU_BUTTON(knopf), "Neu");
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(knopf), n->popover);
	g_object_set_data_full(G_OBJECT(knopf), "neu", n, g_free);

	return knopf;
}
