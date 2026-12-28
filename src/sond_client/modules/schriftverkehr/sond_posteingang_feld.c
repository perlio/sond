/*
 sond (sond_posteingang_feld.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_posteingang_feld.h"

#include "sond_eingang_fenster.h"
#include "../sond_posteingang.h"
#include "../sond_postfach.h"

typedef struct {
	SondClient *client;
	SondPostArt art;
	GtkWidget *seite, *ordner_label, *liste, *meldung;
	gchar *ordner;              /* NULL: keiner festgelegt */
	GPtrArray *fremde;          /* SondPosten*, gewählt und noch nicht importiert */
	GFileMonitor *waechter;
	guint nachlesen;            /* Idle- bzw. Timeout-Quelle */
	gboolean mails_laeuft;
	SondImap konto;             /* host NULL: keines */
	void (*importiert)(gpointer);
	gpointer user_data;
} Feld;

static void feld_free(gpointer data) {
	Feld *f = data;

	if (f->nachlesen)
		g_source_remove(f->nachlesen);
	if (f->waechter)
		g_file_monitor_cancel(f->waechter);
	g_clear_object(&f->waechter);
	sond_postfach_konto_leeren(&f->konto);
	g_free(f->ordner);
	g_ptr_array_unref(f->fremde);
	g_clear_object(&f->client);
	g_free(f);
}

static void melden(Feld *f, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(f->meldung), text);
}

static GtkWindow* fenster(Feld *f) {
	GtkRoot *root = gtk_widget_get_root(f->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

/* ---- Zeilen ---------------------------------------------------------------------------------- */

static SondPosten* posten_von(GtkListBoxRow *row) {
	return g_object_get_data(G_OBJECT(row), "posten");
}

static GtkListBoxRow* zeile_zu(Feld *f, const gchar *schluessel) {
	GtkListBoxRow *row = NULL;

	for (gint i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), i)); i++)
		if (g_strcmp0(posten_von(row)->schluessel, schluessel) == 0)
			return row;

	return NULL;
}

static void on_entfernen(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	GtkWidget *row = gtk_widget_get_ancestor(GTK_WIDGET(button), GTK_TYPE_LIST_BOX_ROW);

	/* eine Mail bleibt ausgeblendet, im Postfach ändert sich nichts */
	sond_posteingang_ausblenden(posten_von(GTK_LIST_BOX_ROW(row))->schluessel);
	gtk_list_box_remove(GTK_LIST_BOX(f->liste), row);
}

static GtkWidget* spalte(GtkWidget *box, const gchar *text, gint zeichen, gboolean dehnt) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
	gtk_widget_set_hexpand(label, dehnt);
	gtk_widget_set_tooltip_text(label, text);
	gtk_box_append(GTK_BOX(box), label);

	return label;
}

/* übernimmt @p */
static void zeile_neu(Feld *f, SondPosten *p) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *row = gtk_list_box_row_new();
	g_autoptr(GDateTime) zeit = g_date_time_new_from_unix_local(p->mtime);
	g_autofree gchar *wann = g_date_time_format(zeit, "%d.%m.%Y %H:%M");

	gtk_widget_set_margin_start(box, 8);
	gtk_widget_set_margin_end(box, 4);
	spalte(box, wann, 16, FALSE);
	if (f->art == SOND_POST_MAIL) {
		spalte(box, p->von, 24, FALSE);
		spalte(box, *p->betreff ? p->betreff : "ohne Betreff", 30, TRUE);
	} else {
		g_autofree gchar *name = g_path_get_basename(p->schluessel);
		g_autofree gchar *titel = p->is_dir ? g_strconcat(name, G_DIR_SEPARATOR_S, NULL) :
				g_strdup(name);

		gtk_widget_set_tooltip_text(spalte(box, titel, 40, TRUE), p->schluessel);
	}
	if (f->art == SOND_POST_MAIL) {
		GtkWidget *entfernen = gtk_button_new_from_icon_name("window-close-symbolic");

		gtk_widget_add_css_class(entfernen, "flat");
		gtk_widget_set_tooltip_text(entfernen, "Ausblenden; im Postfach bleibt die Mail");
		g_signal_connect(entfernen, "clicked", G_CALLBACK(on_entfernen), f);
		gtk_box_append(GTK_BOX(box), entfernen);
	}
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
	g_object_set_data_full(G_OBJECT(row), "posten", p, sond_posten_free);
	gtk_list_box_append(GTK_LIST_BOX(f->liste), row);
}

/* ---- Eingangsfenster ------------------------------------------------------------------------- */

static void oeffnen(Feld *f, const SondPosten *p, guint lfd_nr, guint year);
static void naechste_fremde(Feld *f, guint lfd_nr, guint year);

static void on_importiert(const SondPosten *p, const SondEingangErgebnis *e, gpointer halter) {
	Feld *f = g_object_get_data(G_OBJECT(halter), "feld");
	GtkListBoxRow *row = zeile_zu(f, p->schluessel);
	GtkListBoxRow *naechste = NULL;

	if (row) {
		gint i = gtk_list_box_row_get_index(row);

		gtk_list_box_remove(GTK_LIST_BOX(f->liste), GTK_WIDGET(row));
		naechste = gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), i);
	}
	if (!naechste)
		naechste = gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), 0);
	melden(f, e->meldung);
	if (f->importiert)
		f->importiert(f->user_data);
	if (e->weiter && naechste)
		oeffnen(f, posten_von(naechste), e->lfd_nr, e->year);
}

static void oeffnen(Feld *f, const SondPosten *p, guint lfd_nr, guint year) {
	sond_eingang_fenster_zeigen(fenster(f), f->client, p, f->ordner,
			f->art == SOND_POST_MAIL ? &f->konto : NULL, lfd_nr, year,
			gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), 1) != NULL, on_importiert,
			G_OBJECT(f->seite));
}

/* ---- von anderswo ---------------------------------------------------------------------------- */

static void on_fremde_importiert(const SondPosten *p, const SondEingangErgebnis *e,
		gpointer halter) {
	Feld *f = g_object_get_data(G_OBJECT(halter), "feld");
	GtkListBoxRow *row = zeile_zu(f, p->schluessel);

	if (row)
		gtk_list_box_remove(GTK_LIST_BOX(f->liste), GTK_WIDGET(row));
	melden(f, e->meldung);
	if (f->importiert)
		f->importiert(f->user_data);
	if (e->weiter) {
		naechste_fremde(f, e->lfd_nr, e->year);
	} else if (f->fremde->len) {
		g_autofree gchar *text = g_strdup_printf("%s\n%u weitere gewählte nicht importiert.",
				e->meldung, f->fremde->len);

		melden(f, text);
		g_ptr_array_set_size(f->fremde, 0);
	}
}

/* die gewählten nacheinander, solange "Importieren und weiter" gewählt wird */
static void naechste_fremde(Feld *f, guint lfd_nr, guint year) {
	SondPosten *p = NULL;

	if (!f->fremde->len)
		return;
	p = g_ptr_array_steal_index(f->fremde, 0);
	sond_eingang_fenster_zeigen(fenster(f), f->client, p, f->ordner, NULL, lfd_nr, year,
			f->fremde->len > 0, on_fremde_importiert, G_OBJECT(f->seite));
	sond_posten_free(p);
}

static void on_doppelklick(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	oeffnen(user_data, posten_von(row), 0, 0);
}

/* ---- Ordner ---------------------------------------------------------------------------------- */

/* den Ordner lesen; vorhandene Zeilen bleiben */
static void lesen(Feld *f) {
	GPtrArray *dateien = NULL;
	g_autoptr(GHashTable) da = g_hash_table_new(g_str_hash, g_str_equal);
	GtkListBoxRow *row = NULL;
	GError *error = NULL;

	if (f->ordner && !(dateien = sond_posteingang_lesen(f->ordner, &error))) {
		g_autofree gchar *text = g_strdup_printf("Posteingangsordner nicht lesbar: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);
	}
	for (guint i = 0; dateien && i < dateien->len; i++) {
		SondPostDatei *d = g_ptr_array_index(dateien, i);

		g_hash_table_add(da, d->pfad);
		if (!zeile_zu(f, d->pfad)) {
			SondPosten *p = g_new0(SondPosten, 1);

			p->schluessel = g_strdup(d->pfad);
			p->is_dir = d->is_dir;
			p->mtime = d->mtime;
			zeile_neu(f, p);
		}
	}
	for (gint i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), i));) {
		SondPosten *p = posten_von(row);

		if (!g_hash_table_contains(da, p->schluessel))
			gtk_list_box_remove(GTK_LIST_BOX(f->liste), GTK_WIDGET(row));
		else
			i++;
	}
	if (dateien)
		g_ptr_array_unref(dateien);
}

static gboolean nachlesen(gpointer data) {
	Feld *f = data;

	f->nachlesen = 0;
	lesen(f);

	return G_SOURCE_REMOVE;
}

static void on_ordner_geaendert(GFileMonitor *monitor, GFile *datei, GFile *andere,
		GFileMonitorEvent ereignis, gpointer user_data) {
	Feld *f = user_data;

	if (!f->nachlesen)
		f->nachlesen = g_timeout_add_seconds(1, nachlesen, f);
}

static void ordner_setzen(Feld *f, const gchar *ordner) {
	g_autofree gchar *text = NULL;

	if (f->waechter)
		g_file_monitor_cancel(f->waechter);
	g_clear_object(&f->waechter);
	g_free(f->ordner);
	f->ordner = g_strdup(ordner);
	text = f->ordner ? g_strdup(f->ordner) : g_strdup("kein Posteingangsordner festgelegt (Verwaltung, Register Arbeitsplatz)");
	gtk_label_set_text(GTK_LABEL(f->ordner_label), text);
	if (f->ordner) {
		g_autoptr(GFile) dir = g_file_new_for_path(f->ordner);

		f->waechter = g_file_monitor_directory(dir, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
		if (f->waechter)
			g_signal_connect(f->waechter, "changed", G_CALLBACK(on_ordner_geaendert), f);
	}
	lesen(f);
}

/* nicht in die Liste, sondern gleich ins Eingangsfenster */
static void hinzufuegen(Feld *f, GListModel *liste) {
	g_ptr_array_set_size(f->fremde, 0);
	for (guint i = 0; liste && i < g_list_model_get_n_items(liste); i++) {
		g_autoptr(GFile) datei = g_list_model_get_item(liste, i);
		g_autofree gchar *pfad = g_file_get_path(datei);

		if (pfad) {
			SondPosten *p = g_new0(SondPosten, 1);

			p->schluessel = g_strdup(pfad);
			p->is_dir = g_file_test(pfad, G_FILE_TEST_IS_DIR);
			/* was im Posteingangsordner liegt, wandert danach nach "importiert" */
			p->hinzugefuegt = !f->ordner || !sond_posteingang_liegt_in(f->ordner, pfad);
			p->mtime = g_get_real_time() / G_USEC_PER_SEC;
			g_ptr_array_add(f->fremde, p);
		}
	}
	g_clear_object(&liste);
	naechste_fremde(f, 0, 0);
}

static void on_dateien_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	hinzufuegen(g_object_get_data(G_OBJECT(seite), "feld"),
			gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source), result, NULL));
	g_object_unref(seite);
}

static void on_ordnerquellen_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	hinzufuegen(g_object_get_data(G_OBJECT(seite), "feld"),
			gtk_file_dialog_select_multiple_folders_finish(GTK_FILE_DIALOG(source), result,
					NULL));
	g_object_unref(seite);
}

static void on_dateien(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_open_multiple(dialog, fenster(f), NULL, on_dateien_gewaehlt,
			g_object_ref(f->seite));
}

static void on_ordnerquellen(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_select_multiple_folders(dialog, fenster(f), NULL, on_ordnerquellen_gewaehlt,
			g_object_ref(f->seite));
}

/* ---- Kanzleipostfach ------------------------------------------------------------------------- */

static gboolean konto_holen(Feld *f) {
	const SondImap *konto = sond_client_get_imap(f->client);

	sond_postfach_konto_leeren(&f->konto);
	if (!konto) {
		melden(f, "Das Postfach ist nicht eingerichtet: Abschnitt [imap] mit host, user und "
				"password in der SondClient.conf.");

		return FALSE;
	}
	sond_postfach_konto_kopieren(&f->konto, konto);

	return TRUE;
}

static void mail_zeile(Feld *f, const SondPostMail *m, const gchar *schluessel) {
	g_autoptr(GTimeZone) zone = g_time_zone_new_local();
	g_autoptr(GDateTime) zeit = *m->datum ? g_date_time_new_from_iso8601(m->datum, zone) : NULL;
	SondPosten *p = g_new0(SondPosten, 1);

	p->schluessel = g_strdup(schluessel);
	p->mtime = zeit ? g_date_time_to_unix(zeit) : g_get_real_time() / G_USEC_PER_SEC;
	p->uid = m->uid;
	p->uidvalidity = m->uidvalidity;
	p->von = g_strdup(*m->name ? m->name : m->adresse);
	p->adresse = g_strdup(m->adresse);
	p->betreff = g_strdup(m->betreff);
	p->dateiname = sond_postfach_dateiname(m->datum, p->von, m->betreff);
	zeile_neu(f, p);
}

static void on_mails(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;
	Feld *f = g_object_get_data(G_OBJECT(seite), "feld");
	GError *error = NULL;
	GPtrArray *mails = sond_postfach_liste_finish(result, &error);

	f->mails_laeuft = FALSE;
	if (!mails) {
		g_autofree gchar *text = g_strdup_printf("Postfach nicht gelesen: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);
	} else {
		g_autoptr(GHashTable) weg = sond_posteingang_ausgeblendet();
		g_autoptr(GHashTable) da = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		GtkListBoxRow *row = NULL;
		guint verborgen = 0;
		g_autofree gchar *text = NULL;

		for (guint i = 0; i < mails->len; i++) {
			SondPostMail *m = g_ptr_array_index(mails, i);
			gchar *schluessel = g_strdup_printf("mail:%u:%u.eml", m->uidvalidity, m->uid);

			g_hash_table_add(da, schluessel);
			if (g_hash_table_contains(weg, schluessel))
				verborgen++;
			else if (!zeile_zu(f, schluessel))
				mail_zeile(f, m, schluessel);
		}
		/* was nicht mehr im Postfach ist */
		for (gint i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(f->liste), i));)
			if (!g_hash_table_contains(da, posten_von(row)->schluessel))
				gtk_list_box_remove(GTK_LIST_BOX(f->liste), GTK_WIDGET(row));
			else
				i++;
		text = verborgen ? g_strdup_printf("%u ausgeblendet", verborgen) : g_strdup("");
		melden(f, text);
		g_ptr_array_unref(mails);
	}
	g_object_unref(seite);
}

static void mails_abrufen(Feld *f) {
	if (f->mails_laeuft || !konto_holen(f))
		return;
	f->mails_laeuft = TRUE;
	melden(f, "Rufe Mails ab …");
	sond_postfach_liste_async(&f->konto, on_mails, g_object_ref(f->seite));
}

static void on_abrufen(GtkButton *button, gpointer user_data) {
	mails_abrufen(user_data);
}

static void on_einblenden(GtkButton *button, gpointer user_data) {
	sond_posteingang_alle_einblenden();
	mails_abrufen(user_data);
}

/* ---- Seite ----------------------------------------------------------------------------------- */

static void on_map(GtkWidget *seite, gpointer user_data) {
	Feld *f = user_data;

	if (f->art == SOND_POST_MAIL) {
		mails_abrufen(f);
	} else {
		/* in der Verwaltung kann inzwischen ein anderer Ordner festgelegt sein */
		g_autofree gchar *ordner = sond_posteingang_ordner_laden();

		if (g_strcmp0(ordner, f->ordner) != 0)
			ordner_setzen(f, ordner);
		else if (!f->nachlesen)
			f->nachlesen = g_idle_add(nachlesen, f);
	}
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, GCallback cb, Feld *f) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, f);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

GtkWidget* sond_posteingang_feld_new(SondClient *client, SondPostArt art,
		void (*importiert)(gpointer), gpointer user_data) {
	Feld *f = g_new0(Feld, 1);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *kopf = gtk_label_new("");

	f->client = g_object_ref(client);
	f->art = art;
	f->fremde = g_ptr_array_new_with_free_func(sond_posten_free);
	f->importiert = importiert;
	f->user_data = user_data;
	f->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

	gtk_label_set_xalign(GTK_LABEL(kopf), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(kopf), PANGO_ELLIPSIZE_MIDDLE);
	gtk_widget_set_hexpand(kopf, TRUE);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(leiste), kopf);
	if (art == SOND_POST_MAIL) {
		gtk_label_set_text(GTK_LABEL(kopf), "Kanzleipostfach, Doppelklick zum Importieren");
		knopf(leiste, "Mails abrufen", G_CALLBACK(on_abrufen), f);
		knopf(leiste, "Ausgeblendete zeigen", G_CALLBACK(on_einblenden), f);
	} else {
		f->ordner_label = kopf;
		knopf(leiste, "Dateien importieren …", G_CALLBACK(on_dateien), f);
		knopf(leiste, "Ordner importieren …", G_CALLBACK(on_ordnerquellen), f);
	}
	gtk_box_append(GTK_BOX(f->seite), leiste);

	f->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(f->liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(f->liste), FALSE);
	gtk_list_box_set_placeholder(GTK_LIST_BOX(f->liste), gtk_label_new("Nichts zu verteilen"));
	g_signal_connect(f->liste, "row-activated", G_CALLBACK(on_doppelklick), f);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), f->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(f->seite), scroll);

	f->meldung = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->meldung), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->meldung), TRUE);
	gtk_box_append(GTK_BOX(f->seite), f->meldung);

	g_object_set_data_full(G_OBJECT(f->seite), "feld", f, feld_free);
	g_signal_connect(f->seite, "map", G_CALLBACK(on_map), f);
	if (art == SOND_POST_DATEIEN) {
		g_autofree gchar *ordner = sond_posteingang_ordner_laden();

		ordner_setzen(f, ordner);
	}

	return f->seite;
}
