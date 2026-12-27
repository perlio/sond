/*
 sond (sond_vorlegen_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_vorlegen_fenster.h"

#include "sond_aufgabe_server.h"
#include "../kalender/sond_kalender_hilfen.h"

typedef struct {
	GtkWidget *fenster;
	SondClient *client;
	gint64 akte_id;
	GtkWidget *an, *text;
	GtkStringList *namen;
	SondVorlegenFertig fertig;
	gpointer user_data;
	GDestroyNotify frei;
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	if (f->frei)
		f->frei(f->user_data);
	g_clear_object(&f->client);
	g_free(f);
}

static void meldung(Fenster *f, const gchar *text, const gchar *detail) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	if (detail)
		gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_show(dialog, GTK_WINDOW(f->fenster));
	g_object_unref(dialog);
}

static void on_vorlegen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	const gchar *text = gtk_editable_get_text(GTK_EDITABLE(f->text));
	guint wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->an));
	SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE,
			gtk_string_list_get_string(f->namen, wahl));
	GError *error = NULL;

	a->akte_id = f->akte_id;
	a->text = text[0] ? g_strdup(text) : NULL;
	if (!sond_aufgabe_anlegen(f->client, a, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung(f, "Nicht vorgelegt", grund);
		g_clear_error(&error);
		sond_aufgabe_free(a);

		return;
	}
	sond_aufgabe_free(a);
	if (f->fertig)
		f->fertig(f->user_data);
	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	gtk_window_destroy(GTK_WINDOW(((Fenster*) user_data)->fenster));
}

/* vorgewählt: der erste Sachbearbeiter der Akte, sonst der Angemeldete */
static guint personen_laden(Fenster *f) {
	g_autofree gchar *eigenes = NULL;
	GPtrArray *personen = kal_sb_kuerzel_laden(f->client, &eigenes);
	SondGraphNode *akte = sond_client_load_node(f->client, f->akte_id, NULL);
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	const gchar *vorgabe = sb && sb->len ? g_ptr_array_index(sb, 0) : eigenes;
	guint wahl = 0;

	g_ptr_array_add(personen, g_strdup(KAL_ROLLE_SEKRETARIAT));
	for (guint i = 0; i < personen->len; i++) {
		gtk_string_list_append(f->namen, g_ptr_array_index(personen, i));
		if (g_strcmp0(g_ptr_array_index(personen, i), vorgabe) == 0)
			wahl = i;
	}
	if (sb)
		g_ptr_array_unref(sb);
	g_clear_object(&akte);
	g_ptr_array_unref(personen);

	return wahl;
}

static void zeile(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, nr, 1, 1);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_grid_attach(GTK_GRID(grid), feld, 1, nr, 1, 1);
}

void sond_vorlegen_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		SondVorlegenFertig fertig, gpointer user_data, GDestroyNotify frei) {
	Fenster *f = g_new0(Fenster, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *ok = gtk_button_new_with_label("Vorlegen");
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
	guint wahl = 0;

	f->client = g_object_ref(client);
	f->akte_id = akte_id;
	f->fertig = fertig;
	f->user_data = user_data;
	f->frei = frei;
	f->namen = gtk_string_list_new(NULL);
	wahl = personen_laden(f);

	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Akte vorlegen");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 420, -1);
	gtk_window_set_modal(GTK_WINDOW(f->fenster), TRUE);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(f->fenster), parent);
	g_object_set_data_full(G_OBJECT(f->fenster), "fenster", f, fenster_free);

	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_window_set_child(GTK_WINDOW(f->fenster), box);

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	f->an = gtk_drop_down_new(G_LIST_MODEL(f->namen), NULL);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(f->an), wahl);
	zeile(grid, 0, "an", f->an);
	f->text = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(f->text), "was ist zu tun? z. B. Klageerwiderung");
	zeile(grid, 1, "Stichworte", f->text);
	gtk_box_append(GTK_BOX(box), grid);

	gtk_widget_add_css_class(ok, "suggested-action");
	g_signal_connect(ok, "clicked", G_CALLBACK(on_vorlegen), f);
	g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen), f);
	gtk_box_append(GTK_BOX(leiste), ok);
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(box), leiste);

	gtk_window_present(GTK_WINDOW(f->fenster));
}
