/*
 sond (sond_notiz_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_notiz_fenster.h"

#include "sond_schriftverkehr_server.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_node.h"

typedef struct {
	SondClient *client;
	SondDokument *d;
	GtkWidget *fenster, *meldung;
	void (*fertig)(gpointer);
	gpointer data;
	GDestroyNotify frei;
} Notiz;

static void notiz_free(gpointer p) {
	Notiz *n = p;

	if (n->frei)
		n->frei(n->data);
	sond_dokument_free(n->d);
	g_object_unref(n->client);
	g_free(n);
}

static void on_erledigt(GtkButton *button, gpointer user_data) {
	Notiz *n = user_data;
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new();
	GError *error = NULL;

	if (!sond_schriftverkehr_verfuegen(n->client, n->d, aufgaben, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht erledigt: %s", grund);

		gtk_label_set_text(GTK_LABEL(n->meldung), text);
		g_clear_error(&error);

		return;
	}
	if (n->fertig)
		n->fertig(n->data);
	gtk_window_destroy(GTK_WINDOW(n->fenster));
}

static void on_schliessen(GtkButton *button, gpointer user_data) {
	gtk_window_destroy(GTK_WINDOW(((Notiz*) user_data)->fenster));
}

static GtkWidget* label_neu(const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);

	return label;
}

void sond_notiz_fenster(GtkWindow *parent, SondClient *client, SondDokument *d,
		const gchar *akte, void (*fertig)(gpointer), gpointer data, GDestroyNotify frei) {
	Notiz *n = g_new0(Notiz, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *titel = label_neu(d->betreff ? d->betreff : "");
	GtkWidget *text = label_neu(d->text ? d->text : "");
	g_autofree gchar *wann = sond_zeitpunkt_anzeige(d->datum);
	g_autofree gchar *kopf = g_strdup_printf("%s%s%s", wann, akte ? " · " : "",
			akte ? akte : "");
	g_autofree gchar *fenstertitel = g_strdup_printf("Aktenvermerk%s%s", akte ? " " : "",
			akte ? akte : "");

	n->client = g_object_ref(client);
	n->d = d;
	n->fertig = fertig;
	n->data = data;
	n->frei = frei;
	n->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(n->fenster), fenstertitel);
	gtk_window_set_default_size(GTK_WINDOW(n->fenster), 560, 360);
	if (parent) {
		gtk_window_set_transient_for(GTK_WINDOW(n->fenster), parent);
		gtk_window_set_destroy_with_parent(GTK_WINDOW(n->fenster), TRUE);
	}

	gtk_widget_add_css_class(titel, "heading");
	gtk_label_set_selectable(GTK_LABEL(text), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), text);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(box), titel);
	gtk_box_append(GTK_BOX(box), label_neu(kopf));
	gtk_box_append(GTK_BOX(box), scroll);

	n->meldung = label_neu("");
	gtk_widget_set_hexpand(n->meldung, TRUE);
	gtk_box_append(GTK_BOX(fuss), n->meldung);
	if (d->neu) {
		GtkWidget *erledigt = gtk_button_new_with_label("Erledigt");

		g_signal_connect(erledigt, "clicked", G_CALLBACK(on_erledigt), n);
		gtk_box_append(GTK_BOX(fuss), erledigt);
	}
	GtkWidget *schliessen = gtk_button_new_with_label("Schließen");

	g_signal_connect(schliessen, "clicked", G_CALLBACK(on_schliessen), n);
	gtk_box_append(GTK_BOX(fuss), schliessen);
	gtk_box_append(GTK_BOX(box), fuss);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_window_set_child(GTK_WINDOW(n->fenster), box);
	g_object_set_data_full(G_OBJECT(n->fenster), "notiz", n, notiz_free);
	gtk_window_present(GTK_WINDOW(n->fenster));
	/* sonst hat der markierbare Text den Fokus und ist ganz markiert */
	gtk_widget_grab_focus(schliessen);
	gtk_label_select_region(GTK_LABEL(text), 0, 0);
}

void sond_notiz_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		const gchar *akte, void (*fertig)(gpointer), gpointer data) {
	sond_notiz_fenster(parent, client, d, akte, fertig, data, NULL);
}

typedef struct {
	SondClient *client;
	gint64 akte_id;
	GtkWidget *fenster, *betreff, *text, *korb, *meldung;
	void (*fertig)(gpointer);
	gpointer data;
	GDestroyNotify frei;
} Neu;

static void neu_free(gpointer p) {
	Neu *n = p;

	if (n->frei)
		n->frei(n->data);
	g_object_unref(n->client);
	g_free(n);
}

/* schreibt der Sachbearbeiter der Akte selbst, muss er den Vermerk nicht vorgelegt bekommen */
static gboolean eigene_akte(SondClient *client, gint64 akte_id) {
	g_autofree gchar *eigenes = NULL;
	g_autoptr(GPtrArray) alle = kal_sb_kuerzel_laden(client, &eigenes);
	SondGraphNode *akte = eigenes ? sond_client_load_node(client, akte_id, NULL) : NULL;
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	gboolean ja = sb && g_ptr_array_find_with_equal_func(sb, eigenes, g_str_equal, NULL);

	if (sb)
		g_ptr_array_unref(sb);
	g_clear_object(&akte);

	return ja;
}

static void on_speichern(GtkButton *button, gpointer user_data) {
	Neu *n = user_data;
	GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(n->text));
	GtkTextIter von, bis;
	g_autofree gchar *betreff = g_strdup(gtk_editable_get_text(GTK_EDITABLE(n->betreff)));
	g_autofree gchar *text = NULL;
	SondDokument *d = NULL;
	GError *error = NULL;

	gtk_text_buffer_get_bounds(puffer, &von, &bis);
	text = gtk_text_buffer_get_text(puffer, &von, &bis, FALSE);
	g_strstrip(betreff);
	g_strstrip(text);
	if (!betreff[0]) {
		gtk_label_set_text(GTK_LABEL(n->meldung), "Der Betreff fehlt.");

		return;
	}

	d = sond_dokument_notiz_new(betreff, text);
	d->von_name = g_strdup(sond_client_get_user_id(n->client));
	if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(n->korb)))
		g_clear_pointer(&d->neu, g_free);
	if (!sond_schriftverkehr_eintragen(n->client, n->akte_id, d, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *meldung = g_strdup_printf("Nicht gespeichert: %s", grund);

		gtk_label_set_text(GTK_LABEL(n->meldung), meldung);
		g_clear_error(&error);
		sond_dokument_free(d);

		return;
	}
	sond_dokument_free(d);
	if (n->fertig)
		n->fertig(n->data);
	gtk_window_destroy(GTK_WINDOW(n->fenster));
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	gtk_window_destroy(GTK_WINDOW(((Neu*) user_data)->fenster));
}

void sond_notiz_fenster_neu(GtkWindow *parent, SondClient *client, gint64 akte_id,
		void (*fertig)(gpointer), gpointer data, GDestroyNotify frei) {
	Neu *n = g_new0(Neu, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *speichern = gtk_button_new_with_label("Speichern");
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");

	n->client = g_object_ref(client);
	n->akte_id = akte_id;
	n->fertig = fertig;
	n->data = data;
	n->frei = frei;
	n->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(n->fenster), "Neuer Aktenvermerk");
	gtk_window_set_default_size(GTK_WINDOW(n->fenster), 560, 420);
	if (parent) {
		gtk_window_set_transient_for(GTK_WINDOW(n->fenster), parent);
		gtk_window_set_destroy_with_parent(GTK_WINDOW(n->fenster), TRUE);
	}

	n->betreff = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(n->betreff), "Betreff");
	n->text = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(n->text), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(n->text), 6);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(n->text), 4);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), n->text);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_widget_set_vexpand(scroll, TRUE);
	n->korb = gtk_check_button_new_with_label("Dem Sachbearbeiter vorlegen");
	gtk_widget_set_tooltip_text(n->korb, "Legt den Vermerk in den Eingangskorb");
	gtk_check_button_set_active(GTK_CHECK_BUTTON(n->korb), !eigene_akte(client, akte_id));
	n->meldung = label_neu("");
	gtk_widget_set_hexpand(n->meldung, TRUE);

	g_signal_connect(speichern, "clicked", G_CALLBACK(on_speichern), n);
	g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen), n);
	gtk_box_append(GTK_BOX(fuss), n->meldung);
	gtk_box_append(GTK_BOX(fuss), speichern);
	gtk_box_append(GTK_BOX(fuss), abbrechen);
	gtk_box_append(GTK_BOX(box), n->betreff);
	gtk_box_append(GTK_BOX(box), scroll);
	gtk_box_append(GTK_BOX(box), n->korb);
	gtk_box_append(GTK_BOX(box), fuss);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_window_set_child(GTK_WINDOW(n->fenster), box);
	g_object_set_data_full(G_OBJECT(n->fenster), "neu", n, neu_free);
	gtk_window_present(GTK_WINDOW(n->fenster));
	gtk_widget_grab_focus(n->betreff);
}
