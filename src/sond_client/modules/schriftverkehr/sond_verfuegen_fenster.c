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

#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_eingang_zettel.h"
#include "sond_verfuegen_fenster.h"

#include <string.h>

#include "sond_schriftverkehr.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../vorrat/sond_bearbeiten_fenster.h"

/* der Anlass "neuer Eingang" im Fenster "Akte bearbeiten" */
typedef struct {
	SondClient *client;
	SondBearbeiten *b;
	SondDokument *d;
	gint64 akte_id;
	guint lfd_nr, year;
	SondVerfuegenFertig fertig;
	gpointer fertig_data;

	GtkWidget *kenntnis, *kenntnis_am;  /* EB noch offen, sonst NULL */
	GtkWidget *eb_abgeben;              /* bei EB, sonst NULL */
} Eingang;

static void eingang_free(gpointer data) {
	Eingang *f = data;

	g_clear_object(&f->client);
	sond_dokument_free(f->d);
	g_free(f);
}

static void on_datei(GtkButton *button, gpointer user_data) {
	Eingang *f = user_data;

	sond_schriftverkehr_datei_oeffnen(sond_bearbeiten_fenster(f->b), f->client, f->lfd_nr,
			f->year, g_object_get_data(G_OBJECT(button), "datei"));
}

static GtkWidget* text_links(const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);

	return label;
}

/* der Zustelltag, auch der gerade eingetragene (g_free); NULL: keiner */
static gchar* zugestellt(gpointer user_data) {
	const Eingang *f = user_data;
	gchar *iso = NULL;

	if (!f->kenntnis)
		return g_strdup(f->d->zugestellt_am);
	if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(f->kenntnis))
			|| !sond_eingang_datum_parse(
					gtk_editable_get_text(GTK_EDITABLE(f->kenntnis_am)), &iso))
		return NULL;

	return iso;
}

static gboolean an(GtkWidget *check) {
	return gtk_check_button_get_active(GTK_CHECK_BUTTON(check));
}

static gboolean verfuegen(SondBearbeiten *b, GPtrArray *aufgaben, gpointer user_data,
		GError **error) {
	Eingang *f = user_data;
	g_autofree gchar *tag = zugestellt(f);

	if (f->kenntnis && an(f->kenntnis)) {
		g_autofree gchar *heute = sond_eingang_datum_heute();

		if (!tag || strcmp(tag, heute) > 0) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Das Datum der Kenntnisnahme ist nicht lesbar oder liegt in der Zukunft.");

			return FALSE;
		}
	}
	if (f->eb_abgeben && an(f->eb_abgeben)) {
		SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, SOND_VERFUEGUNG_SEKRETARIAT);

		a->akte_id = f->akte_id;
		a->text = g_strdup(tag ? "EB abgeben" : "Kenntnisnahme eintragen und EB abgeben");
		g_ptr_array_add(aufgaben, a);
	}
	if (!sond_auftrag_maske_ablegen(sond_bearbeiten_maske(b), aufgaben, error))
		return FALSE;
	if (f->kenntnis) {
		g_free(f->d->zugestellt_am);
		f->d->zugestellt_am = g_strdup(tag);
	}
	if (!sond_schriftverkehr_verfuegen(f->client, f->d, aufgaben, error)) {
		if (f->kenntnis)
			g_clear_pointer(&f->d->zugestellt_am, g_free);

		return FALSE;
	}
	if (f->fertig)
		f->fertig(f->fertig_data);

	return TRUE;
}

/* was beim Import zu den Fristen vermerkt wurde */
static GtkWidget* fristen_vermerk(const SondDokument *d) {
	g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->fristen_geprueft_am);
	g_autofree gchar *text = d->fristen_geprueft_am ?
			g_strdup_printf("Auf Fristen geprüft am %s", tag) :
			g_strdup("Nicht auf Fristen geprüft");
	GtkWidget *label = text_links(text);

	if (!d->fristen_geprueft_am)
		gtk_widget_add_css_class(label, "error");

	return label;
}

void sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year, const gchar *akte_text,
		SondVerfuegenFertig fertig, gpointer user_data) {
	Eingang *f = g_new0(Eingang, 1);
	g_autofree gchar *kopf = NULL;
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum);
	GtkWidget *box = NULL;

	f->client = g_object_ref(client);
	f->d = d;
	f->akte_id = akte_id;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->fertig = fertig;
	f->fertig_data = user_data;
	kopf = g_strdup_printf("%s\nEingang %s%s%s%s%s", akte_text ? akte_text : "ohne Akte",
			datum, d->weg ? ", " : "", d->weg ? d->weg : "",
			d->von_name ? ", von " : "", d->von_name ? d->von_name : "");
	f->b = sond_bearbeiten_new(client, akte_id, lfd_nr, year, d->id, kopf);
	g_object_set_data_full(G_OBJECT(sond_bearbeiten_fenster(f->b)), "eingang", f, eingang_free);
	if (!sond_dokument_pdf(d))
		sond_auftrag_maske_ohne_durchschrift(sond_bearbeiten_maske(f->b));
	box = sond_bearbeiten_anlass(f->b);

	for (guint i = 0; d->dateien && d->dateien[i]; i++) {
		GtkWidget *datei = gtk_button_new_with_label(d->dateien[i]);

		gtk_widget_set_halign(datei, GTK_ALIGN_START);
		gtk_widget_set_tooltip_text(datei, "Öffnen");
		gtk_widget_set_sensitive(datei, akte_id > 0);
		g_object_set_data_full(G_OBJECT(datei), "datei", g_strdup(d->dateien[i]), g_free);
		g_signal_connect(datei, "clicked", G_CALLBACK(on_datei), f);
		gtk_box_append(GTK_BOX(box), datei);
	}
	gtk_box_append(GTK_BOX(box), fristen_vermerk(d));
	if (d->zustellung) {
		GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		g_autofree gchar *stand = sond_dokument_zustellung_text(d);

		if (sond_dokument_eb_offen(d)) {
			g_autofree gchar *heute = sond_eingang_datum_heute();
			g_autofree gchar *anzeige = sond_eingang_datum_anzeige(heute);
			GtkWidget *label = text_links("EB offen");

			gtk_widget_add_css_class(label, "error");
			f->kenntnis = gtk_check_button_new_with_label("zur Kenntnis genommen am");
			f->kenntnis_am = sond_datum_feld_new();
			gtk_editable_set_text(GTK_EDITABLE(f->kenntnis_am), anzeige);
			gtk_box_append(GTK_BOX(zeile), label);
			gtk_box_append(GTK_BOX(zeile), f->kenntnis);
			gtk_box_append(GTK_BOX(zeile), f->kenntnis_am);
		} else
			gtk_box_append(GTK_BOX(zeile), text_links(stand));
		gtk_box_append(GTK_BOX(box), zeile);
		if (g_strcmp0(d->zustellung, SOND_ZUSTELLUNG_EB) == 0) {
			f->eb_abgeben = gtk_check_button_new_with_label(
					"Auftrag \"EB abgeben\" ans Sekretariat");
			gtk_check_button_set_active(GTK_CHECK_BUTTON(f->eb_abgeben), TRUE);
			gtk_widget_set_sensitive(f->eb_abgeben, akte_id > 0);
			if (akte_id <= 0)
				gtk_check_button_set_active(GTK_CHECK_BUTTON(f->eb_abgeben), FALSE);
			gtk_box_append(GTK_BOX(box), f->eb_abgeben);
		}
	}

	sond_bearbeiten_set_zugestellt(f->b, zugestellt, f);
	sond_bearbeiten_knopf(f->b, "Verfügen", "Eingang verfügen", verfuegen, f);
	sond_bearbeiten_zeigen(f->b, parent, "Aufträge (ohne Vorlage geht die Akte in den Schrank)");
}
