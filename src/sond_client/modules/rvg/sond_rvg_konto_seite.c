/*
 sond (sond_rvg_konto_seite.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_rvg_konto_seite.h"

#include <string.h>

#include "../kalender/sond_kalender_hilfen.h"
#include "../schriftverkehr/sond_mail_fenster.h"
#include "sond_rvg.h"
#include "sond_rvg_beleg.h"
#include "../buch/sond_buchung_server.h"
#include "../buch/sond_konto_server.h"
#include "sond_rvg_konto_server.h"

#define SPALTEN 5           /* Datum, Text, Honorar, Auslagen, Fremdgeld */
#define SPALTE_TEXT 1

typedef struct {
	SondClient *client;
	GtkWidget *seite, *liste, *hinweis, *btn_oeffnen, *btn_storno;
	GtkSizeGroup *spalten[SPALTEN];
	GtkWidget *saldo[3];    /* Honorar, Auslagen, Fremdgeld */
	gint64 akte_id;
	gchar *akte;
	GtkWindow *fenster;     /* auf dessen Aktivwerden neu geladen wird */
} Konto;

static void konto_free(gpointer data) {
	Konto *k = data;

	for (guint i = 0; i < SPALTEN; i++)
		g_object_unref(k->spalten[i]);
	g_object_unref(k->client);
	g_free(k->akte);
	g_free(k);
}

static void melden(Konto *k, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(k->hinweis), text);
}

static void fehler_melden(Konto *k, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	melden(k, text);
	g_clear_error(error);
}

static GtkWidget* zeile_bauen(Konto *k, const gchar *const *texte) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

	for (guint i = 0; i < SPALTEN; i++) {
		GtkWidget *label = gtk_label_new(texte[i]);

		/* die Beträge rechtsbündig */
		gtk_label_set_xalign(GTK_LABEL(label), i > SPALTE_TEXT ? 1.0f : 0.0f);
		gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
		if (i == SPALTE_TEXT) {
			/* umbrechen: auch das Ende ("storniert durch …") muss zu lesen sein */
			gtk_label_set_wrap(GTK_LABEL(label), TRUE);
			gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
			gtk_label_set_width_chars(GTK_LABEL(label), 20);
			gtk_widget_set_hexpand(label, TRUE);
		} else {
			gtk_label_set_width_chars(GTK_LABEL(label), i ? 13 : 10);
			gtk_size_group_add_widget(k->spalten[i], label);
		}
		gtk_box_append(GTK_BOX(box), label);
	}
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);

	return box;
}

/* Kopf und Salden stehen außerhalb der Liste: deren Zeilen sind beidseits 2 px eingerückt */
static void wie_listenzeile(GtkWidget *zeile) {
	gtk_widget_set_margin_start(zeile, gtk_widget_get_margin_start(zeile) + 2);
	gtk_widget_set_margin_end(zeile, gtk_widget_get_margin_end(zeile) + 2);
}

static SondRechnung* gewaehlt(Konto *k) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(k->liste));

	return row ? g_object_get_data(G_OBJECT(row), "rechnung") : NULL;
}

static void knoepfe(Konto *k) {
	SondRechnung *r = gewaehlt(k);

	gtk_widget_set_sensitive(k->btn_oeffnen, r && r->datei);
	gtk_widget_set_sensitive(k->btn_storno, r && sond_rechnung_abziehbar(r));
}

/* die Salden unter der Liste; @zeilen NULL: leer */
static void saldo_zeigen(Konto *k, GPtrArray *zeilen) {
	gint64 summen[3] = { 0 };

	if (zeilen)
		sond_konto_saldo(zeilen, &summen[0], &summen[1], &summen[2]);
	for (guint i = 0; i < 3; i++) {
		g_autofree gchar *text = zeilen ? sond_konto_betrag_text(summen[i]) : g_strdup("");

		gtk_label_set_text(GTK_LABEL(k->saldo[i]), text);
	}
}

/* @liste (element-type SondRechnung) wird geleert: die Rechnungen gehören dann den Zeilen */
static void zeigen(Konto *k, GPtrArray *liste, GPtrArray *buchungen, GPtrArray *konten) {
	g_autoptr(GPtrArray) zeilen = sond_konto_zeilen(liste);

	sond_konto_buchungen(zeilen, buchungen, konten);

	for (guint i = 0; i < zeilen->len; i++) {
		const SondKontoZeile *z = g_ptr_array_index(zeilen, i);
		g_autofree gchar *datum = kal_datum_anzeige(z->datum);
		g_autofree gchar *honorar = z->rechnung || z->honorar ?
				sond_konto_betrag_text(z->honorar) : g_strdup("");
		g_autofree gchar *auslagen = z->auslagen ?
				sond_konto_betrag_text(z->auslagen) : g_strdup("");
		g_autofree gchar *fremdgeld = z->fremdgeld ?
				sond_konto_betrag_text(z->fremdgeld) : g_strdup("");
		const gchar *texte[SPALTEN] = { datum, z->text, honorar, auslagen, fremdgeld };
		GtkWidget *row = gtk_list_box_row_new();

		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), zeile_bauen(k, texte));
		if (z->grau)
			gtk_widget_add_css_class(row, "dim-label");
		if (z->rechnung)
			g_object_set_data_full(G_OBJECT(row), "rechnung", (SondRechnung*) z->rechnung,
					(GDestroyNotify) sond_rechnung_free);
		gtk_list_box_append(GTK_LIST_BOX(k->liste), row);
	}
	saldo_zeigen(k, zeilen);
	if (!zeilen->len)
		melden(k, "Noch keine Buchung");
	g_ptr_array_set_free_func(liste, NULL);
	g_ptr_array_set_size(liste, 0);
}

static void laden(Konto *k) {
	GError *error = NULL;
	g_autoptr(GPtrArray) liste = NULL;
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) konten = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(k->liste));
	saldo_zeigen(k, NULL);
	melden(k, "");
	if (k->akte_id <= 0 || !sond_client_login(k->client, NULL)) {
		knoepfe(k);

		return;
	}
	liste = sond_rvg_konto_liste(k->client, k->akte_id, &error);
	if (liste)
		buchungen = sond_buchung_der_akte(k->client, k->akte_id, &error);
	if (buchungen)
		konten = sond_konto_liste(k->client, &error);
	/* ein halbes Konto wäre irreführend */
	if (!konten)
		fehler_melden(k, "Nicht geladen", &error);
	else
		zeigen(k, liste, buchungen, konten);
	knoepfe(k);
}

static GtkWindow* fenster_von(Konto *k) {
	GtkRoot *root = gtk_widget_get_root(k->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void oeffnen(Konto *k, const gchar *pfad) {
	g_autoptr(GFile) file = g_file_new_for_path(pfad);
	g_autoptr(GtkFileLauncher) launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, fenster_von(k), NULL, NULL, NULL);
}

static void on_oeffnen(GtkButton *button, gpointer user_data) {
	Konto *k = user_data;
	SondRechnung *r = gewaehlt(k);
	GError *error = NULL;
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *pfad = NULL;

	if (!r || !r->datei)
		return;
	if (!sond_mail_verzeichnisse(k->client, k->akte_id, &akte_dir, &vorlagen_dir, &error)) {
		fehler_melden(k, "Nicht geöffnet", &error);

		return;
	}
	pfad = g_build_filename(akte_dir, r->datei, NULL);
	if (g_file_test(pfad, G_FILE_TEST_EXISTS))
		oeffnen(k, pfad);
	else
		melden(k, "Die Datei ist nicht (mehr) da.");
}

static void stornieren(Konto *k, gint64 id) {
	GError *error = NULL;
	g_autofree gchar *meldung = NULL;
	g_autoptr(GPtrArray) alle = sond_rvg_konto_liste(k->client, k->akte_id, &error);

	if (!alle) {
		fehler_melden(k, "Nicht storniert", &error);

		return;
	}
	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *r = g_ptr_array_index(alle, i);

		if (r->id != id)
			continue;
		meldung = sond_rechnung_storno_hindernis(r, alle);
		if (!meldung && !sond_rvg_beleg_storno(k->client, k->akte_id, k->akte, r, &meldung,
				&error)) {
			fehler_melden(k, "Nicht storniert", &error);

			return;
		}
		break;
	}
	laden(k);
	if (meldung)
		melden(k, meldung);
}

typedef struct {
	GtkWidget *seite;       /* mit Referenz */
	gint64 id, akte_id;
} Frage;

static void on_storno_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Frage *f = user_data;
	Konto *k = g_object_get_data(G_OBJECT(f->seite), "konto");

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0
			&& k->akte_id == f->akte_id)
		stornieren(k, f->id);
	g_object_unref(f->seite);
	g_free(f);
}

static void on_storno(GtkButton *button, gpointer user_data) {
	static const char *const wahl[] = { "Stornieren", "Abbrechen", NULL };
	Konto *k = user_data;
	SondRechnung *r = gewaehlt(k);
	GtkAlertDialog *dialog = NULL;
	Frage *f = NULL;

	if (!r)
		return;
	f = g_new0(Frage, 1);
	f->seite = g_object_ref(k->seite);
	f->id = r->id;
	f->akte_id = k->akte_id;
	dialog = gtk_alert_dialog_new("Rechnung %s stornieren?", r->nummer);
	gtk_alert_dialog_set_detail(dialog, "In der E-Akte entsteht der Entwurf einer "
			"Stornorechnung. Storniert ist erst, wenn sie ausgefertigt ist.");
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, fenster_von(k), NULL, on_storno_antwort, f);
	g_object_unref(dialog);
}

static void on_auswahl(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) != NULL)
		knoepfe(user_data);
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	on_oeffnen(NULL, user_data);
}

/* nach dem Abrechnungsfenster: die neue Rechnung zeigen */
static void on_fenster_aktiv(GObject *fenster, GParamSpec *pspec, gpointer user_data) {
	Konto *k = user_data;

	if (gtk_window_is_active(GTK_WINDOW(fenster)) && gtk_widget_get_mapped(k->seite))
		laden(k);
}

/* jedes Mal neu laden: ausgefertigt wird auf einer anderen Seite */
static void on_map(GtkWidget *widget, gpointer user_data) {
	Konto *k = user_data;

	if (!k->fenster && (k->fenster = fenster_von(k)))
		g_signal_connect(k->fenster, "notify::is-active", G_CALLBACK(on_fenster_aktiv), k);
	laden(k);
}

/* die Seite verschwindet vor dem Fenster */
static void on_weg(GtkWidget *widget, gpointer user_data) {
	Konto *k = user_data;

	if (k->fenster)
		g_signal_handlers_disconnect_by_data(k->fenster, k);
	k->fenster = NULL;
}

static GtkWidget* knopf(Konto *k, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *b = gtk_button_new_with_label(text);

	g_signal_connect(b, "clicked", cb, k);
	gtk_box_append(GTK_BOX(leiste), b);

	return b;
}

GtkWidget* sond_rvg_konto_seite_new(SondClient *client, GtkWidget *abrechnung) {
	static const gchar *const koepfe[SPALTEN] = { "Datum", "Text", "Honorar €", "Auslagen €",
			"Fremdgeld €" };
	static const gchar *const leer[SPALTEN] = { "", "Saldo", "", "",
			"" };
	Konto *k = g_new0(Konto, 1);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *kopf = NULL;

	k->client = g_object_ref(client);
	for (guint i = 0; i < SPALTEN; i++)
		k->spalten[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	k->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

	/* oben, was Neues anlegt; unten, was die markierte Zeile betrifft */
	gtk_box_append(GTK_BOX(leiste), abrechnung);
	k->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(k->hinweis, "dim-label");
	gtk_label_set_wrap(GTK_LABEL(k->hinweis), TRUE);
	gtk_box_append(GTK_BOX(leiste), k->hinweis);
	gtk_box_append(GTK_BOX(k->seite), leiste);

	kopf = zeile_bauen(k, koepfe);
	wie_listenzeile(kopf);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(k->seite), kopf);

	k->liste = gtk_list_box_new();
	g_signal_connect(k->liste, "row-selected", G_CALLBACK(on_auswahl), k);
	g_signal_connect(k->liste, "row-activated", G_CALLBACK(on_aktiviert), k);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(k->liste), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 180);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), k->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(k->seite), scroll);

	gtk_box_append(GTK_BOX(k->seite), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	kopf = zeile_bauen(k, leer);
	wie_listenzeile(kopf);
	gtk_widget_add_css_class(kopf, "heading");
	{
		GtkWidget *label = gtk_widget_get_first_child(kopf);

		for (guint i = 0; i < SPALTEN; i++, label = gtk_widget_get_next_sibling(label))
			if (i > SPALTE_TEXT)
				k->saldo[i - SPALTE_TEXT - 1] = label;
	}
	gtk_box_append(GTK_BOX(k->seite), kopf);

	gtk_box_append(GTK_BOX(fuss), gtk_label_new("Markiert:"));
	k->btn_oeffnen = knopf(k, fuss, "Öffnen", G_CALLBACK(on_oeffnen));
	k->btn_storno = knopf(k, fuss, "Stornieren …", G_CALLBACK(on_storno));
	gtk_box_append(GTK_BOX(k->seite), fuss);

	g_signal_connect(k->seite, "map", G_CALLBACK(on_map), k);
	g_signal_connect(k->seite, "unrealize", G_CALLBACK(on_weg), k);
	g_object_set_data_full(G_OBJECT(k->seite), "konto", k, konto_free);
	knoepfe(k);

	return k->seite;
}

void sond_rvg_konto_seite_laden(GtkWidget *seite, gint64 akte_id, const gchar *akte) {
	Konto *k = g_object_get_data(G_OBJECT(seite), "konto");

	k->akte_id = akte_id;
	g_free(k->akte);
	k->akte = g_strdup(akte ? akte : "");
	gtk_list_box_remove_all(GTK_LIST_BOX(k->liste));
	melden(k, "");
	if (gtk_widget_get_mapped(seite))
		laden(k);
	else
		knoepfe(k);
}
