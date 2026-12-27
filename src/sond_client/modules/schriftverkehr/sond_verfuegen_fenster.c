/*
 sond (sond_verfuegen_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_verfuegen_fenster.h"

#include <string.h>

#include "sond_schriftverkehr.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../kalender/sond_kalender_frist.h"
#include "../vorrat/sond_auftrag_maske.h"

typedef struct {
	GtkWidget *fenster;
	SondClient *client;
	SondDokument *d;
	gint64 akte_id;
	guint lfd_nr, year;
	SondVerfuegenFertig fertig;
	gpointer fertig_data;

	GPtrArray *personen;    /* Kürzel, dann Sekretariat */
	GtkStringList *namen;   /* dieselben für die Auswahllisten */
	GtkWidget *schrank, *vorlegen;
	GtkWidget *vorlegen_an, *stichworte;
	SondAuftragMaske *auftraege;
	GtkWidget *wiedervorlage, *frist;   /* von den Kalenderfenstern angehakt */
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	g_clear_object(&f->client);
	sond_dokument_free(f->d);
	g_ptr_array_unref(f->personen);
	sond_auftrag_maske_free(f->auftraege);
	g_clear_object(&f->namen);
	g_free(f);
}

static void meldung(GtkWindow *parent, const gchar *text, const gchar *detail) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	if (detail)
		gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
}

static void on_datei(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	sond_schriftverkehr_datei_oeffnen(GTK_WINDOW(f->fenster), f->client, f->lfd_nr, f->year,
			g_object_get_data(G_OBJECT(button), "datei"));
}

static void on_wiedervorlage_fertig(gpointer user_data) {
	gtk_check_button_set_active(GTK_CHECK_BUTTON(((Fenster*) user_data)->wiedervorlage), TRUE);
}

static void on_frist_fertig(gpointer user_data) {
	gtk_check_button_set_active(GTK_CHECK_BUTTON(((Fenster*) user_data)->frist), TRUE);
}

static void on_wiedervorlage(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	kalender_wvfrist_dialog(GTK_WINDOW(f->fenster), f->client, 0, FALSE, f->akte_id,
			on_wiedervorlage_fertig, f);
}

static void on_frist(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	kalender_wvfrist_dialog(GTK_WINDOW(f->fenster), f->client, 0, TRUE, f->akte_id,
			on_frist_fertig, f);
}

/* das Kürzel bzw. "Sekretariat" der Auswahl @dd */
static const gchar* person(const Fenster *f, GtkWidget *dd) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));

	return i < f->personen->len ? g_ptr_array_index(f->personen, i) : SOND_VERFUEGUNG_SEKRETARIAT;
}

static gboolean an(GtkWidget *check) {
	return gtk_check_button_get_active(GTK_CHECK_BUTTON(check));
}

/* die Eingaben als Punkte und Aufgaben; bei ungültiger Eingabe FALSE (dann ist gemeldet) */
static gboolean sammeln(Fenster *f, GPtrArray *punkte, GPtrArray *aufgaben) {
	const gchar *fehler = NULL;

	if (an(f->schrank))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_SCHRANK, NULL));
	else {
		SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, person(f, f->vorlegen_an));
		const gchar *text = gtk_editable_get_text(GTK_EDITABLE(f->stichworte));

		a->akte_id = f->akte_id;
		a->text = text[0] ? g_strdup(text) : NULL;
		g_ptr_array_add(aufgaben, a);
	}
	sond_auftrag_maske_sammeln(f->auftraege, aufgaben, &fehler);
	if (an(f->wiedervorlage))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_WIEDERVORLAGE, NULL));
	if (an(f->frist))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_FRIST, NULL));
	if (fehler)
		meldung(GTK_WINDOW(f->fenster), fehler, NULL);

	return !fehler;
}

static void on_verfuegen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	g_autoptr(GPtrArray) punkte = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_verfuegung_free);
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_aufgabe_free);
	GError *error = NULL;

	if (!sammeln(f, punkte, aufgaben))
		return;
	if (!sond_auftrag_maske_ablegen(f->auftraege, aufgaben, &error)
			|| !sond_schriftverkehr_verfuegen(f->client, f->d, punkte, aufgaben, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung(GTK_WINDOW(f->fenster), "Nicht verfügt", grund);
		g_clear_error(&error);

		return;
	}
	if (f->fertig)
		f->fertig(f->fertig_data);
	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	gtk_window_destroy(GTK_WINDOW(((Fenster*) user_data)->fenster));
}

static GtkWidget* text_links(const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);

	return label;
}

/* Auswahl der Personen, vorgewählt @vorgabe (Kürzel oder "Sekretariat") */
static GtkWidget* person_auswahl(Fenster *f, const gchar *vorgabe) {
	GtkWidget *dd = gtk_drop_down_new(G_LIST_MODEL(g_object_ref(f->namen)), NULL);

	for (guint i = 0; vorgabe && i < f->personen->len; i++)
		if (g_strcmp0(g_ptr_array_index(f->personen, i), vorgabe) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), i);

	return dd;
}

/* was beim Import zu den Fristen vermerkt wurde */
static GtkWidget* fristen_vermerk(const SondDokument *d) {
	g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->fristen_geprueft_am,
			d->fristen_geprueft_zeit);
	g_autofree gchar *text = d->fristen_geprueft_am ?
			g_strdup_printf("Auf Fristen geprüft am %s", tag) :
			g_strdup("Nicht auf Fristen geprüft");
	GtkWidget *label = text_links(text);

	if (!d->fristen_geprueft_am)
		gtk_widget_add_css_class(label, "error");

	return label;
}

/* Haken, den das Kalenderfenster setzt, und der Knopf dorthin */
static GtkWidget* kalender_zeile(Fenster *f, GtkWidget *grid, gint reihe, const gchar *titel,
		const gchar *knopf, GCallback cb) {
	GtkWidget *check = gtk_check_button_new_with_label(titel);
	GtkWidget *button = gtk_button_new_with_label(knopf);

	gtk_widget_set_sensitive(check, FALSE);
	gtk_widget_set_sensitive(button, f->akte_id > 0);
	g_signal_connect(button, "clicked", cb, f);
	gtk_grid_attach(GTK_GRID(grid), check, 0, reihe, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), button, 1, reihe, 1, 1);

	return check;
}

void sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year, const gchar *akte_text,
		SondVerfuegenFertig fertig, gpointer user_data) {
	Fenster *f = g_new0(Fenster, 1);
	g_autofree gchar *eigenes = NULL;
	g_autofree gchar *kopfzeile = NULL;
	g_autofree gchar *datum = NULL;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gint r = 0;

	f->client = g_object_ref(client);
	f->d = d;
	f->akte_id = akte_id;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->fertig = fertig;
	f->fertig_data = user_data;
	f->personen = kal_sb_kuerzel_laden(client, &eigenes);
	g_ptr_array_add(f->personen, g_strdup(SOND_VERFUEGUNG_SEKRETARIAT));
	f->namen = gtk_string_list_new(NULL);
	for (guint i = 0; i < f->personen->len; i++)
		gtk_string_list_append(f->namen, g_ptr_array_index(f->personen, i));
	f->auftraege = sond_auftrag_maske_new(client, akte_id, lfd_nr, year, d->id);

	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Verfügen");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 620, -1);
	gtk_window_set_modal(GTK_WINDOW(f->fenster), TRUE);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(f->fenster), parent);
	g_object_set_data_full(G_OBJECT(f->fenster), "fenster", f, fenster_free);

	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_window_set_child(GTK_WINDOW(f->fenster), box);

	datum = sond_zeitpunkt_anzeige(d->datum, d->zeit);
	kopfzeile = g_strdup_printf("%s\nEingang %s%s%s%s%s", akte_text ? akte_text : "ohne Akte",
			datum, d->weg ? ", " : "", d->weg ? d->weg : "",
			d->von_name ? ", von " : "", d->von_name ? d->von_name : "");
	gtk_box_append(GTK_BOX(box), text_links(kopfzeile));

	for (guint i = 0; d->dateien && d->dateien[i]; i++) {
		GtkWidget *datei = gtk_button_new_with_label(d->dateien[i]);

		gtk_widget_set_halign(datei, GTK_ALIGN_START);
		gtk_widget_set_tooltip_text(datei, "Öffnen");
		gtk_widget_set_sensitive(datei, akte_id > 0);
		g_object_set_data_full(G_OBJECT(datei), "datei", g_strdup(d->dateien[i]), g_free);
		g_signal_connect(datei, "clicked", G_CALLBACK(on_datei), f);
		gtk_box_append(GTK_BOX(box), datei);
	}
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

	gtk_box_append(GTK_BOX(box), fristen_vermerk(d));

	/* wohin die Akte geht */
	GtkWidget *wohin = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	f->schrank = gtk_check_button_new_with_label("in den Schrank");
	f->vorlegen = gtk_check_button_new_with_label("vorlegen an");
	gtk_check_button_set_group(GTK_CHECK_BUTTON(f->vorlegen), GTK_CHECK_BUTTON(f->schrank));
	gtk_check_button_set_active(GTK_CHECK_BUTTON(f->schrank), TRUE);
	gtk_widget_set_sensitive(f->vorlegen, akte_id > 0);
	f->vorlegen_an = person_auswahl(f, eigenes);
	f->stichworte = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(f->stichworte),
			"was ist zu tun? z. B. Klageerwiderung");
	gtk_widget_set_hexpand(f->stichworte, TRUE);
	gtk_box_append(GTK_BOX(wohin), gtk_label_new("Akte:"));
	gtk_box_append(GTK_BOX(wohin), f->schrank);
	gtk_box_append(GTK_BOX(wohin), f->vorlegen);
	gtk_box_append(GTK_BOX(wohin), f->vorlegen_an);
	gtk_box_append(GTK_BOX(wohin), f->stichworte);
	gtk_box_append(GTK_BOX(box), wohin);
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

	gtk_box_append(GTK_BOX(box), sond_auftrag_maske_widget(f->auftraege));
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	f->wiedervorlage = kalender_zeile(f, grid, r++, "Wiedervorlage", "Anlegen …",
			G_CALLBACK(on_wiedervorlage));
	f->frist = kalender_zeile(f, grid, r++, "Frist", "Anlegen …", G_CALLBACK(on_frist));
	gtk_box_append(GTK_BOX(box), grid);

	GtkWidget *ok = gtk_button_new_with_label("Verfügen");
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");

	gtk_widget_add_css_class(ok, "suggested-action");
	g_signal_connect(ok, "clicked", G_CALLBACK(on_verfuegen), f);
	g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen), f);
	gtk_box_append(GTK_BOX(leiste), ok);
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(box), leiste);

	gtk_window_present(GTK_WINDOW(f->fenster));
}
