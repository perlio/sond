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

#include "sond_durchschrift.h"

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
	GtkWidget *durchschrift;            /* nur bei einer PDF, sonst NULL */
	void (*danach)(gpointer);           /* nach der Durchschrift */
	gpointer danach_data;
	GDestroyNotify danach_frei;
} Eingang;

static void eingang_free(gpointer data) {
	Eingang *f = data;

	if (f->danach_frei)
		f->danach_frei(f->danach_data);
	g_clear_object(&f->client);
	sond_dokument_free(f->d);
	g_free(f);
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
	if (f->durchschrift && an(f->durchschrift)) {
		sond_durchschrift_fenster(gtk_window_get_transient_for(sond_bearbeiten_fenster(b)),
				f->client, f->akte_id, f->d->id, f->danach, f->danach_data, f->danach_frei);
		f->danach_frei = NULL;
	}

	return TRUE;
}

GtkWindow* sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year,
		SondVerfuegenFertig fertig, gpointer user_data) {
	Eingang *f = g_new0(Eingang, 1);
	GtkWidget *zeile = NULL;

	f->client = g_object_ref(client);
	f->d = d;
	f->akte_id = akte_id;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->fertig = fertig;
	f->fertig_data = user_data;
	f->b = sond_bearbeiten_new(client, akte_id, lfd_nr, year, d->id, NULL);
	g_object_set_data_full(G_OBJECT(sond_bearbeiten_fenster(f->b)), "eingang", f, eingang_free);
	if (sond_dokument_eb_offen(d)) {
		g_autofree gchar *heute = sond_eingang_datum_heute();
		g_autofree gchar *anzeige = sond_eingang_datum_anzeige(heute);
		GtkWidget *label = text_links("EB offen");

		zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		gtk_widget_add_css_class(label, "error");
		f->kenntnis = gtk_check_button_new_with_label("zur Kenntnis genommen am");
		f->kenntnis_am = sond_datum_feld_new();
		gtk_editable_set_text(GTK_EDITABLE(f->kenntnis_am), anzeige);
		gtk_box_append(GTK_BOX(zeile), label);
		gtk_box_append(GTK_BOX(zeile), f->kenntnis);
		gtk_box_append(GTK_BOX(zeile), f->kenntnis_am);
	}
	sond_bearbeiten_dokument(f->b, d, zeile);
	if (g_strcmp0(d->zustellung, SOND_ZUSTELLUNG_EB) == 0) {
		f->eb_abgeben = gtk_check_button_new_with_label("Auftrag \"EB abgeben\" ans Sekretariat");
		gtk_check_button_set_active(GTK_CHECK_BUTTON(f->eb_abgeben), akte_id > 0);
		gtk_widget_set_sensitive(f->eb_abgeben, akte_id > 0);
		gtk_box_append(GTK_BOX(sond_bearbeiten_anlass(f->b)), f->eb_abgeben);
	}

	if (akte_id > 0 && sond_dokument_pdf(d)) {
		f->durchschrift = gtk_check_button_new_with_label(
				"danach Durchschrift an Mandant …");
		gtk_box_append(GTK_BOX(sond_bearbeiten_anlass(f->b)), f->durchschrift);
	}

	sond_bearbeiten_set_zugestellt(f->b, zugestellt, f);
	sond_bearbeiten_knopf(f->b, "Verfügen", "Eingang verfügen", verfuegen, f);
	sond_bearbeiten_zeigen(f->b, parent, "Aufträge");

	return sond_bearbeiten_fenster(f->b);
}

void sond_verfuegen_fenster_danach(GtkWindow *fenster, void (*danach)(gpointer), gpointer data,
		GDestroyNotify frei) {
	Eingang *f = g_object_get_data(G_OBJECT(fenster), "eingang");

	f->danach = danach;
	f->danach_data = data;
	f->danach_frei = frei;
}
