/*
 sond (sond_auftrag_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_auftrag_fenster.h"

#include "sond_aufgabe_server.h"
#include "sond_auftrag_maske.h"
#include "../kalender/sond_kalender_hilfen.h"

typedef struct {
	SondClient *client;
	SondAuftragMaske *maske;
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
	GtkWidget *fenster, *status;
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	if (f->frei)
		f->frei(f->user_data);
	sond_auftrag_maske_free(f->maske);
	g_clear_object(&f->client);
	g_free(f);
}

static void fehler(Fenster *f, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	gtk_label_set_text(GTK_LABEL(f->status), text);
	g_clear_error(error);
}

static void on_erteilen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_aufgabe_free);
	const gchar *grund = NULL;
	GError *error = NULL;
	guint angelegt = 0;

	if (!sond_auftrag_maske_sammeln(f->maske, aufgaben, &grund)) {
		gtk_label_set_text(GTK_LABEL(f->status), grund);

		return;
	}
	if (!aufgaben->len) {
		gtk_label_set_text(GTK_LABEL(f->status), "Es ist noch kein Auftrag eingetragen.");

		return;
	}
	if (!sond_auftrag_maske_ablegen(f->maske, aufgaben, &error)) {
		fehler(f, "Tondatei nicht abgelegt", &error);

		return;
	}
	while (angelegt < aufgaben->len
			&& sond_aufgabe_anlegen(f->client, g_ptr_array_index(aufgaben, angelegt), &error))
		angelegt++;
	if (angelegt < aufgaben->len) {
		g_autofree gchar *was = g_strdup_printf("%u von %u angelegt", angelegt,
				aufgaben->len);

		fehler(f, was, &error);
		gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);

		return;
	}
	if (f->fertig)
		f->fertig(f->user_data);
	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

void sond_auftrag_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		guint lfd_nr, guint year, gint64 dokument_id, const gchar *titel, gboolean pdf,
		void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei) {
	Fenster *f = g_new0(Fenster, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *ok = gtk_button_new_with_label("Erteilen");
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
	GtkWidget *label = gtk_label_new(titel);

	f->client = g_object_ref(client);
	f->fertig = fertig;
	f->user_data = user_data;
	f->frei = frei;
	f->maske = sond_auftrag_maske_new(client, akte_id, lfd_nr, year, dokument_id);
	if (!pdf)
		sond_auftrag_maske_ohne_durchschrift(f->maske);

	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(box), label);
	gtk_box_append(GTK_BOX(box), sond_auftrag_maske_widget(f->maske));

	f->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->status), TRUE);
	gtk_box_append(GTK_BOX(box), f->status);

	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	gtk_widget_add_css_class(ok, "suggested-action");
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(leiste), ok);
	gtk_box_append(GTK_BOX(box), leiste);

	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Auftrag");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 760, -1);
	gtk_window_set_modal(GTK_WINDOW(f->fenster), TRUE);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(f->fenster), parent);
	gtk_window_set_child(GTK_WINDOW(f->fenster), box);
	g_object_set_data_full(G_OBJECT(f->fenster), "fenster", f, fenster_free);
	g_signal_connect(ok, "clicked", G_CALLBACK(on_erteilen), f);
	g_signal_connect_swapped(abbrechen, "clicked", G_CALLBACK(gtk_window_destroy), f->fenster);
	/* gleich eine Zeile anbieten */
	sond_auftrag_maske_zeile(f->maske);
	gtk_window_present(GTK_WINDOW(f->fenster));
}
