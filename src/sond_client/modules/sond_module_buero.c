/*
 sond (sond_module_buero.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_buero.h"
#include "rvg/sond_rvg_ordner.h"

#include "schriftverkehr/sond_module_eingang.h"
#include "schriftverkehr/sond_module_ausgang.h"
#include "schriftverkehr/sond_posteingang_feld.h"
#include "vorrat/sond_module_vorrat.h"

/* das zuletzt benutzte Register dieses Arbeitsplatzes */
static gchar* register_datei(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "buero_register", NULL);
}

static void on_register(GtkNotebook *notebook, GtkWidget *seite, guint nr, gpointer user_data) {
	g_autofree gchar *datei = register_datei();
	g_autofree gchar *dir = g_path_get_dirname(datei);
	g_autofree gchar *text = g_strdup_printf("%u", nr);

	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(datei, text, -1, NULL);
}

static GtkWidget* quelle(SondClient *client, SondPostArt art, const gchar *titel,
		GtkWidget *korb) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	GtkWidget *label = gtk_label_new(titel);
	GtkWidget *feld = sond_posteingang_feld_new(client, art, sond_module_eingang_importiert,
			korb);

	gtk_widget_set_margin_top(box, 8);
	gtk_widget_set_margin_bottom(box, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_add_css_class(label, "heading");
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_box_append(GTK_BOX(box), label);
	gtk_widget_set_vexpand(feld, TRUE);
	gtk_box_append(GTK_BOX(box), feld);

	return box;
}

GtkWidget* sond_module_buero_new(SondClient *client) {
	GtkWidget *notebook = gtk_notebook_new();
	GtkWidget *korb = sond_module_eingang_new(client);
	GtkWidget *teilung = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
	g_autofree gchar *datei = register_datei();
	g_autofree gchar *gemerkt = NULL;
	GtkWidget *stapel = sond_module_vorrat_new(client);
	const struct { GtkWidget *seite; const gchar *titel; } seiten[] = {
		{ teilung, "Import" }, { korb, "Eingangskorb" },
		{ stapel, "Schreibtisch" }, { sond_module_vorrat_auftraege(stapel), "Aufträge" },
		{ sond_module_ausgang_new(client), "Postausgang" },
		{ sond_rvg_ordner_new(client), "Rechnungen" } };

	gtk_paned_set_start_child(GTK_PANED(teilung),
			quelle(client, SOND_POST_DATEIEN, "Dateien", korb));
	gtk_paned_set_end_child(GTK_PANED(teilung),
			quelle(client, SOND_POST_MAIL, "E-Mail", korb));
	gtk_paned_set_shrink_start_child(GTK_PANED(teilung), FALSE);
	gtk_paned_set_shrink_end_child(GTK_PANED(teilung), FALSE);
	gtk_paned_set_position(GTK_PANED(teilung), 320);

	for (guint i = 0; i < G_N_ELEMENTS(seiten); i++)
		gtk_notebook_append_page(GTK_NOTEBOOK(notebook), seiten[i].seite,
				gtk_label_new(seiten[i].titel));
	if (g_file_get_contents(datei, &gemerkt, NULL, NULL))
		gtk_notebook_set_current_page(GTK_NOTEBOOK(notebook),
				(gint) g_ascii_strtoull(gemerkt, NULL, 10));
	g_signal_connect(notebook, "switch-page", G_CALLBACK(on_register), NULL);

	return notebook;
}
