/*
 sond (sond_schriftverkehr.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_schriftverkehr.h"

#include <stdio.h>

#include "sond_dokument.h"
#include "sond_schriftverkehr_server.h"
#include "sond_schreiben_fenster.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_file_helper.h"

/* Zustand an der Seite */
typedef struct {
	GtkWidget *seite;
	GtkWidget *liste;
	SondClient *client;
	gint64 akte_id;
	gboolean aenderbar;
	GtkWidget *btn_neu, *btn_oeffnen;
} Stand;

static void stand_free(gpointer data) {
	Stand *s = data;

	g_clear_object(&s->client);
	g_free(s);
}

static Stand* stand(GtkWidget *seite) {
	return g_object_get_data(G_OBJECT(seite), "stand");
}

static void knoepfe_aktualisieren(Stand *s) {
	gtk_widget_set_sensitive(s->btn_neu, s->aenderbar && s->akte_id > 0);
	gtk_widget_set_sensitive(s->btn_oeffnen,
			gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste)) != NULL);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	knoepfe_aktualisieren(user_data);
}

static GtkWindow* fenster_von(Stand *s) {
	GtkRoot *root = gtk_widget_get_root(s->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

void sond_schriftverkehr_datei_oeffnen(GtkWindow *parent, SondClient *client, guint lfd_nr,
		guint year, const gchar *datei) {
	g_autofree gchar *root = NULL, *name = NULL, *dir = NULL, *pfad = NULL;
	GError *error = NULL;

	if (!datei)
		return;
	root = sond_client_find_seadrive_root(client, &error);
	if (root) {
		name = sond_akten_library_name(lfd_nr, year);
		dir = sond_import_find_library_dir(root, name, &error);
	}
	if (dir)
		pfad = g_build_filename(dir, datei, NULL);
	if (!pfad || !sond_exists(pfad)) {
		g_autofree gchar *text = g_strdup_printf("Datei nicht erreichbar: %s",
				error ? error->message : datei);
		GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}

	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, parent, NULL, NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

static void datei_oeffnen(Stand *s, const gchar *datei) {
	guint lfd_nr = 0, year = 0;

	if (sond_client_get_current_akte(s->client, &lfd_nr, &year))
		sond_schriftverkehr_datei_oeffnen(fenster_von(s), s->client, lfd_nr, year, datei);
}

static void zeile_oeffnen(Stand *s, GtkListBoxRow *row) {
	if (row)
		datei_oeffnen(s, g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "datei"));
}

static void on_oeffnen(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;

	zeile_oeffnen(s, gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste)));
}

/* Doppelklick oder Eingabetaste */
static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	zeile_oeffnen(user_data, row);
}

static GtkWidget* spalte(const gchar *text, gint zeichen, gboolean dehnen) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(label, dehnen);

	return label;
}

static void hinweis(Stand *s, const gchar *text) {
	GtkWidget *label = gtk_label_new(text);
	GtkWidget *row = gtk_list_box_row_new();

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_widget_set_margin_start(label, 6);
	gtk_widget_add_css_class(label, "dim-label");
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
	gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
	gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
	gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
}

static void zeile_anhaengen(Stand *s, const SondDokument *d, GPtrArray *punkte) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = NULL;
	guint j = 0, m = 0, t = 0;

	if (d->datum && sscanf(d->datum, "%4u-%2u-%2u", &j, &m, &t) == 3)
		datum = g_strdup_printf("%02u.%02u.%04u", t, m, j);
	gtk_box_append(GTK_BOX(box), spalte(datum ? datum : "", 10, FALSE));
	/* bei Eingängen der Weg */
	const gchar *art = d->art ? d->art : d->weg;

	gtk_box_append(GTK_BOX(box), spalte(art ? art : "", 12, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(d->betreff ? d->betreff : "", 30, TRUE));
	/* bei Eingängen der Absender */
	gboolean eingang = g_strcmp0(d->richtung, "eingang") == 0;
	const gchar *wer = eingang ? d->von_name : d->an_name;
	g_autofree gchar *mit = wer ? g_strconcat(eingang ? "von " : "an ", wer, NULL) : NULL;

	gtk_box_append(GTK_BOX(box), spalte(mit ? mit : "", 30, FALSE));
	const gchar *stand = d->korb ? "zu verfügen" : d->stand;

	gtk_box_append(GTK_BOX(box), spalte(stand ? stand : "", 12, FALSE));
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	g_autofree gchar *alle = d->dateien ? g_strjoinv("\n", d->dateien) : NULL;

	gtk_widget_set_tooltip_text(box, alle);
	g_object_set_data_full(G_OBJECT(box), "datei",
			g_strdup(d->dateien ? d->dateien[0] : NULL), g_free);
	if (!d->verfuegt_am) {
		gtk_list_box_append(GTK_LIST_BOX(s->liste), box);

		return;
	}

	/* darunter der Verfügungsvermerk */
	GtkWidget *beide = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	g_autofree gchar *tag = kal_datum_anzeige(d->verfuegt_am);
	GString *vermerk = g_string_new(NULL);
	GtkWidget *label = NULL;

	g_string_append_printf(vermerk, "Verfügt %s%s%s:", tag, d->verfuegt_von ? " von " : "",
			d->verfuegt_von ? d->verfuegt_von : "");
	for (guint i = 0; punkte && i < punkte->len; i++) {
		g_autofree gchar *text = sond_verfuegung_text(g_ptr_array_index(punkte, i));

		g_string_append_printf(vermerk, "%s %s", i ? ";" : "", text);
	}
	label = gtk_label_new(vermerk->str);
	g_string_free(vermerk, TRUE);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_widget_set_margin_start(label, 24);
	gtk_widget_add_css_class(label, "dim-label");
	gtk_box_append(GTK_BOX(beide), box);
	gtk_box_append(GTK_BOX(beide), label);
	/* die Datei steht an dem, was die Zeile hält */
	g_object_set_data_full(G_OBJECT(beide), "datei",
			g_strdup(d->dateien ? d->dateien[0] : NULL), g_free);
	gtk_list_box_append(GTK_LIST_BOX(s->liste), beide);
}

void sond_schriftverkehr_laden(GtkWidget *seite, SondClient *client, gint64 akte_id) {
	Stand *s = stand(seite);
	GError *error = NULL;
	GPtrArray *liste = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	g_set_object(&s->client, client);
	s->akte_id = 0;
	knoepfe_aktualisieren(s);
	if (akte_id <= 0)
		return;

	liste = sond_schriftverkehr_liste(client, akte_id, &error);
	if (!liste) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Schriftverkehr nicht geladen: %s", grund);

		hinweis(s, text);
		g_clear_error(&error);

		return;
	}
	s->akte_id = akte_id;
	if (!liste->len)
		hinweis(s, "Keine Schreiben");
	/* ohne die Punkte steht wenigstens "Verfügt am ..." da */
	GHashTable *verfuegungen = sond_schriftverkehr_verfuegungen(client, liste, NULL);

	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);

		zeile_anhaengen(s, d, verfuegungen ? g_hash_table_lookup(verfuegungen, &d->id) : NULL);
	}
	if (verfuegungen)
		g_hash_table_destroy(verfuegungen);
	g_ptr_array_unref(liste);
	knoepfe_aktualisieren(s);
}

typedef struct {
	GtkWidget *seite;
	gint64 akte_id;
} Nachladen;

static void nachladen_free(gpointer data) {
	Nachladen *n = data;

	g_object_unref(n->seite);
	g_free(n);
}

static void nachladen(gpointer data) {
	Nachladen *n = data;
	Stand *s = stand(n->seite);

	/* die Akte kann inzwischen gewechselt haben */
	if (s->akte_id == n->akte_id)
		sond_schriftverkehr_laden(n->seite, s->client, n->akte_id);
}

static void on_neu(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;
	Nachladen *n = g_new0(Nachladen, 1);

	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;
	sond_schreiben_fenster_zeigen(fenster_von(s), s->client, s->akte_id, 0, NULL, nachladen, n,
			nachladen_free);
}

/* beim Anzeigen neu laden: im Bereich "Eingang" kann verfügt worden sein */
static void on_map(GtkWidget *seite, gpointer user_data) {
	Stand *s = user_data;

	if (s->akte_id > 0)
		sond_schriftverkehr_laden(seite, s->client, s->akte_id);
}

GtkWidget* sond_schriftverkehr_new(void) {
	Stand *s = g_new0(Stand, 1);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	s->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	s->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
	g_signal_connect(s->liste, "selected-rows-changed", G_CALLBACK(on_auswahl), s);
	g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_aktiviert), s);

	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 140);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(s->seite), scroll);

	s->btn_neu = gtk_button_new_with_label("Neues Schreiben");
	s->btn_oeffnen = gtk_button_new_with_label("Öffnen");
	g_signal_connect(s->btn_neu, "clicked", G_CALLBACK(on_neu), s);
	g_signal_connect(s->btn_oeffnen, "clicked", G_CALLBACK(on_oeffnen), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_neu);
	gtk_box_append(GTK_BOX(leiste), s->btn_oeffnen);
	gtk_box_append(GTK_BOX(s->seite), leiste);

	g_object_set_data_full(G_OBJECT(s->seite), "stand", s, stand_free);
	g_signal_connect(s->seite, "map", G_CALLBACK(on_map), s);
	knoepfe_aktualisieren(s);

	return s->seite;
}

void sond_schriftverkehr_set_aenderbar(GtkWidget *seite, gboolean aenderbar) {
	Stand *s = stand(seite);

	s->aenderbar = aenderbar;
	knoepfe_aktualisieren(s);
}

/* ---------------------------------------------------------------------------------------- */
/* Verwaltung                                                                               */

typedef struct {
	SondClient *client;
	GtkWidget *bibliothek;
	GtkWidget *status;
	gboolean geladen;
} Einstellung;

static void einstellung_free(gpointer data) {
	Einstellung *e = data;

	g_object_unref(e->client);
	g_free(e);
}

static void on_einstellung_zeigen(GtkWidget *widget, gpointer user_data) {
	Einstellung *e = user_data;
	GError *error = NULL;
	g_autofree gchar *name = sond_schriftverkehr_bibliothek(e->client, &error);

	e->geladen = name != NULL;
	if (name)
		gtk_editable_set_text(GTK_EDITABLE(e->bibliothek), name);
	gtk_label_set_text(GTK_LABEL(e->status), name ? "" :
			error ? error->message : "nicht geladen");
	g_clear_error(&error);
}

static void on_einstellung_speichern(GtkButton *button, gpointer user_data) {
	Einstellung *e = user_data;
	g_autofree gchar *name = g_strstrip(g_strdup(
			gtk_editable_get_text(GTK_EDITABLE(e->bibliothek))));
	GError *error = NULL;

	if (!e->geladen)
		return;
	if (!name[0])
		gtk_label_set_text(GTK_LABEL(e->status), "Die Bibliothek braucht einen Namen.");
	else if (sond_schriftverkehr_bibliothek_speichern(e->client, name, &error))
		gtk_label_set_text(GTK_LABEL(e->status), "Gespeichert.");
	else
		gtk_label_set_text(GTK_LABEL(e->status), error ? error->message : "nicht gespeichert");
	g_clear_error(&error);
}

GtkWidget* sond_schriftverkehr_einstellungen_seite_new(SondClient *client) {
	Einstellung *e = g_new0(Einstellung, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *speichern = gtk_button_new_with_label("Speichern");
	GtkWidget *hinweis_text = gtk_label_new("Die Briefvorlagen (.ott) liegen im Ordner \"Vorlagen\" "
			"dieser Bibliothek.");

	e->client = g_object_ref(client);
	e->bibliothek = gtk_entry_new();
	e->status = gtk_label_new("");

	gtk_box_append(GTK_BOX(zeile), gtk_label_new("Seafile-Bibliothek"));
	gtk_widget_set_hexpand(e->bibliothek, TRUE);
	gtk_box_append(GTK_BOX(zeile), e->bibliothek);
	gtk_box_append(GTK_BOX(box), zeile);
	gtk_label_set_xalign(GTK_LABEL(hinweis_text), 0.0f);
	gtk_widget_add_css_class(hinweis_text, "dim-label");
	gtk_box_append(GTK_BOX(box), hinweis_text);

	gtk_widget_set_halign(speichern, GTK_ALIGN_START);
	g_signal_connect(speichern, "clicked", G_CALLBACK(on_einstellung_speichern), e);
	gtk_box_append(GTK_BOX(box), speichern);
	gtk_label_set_xalign(GTK_LABEL(e->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(e->status), TRUE);
	gtk_box_append(GTK_BOX(box), e->status);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);

	g_signal_connect(box, "map", G_CALLBACK(on_einstellung_zeigen), e);
	g_object_set_data_full(G_OBJECT(box), "einstellung", e, einstellung_free);

	return box;
}
