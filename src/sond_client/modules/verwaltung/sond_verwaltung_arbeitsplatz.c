/*
 sond (sond_verwaltung_arbeitsplatz.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#include "sond_verwaltung_arbeitsplatz.h"

#include "../sond_posteingang.h"

static void ordner_zeigen(GtkLabel *label) {
	g_autofree gchar *ordner = sond_posteingang_ordner_laden();

	gtk_label_set_text(label, ordner ? ordner : "keiner festgelegt");
}

static void on_ordner_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkLabel *label = user_data;
	g_autoptr(GFile) ordner = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source),
			result, NULL);
	g_autofree gchar *pfad = ordner ? g_file_get_path(ordner) : NULL;

	if (pfad) {
		sond_posteingang_ordner_merken(pfad);
		ordner_zeigen(label);
	}
	g_object_unref(label);
}

static void on_festlegen(GtkButton *button, gpointer user_data) {
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(button));

	gtk_file_dialog_set_title(dialog, "Posteingangsordner dieses Arbeitsplatzes");
	gtk_file_dialog_select_folder(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_ordner_gewaehlt, g_object_ref(user_data));
}

GtkWidget* sond_verwaltung_arbeitsplatz_seite_new(void) {
	GtkWidget *seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *hinweis = gtk_label_new("Diese Einstellungen gelten nur an diesem Rechner.");
	GtkWidget *titel = gtk_label_new("Posteingangsordner");
	GtkWidget *pfad = gtk_label_new("");
	GtkWidget *knopf = gtk_button_new_with_label("Ordner festlegen …");

	gtk_widget_set_margin_top(seite, 12);
	gtk_widget_set_margin_start(seite, 12);
	gtk_widget_set_margin_end(seite, 12);
	gtk_label_set_xalign(GTK_LABEL(hinweis), 0.0f);
	gtk_widget_add_css_class(hinweis, "dim-label");
	gtk_box_append(GTK_BOX(seite), hinweis);

	gtk_label_set_xalign(GTK_LABEL(pfad), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(pfad), PANGO_ELLIPSIZE_MIDDLE);
	gtk_label_set_selectable(GTK_LABEL(pfad), TRUE);
	gtk_widget_set_hexpand(pfad, TRUE);
	ordner_zeigen(GTK_LABEL(pfad));
	g_signal_connect(knopf, "clicked", G_CALLBACK(on_festlegen), pfad);
	gtk_box_append(GTK_BOX(zeile), titel);
	gtk_box_append(GTK_BOX(zeile), pfad);
	gtk_box_append(GTK_BOX(zeile), knopf);
	gtk_box_append(GTK_BOX(seite), zeile);

	return seite;
}
