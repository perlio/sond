/*
 sond (sond_durchschrift.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_durchschrift.h"

#include <string.h>

#include "sond_ausgang_fenster.h"
#include "sond_email_fenster.h"
#include "sond_schreiben_fenster.h"
#include "sond_schriftverkehr_server.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_file_helper.h"

#define VORLAGE_EMAIL_DURCHSCHRIFT "E-Mail Durchschrift.txt"

static const gchar *MAILTEXT =
		"{{anrede}}\n\nanbei erhalten Sie zur Kenntnisnahme eine Durchschrift {{schreiben}}.\n\n"
		"Mit freundlichen Grüßen\n";

static void melden(GtkWindow *parent, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s: %s", was, grund);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
	g_clear_error(error);
}

/* "des hier am ... eingegangenen Schreibens (Absender)" bzw. "unseres Schreibens an ..." */
static gchar* schreiben_nennen(const SondDokument *o) {
	g_autofree gchar *tag = o->datum ? sond_zeitpunkt_anzeige(o->datum) : g_strdup("");
	const gchar *an = o->empfaenger && o->empfaenger->len ?
			((SondEmpfaenger*) g_ptr_array_index(o->empfaenger, 0))->name : NULL;

	if (strlen(tag) > 10)   /* ohne Uhrzeit */
		tag[10] = '\0';
	if (g_strcmp0(o->richtung, "eingang") == 0)
		return g_strdup_printf("des hier am %s eingegangenen Schreibens%s%s%s", tag,
				o->von_name ? " (" : "", o->von_name ? o->von_name : "",
				o->von_name ? ")" : "");

	return g_strdup_printf("unseres Schreibens%s%s vom %s", an ? " an " : "", an ? an : "", tag);
}

/* Vorlage für den Mailtext; fehlt sie, wird sie angelegt (g_free) */
static gchar* mail_vorlage(const gchar *vorlagen_dir) {
	g_autofree gchar *pfad = NULL;
	gchar *text = NULL;

	if (!vorlagen_dir)
		return g_strdup(MAILTEXT);
	pfad = g_build_filename(vorlagen_dir, VORLAGE_EMAIL_DURCHSCHRIFT, NULL);
	if (g_file_get_contents(pfad, &text, NULL, NULL) && g_utf8_validate(text, -1, NULL))
		return text;
	g_free(text);
	if (!sond_exists(pfad) && sond_mkdir_with_parents(vorlagen_dir, NULL))
		g_file_set_contents(pfad, MAILTEXT, -1, NULL);

	return g_strdup(MAILTEXT);
}

gchar* sond_durchschrift_mailtext(const gchar *vorlagen_dir, const gchar *anrede,
		const SondDokument *original) {
	g_autofree gchar *vorlage = mail_vorlage(vorlagen_dir);
	g_autofree gchar *was = schreiben_nennen(original);
	GString *text = g_string_new(vorlage);

	g_string_replace(text, "{{anrede}}",
			anrede && anrede[0] ? anrede : "Sehr geehrte Damen und Herren,", 0);
	g_string_replace(text, "{{schreiben}}", was, 0);

	return g_string_free(text, FALSE);
}

/* ---- das Fenster "Durchschrift" ------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	gint64 akte_id, dokument_id;
	GArray *kontakte;
	GtkWidget *fenster, *an;
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
} Durchschrift;

static void durchschrift_free(gpointer data) {
	Durchschrift *w = data;

	if (w->frei)
		w->frei(w->user_data);
	g_clear_object(&w->client);
	g_array_unref(w->kontakte);
	g_free(w);
}

static gint64 gewaehlt(Durchschrift *w) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->an));

	return i < w->kontakte->len ? g_array_index(w->kontakte, gint64, i) : 0;
}

/* die E-Mail ist ausgefüllt und wird nur noch gesendet */
static void on_email(GtkButton *button, gpointer user_data) {
	Durchschrift *w = user_data;
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(w->fenster));
	gint64 an_id = gewaehlt(w);
	void (*fertig)(gpointer) = w->fertig;
	gpointer data = w->user_data;
	GDestroyNotify frei = w->frei;

	/* die Aufrufe gehen an das E-Mail-Fenster über */
	w->fertig = NULL;
	w->frei = NULL;
	sond_email_fenster_durchschrift(parent, w->client, w->akte_id, an_id, w->dokument_id,
			fertig, data, frei);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
}

/* Anschreiben anlegen und gleich ausfertigen; gedruckt und versandt wird aus dem "Ausgang" */
static void on_post(GtkButton *button, gpointer user_data) {
	Durchschrift *w = user_data;
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(w->fenster));
	GError *error = NULL;
	SondDokument *original = sond_schriftverkehr_laden_dokument(w->client, w->dokument_id,
			&error);
	SondDokument *brief = NULL;
	g_autofree gchar *pfad = NULL;
	gint64 neu_id = 0;

	if (original)
		pfad = sond_schreiben_durchschrift(w->client, w->akte_id, gewaehlt(w), original,
				&neu_id, &error);
	if (pfad)
		brief = sond_schriftverkehr_laden_dokument(w->client, neu_id, &error);
	sond_dokument_free(original);
	if (!brief) {
		melden(GTK_WINDOW(w->fenster), pfad ?
				"Das Anschreiben liegt als Entwurf in der E-Akte, ist aber nicht ausgefertigt" :
				"Kein Anschreiben angelegt", &error);

		return;
	}
	if (w->fertig)
		w->fertig(w->user_data);    /* der Entwurf ist schon da */
	sond_ausfertigen_fenster_zeigen(parent, w->client, brief, w->akte_id, w->fertig,
			w->user_data, w->frei);
	w->fertig = NULL;
	w->frei = NULL;
	gtk_window_destroy(GTK_WINDOW(w->fenster));
}

void sond_durchschrift_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 dokument_id, void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei) {
	Durchschrift *w = g_new0(Durchschrift, 1);
	GError *error = NULL;
	SondDokument *d = sond_schriftverkehr_laden_dokument(client, dokument_id, &error);
	GPtrArray *kanten = d ? sond_client_load_edges(client, akte_id, "Beteiligter", FALSE,
			&error) : NULL;
	GtkStringList *namen = gtk_string_list_new(NULL);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
	GtkWidget *post = gtk_button_new_with_label("Per Post");
	GtkWidget *email = gtk_button_new_with_label("Per E-Mail");
	GtkWidget *titel = NULL;
	guint mandant = 0;
	gboolean gefunden = FALSE;

	w->client = g_object_ref(client);
	w->akte_id = akte_id;
	w->dokument_id = dokument_id;
	w->fertig = fertig;
	w->user_data = user_data;
	w->frei = frei;
	w->kontakte = g_array_new(FALSE, FALSE, sizeof(gint64));
	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		g_autofree gchar *name = kontakt_wert(en->node, "name");
		g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
		g_autofree gchar *eintrag = g_strconcat(rolle, rolle[0] ? ": " : "", vorname,
				vorname[0] ? " " : "", name, NULL);
		gint64 id = sond_graph_node_get_id(en->node);

		if (!gefunden && g_str_has_prefix(rolle, "Mandant")) {
			mandant = w->kontakte->len;
			gefunden = TRUE;
		}
		g_array_append_val(w->kontakte, id);
		gtk_string_list_append(namen, eintrag);
	}
	g_clear_pointer(&kanten, g_ptr_array_unref);
	if (!d || !sond_dokument_pdf(d) || !w->kontakte->len) {
		if (!error)
			g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
					d && sond_dokument_pdf(d) ? "Die Akte hat keine Beteiligten." :
					"Das Dokument hat keine PDF-Datei.");
		melden(parent, "Durchschrift nicht möglich", &error);
		sond_dokument_free(d);
		g_object_unref(namen);
		g_object_ref_sink(box);
		g_object_unref(box);
		g_object_ref_sink(zeile);
		g_object_unref(zeile);
		g_object_ref_sink(leiste);
		g_object_unref(leiste);
		g_object_ref_sink(abbrechen);
		g_object_unref(abbrechen);
		g_object_ref_sink(post);
		g_object_unref(post);
		g_object_ref_sink(email);
		g_object_unref(email);
		durchschrift_free(w);

		return;
	}

	w->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(w->fenster), "Durchschrift");
	gtk_window_set_default_size(GTK_WINDOW(w->fenster), 460, -1);
	gtk_window_set_modal(GTK_WINDOW(w->fenster), TRUE);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(w->fenster), parent);
	g_object_set_data_full(G_OBJECT(w->fenster), "daten", w, durchschrift_free);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_window_set_child(GTK_WINDOW(w->fenster), box);

	titel = gtk_label_new(sond_dokument_titel(d));
	gtk_label_set_xalign(GTK_LABEL(titel), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(titel), TRUE);
	gtk_widget_add_css_class(titel, "heading");
	gtk_box_append(GTK_BOX(box), titel);
	sond_dokument_free(d);

	w->an = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(w->an), mandant);
	gtk_widget_set_hexpand(w->an, TRUE);
	gtk_box_append(GTK_BOX(zeile), gtk_label_new("an"));
	gtk_box_append(GTK_BOX(zeile), w->an);
	gtk_box_append(GTK_BOX(box), zeile);

	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	gtk_widget_add_css_class(email, "suggested-action");
	g_signal_connect_swapped(abbrechen, "clicked", G_CALLBACK(gtk_window_destroy), w->fenster);
	g_signal_connect(post, "clicked", G_CALLBACK(on_post), w);
	g_signal_connect(email, "clicked", G_CALLBACK(on_email), w);
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(leiste), post);
	gtk_box_append(GTK_BOX(leiste), email);
	gtk_box_append(GTK_BOX(box), leiste);
	gtk_window_present(GTK_WINDOW(w->fenster));
}
