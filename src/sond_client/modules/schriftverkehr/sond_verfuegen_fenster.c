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
	GtkWidget *termine;     /* Fristen und Wiedervorlagen der Akte, dann die neuen */
	GtkWidget *rollen;      /* um die Liste */
	GPtrArray *neue;        /* SondGraphNode, noch nicht gespeichert */
	gint ersetzt;           /* Index des neuen Termins, der gerade geändert wird, sonst -1 */
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	g_clear_object(&f->client);
	sond_dokument_free(f->d);
	g_ptr_array_unref(f->personen);
	sond_auftrag_maske_free(f->auftraege);
	g_clear_object(&f->namen);
	g_ptr_array_unref(f->neue);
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

static void termine_zeigen(Fenster *f);
static GtkWidget* text_links(const gchar *text);

static gchar* eigenschaft(SondGraphNode *node, const gchar *name) {
	return sond_graph_node_get_property_string(node, name);
}

/* "Frist  30.12.2026  Berufungsbegründung" */
static gchar* termin_text(SondGraphNode *node) {
	g_autofree gchar *typ = eigenschaft(node, "typ");
	g_autofree gchar *ende = eigenschaft(node, "ende");
	g_autofree gchar *grund = eigenschaft(node, "grund");
	g_autofree gchar *titel = eigenschaft(node, "titel");
	g_autofree gchar *tag = kal_datum_anzeige(ende);

	return g_strdup_printf("%s  %s  %s", g_strcmp0(typ, "Frist") == 0 ? "Frist" : "WV",
			tag ? tag : "", grund && *grund ? grund : titel && g_strcmp0(titel, typ) ? titel : "");
}

static gint nach_ende(gconstpointer a, gconstpointer b) {
	g_autofree gchar *x = eigenschaft(*(SondGraphNode* const*) a, "ende");
	g_autofree gchar *y = eigenschaft(*(SondGraphNode* const*) b, "ende");

	return g_strcmp0(x, y);
}

/* offene Fristen und Wiedervorlagen der Akte; NULL = nicht lesbar */
static GPtrArray* termine_laden(Fenster *f) {
	GPtrArray *kanten = sond_client_load_edges(f->client, f->akte_id, "Termin", FALSE, NULL);
	GPtrArray *termine = NULL;

	if (!kanten)
		return NULL;
	termine = g_ptr_array_new_with_free_func(g_object_unref);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *typ = eigenschaft(en->node, "typ");
		g_autofree gchar *erledigt = eigenschaft(en->node, "erledigt_am");

		if (!erledigt && (g_strcmp0(typ, "Frist") == 0 || g_strcmp0(typ, "Wiedervorlage") == 0))
			g_ptr_array_add(termine, g_object_ref(en->node));
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_sort(termine, nach_ende);

	return termine;
}

static void on_termin_geaendert(gpointer user_data) {
	termine_zeigen(user_data);
}

static void on_neuer_termin(SondGraphNode *node, gpointer user_data) {
	Fenster *f = user_data;

	if (f->ersetzt >= 0 && (guint) f->ersetzt < f->neue->len) {
		g_object_unref(f->neue->pdata[f->ersetzt]);
		f->neue->pdata[f->ersetzt] = node;
	} else
		g_ptr_array_add(f->neue, node);
	termine_zeigen(f);
}

static void on_termin_neu(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	f->ersetzt = -1;
	kalender_wvfrist_dialog_neu(GTK_WINDOW(f->fenster), f->client,
			g_object_get_data(G_OBJECT(button), "frist") != NULL, f->akte_id, NULL,
			on_neuer_termin, f);
}

static void on_neuen_aendern(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	f->ersetzt = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "index"));
	kalender_wvfrist_dialog_neu(GTK_WINDOW(f->fenster), f->client, FALSE, f->akte_id,
			g_ptr_array_index(f->neue, f->ersetzt), on_neuer_termin, f);
}

static void on_neuen_entfernen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	g_ptr_array_remove_index(f->neue,
			GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "index")));
	termine_zeigen(f);
}

/* gespeicherte Termine werden im Terminfenster sofort geändert */
static void on_aendern(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");

	kalender_wvfrist_dialog(GTK_WINDOW(f->fenster), f->client, *id, FALSE, 0,
			on_termin_geaendert, f);
}

static GtkWidget* termin_zeile(Fenster *f, const gchar *text) {
	GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *label = text_links(text);

	gtk_widget_set_hexpand(label, TRUE);
	gtk_box_append(GTK_BOX(zeile), label);
	gtk_box_append(GTK_BOX(f->termine), zeile);

	return zeile;
}

static GtkWidget* zeilen_knopf(Fenster *f, GtkWidget *zeile, const gchar *text, GCallback cb) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, f);
	gtk_box_append(GTK_BOX(zeile), button);

	return button;
}

static void termine_zeigen(Fenster *f) {
	GtkWidget *kind = NULL;
	g_autoptr(GPtrArray) termine = f->akte_id > 0 ? termine_laden(f) : NULL;

	while ((kind = gtk_widget_get_first_child(f->termine)))
		gtk_box_remove(GTK_BOX(f->termine), kind);

	if (f->akte_id > 0 && !termine)
		termin_zeile(f, "Die gespeicherten Termine sind nicht lesbar.");
	else if ((!termine || !termine->len) && !f->neue->len)
		termin_zeile(f, "keine");
	for (guint i = 0; i < f->neue->len; i++) {
		g_autofree gchar *text = termin_text(g_ptr_array_index(f->neue, i));
		g_autofree gchar *neu = g_strconcat("neu: ", text, NULL);
		GtkWidget *zeile = termin_zeile(f, neu);

		g_object_set_data(G_OBJECT(zeilen_knopf(f, zeile, "Ändern …",
				G_CALLBACK(on_neuen_aendern))), "index", GINT_TO_POINTER(i));
		g_object_set_data(G_OBJECT(zeilen_knopf(f, zeile, "Entfernen",
				G_CALLBACK(on_neuen_entfernen))), "index", GINT_TO_POINTER(i));
	}
	for (guint i = 0; termine && i < termine->len; i++) {
		SondGraphNode *node = g_ptr_array_index(termine, i);
		g_autofree gchar *text = termin_text(node);
		gint64 *id = g_new(gint64, 1);

		*id = sond_graph_node_get_id(node);
		g_object_set_data_full(G_OBJECT(zeilen_knopf(f, termin_zeile(f, text), "Ändern …",
				G_CALLBACK(on_aendern))), "id", id, g_free);
	}

	/* die Liste wächst bis zur Höchsthöhe mit; ohne Mindesthöhe bliebe sie so hoch wie beim Öffnen */
	guint zeilen = f->neue->len + (termine ? termine->len : 0);

	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(f->rollen),
			MIN(MAX(zeilen, 1) * 38, 220));
}

static void termine_verwerfen(Fenster *f, guint anzahl) {
	for (guint i = 0; i < anzahl; i++) {
		SondGraphNode *node = g_ptr_array_index(f->neue, i);

		sond_client_delete_node(f->client, node, NULL);
		sond_graph_node_set_id(node, 0);
	}
}

/* die neuen Termine speichern, sie bleiben gesperrt; FALSE: keiner ist gespeichert */
static gboolean termine_speichern(Fenster *f, GError **error) {
	for (guint i = 0; i < f->neue->len; i++)
		if (!kalender_wvfrist_anlegen(f->client, g_ptr_array_index(f->neue, i), f->akte_id,
				f->d->id, error)) {
			termine_verwerfen(f, i);

			return FALSE;
		}

	return TRUE;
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
static gboolean sammeln(Fenster *f, GPtrArray *aufgaben) {
	const gchar *fehler = NULL;

	g_clear_pointer(&f->d->ergebnis, g_free);
	if (an(f->schrank))
		f->d->ergebnis = g_strdup(SOND_VERFUEGUNG_SCHRANK);
	else {
		SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, person(f, f->vorlegen_an));
		const gchar *text = gtk_editable_get_text(GTK_EDITABLE(f->stichworte));

		a->akte_id = f->akte_id;
		a->text = text[0] ? g_strdup(text) : NULL;
		g_ptr_array_add(aufgaben, a);
	}
	sond_auftrag_maske_sammeln(f->auftraege, aufgaben, &fehler);
	if (fehler)
		meldung(GTK_WINDOW(f->fenster), fehler, NULL);

	return !fehler;
}

static void on_verfuegen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_aufgabe_free);
	GError *error = NULL;
	gboolean ok = FALSE;

	if (!sammeln(f, aufgaben))
		return;
	if (sond_auftrag_maske_ablegen(f->auftraege, aufgaben, &error)
			&& termine_speichern(f, &error)) {
		ok = sond_schriftverkehr_verfuegen(f->client, f->d, aufgaben, &error);
		if (!ok)
			termine_verwerfen(f, f->neue->len);
		for (guint i = 0; ok && i < f->neue->len; i++)
			sond_client_unlock_node(f->client,
					sond_graph_node_get_id(g_ptr_array_index(f->neue, i)), NULL);
	}
	if (!ok) {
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

void sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year, const gchar *akte_text,
		SondVerfuegenFertig fertig, gpointer user_data) {
	Fenster *f = g_new0(Fenster, 1);
	g_autofree gchar *eigenes = NULL;
	g_autofree gchar *kopfzeile = NULL;
	g_autofree gchar *datum = NULL;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	f->client = g_object_ref(client);
	f->d = d;
	f->akte_id = akte_id;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->fertig = fertig;
	f->fertig_data = user_data;
	f->neue = g_ptr_array_new_with_free_func(g_object_unref);
	f->ersetzt = -1;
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

	GtkWidget *ueberschrift = text_links("Fristen und Wiedervorlagen der Akte");
	GtkWidget *anlegen = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	gtk_widget_add_css_class(ueberschrift, "heading");
	f->termine = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	GtkWidget *rollen = f->rollen = gtk_scrolled_window_new();

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rollen), f->termine);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(rollen), TRUE);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(rollen), 220);
	for (gint frist = 1; frist >= 0; frist--) {
		GtkWidget *button = gtk_button_new_with_label(frist ? "Neue Frist …" :
				"Neue Wiedervorlage …");

		if (frist)
			g_object_set_data(G_OBJECT(button), "frist", GINT_TO_POINTER(1));
		gtk_widget_set_sensitive(button, akte_id > 0);
		g_signal_connect(button, "clicked", G_CALLBACK(on_termin_neu), f);
		gtk_box_append(GTK_BOX(anlegen), button);
	}
	gtk_box_append(GTK_BOX(box), ueberschrift);
	gtk_box_append(GTK_BOX(box), rollen);
	gtk_box_append(GTK_BOX(box), anlegen);
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

	/* wohin die Akte geht */
	GtkWidget *wohin = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	f->schrank = gtk_check_button_new_with_label("in den Schrank");
	f->vorlegen = gtk_check_button_new_with_label("sofort vorlegen an");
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

	GtkWidget *ok = gtk_button_new_with_label("Verfügen");
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");

	gtk_widget_add_css_class(ok, "suggested-action");
	g_signal_connect(ok, "clicked", G_CALLBACK(on_verfuegen), f);
	g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen), f);
	gtk_box_append(GTK_BOX(leiste), ok);
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(box), leiste);

	termine_zeigen(f);
	gtk_window_present(GTK_WINDOW(f->fenster));
}
