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
#include "../kontakt/sond_kontakt_daten.h"
#include "../vorrat/sond_aufgabe.h"

/* ankreuzbare Aufgaben mit Empfänger */
typedef enum {
	P_VORLAGE, P_AUFTRAG, P_DURCHSCHRIFT, P_ANZAHL
} Punkt;

typedef struct {
	GtkWidget *check;
	GtkWidget *an;          /* wer es zu erledigen hat */
} Zeile;

typedef struct {
	GtkWidget *fenster;
	SondClient *client;
	SondDokument *d;
	gint64 akte_id;
	guint lfd_nr, year;
	SondVerfuegenFertig fertig;
	gpointer fertig_data;

	GPtrArray *personen;    /* Kürzel, dann Sekretariat */
	GtkWidget *abheften;
	GtkWidget *wiedervorlage, *frist;   /* von den Kalenderfenstern angehakt */
	Zeile zeile[P_ANZAHL];
	GtkWidget *faellig;     /* zur Vorlage */
	GtkWidget *auftrag;     /* was zu tun ist */
	GtkWidget *beteiligter; /* an wen die Durchschrift */
	GArray *kontakte;       /* ihre IDs, in der Reihenfolge der Auswahl */
	GtkWidget *geprueft;    /* auf Fristen geprüft */
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	g_clear_object(&f->client);
	sond_dokument_free(f->d);
	g_ptr_array_unref(f->personen);
	g_array_unref(f->kontakte);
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

static const gchar* empfaenger(const Fenster *f, Punkt p) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->zeile[p].an));

	return i < f->personen->len ? g_ptr_array_index(f->personen, i) : SOND_VERFUEGUNG_SEKRETARIAT;
}

static gboolean an(GtkWidget *check) {
	return gtk_check_button_get_active(GTK_CHECK_BUTTON(check));
}

/* die angekreuzte Aufgabe der Zeile @p */
static SondAufgabe* aufgabe_neu(Fenster *f, Punkt p, const gchar *art) {
	SondAufgabe *a = sond_aufgabe_new(art, empfaenger(f, p));

	a->akte_id = f->akte_id;

	return a;
}

/* die Eingaben als Punkte und Aufgaben; bei ungültiger Eingabe FALSE (dann ist gemeldet) */
static gboolean sammeln(Fenster *f, GPtrArray *punkte, GPtrArray *aufgaben) {
	const gchar *fehler = NULL;
	const gchar *text = gtk_editable_get_text(GTK_EDITABLE(f->auftrag));
	const gchar *datum = gtk_editable_get_text(GTK_EDITABLE(f->faellig));

	if (an(f->abheften))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_ZU_DEN_AKTEN, NULL));
	if (an(f->wiedervorlage))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_WIEDERVORLAGE, NULL));
	if (an(f->frist))
		g_ptr_array_add(punkte, sond_verfuegung_new(SOND_VERFUEGUNG_FRIST, NULL));
	if (an(f->zeile[P_VORLAGE].check)) {
		SondAufgabe *a = aufgabe_neu(f, P_VORLAGE, SOND_AUFGABE_VORLAGE);

		if (datum[0]) {
			a->faellig = kal_datum_zu_iso(datum);
			if (!a->faellig)
				fehler = "Das Datum der Vorlage ist ungültig (TT.MM.JJJJ).";
		}
		g_ptr_array_add(aufgaben, a);
	}
	if (an(f->zeile[P_AUFTRAG].check)) {
		SondAufgabe *a = aufgabe_neu(f, P_AUFTRAG, SOND_AUFGABE_AUFTRAG);

		if (!text[0])
			fehler = "Was ist zu tun? Der Text des Auftrags fehlt.";
		a->text = g_strdup(text);
		g_ptr_array_add(aufgaben, a);
	}
	if (an(f->zeile[P_DURCHSCHRIFT].check)) {
		SondAufgabe *a = aufgabe_neu(f, P_DURCHSCHRIFT, SOND_AUFGABE_DURCHSCHRIFT);
		guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->beteiligter));

		if (i < f->kontakte->len) {
			GtkStringObject *name = gtk_drop_down_get_selected_item(
					GTK_DROP_DOWN(f->beteiligter));

			a->an_id = g_array_index(f->kontakte, gint64, i);
			a->text = g_strdup(gtk_string_object_get_string(name));
		} else
			fehler = "An wen geht die Durchschrift? Die Akte hat keine Beteiligten.";
		g_ptr_array_add(aufgaben, a);
	}
	if (!fehler && !punkte->len && !aufgaben->len)
		fehler = "Bitte mindestens einen Punkt ankreuzen.";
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
	if (!sond_schriftverkehr_verfuegen(f->client, f->d, punkte, aufgaben, an(f->geprueft),
			&error)) {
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

/* Haken und "wer"; @vorgabe: Kürzel oder "Sekretariat". Aufgaben gibt es nur an einer Akte */
static void zeile_bauen(Fenster *f, GtkWidget *grid, gint reihe, Punkt p, const gchar *titel,
		const gchar *vorgabe, GtkStringList *namen) {
	guint wahl = 0;

	for (guint i = 0; vorgabe && i < f->personen->len; i++)
		if (g_strcmp0(g_ptr_array_index(f->personen, i), vorgabe) == 0)
			wahl = i;
	f->zeile[p].check = gtk_check_button_new_with_label(titel);
	f->zeile[p].an = gtk_drop_down_new(G_LIST_MODEL(g_object_ref(namen)), NULL);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(f->zeile[p].an), wahl);
	gtk_widget_set_sensitive(f->zeile[p].check, f->akte_id > 0);
	gtk_grid_attach(GTK_GRID(grid), f->zeile[p].check, 0, reihe, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), f->zeile[p].an, 1, reihe, 1, 1);
}

/* Auswahl der Beteiligten, vorgewählt der Mandant */
static GtkWidget* beteiligte_auswahl(Fenster *f) {
	GtkStringList *namen = gtk_string_list_new(NULL);
	GPtrArray *kanten = f->akte_id > 0 ? sond_client_load_edges(f->client, f->akte_id,
			"Beteiligter", FALSE, NULL) : NULL;
	GtkWidget *auswahl = NULL;
	guint mandant = GTK_INVALID_LIST_POSITION;

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		g_autofree gchar *name = kontakt_wert(en->node, "name");
		g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
		g_autofree gchar *eintrag = g_strconcat(vorname, vorname[0] ? " " : "", name, NULL);
		gint64 id = sond_graph_node_get_id(en->node);

		if (mandant == GTK_INVALID_LIST_POSITION && g_str_has_prefix(rolle, "Mandant"))
			mandant = i;
		g_array_append_val(f->kontakte, id);
		gtk_string_list_append(namen, eintrag);
	}
	if (kanten)
		g_ptr_array_unref(kanten);
	auswahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	if (mandant != GTK_INVALID_LIST_POSITION)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(auswahl), mandant);

	return auswahl;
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
	GtkStringList *namen = NULL;
	gint r = 0;

	f->client = g_object_ref(client);
	f->kontakte = g_array_new(FALSE, FALSE, sizeof(gint64));
	f->d = d;
	f->akte_id = akte_id;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->fertig = fertig;
	f->fertig_data = user_data;
	f->personen = kal_sb_kuerzel_laden(client, &eigenes);
	g_ptr_array_add(f->personen, g_strdup(SOND_VERFUEGUNG_SEKRETARIAT));
	namen = gtk_string_list_new(NULL);
	for (guint i = 0; i < f->personen->len; i++)
		gtk_string_list_append(namen, g_ptr_array_index(f->personen, i));

	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Verfügen");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 520, -1);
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

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
	f->abheften = gtk_check_button_new_with_label("Abheften (zu den Akten)");
	gtk_grid_attach(GTK_GRID(grid), f->abheften, 0, r++, 2, 1);

	zeile_bauen(f, grid, r++, P_VORLAGE, "Akte vorlegen an", eigenes, namen);
	f->faellig = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(f->faellig), "TT.MM.JJJJ, leer = sobald Zeit ist");
	gtk_grid_attach(GTK_GRID(grid), text_links("      bis"), 0, r, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), f->faellig, 1, r++, 1, 1);

	zeile_bauen(f, grid, r++, P_AUFTRAG, "Auftrag an", SOND_VERFUEGUNG_SEKRETARIAT, namen);
	f->auftrag = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(f->auftrag), "z. B. Mandant anrufen");
	gtk_widget_set_hexpand(f->auftrag, TRUE);
	gtk_grid_attach(GTK_GRID(grid), f->auftrag, 0, r++, 2, 1);

	zeile_bauen(f, grid, r++, P_DURCHSCHRIFT, "Durchschrift durch",
			SOND_VERFUEGUNG_SEKRETARIAT, namen);
	f->beteiligter = beteiligte_auswahl(f);
	gtk_grid_attach(GTK_GRID(grid), text_links("      an"), 0, r, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), f->beteiligter, 1, r++, 1, 1);

	gtk_grid_attach(GTK_GRID(grid), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), 0, r++, 2, 1);
	f->wiedervorlage = kalender_zeile(f, grid, r++, "Wiedervorlage", "Anlegen …",
			G_CALLBACK(on_wiedervorlage));
	f->frist = kalender_zeile(f, grid, r++, "Frist", "Anlegen …", G_CALLBACK(on_frist));
	f->geprueft = gtk_check_button_new_with_label("auf Fristen geprüft");
	gtk_grid_attach(GTK_GRID(grid), f->geprueft, 0, r++, 2, 1);
	gtk_box_append(GTK_BOX(box), grid);
	g_object_unref(namen);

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
