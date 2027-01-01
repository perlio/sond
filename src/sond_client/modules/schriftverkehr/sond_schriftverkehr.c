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

#include <string.h>
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_eingang_zettel.h"
#include "sond_schriftverkehr.h"

#include <stdio.h>

#include "sond_dokument.h"
#include "sond_schriftverkehr_server.h"
#include "sond_schreiben_fenster.h"
#include "sond_email_fenster.h"
#include "sond_neu_knopf.h"
#include "../../../sond_renderer.h"
#include "sond_ausgang_fenster.h"
#include "sond_durchschrift.h"
#include "sond_notiz_fenster.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_verschieben_fenster.h"
#include "../../../sond_file_helper.h"

/* Zustand an der Seite */
typedef struct {
	GtkWidget *seite;
	GtkWidget *liste;
	SondClient *client;
	gint64 akte_id;
	gboolean aenderbar;
	GtkWidget *btn_neu, *btn_oeffnen;
	GtkWidget *btn_ausfertigen, *btn_versenden, *btn_zurueck, *btn_verschieben, *btn_zugestellt, *btn_durchschrift, *btn_bestaetigung;
	GPtrArray *dokumente;   /* die angezeigten */
} Stand;

static void stand_free(gpointer data) {
	Stand *s = data;

	g_clear_object(&s->client);
	g_clear_pointer(&s->dokumente, g_ptr_array_unref);
	g_free(s);
}

static Stand* stand(GtkWidget *seite) {
	return g_object_get_data(G_OBJECT(seite), "stand");
}

static SondDokument* gewaehlt(Stand *s) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));

	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "dokument") : NULL;
}

static void knoepfe_aktualisieren(Stand *s) {
	SondDokument *d = gewaehlt(s);
	gboolean aus = s->aenderbar && d && g_strcmp0(d->richtung, "ausgang") == 0;
	gboolean entwurf = aus && g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0;
	gboolean fertig = aus && g_strcmp0(d->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0;

	gtk_widget_set_sensitive(s->btn_neu, s->aenderbar && s->akte_id > 0);
	gtk_widget_set_sensitive(s->btn_oeffnen, d != NULL);
	gtk_widget_set_sensitive(s->btn_verschieben,
			s->aenderbar && d && g_strcmp0(d->richtung, "eingang") == 0);
	gtk_widget_set_sensitive(s->btn_durchschrift,
			s->aenderbar && d && s->akte_id > 0 && sond_dokument_pdf(d));
	gtk_widget_set_visible(s->btn_zugestellt, d && sond_dokument_eb_offen(d));
	gtk_widget_set_sensitive(s->btn_zugestellt, s->aenderbar);
	{
		gboolean offen = d && sond_dokument_bestaetigung_offen(d);

		gtk_widget_set_visible(s->btn_bestaetigung,
				offen || (d && sond_dokument_bestaetigung(d)));
		gtk_widget_set_sensitive(s->btn_bestaetigung, !offen || s->aenderbar);
		gtk_button_set_label(GTK_BUTTON(s->btn_bestaetigung),
				offen ? "Eingangsbestätigung …" : "Bestätigung öffnen");
	}
	gtk_widget_set_sensitive(s->btn_ausfertigen, entwurf && sond_dokument_entwurf(d));
	gtk_widget_set_sensitive(s->btn_versenden,
			fertig || (aus && g_strcmp0(d->stand, SOND_DOKUMENT_VERSANDT) == 0
					&& sond_dokument_pdf(d)));
	gtk_button_set_label(GTK_BUTTON(s->btn_versenden),
			d && g_strcmp0(d->stand, SOND_DOKUMENT_VERSANDT) == 0 && sond_dokument_pdf(d) ?
					"Erneut versenden …" : "Versand …");
	gtk_button_set_label(GTK_BUTTON(s->btn_zurueck),
			entwurf ? "Verwerfen …" : "Zurücknehmen");
	gtk_widget_set_sensitive(s->btn_zurueck,
			entwurf || (fertig && !d->rechnung
					&& !sond_empfaenger_versandt_an_einen(d->empfaenger)));
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;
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

	/* E-Mails im eigenen Fenster */
	{
		g_autofree gchar *klein = g_ascii_strdown(pfad, -1);
		gchar *inhalt = NULL;
		gsize laenge = 0;

		if (g_str_has_suffix(klein, ".eml")
				&& g_file_get_contents(pfad, &inhalt, &laenge, NULL)) {
			g_autoptr(GBytes) mail = g_bytes_new_take(inhalt, laenge);
			g_autofree gchar *titel = g_path_get_basename(pfad);

			if (!sond_render_mail(mail, titel, parent, &error))
				return;
			g_clear_error(&error);      /* dann das Programm des Systems */
		}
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

static void entwurf_bearbeiten(Stand *s, gint64 id);
static void notiz_zeigen(Stand *s, gint64 id);

/* ein eigener E-Mail-Entwurf öffnet sich zum Weiterschreiben, sonst die Datei */
static void zeile_oeffnen(Stand *s, GtkListBoxRow *row) {
	SondDokument *d = row ?
			g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "dokument") : NULL;

	if (d && g_strcmp0(d->richtung, SOND_DOKUMENT_INTERN) == 0)
		notiz_zeigen(s, d->id);
	else if (d && s->aenderbar && sond_email_ist_entwurf(d))
		entwurf_bearbeiten(s, d->id);
	else if (d && d->dateien)
		datei_oeffnen(s, d->dateien[0]);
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

typedef enum {
	RICHTUNG_EINGANG,
	RICHTUNG_AUSGANG,
	RICHTUNG_HIER,  /* ausgefertigt, noch nicht versandt */
	RICHTUNG_ENTWURF,
	RICHTUNG_NOTIZ
} Richtung;

/* Pfeil nach links oder rechts bzw. Punkt oder Ring; gezeichnet, weil Windows die Pfeilzeichen als
 * Emoji darstellt */
static void zeichen_malen(GtkDrawingArea *area, cairo_t *cr, int breite, int hoehe,
		gpointer user_data) {
	Richtung richtung = GPOINTER_TO_INT(user_data);
	double x = breite / 2.0, y = hoehe / 2.0;

	if (richtung == RICHTUNG_NOTIZ) {
		cairo_set_source_rgb(cr, 0.45, 0.45, 0.45);
		cairo_rectangle(cr, x - 5, y - 5, 10, 10);
		cairo_fill(cr);

		return;
	}
	if (richtung == RICHTUNG_HIER || richtung == RICHTUNG_ENTWURF) {
		cairo_set_source_rgb(cr, 0.90, 0.38, 0.0);
		if (richtung == RICHTUNG_HIER) {
			cairo_arc(cr, x, y, 5.5, 0, 2 * G_PI);
			cairo_fill(cr);
		} else {
			cairo_set_line_width(cr, 2.0);
			cairo_arc(cr, x, y, 4.5, 0, 2 * G_PI);
			cairo_stroke(cr);
		}

		return;
	}
	if (richtung == RICHTUNG_EINGANG)
		cairo_set_source_rgb(cr, 0.10, 0.37, 0.71);
	else
		cairo_set_source_rgb(cr, 0.15, 0.55, 0.30);
	/* Umriss eines Pfeils nach rechts, für den Eingang gespiegelt */
	cairo_translate(cr, x, y);
	if (richtung == RICHTUNG_EINGANG)
		cairo_scale(cr, -1, 1);
	cairo_move_to(cr, -10, -3.5);
	cairo_line_to(cr, 0, -3.5);
	cairo_line_to(cr, 0, -8);
	cairo_line_to(cr, 10, 0);
	cairo_line_to(cr, 0, 8);
	cairo_line_to(cr, 0, 3.5);
	cairo_line_to(cr, -10, 3.5);
	cairo_close_path(cr);
	cairo_fill(cr);
}

static GtkWidget* zeichen_neu(Richtung richtung) {
	GtkWidget *area = gtk_drawing_area_new();

	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), 24);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), 18);
	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), zeichen_malen,
			GINT_TO_POINTER(richtung), NULL);

	return area;
}

static GtkWidget* zeichen(const SondDokument *d) {
	return zeichen_neu(g_strcmp0(d->richtung, SOND_DOKUMENT_INTERN) == 0 ? RICHTUNG_NOTIZ :
			g_strcmp0(d->richtung, "eingang") == 0 ? RICHTUNG_EINGANG :
			g_strcmp0(d->stand, SOND_DOKUMENT_VERSANDT) == 0 ? RICHTUNG_AUSGANG :
			g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0 ? RICHTUNG_ENTWURF :
			RICHTUNG_HIER);
}

GtkWidget* sond_schriftverkehr_zeichen_eingang(void) {
	return zeichen_neu(RICHTUNG_EINGANG);
}

/* Spalte mit farbigem Text; ohne Farbe wie spalte() */
static GtkWidget* spalte_farbig(const gchar *text, const gchar *farbe, gint zeichen,
		gboolean dehnen) {
	GtkWidget *label = spalte(text, zeichen, dehnen);

	if (farbe) {
		g_autofree gchar *markup = g_markup_printf_escaped("<span foreground=\"%s\">%s</span>",
				farbe, text);

		gtk_label_set_markup(GTK_LABEL(label), markup);
	}

	return label;
}

static void zeile_anhaengen(Stand *s, SondDokument *d, GHashTable *kuerzel) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum);
	gboolean eingang = g_strcmp0(d->richtung, "eingang") == 0;
	g_autofree gchar *verlauf = sond_dokument_verlauf(d, NULL, kuerzel);
	g_autofree gchar *ausgang = eingang ? NULL : sond_dokument_art_text(d);
	/* bei Eingängen der Weg und der Absender */
	const gchar *art = eingang ? d->weg : ausgang;
	const gchar *wer = eingang ? d->von_name : d->an_name;
	g_autofree gchar *mit = wer ? g_strconcat(eingang ? "von " : "an ", wer, NULL) : NULL;

	gtk_box_append(GTK_BOX(box), zeichen(d));
	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	/* ein offenes EB und eine fehlende Eingangsbestätigung zeigen weder Zeichen noch Art */
	gboolean eb = sond_dokument_eb_offen(d);
	gboolean best = sond_dokument_bestaetigung_offen(d) != NULL;
	g_autofree gchar *art_eb = best ? g_strdup("Bestätigung fehlt") :
			g_strconcat(art ? art : "", eb && art ? " \302\267 " : "", eb ? "EB offen" : "",
					NULL);

	gtk_box_append(GTK_BOX(box), spalte_farbig(art_eb, eb || best ? "#c01c28" : NULL, 18, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(sond_dokument_titel(d), 28, TRUE));
	gtk_box_append(GTK_BOX(box), spalte(mit ? mit : "", 24, FALSE));
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	gtk_widget_set_tooltip_text(box, verlauf);
	g_object_set_data(G_OBJECT(box), "dokument", d);
	gtk_list_box_append(GTK_LIST_BOX(s->liste), box);
}

void sond_schriftverkehr_laden(GtkWidget *seite, SondClient *client, gint64 akte_id) {
	Stand *s = stand(seite);
	GError *error = NULL;
	GPtrArray *liste = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	g_clear_pointer(&s->dokumente, g_ptr_array_unref);
	g_set_object(&s->client, client);
	s->akte_id = 0;
	knoepfe_aktualisieren(s);
	if (akte_id <= 0)
		return;

	liste = sond_schriftverkehr_liste(client, akte_id, &error);
	if (!liste) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("E-Akte nicht geladen: %s", grund);

		hinweis(s, text);
		g_clear_error(&error);

		return;
	}
	s->akte_id = akte_id;
	/* was noch nicht verfügt ist, ist noch nicht in der Akte */
	guint im_korb = 0;

	for (guint i = liste->len; i > 0; i--) {
		const SondDokument *x = g_ptr_array_index(liste, i - 1);

		/* Aktenvermerke stehen gleich in der Akte */
		if (x->neu && g_strcmp0(x->richtung, SOND_DOKUMENT_INTERN) != 0) {
			g_ptr_array_remove_index(liste, i - 1);
			im_korb++;
		}
	}
	if (im_korb) {
		g_autofree gchar *text = g_strdup_printf(im_korb == 1 ?
				"%u Eingang noch im Eingangskorb" : "%u Eingänge noch im Eingangskorb", im_korb);

		hinweis(s, text);
	} else if (!liste->len)
		hinweis(s, "Keine Einträge");
	GHashTable *kuerzel = kal_sb_konten_laden(client);

	for (guint i = 0; i < liste->len; i++)
		zeile_anhaengen(s, g_ptr_array_index(liste, i), kuerzel);
	g_hash_table_destroy(kuerzel);
	s->dokumente = liste;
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

static void notiz_zeigen(Stand *s, gint64 id) {
	GError *error = NULL;
	/* frisch: ein anderer kann sie schon erledigt haben */
	SondDokument *d = sond_schriftverkehr_laden_dokument(s->client, id, &error);
	Nachladen *n = NULL;

	if (!d) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht geladen: %s", grund);

		gtk_alert_dialog_show(dialog, fenster_von(s));
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}
	n = g_new0(Nachladen, 1);
	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;
	sond_notiz_fenster(fenster_von(s), s->client, d, NULL, nachladen, n, nachladen_free);
}

static void neues_schreiben(gpointer user_data) {
	Stand *s = user_data;
	Nachladen *n = g_new0(Nachladen, 1);

	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;
	sond_schreiben_fenster_zeigen(fenster_von(s), s->client, s->akte_id, 0, NULL, nachladen, n,
			nachladen_free);
}

static void neue_mail(gpointer user_data) {
	Stand *s = user_data;
	Nachladen *n = g_new0(Nachladen, 1);

	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;
	sond_email_fenster_zeigen(fenster_von(s), s->client, s->akte_id, NULL, nachladen, n,
			nachladen_free);
}

static void neuer_vermerk(gpointer user_data) {
	Stand *s = user_data;
	Nachladen *n = g_new0(Nachladen, 1);

	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;
	sond_notiz_fenster_neu(fenster_von(s), s->client, s->akte_id, nachladen, n, nachladen_free);
}

static void on_neu_wahl(SondNeuArt art, gpointer user_data) {
	if (art == SOND_NEU_EMAIL)
		neue_mail(user_data);
	else if (art == SOND_NEU_VERMERK)
		neuer_vermerk(user_data);
	else
		neues_schreiben(user_data);
}

static Nachladen* nachladen_neu(Stand *s) {
	Nachladen *n = g_new0(Nachladen, 1);

	n->seite = g_object_ref(s->seite);
	n->akte_id = s->akte_id;

	return n;
}

static void entwurf_bearbeiten(Stand *s, gint64 id) {
	Nachladen *n = NULL;
	GError *error = NULL;
	SondDokument *d = sond_schriftverkehr_laden_dokument(s->client, id, &error);

	if (!d) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht geladen: %s", grund);

		gtk_alert_dialog_show(dialog, fenster_von(s));
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}
	n = nachladen_neu(s);
	sond_email_fenster_zeigen(fenster_von(s), s->client, s->akte_id, d, nachladen, n,
			nachladen_free);
}

typedef enum {
	AKTION_AUSFERTIGEN,
	AKTION_VERSENDEN,
	AKTION_ZURUECK
} Aktion;

/* die Fenster arbeiten mit einem frisch geladenen Dokument */
static void aktion(Stand *s, Aktion was) {
	SondDokument *alt = gewaehlt(s), *d = NULL;
	GError *error = NULL;

	if (!alt || s->akte_id <= 0)
		return;
	d = sond_schriftverkehr_laden_dokument(s->client, alt->id, &error);
	if (!d) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht geladen: %s", grund);

		gtk_alert_dialog_show(dialog, fenster_von(s));
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}
	if (was == AKTION_AUSFERTIGEN)
		sond_ausfertigen_fenster_zeigen(fenster_von(s), s->client, d, s->akte_id, nachladen,
				nachladen_neu(s), nachladen_free);
	else if (was == AKTION_VERSENDEN)
		sond_versand_fenster_zeigen(fenster_von(s), s->client, d, s->akte_id, 0, NULL, nachladen,
				nachladen_neu(s), nachladen_free);
	else
		sond_ausgang_zuruecknehmen(fenster_von(s), s->client, d, s->akte_id, nachladen,
				nachladen_neu(s), nachladen_free);
}

static void on_ausfertigen(GtkButton *button, gpointer user_data) {
	aktion(user_data, AKTION_AUSFERTIGEN);
}

static void on_versenden(GtkButton *button, gpointer user_data) {
	aktion(user_data, AKTION_VERSENDEN);
}

static void on_zurueck(GtkButton *button, gpointer user_data) {
	aktion(user_data, AKTION_ZURUECK);
}

static void on_verschieben(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;
	SondDokument *d = gewaehlt(s);
	guint lfd_nr = 0, year = 0;

	if (d && sond_client_get_current_akte(s->client, &lfd_nr, &year))
		sond_verschieben_fenster(fenster_von(s), s->client, d->id, s->akte_id, lfd_nr, year,
				nachladen, nachladen_neu(s), nachladen_free);
}

/* das Zustelldatum zu einem offenen EB nachtragen */
typedef struct {
	Stand *s;
	GtkWidget *seite, *fenster, *datum, *meldung;
	gint64 dokument_id;
} Zustellung;

static void on_zugestellt_ok(GtkButton *button, gpointer user_data) {
	Zustellung *z = user_data;
	Stand *s = z->s;
	SondDokument *d = NULL;
	g_autofree gchar *datum = NULL;
	g_autofree gchar *heute = sond_eingang_datum_heute();
	GError *error = NULL;

	for (guint i = 0; s->dokumente && i < s->dokumente->len; i++)
		if (((SondDokument*) g_ptr_array_index(s->dokumente, i))->id == z->dokument_id)
			d = g_ptr_array_index(s->dokumente, i);
	if (!sond_eingang_datum_parse(gtk_editable_get_text(GTK_EDITABLE(z->datum)), &datum)
			|| strcmp(datum, heute) > 0) {
		gtk_label_set_text(GTK_LABEL(z->meldung),
				"Das Datum ist nicht lesbar oder liegt in der Zukunft.");

		return;
	}
	if (d && !sond_schriftverkehr_zugestellt(s->client, d, datum, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		gtk_label_set_text(GTK_LABEL(z->meldung), grund);
		g_clear_error(&error);

		return;
	}
	gtk_window_destroy(GTK_WINDOW(z->fenster));
	sond_schriftverkehr_laden(s->seite, s->client, s->akte_id);
}

static void zustellung_free(gpointer data) {
	Zustellung *z = data;

	g_object_unref(z->seite);
	g_free(z);
}

static void on_zugestellt(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;
	SondDokument *d = gewaehlt(s);
	g_autofree gchar *heute = sond_eingang_datum_heute();
	g_autofree gchar *anzeige = sond_eingang_datum_anzeige(heute);
	Zustellung *z = NULL;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *aussen = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *ok = gtk_button_new_with_label("Eintragen");

	if (!d)
		return;
	z = g_new0(Zustellung, 1);
	z->s = s;
	z->seite = g_object_ref(s->seite);
	z->dokument_id = d->id;
	z->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(z->fenster), "Zustellung gegen EB");
	gtk_window_set_modal(GTK_WINDOW(z->fenster), TRUE);
	gtk_window_set_transient_for(GTK_WINDOW(z->fenster), fenster_von(s));
	g_object_set_data_full(G_OBJECT(z->fenster), "zustellung", z, zustellung_free);
	z->datum = sond_datum_feld_new();
	gtk_editable_set_text(GTK_EDITABLE(z->datum), anzeige);
	z->meldung = gtk_label_new("");
	g_signal_connect(ok, "clicked", G_CALLBACK(on_zugestellt_ok), z);
	gtk_box_append(GTK_BOX(box), gtk_label_new("zur Kenntnis genommen am"));
	gtk_box_append(GTK_BOX(box), z->datum);
	gtk_box_append(GTK_BOX(box), ok);
	gtk_box_append(GTK_BOX(aussen), box);
	gtk_box_append(GTK_BOX(aussen), z->meldung);
	gtk_widget_set_margin_top(aussen, 12);
	gtk_widget_set_margin_bottom(aussen, 12);
	gtk_widget_set_margin_start(aussen, 12);
	gtk_widget_set_margin_end(aussen, 12);
	gtk_window_set_child(GTK_WINDOW(z->fenster), aussen);
	gtk_window_present(GTK_WINDOW(z->fenster));
}

static void on_bestaetigung(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;
	SondDokument *alt = gewaehlt(s), *d = NULL;

	if (!alt)
		return;
	if (!sond_dokument_bestaetigung_offen(alt)) {
		datei_oeffnen(s, sond_dokument_bestaetigung(alt));

		return;
	}
	d = sond_schriftverkehr_laden_dokument(s->client, alt->id, NULL);
	if (d)
		sond_ausgang_bestaetigung(fenster_von(s), s->client, d, s->akte_id, 0, nachladen,
				nachladen_neu(s), nachladen_free);
}

static void on_durchschrift(GtkButton *button, gpointer user_data) {
	Stand *s = user_data;
	SondDokument *d = gewaehlt(s);

	if (d)
		sond_durchschrift_fenster(fenster_von(s), s->client, s->akte_id, d->id, nachladen,
				nachladen_neu(s), nachladen_free);
}

/* beim Anzeigen neu laden: im Bereich "Eingang" kann verfügt worden sein */
static void on_map(GtkWidget *seite, gpointer user_data) {
	Stand *s = user_data;

	if (s->akte_id > 0)
		sond_schriftverkehr_laden(seite, s->client, s->akte_id);
}

/* Spaltenköpfe als eigene Liste, damit sie wie die Zeilen ausgerichtet sind und nicht mitrollen;
 * die Breiten wie in zeile_anhaengen */
static GtkWidget* spaltenkoepfe(void) {
	static const struct {
		const gchar *text;
		gint breite;
		gboolean dehnt;
	} koepfe[] = { { "Datum", 16, FALSE }, { "Art", 18, FALSE }, { "Dokument", 28, TRUE },
			{ "Von / An", 24, FALSE } };
	GtkWidget *liste = gtk_list_box_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *platz = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

	gtk_widget_set_size_request(platz, 24, -1);      /* so breit wie das Zeichen */
	gtk_box_append(GTK_BOX(box), platz);
	for (guint i = 0; i < G_N_ELEMENTS(koepfe); i++) {
		GtkWidget *kopf = spalte(koepfe[i].text, koepfe[i].breite, koepfe[i].dehnt);

		gtk_widget_add_css_class(kopf, "heading");
		gtk_box_append(GTK_BOX(box), kopf);
	}
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_NONE);
	gtk_list_box_append(GTK_LIST_BOX(liste), box);
	gtk_list_box_row_set_activatable(gtk_list_box_get_row_at_index(GTK_LIST_BOX(liste), 0),
			FALSE);

	return liste;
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
	/* oben, was Neues anlegt; unten, was die markierte Zeile betrifft */
	GtkWidget *oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	gtk_box_append(GTK_BOX(s->seite), oben);
	gtk_box_append(GTK_BOX(s->seite), spaltenkoepfe());
	gtk_box_append(GTK_BOX(s->seite), scroll);

	s->btn_neu = sond_neu_knopf(on_neu_wahl, s);
	s->btn_oeffnen = gtk_button_new_with_label("Öffnen");
	g_signal_connect(s->btn_oeffnen, "clicked", G_CALLBACK(on_oeffnen), s);
	gtk_box_append(GTK_BOX(oben), s->btn_neu);
	gtk_box_append(GTK_BOX(leiste), gtk_label_new("Markiert:"));
	gtk_box_append(GTK_BOX(leiste), s->btn_oeffnen);
	s->btn_ausfertigen = gtk_button_new_with_label("Ausfertigen …");
	s->btn_versenden = gtk_button_new_with_label("Versand …");
	s->btn_zurueck = gtk_button_new_with_label("Zurücknehmen");
	g_signal_connect(s->btn_ausfertigen, "clicked", G_CALLBACK(on_ausfertigen), s);
	g_signal_connect(s->btn_versenden, "clicked", G_CALLBACK(on_versenden), s);
	g_signal_connect(s->btn_zurueck, "clicked", G_CALLBACK(on_zurueck), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_ausfertigen);
	gtk_box_append(GTK_BOX(leiste), s->btn_versenden);
	gtk_box_append(GTK_BOX(leiste), s->btn_zurueck);
	s->btn_durchschrift = gtk_button_new_with_label("Durchschrift …");
	g_signal_connect(s->btn_durchschrift, "clicked", G_CALLBACK(on_durchschrift), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_durchschrift);
	s->btn_verschieben = gtk_button_new_with_label("In andere Akte …");
	g_signal_connect(s->btn_verschieben, "clicked", G_CALLBACK(on_verschieben), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_verschieben);
	s->btn_zugestellt = gtk_button_new_with_label("Zustelldatum …");
	g_signal_connect(s->btn_zugestellt, "clicked", G_CALLBACK(on_zugestellt), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_zugestellt);
	s->btn_bestaetigung = gtk_button_new_with_label("Eingangsbestätigung …");
	g_signal_connect(s->btn_bestaetigung, "clicked", G_CALLBACK(on_bestaetigung), s);
	gtk_box_append(GTK_BOX(leiste), s->btn_bestaetigung);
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
