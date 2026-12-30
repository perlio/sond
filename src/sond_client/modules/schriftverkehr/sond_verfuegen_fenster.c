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
#include "../vorrat/sond_aufgabe_server.h"
#include "../../../sond_graph/sond_graph_node.h"

/* die Verfügung auf einem neuen Eingang, im Fenster "Akte bearbeiten" */
typedef struct {
	SondClient *client;
	SondBearbeiten *b;
	SondDokument *d;
	gint64 akte_id;
	SondVerfuegenFertig fertig;
	gpointer fertig_data;

	GtkWidget *kenntnis, *kenntnis_am;  /* EB noch offen, sonst NULL */
	GtkWidget *eb_abgeben;              /* bei EB, sonst NULL */
	/* Durchschrift: nur bei einer PDF mit Akte und Beteiligten, sonst NULL */
	GtkWidget *durchschrift, *an, *post;
	GArray *kontakte;
	/* Vorlage */
	GtkWidget *vorlegen, *bei, *grund;
} Eingang;

static void eingang_free(gpointer data) {
	Eingang *f = data;

	g_clear_object(&f->client);
	g_clear_pointer(&f->kontakte, g_array_unref);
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
	return check && gtk_check_button_get_active(GTK_CHECK_BUTTON(check));
}

static void melden(GtkWindow *parent, const gchar *was, GError *error) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s: %s", was,
			error ? error->message : "unbekannter Fehler");

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
}

static gboolean verfuegen(SondBearbeiten *b, GPtrArray *aufgaben, gpointer user_data,
		GError **error) {
	Eingang *f = user_data;
	GtkWindow *parent = gtk_window_get_transient_for(sond_bearbeiten_fenster(b));
	g_autofree gchar *tag = zugestellt(f);
	g_autofree gchar *kuerzel = NULL;
	g_autofree gchar *grund = NULL;

	if (an(f->kenntnis)) {
		g_autofree gchar *heute = sond_eingang_datum_heute();

		if (!tag || strcmp(tag, heute) > 0) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Das Datum der Kenntnisnahme ist nicht lesbar oder liegt in der Zukunft.");

			return FALSE;
		}
	}
	if (an(f->vorlegen)) {
		GtkStringObject *o = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(f->bei));

		if (!o) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Wem soll die Akte vorgelegt werden?");

			return FALSE;
		}
		kuerzel = g_strdup(gtk_string_object_get_string(o));
		grund = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(f->grund))));
	}
	if (an(f->eb_abgeben)) {
		SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_AUFTRAG, SOND_VERFUEGUNG_SEKRETARIAT);

		a->akte_id = f->akte_id;
		a->text = g_strdup_printf("%s (%s)",
				tag ? "EB abgeben" : "Kenntnisnahme eintragen und EB abgeben",
				sond_dokument_titel(f->d));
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
	/* verfügt ist; was jetzt misslingt, wird nur gemeldet */
	if (kuerzel) {
		GError *local = NULL;

		if (!sond_aufgabe_server_vorlegen(f->client, f->akte_id, kuerzel, grund, &local)) {
			melden(parent, "Verfügt, aber die Akte ist nicht vorgelegt", local);
			g_clear_error(&local);
		}
	}
	if (f->fertig)
		f->fertig(f->fertig_data);
	if (an(f->durchschrift)) {
		guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->an));

		if (i < f->kontakte->len)
			sond_durchschrift_ausfuehren(parent, f->client, f->akte_id,
					g_array_index(f->kontakte, gint64, i), f->d->id, an(f->post),
					f->fertig, f->fertig_data, NULL);
	}

	return TRUE;
}

/* "Schreiben vom 30.12.2026" (g_free) */
static gchar* nennen(const SondDokument *d) {
	g_autofree gchar *tag = d->datum ? sond_zeitpunkt_anzeige(d->datum) : NULL;

	return g_strdup_printf("%s%s%s", sond_dokument_titel(d), tag ? " vom " : "",
			tag ? tag : "");
}

/* wem die Akte vorgelegt wird: zuerst ihrem Sachbearbeiter, sonst mir */
static GtkWidget* sb_auswahl(Eingang *f) {
	g_autofree gchar *eigenes = NULL;
	GPtrArray *kuerzel = kal_sb_laden(f->client, &eigenes, NULL, FALSE);
	SondGraphNode *akte = sond_client_load_node(f->client, f->akte_id, NULL);
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	const gchar *vorwahl = sb && sb->len ? g_ptr_array_index(sb, 0) : eigenes;
	GtkStringList *namen = gtk_string_list_new(NULL);
	GtkWidget *auswahl = NULL;
	guint wahl = 0;

	for (guint i = 0; i < kuerzel->len; i++) {
		gtk_string_list_append(namen, g_ptr_array_index(kuerzel, i));
		if (g_strcmp0(g_ptr_array_index(kuerzel, i), vorwahl) == 0)
			wahl = i;
	}
	auswahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(auswahl), wahl);
	if (sb)
		g_ptr_array_unref(sb);
	g_clear_object(&akte);
	g_ptr_array_unref(kuerzel);

	return auswahl;
}

static void ueberschrift(GtkWidget *box, const gchar *text) {
	GtkWidget *label = text_links(text);

	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(box), label);
}

/* was verfügt werden kann; ohne Haken und ohne Auftrag wird nur abgeheftet */
static GtkWidget* verfuegung_bauen(Eingang *f) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	SondAuftragMaske *maske = sond_bearbeiten_maske(f->b);
	g_autofree gchar *name = nennen(f->d);
	g_autofree gchar *vorgabe = g_strdup_printf("Zu %s: ", name);

	ueberschrift(box, "Verfügung");
	if (f->akte_id > 0 && sond_dokument_pdf(f->d)) {
		GtkWidget *an_wen = sond_durchschrift_empfaenger(f->client, f->akte_id, &f->kontakte,
				NULL);
		GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
		GtkWidget *email = gtk_check_button_new_with_label("E-Mail");

		f->durchschrift = gtk_check_button_new_with_label("Durchschrift an");
		gtk_box_append(GTK_BOX(zeile), f->durchschrift);
		if (an_wen) {
			f->an = an_wen;
			f->post = gtk_check_button_new_with_label("Post");
			gtk_check_button_set_group(GTK_CHECK_BUTTON(f->post), GTK_CHECK_BUTTON(email));
			gtk_check_button_set_active(GTK_CHECK_BUTTON(email), TRUE);
			gtk_widget_set_hexpand(f->an, TRUE);
			gtk_box_append(GTK_BOX(zeile), f->an);
			gtk_box_append(GTK_BOX(zeile), email);
			gtk_box_append(GTK_BOX(zeile), f->post);
		} else {
			g_object_ref_sink(email);
			g_object_unref(email);
			gtk_widget_set_sensitive(f->durchschrift, FALSE);
			gtk_box_append(GTK_BOX(zeile), text_links("– die Akte hat keine Beteiligten"));
		}
		gtk_box_append(GTK_BOX(box), zeile);
	}
	if (f->akte_id > 0) {
		GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
		g_autofree gchar *grund = g_strdup_printf("Eingang %s", name);

		f->vorlegen = gtk_check_button_new_with_label("Akte mit Eingang vorlegen an");
		f->bei = sb_auswahl(f);
		f->grund = gtk_entry_new();
		gtk_editable_set_text(GTK_EDITABLE(f->grund), grund);
		gtk_widget_set_hexpand(f->grund, TRUE);
		gtk_box_append(GTK_BOX(zeile), f->vorlegen);
		gtk_box_append(GTK_BOX(zeile), f->bei);
		gtk_box_append(GTK_BOX(zeile), f->grund);
		gtk_box_append(GTK_BOX(box), zeile);
	}
	sond_auftrag_maske_set_vorgabe(maske, vorgabe);
	gtk_box_append(GTK_BOX(box), sond_auftrag_maske_widget(maske));

	return box;
}

GtkWindow* sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year,
		SondVerfuegenFertig fertig, gpointer user_data) {
	Eingang *f = g_new0(Eingang, 1);
	GtkWidget *zeile = NULL;

	f->client = g_object_ref(client);
	f->d = d;
	f->akte_id = akte_id;
	f->fertig = fertig;
	f->fertig_data = user_data;
	f->b = sond_bearbeiten_new(client, akte_id, lfd_nr, year, d->id, NULL);
	gtk_window_set_title(sond_bearbeiten_fenster(f->b), "Verfügung");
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
	sond_anlass_dokument(sond_bearbeiten_anlass(f->b), client, lfd_nr, year, akte_id > 0, d,
			zeile);
	if (g_strcmp0(d->zustellung, SOND_ZUSTELLUNG_EB) == 0) {
		f->eb_abgeben = gtk_check_button_new_with_label("Auftrag \"EB abgeben\" ans Sekretariat");
		gtk_check_button_set_active(GTK_CHECK_BUTTON(f->eb_abgeben), akte_id > 0);
		gtk_widget_set_sensitive(f->eb_abgeben, akte_id > 0);
		gtk_box_append(GTK_BOX(sond_bearbeiten_anlass(f->b)), f->eb_abgeben);
	}

	sond_bearbeiten_set_zugestellt(f->b, zugestellt, f);
	sond_bearbeiten_knopf(f->b, "Verfügen", "Eingang verfügen", verfuegen, f);
	sond_bearbeiten_zeigen(f->b, parent, verfuegung_bauen(f));

	return sond_bearbeiten_fenster(f->b);
}
