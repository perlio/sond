/*
 sond (sond_ausgang_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "../vorrat/sond_aufgabe_server.h"
#include "sond_ausgang_fenster.h"

#include <string.h>

#include "sond_ausfertigen.h"
#include "sond_schriftverkehr_server.h"
#include "sond_schreiben_fenster.h"
#include "sond_mail_fenster.h"
#include "sond_drucken.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../sond_import.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_file_helper.h"
#include "../../../sond_mail.h"

/* was nach Erfolg zu tun ist */
typedef struct {
	SondAusgangFertig fertig;
	gpointer user_data;
	GDestroyNotify frei;
} Danach;

static void danach_ende(Danach *n) {
	if (n->frei)
		n->frei(n->user_data);
	n->frei = NULL;
}

static void melden(GtkWindow *parent, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s: %s", was, grund);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
	g_clear_error(error);
}

static void status_setzen(GtkWidget *status, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	gtk_label_set_text(GTK_LABEL(status), text);
	g_clear_error(error);
}

static gboolean datum_lesen(GtkWidget *feld, gchar **iso, gchar **deutsch) {
	GDate tag;

	g_date_clear(&tag, 1);
	if (!sond_datum_feld_parse(gtk_editable_get_text(GTK_EDITABLE(feld)), &tag))
		return FALSE;
	*iso = g_strdup_printf("%04u-%02u-%02u", g_date_get_year(&tag), g_date_get_month(&tag),
			g_date_get_day(&tag));
	if (deutsch)
		*deutsch = g_strdup_printf("%02u.%02u.%04u", g_date_get_day(&tag),
				g_date_get_month(&tag), g_date_get_year(&tag));

	return TRUE;
}

static GtkWidget* datum_heute(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *heute = g_date_time_format(jetzt, "%d.%m.%Y");
	GtkWidget *feld = sond_datum_feld_new();

	gtk_editable_set_text(GTK_EDITABLE(feld), heute);

	return feld;
}

static void zeile(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, nr, 1, 1);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_grid_attach(GTK_GRID(grid), feld, 1, nr, 1, 1);
}

static GtkWidget* text_label(const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 60);

	return label;
}

/* Rahmen eines Dialogs: Inhalt, Statuszeile, "Abbrechen" und Bestätigung */
static GtkWidget* fenster_bauen(GtkWindow *parent, const gchar *titel, GtkWidget *box,
		const gchar *bestaetigen, GtkWidget **status, GtkWidget **ja, GtkWidget **nein) {
	GtkWidget *fenster = gtk_window_new();
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	*status = text_label("");
	gtk_box_append(GTK_BOX(box), *status);
	*nein = gtk_button_new_with_label("Abbrechen");
	*ja = gtk_button_new_with_label(bestaetigen);
	gtk_widget_add_css_class(*ja, "suggested-action");
	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(fuss), *nein);
	gtk_box_append(GTK_BOX(fuss), *ja);
	gtk_box_append(GTK_BOX(box), fuss);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_window_set_title(GTK_WINDOW(fenster), titel);
	gtk_window_set_default_size(GTK_WINDOW(fenster), 520, -1);
	gtk_window_set_transient_for(GTK_WINDOW(fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(fenster), TRUE);
	gtk_window_set_child(GTK_WINDOW(fenster), box);

	return fenster;
}

static void on_abbrechen(GtkButton *button, gpointer fenster) {
	gtk_window_destroy(GTK_WINDOW(fenster));
}

/* ---- Versandwege vorbereiten ---------------------------------------------------------------- */

/* je Weg ein Häkchen, in der Reihenfolge der Bits */
static GtkWidget* wege_haken(GtkWidget **haken, guint vorwahl) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	for (guint w = 0; w < SOND_WEGE; w++) {
		haken[w] = gtk_check_button_new_with_label(sond_weg_namen[w]);
		gtk_check_button_set_active(GTK_CHECK_BUTTON(haken[w]), (vorwahl >> w) & 1);
		gtk_box_append(GTK_BOX(box), haken[w]);
	}

	return box;
}

static guint wege_gewaehlt(GtkWidget **haken) {
	guint wege = 0;

	for (guint w = 0; w < SOND_WEGE; w++)
		if (haken[w] && gtk_check_button_get_active(GTK_CHECK_BUTTON(haken[w])))
			wege |= 1u << w;

	return wege;
}

static SondEmpfaenger* erster_empfaenger(const SondDokument *d) {
	return d->empfaenger && d->empfaenger->len ? g_ptr_array_index(d->empfaenger, 0) : NULL;
}

/* "An: ..." mit dem Versandvermerk aus der Anschrift */
static void adressat_zeigen(const SondDokument *d, GtkWidget *box) {
	g_autoptr(GString) an = g_string_new(NULL);
	SondEmpfaenger *erster = erster_empfaenger(d);
	g_autofree gchar *vermerk = NULL;

	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);
		gboolean schon = FALSE;

		for (guint k = 0; !schon && k < i; k++)
			schon = ((SondEmpfaenger*) g_ptr_array_index(d->empfaenger, k))->an_id == e->an_id;
		if (!schon)
			g_string_append_printf(an, "%s%s", an->len ? ", " : "An: ",
					e->name ? e->name : "?");
	}
	if (!an->len)
		return;
	gtk_box_append(GTK_BOX(box), text_label(an->str));
	vermerk = sond_versandvermerk(erster->anschrift);
	if (vermerk) {
		g_autofree gchar *zeile = g_strdup_printf("Vermerk im Schreiben: %s", vermerk);

		gtk_box_append(GTK_BOX(box), text_label(zeile));
	}
}

/* E-Mail erzeugen und Papier drucken, was die Wege verlangen; gespeichert wird noch nichts */
typedef struct {
	GtkWindow *parent;
	gchar *akte_dir;
	gchar **dateien;        /* PDF und Anlagen, absolut */
	gchar *stamm;           /* Name der E-Mail ohne Endung */
	gchar *eml;             /* relativ zu akte_dir, NULL ohne E-Mail */
	guint wege;
	/* @meldung: warum nicht, NULL bei Abbruch */
	void (*fertig)(gboolean ok, const gchar *eml, const gchar *meldung, gpointer user_data);
	gpointer user_data;
} Vorbereitung;

static void vorbereitung_ende(Vorbereitung *v, gboolean ok, const gchar *meldung) {
	if (!ok && v->eml) {
		g_autofree gchar *pfad = g_build_filename(v->akte_dir, v->eml, NULL);

		sond_remove(pfad, NULL);
	}
	v->fertig(ok, ok ? v->eml : NULL, meldung, v->user_data);
	g_clear_object(&v->parent);
	g_free(v->akte_dir);
	g_strfreev(v->dateien);
	g_free(v->stamm);
	g_free(v->eml);
	g_free(v);
}

static void vorbereitung_drucken(Vorbereitung *v) {
	GError *error = NULL;

	if ((v->wege & SOND_WEGE_PAPIER) && !sond_drucken(v->parent,
			(const gchar* const*) v->dateien, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : NULL;
		g_autofree gchar *meldung = grund ? g_strdup_printf("Nicht gedruckt: %s", grund) :
				g_strdup("Der Druck wurde abgebrochen.");

		g_clear_error(&error);
		vorbereitung_ende(v, FALSE, meldung);

		return;
	}
	vorbereitung_ende(v, TRUE, NULL);
}

static void on_mail_erzeugt(GBytes *nachricht, gpointer user_data) {
	Vorbereitung *v = user_data;
	GError *error = NULL;

	if (!nachricht) {
		vorbereitung_ende(v, FALSE, NULL);

		return;
	}
	if (!sond_mail_ablegen(v->akte_dir, SOND_ORDNER_AUSGANG, v->stamm, nachricht, &v->eml, &error)) {
		g_autofree gchar *grund = kal_fehlertext(error);
		g_autofree gchar *meldung = g_strdup_printf("E-Mail nicht abgelegt: %s", grund);

		g_clear_error(&error);
		vorbereitung_ende(v, FALSE, meldung);

		return;
	}
	vorbereitung_drucken(v);
}

/* @pdf: relativ zur Aktenbibliothek, schon vorhanden. @fertig wird genau einmal gerufen. */
static void vorbereiten(GtkWindow *parent, SondClient *client, const SondDokument *d,
		gint64 akte_id, const gchar *pdf, guint wege,
		void (*fertig)(gboolean, const gchar*, const gchar*, gpointer), gpointer user_data) {
	Vorbereitung *v = g_new0(Vorbereitung, 1);
	g_autofree gchar *vorlagen_dir = NULL, *text = NULL, *adresse = NULL, *name = NULL;
	g_autoptr(GStrvBuilder) pfade = g_strv_builder_new();
	g_auto(GStrv) anlagen = NULL;
	GError *error = NULL;

	v->parent = parent ? g_object_ref(parent) : NULL;
	v->wege = wege;
	v->fertig = fertig;
	v->user_data = user_data;
	if (sond_mail_verzeichnisse(client, akte_id, &v->akte_dir, &vorlagen_dir, &error))
		anlagen = sond_mail_anlagen(client, d, &error);
	if (!anlagen) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		g_clear_error(&error);
		vorbereitung_ende(v, FALSE, grund);

		return;
	}
	g_strv_builder_take(pfade, g_build_filename(v->akte_dir, pdf, NULL));
	g_strv_builder_addv(pfade, (const gchar**) anlagen);
	v->dateien = g_strv_builder_end(pfade);
	if (!(wege & SOND_WEG_EMAIL)) {
		vorbereitung_drucken(v);

		return;
	}
	name = g_path_get_basename(pdf);
	v->stamm = g_str_has_suffix(name, ".pdf") ? g_strndup(name, strlen(name) - 4) :
			g_strdup(name);
	adresse = sond_mail_adresse(client, d);
	text = sond_mail_begleittext(vorlagen_dir);
	sond_mail_fenster(parent, adresse, d->betreff, text, (const gchar* const*) v->dateien,
			on_mail_erzeugt, v);
}

/* ---- Ausfertigen --------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	gchar *dir;
	gchar *odt, *pdf, *pdf_relativ;
	gchar *iso, *deutsch;
	guint wege;
	GtkWidget *haken[SOND_WEGE];
	GtkWidget *fenster, *datum, *status, *ja, *nein;
} Ausfertigen;

static void ausfertigen_free(gpointer data) {
	Ausfertigen *a = data;

	danach_ende(&a->danach);
	g_clear_object(&a->client);
	sond_dokument_free(a->d);
	g_free(a->dir);
	g_free(a->odt);
	g_free(a->pdf);
	g_free(a->pdf_relativ);
	g_free(a->iso);
	g_free(a->deutsch);
	g_free(a);
}

/* freier Name in Ausgang/, nach dem Entwurf benannt */
static void pdf_ziel(Ausfertigen *a) {
	g_autofree gchar *name = g_path_get_basename(a->odt);
	gchar *punkt = strrchr(name, '.');
	g_autofree gchar *basis = NULL;

	if (punkt)
		*punkt = '\0';
	basis = g_strconcat(name, ".pdf", NULL);
	g_clear_pointer(&a->pdf, g_free);
	g_clear_pointer(&a->pdf_relativ, g_free);
	for (guint i = 1; !a->pdf; i++) {
		g_autofree gchar *datei = i == 1 ? g_strdup(basis) :
				sond_filename_add_counter(basis, i, TRUE);
		gchar *pfad = g_build_filename(a->dir, SOND_ORDNER_AUSGANG, datei, NULL);

		if (sond_exists(pfad))
			g_free(pfad);
		else {
			a->pdf = pfad;
			a->pdf_relativ = g_strconcat(SOND_ORDNER_AUSGANG, "/", datei, NULL);
		}
	}
}

/* LibreOffice braucht einige Sekunden: nicht im Hauptthread */
static void umwandeln_thread(GTask *task, gpointer source, gpointer data,
		GCancellable *cancellable) {
	Ausfertigen *a = data;
	GError *error = NULL;

	if (sond_ausfertigen_pdf(a->odt, a->deutsch, a->pdf, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

static void gesperrt(Ausfertigen *a, gboolean laeuft) {
	gtk_widget_set_sensitive(a->ja, !laeuft);
	gtk_widget_set_sensitive(a->nein, !laeuft);
	gtk_window_set_deletable(GTK_WINDOW(a->fenster), !laeuft);
}

static void on_vorbereitet(gboolean ok, const gchar *eml, const gchar *meldung,
		gpointer user_data) {
	Ausfertigen *a = user_data;
	GError *error = NULL;

	gesperrt(a, FALSE);
	if (ok && !sond_schriftverkehr_ausfertigen(a->client, a->d, a->pdf_relativ, eml, a->iso,
			a->wege, &error)) {
		if (eml) {
			g_autofree gchar *pfad = g_build_filename(a->dir, eml, NULL);

			sond_remove(pfad, NULL);
		}
		sond_remove(a->pdf, NULL);
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	if (!ok) {
		g_autofree gchar *text = g_strdup_printf("Nicht ausgefertigt. %s",
				meldung ? meldung : "");

		sond_remove(a->pdf, NULL);
		gtk_label_set_text(GTK_LABEL(a->status), text);

		return;
	}
	if (a->danach.fertig)
		a->danach.fertig(a->danach.user_data);
	/* "Jetzt senden?": das Versandfenster übernimmt Dokument und Aufruf */
	if (a->wege & SOND_WEG_EMAIL) {
		Danach danach = a->danach;

		a->danach = (Danach) { NULL, NULL, NULL };
		sond_versand_fenster_zeigen(gtk_window_get_transient_for(GTK_WINDOW(a->fenster)),
				a->client, g_steal_pointer(&a->d), a->akte_id, 0, "E-Mail", danach.fertig,
				danach.user_data, danach.frei);
	}
	gtk_window_destroy(GTK_WINDOW(a->fenster));
}

static void on_umgewandelt(GObject *source, GAsyncResult *result, gpointer user_data) {
	Ausfertigen *a = user_data;
	GError *error = NULL;

	if (!g_task_propagate_boolean(G_TASK(result), &error)) {
		gesperrt(a, FALSE);
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	gtk_label_set_text(GTK_LABEL(a->status), "");
	/* gesperrt bleibt es, bis E-Mail und Druck erledigt sind */
	vorbereiten(GTK_WINDOW(a->fenster), a->client, a->d, a->akte_id, a->pdf_relativ, a->wege,
			on_vorbereitet, a);
}

static void on_ausfertigen(GtkButton *button, gpointer user_data) {
	Ausfertigen *a = user_data;
	GError *error = NULL;
	GTask *task = NULL;

	g_clear_pointer(&a->iso, g_free);
	g_clear_pointer(&a->deutsch, g_free);
	if (!datum_lesen(a->datum, &a->iso, &a->deutsch)) {
		gtk_label_set_text(GTK_LABEL(a->status), "Das Datum ist nicht lesbar.");

		return;
	}
	a->wege = wege_gewaehlt(a->haken);
	if (!a->wege && erster_empfaenger(a->d)) {
		gtk_label_set_text(GTK_LABEL(a->status), "Es ist kein Versandweg angekreuzt.");

		return;
	}
	if (sond_ausfertigen_offen(a->odt)) {
		gtk_label_set_text(GTK_LABEL(a->status),
				"Der Entwurf ist noch geöffnet. Bitte erst speichern und schließen.");

		return;
	}
	if (!sond_import_ordner_anlegen(a->dir, &error)) {
		status_setzen(a->status, "Ordner nicht angelegt", &error);

		return;
	}
	pdf_ziel(a);
	gesperrt(a, TRUE);
	gtk_label_set_text(GTK_LABEL(a->status), "PDF wird erzeugt …");
	/* die Aufgabe hält das Fenster und damit @a fest */
	task = g_task_new(a->fenster, NULL, on_umgewandelt, a);
	g_task_set_task_data(task, a, NULL);
	g_task_run_in_thread(task, umwandeln_thread);
	g_object_unref(task);
}

void sond_ausfertigen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, SondAusgangFertig fertig, gpointer user_data, GDestroyNotify frei) {
	Ausfertigen *a = g_new0(Ausfertigen, 1);
	GtkWidget *box = NULL, *grid = NULL;
	const gchar *entwurf = sond_dokument_entwurf(d);
	g_autofree gchar *vorlagen_dir = NULL;
	GError *error = NULL;

	a->client = g_object_ref(client);
	a->d = d;
	a->akte_id = akte_id;
	a->danach = (Danach) { fertig, user_data, frei };
	if (sond_mail_verzeichnisse(client, akte_id, &a->dir, &vorlagen_dir, &error) && entwurf)
		a->odt = g_build_filename(a->dir, entwurf, NULL);
	if (!a->odt || !sond_exists(a->odt)) {
		if (!error)
			g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
					"Der Entwurf ist nicht erreichbar.");
		melden(parent, "Ausfertigen nicht möglich", &error);
		ausfertigen_free(a);

		return;
	}

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_box_append(GTK_BOX(box), text_label(entwurf));
	adressat_zeigen(d, box);
	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	a->datum = datum_heute();
	zeile(grid, 0, "Briefdatum", a->datum);
	{
		SondEmpfaenger *erster = erster_empfaenger(d);

		/* ohne Empfänger gibt es nichts zu versenden */
		if (erster)
			zeile(grid, 1, "Versand",
					wege_haken(a->haken, sond_versandwege(erster->anschrift)));
	}
	gtk_box_append(GTK_BOX(box), grid);
	a->fenster = fenster_bauen(parent, "Ausfertigen", box, "Ausfertigen", &a->status, &a->ja,
			&a->nein);
	g_object_set_data_full(G_OBJECT(a->fenster), "daten", a, ausfertigen_free);
	g_signal_connect(a->ja, "clicked", G_CALLBACK(on_ausfertigen), a);
	g_signal_connect(a->nein, "clicked", G_CALLBACK(on_abbrechen), a->fenster);
	gtk_window_present(GTK_WINDOW(a->fenster));
}

/* ---- weiterer Versandweg -------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	guint wege;
	GtkWidget *haken[SOND_WEGE];
	GtkWidget *fenster, *status, *ja, *nein;
} Wege;

static void wege_free(gpointer data) {
	Wege *w = data;

	danach_ende(&w->danach);
	g_clear_object(&w->client);
	sond_dokument_free(w->d);
	g_free(w);
}

static void on_weg_vorbereitet(gboolean ok, const gchar *eml, const gchar *meldung,
		gpointer user_data) {
	Wege *w = user_data;
	GError *error = NULL;

	gtk_widget_set_sensitive(w->ja, TRUE);
	gtk_widget_set_sensitive(w->nein, TRUE);
	if (!ok) {
		gtk_label_set_text(GTK_LABEL(w->status), meldung ? meldung : "");

		return;
	}
	if (!sond_schriftverkehr_wege(w->client, w->d, w->wege, eml, &error)) {
		status_setzen(w->status, "Nicht gespeichert", &error);

		return;
	}
	if (w->danach.fertig)
		w->danach.fertig(w->danach.user_data);
	if (w->wege & SOND_WEG_EMAIL) {
		SondDokument *d = sond_schriftverkehr_laden_dokument(w->client, w->d->id, NULL);
		Danach danach = w->danach;

		if (d) {
			w->danach = (Danach) { NULL, NULL, NULL };
			sond_versand_fenster_zeigen(
					gtk_window_get_transient_for(GTK_WINDOW(w->fenster)), w->client, d,
					w->akte_id, 0, "E-Mail", danach.fertig, danach.user_data, danach.frei);
		}
	}
	gtk_window_destroy(GTK_WINDOW(w->fenster));
}

static void on_weg_weiter(GtkButton *button, gpointer user_data) {
	Wege *w = user_data;

	w->wege = wege_gewaehlt(w->haken);
	if (!w->wege) {
		gtk_label_set_text(GTK_LABEL(w->status), "Es ist kein Versandweg angekreuzt.");

		return;
	}
	gtk_label_set_text(GTK_LABEL(w->status), "");
	gtk_widget_set_sensitive(w->ja, FALSE);
	gtk_widget_set_sensitive(w->nein, FALSE);
	vorbereiten(GTK_WINDOW(w->fenster), w->client, w->d, w->akte_id, sond_dokument_pdf(w->d),
			w->wege, on_weg_vorbereitet, w);
}

/* übernimmt @d und @danach */
static void weg_fenster(GtkWindow *parent, SondClient *client, SondDokument *d, gint64 akte_id,
		Danach danach) {
	Wege *w = g_new0(Wege, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	SondEmpfaenger *erster = erster_empfaenger(d);

	w->client = g_object_ref(client);
	w->d = d;
	w->akte_id = akte_id;
	w->danach = danach;
	gtk_box_append(GTK_BOX(box), text_label(sond_dokument_titel(d)));
	adressat_zeigen(d, box);
	gtk_box_append(GTK_BOX(box), wege_haken(w->haken,
			erster ? sond_versandwege(erster->anschrift) : 0));
	w->fenster = fenster_bauen(parent, "Versandweg wählen", box, "Weiter", &w->status, &w->ja,
			&w->nein);
	g_object_set_data_full(G_OBJECT(w->fenster), "daten", w, wege_free);
	g_signal_connect(w->ja, "clicked", G_CALLBACK(on_weg_weiter), w);
	g_signal_connect(w->nein, "clicked", G_CALLBACK(on_abbrechen), w->fenster);
	gtk_window_present(GTK_WINDOW(w->fenster));
}

/* ---- Versand ------------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	GPtrArray *offen;       /* offene Empfänger, gehören d */
	gchar *eml;             /* absoluter Pfad der wartenden E-Mail */
	GPtrArray *aufgaben;    /* offene SondVerfuegung */
	GPtrArray *aufgaben_haken;
	GPtrArray *diktate;     /* offene Aufträge (SondAufgabe) */
	GPtrArray *diktate_haken;
	GtkWidget *dd_weg;
	GtkWidget *mail;        /* Empfänger und Betreff der E-Mail */
	GtkWidget *angaben;     /* Versand von Hand */
	GtkWidget *dd_durchschrift;    /* NULL: keine Beteiligten zur Wahl */
	GArray *durchschrift_ids;      /* Kontakt je Eintrag ab der zweiten Stelle */
	GtkWidget *fenster, *datum, *zeit, *ausfertigungen, *abschriften, *status, *ja, *nein;
	/* was zu vermerken ist */
	GPtrArray *versand;
} Versand;

static void versand_free(gpointer data) {
	Versand *v = data;

	danach_ende(&v->danach);
	g_clear_object(&v->client);
	sond_dokument_free(v->d);
	g_free(v->eml);
	g_ptr_array_unref(v->offen);
	g_ptr_array_unref(v->aufgaben);
	g_ptr_array_unref(v->aufgaben_haken);
	g_ptr_array_unref(v->diktate);
	g_ptr_array_unref(v->diktate_haken);
	g_array_unref(v->durchschrift_ids);
	g_clear_pointer(&v->versand, g_ptr_array_unref);
	g_free(v);
}

static SondEmpfaenger* gewaehlter_weg(Versand *v) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(v->dd_weg));

	return i < v->offen->len ? g_ptr_array_index(v->offen, i) : NULL;
}

static gboolean ist_mail(const SondEmpfaenger *e) {
	return g_strcmp0(e->weg, "E-Mail") == 0;
}

static void schon_versandt_zeigen(const SondDokument *d, GtkWidget *box) {
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);
		g_autofree gchar *tag = NULL, *text = NULL;

		if (!e->datum)
			continue;
		tag = sond_zeitpunkt_anzeige(e->datum);
		text = g_strdup_printf("Schon versandt an %s%s%s am %s", e->name ? e->name : "?",
				e->weg ? " per " : "", e->weg ? e->weg : "", tag);
		gtk_box_append(GTK_BOX(box), text_label(text));
	}
}

/* "Durchschrift an": die übrigen Beteiligten, Mandanten zuerst; NULL, wenn es keinen gibt */
static GtkWidget* durchschrift_wahl(Versand *v) {
	GPtrArray *beteiligte = sond_client_load_edges(v->client, v->akte_id, "Beteiligter", FALSE,
			NULL);
	GtkStringList *namen = gtk_string_list_new(NULL);
	GtkWidget *wahl = NULL;

	gtk_string_list_append(namen, "keine");
	for (guint runde = 0; beteiligte && runde < 2; runde++)
		for (guint i = 0; i < beteiligte->len; i++) {
			SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
			gint64 id = sond_graph_node_get_id(en->node);
			g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
			g_autofree gchar *name = kontakt_wert(en->node, "name");
			g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
			g_autofree gchar *eintrag = g_strconcat(rolle, rolle[0] ? ": " : "", vorname,
					vorname[0] ? " " : "", name, NULL);
			gboolean schon = FALSE;

			if (g_str_has_prefix(rolle, "Mandant") != (runde == 0))
				continue;
			for (guint k = 0; !schon && v->d->empfaenger && k < v->d->empfaenger->len; k++)
				schon = ((SondEmpfaenger*) g_ptr_array_index(v->d->empfaenger, k))->an_id == id;
			for (guint k = 0; !schon && k < v->durchschrift_ids->len; k++)
				schon = g_array_index(v->durchschrift_ids, gint64, k) == id;
			if (schon)
				continue;
			g_array_append_val(v->durchschrift_ids, id);
			gtk_string_list_append(namen, eintrag);
		}
	g_clear_pointer(&beteiligte, g_ptr_array_unref);
	if (v->durchschrift_ids->len)
		wahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	else
		g_object_unref(namen);

	return wahl;
}

/* Anschreiben als Entwurf anlegen und öffnen */
static void durchschrift_anlegen(Versand *v, GtkWindow *parent) {
	guint wahl = v->dd_durchschrift ?
			gtk_drop_down_get_selected(GTK_DROP_DOWN(v->dd_durchschrift)) : 0;
	g_autofree gchar *pfad = NULL;
	GError *error = NULL;

	if (wahl == 0 || wahl > v->durchschrift_ids->len)
		return;
	pfad = sond_schreiben_durchschrift(v->client, v->akte_id,
			g_array_index(v->durchschrift_ids, gint64, wahl - 1), v->d, NULL, &error);
	if (!pfad) {
		melden(parent, "Versand vermerkt, aber kein Anschreiben zur Durchschrift angelegt",
				&error);

		return;
	}

	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, parent, NULL, NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

/* erst das Fenster zu, dann der Aufruf: er darf das Elternfenster schließen */
static void schliessen(Versand *v) {
	Danach danach = v->danach;

	v->danach = (Danach) { NULL, NULL, NULL };
	gtk_window_destroy(GTK_WINDOW(v->fenster));
	if (danach.fertig)
		danach.fertig(danach.user_data);
	danach_ende(&danach);
}

/* die vorbereiteten Vermerke speichern, Aufgaben abhaken, Fenster schließen */
static void versand_abschliessen(gpointer user_data) {
	Versand *v = user_data;
	g_autoptr(GString) offen = g_string_new(NULL);
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(v->fenster));
	GError *error = NULL;

	if (!sond_schriftverkehr_versenden(v->client, v->d, v->versand, &error)) {
		/* ein Teil kann gespeichert sein: neu öffnen zeigt den Stand */
		melden(parent, "Versand nicht (vollständig) vermerkt", &error);
		schliessen(v);

		return;
	}
	for (guint i = 0; i < v->aufgaben->len; i++) {
		SondVerfuegung *p = g_ptr_array_index(v->aufgaben, i);

		if (!gtk_check_button_get_active(
				GTK_CHECK_BUTTON(g_ptr_array_index(v->aufgaben_haken, i))))
			continue;
		if (!sond_schriftverkehr_ausgefuehrt(v->client, p, &error)) {
			g_autofree gchar *grund = error ? kal_fehlertext(error) :
					g_strdup("unbekannter Fehler");

			g_string_append_printf(offen, "\n%s: %s", p->art, grund);
			g_clear_error(&error);
		}
	}
	for (guint i = 0; i < v->diktate->len; i++) {
		SondAufgabe *a = g_ptr_array_index(v->diktate, i);

		if (!gtk_check_button_get_active(
				GTK_CHECK_BUTTON(g_ptr_array_index(v->diktate_haken, i))))
			continue;
		if (!sond_aufgabe_server_ausfuehren(v->client, a, &error)) {
			g_autofree gchar *grund = error ? kal_fehlertext(error) :
					g_strdup("unbekannter Fehler");

			g_string_append_printf(offen, "\n%s: %s", a->art, grund);
			g_clear_error(&error);
		}
	}
	if (offen->len) {
		GtkAlertDialog *dialog = gtk_alert_dialog_new(
				"Der Versand ist vermerkt, diese Aufgaben sind noch offen:%s", offen->str);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
	}
	durchschrift_anlegen(v, parent);
	schliessen(v);
}

/* die angekreuzten Aufgaben erledigt, der Weg vermerkt */
static void on_versenden(GtkButton *button, gpointer user_data) {
	Versand *v = user_data;
	SondEmpfaenger *wahl = gewaehlter_weg(v);
	g_autofree gchar *iso = NULL, *zeit = NULL, *warnung = NULL;
	g_autofree gchar *ausf = g_strstrip(g_strdup(
			gtk_editable_get_text(GTK_EDITABLE(v->ausfertigungen))));
	g_autofree gchar *abschr = g_strstrip(g_strdup(
			gtk_editable_get_text(GTK_EDITABLE(v->abschriften))));
	GError *error = NULL;

	if (!wahl)
		return;
	g_clear_pointer(&v->versand, g_ptr_array_unref);
	v->versand = g_ptr_array_new();
	if (!ist_mail(wahl)) {
		if (!datum_lesen(v->datum, &iso, NULL)) {
			gtk_label_set_text(GTK_LABEL(v->status), "Das Datum ist nicht lesbar.");

			return;
		}
		zeit = kal_zeit_zu_text(gtk_editable_get_text(GTK_EDITABLE(v->zeit)));
		if (!zeit) {
			gtk_label_set_text(GTK_LABEL(v->status), "Die Uhrzeit ist nicht lesbar (HH:MM).");

			return;
		}
		g_free(wahl->datum);
		wahl->datum = sond_zeitpunkt(iso, zeit);
		g_free(wahl->ausfertigungen);
		wahl->ausfertigungen = ausf[0] ? g_strdup(ausf) : NULL;
		g_free(wahl->abschriften);
		wahl->abschriften = abschr[0] ? g_strdup(abschr) : NULL;
		g_ptr_array_add(v->versand, wahl);
		versand_abschliessen(v);

		return;
	}

	/* eine Nachricht geht an alle: alle offenen E-Mail-Wege sind damit versandt */
	gtk_widget_set_sensitive(v->ja, FALSE);
	if (!v->eml || !sond_mail_datei_senden(v->client, v->eml, &warnung, &error)) {
		if (!v->eml)
			g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
					"Die abgelegte E-Mail ist nicht erreichbar.");
		status_setzen(v->status, "Nicht gesendet", &error);
		gtk_widget_set_sensitive(v->ja, TRUE);

		return;
	}
	if (warnung) {
		GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", warnung);

		gtk_alert_dialog_show(dialog, gtk_window_get_transient_for(GTK_WINDOW(v->fenster)));
		g_object_unref(dialog);
	}
	for (guint i = 0; i < v->offen->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(v->offen, i);

		if (!ist_mail(e))
			continue;
		g_free(e->datum);
		e->datum = sond_zeitpunkt_jetzt();
		g_ptr_array_add(v->versand, e);
	}
	versand_abschliessen(v);
}

static void on_weg_gewaehlt(Versand *v) {
	SondEmpfaenger *e = gewaehlter_weg(v);
	gboolean mail = e && ist_mail(e);

	gtk_widget_set_visible(v->mail, mail);
	gtk_widget_set_visible(v->angaben, !mail);
	gtk_button_set_label(GTK_BUTTON(v->ja), mail ? "Senden" : "Vermerken");
	gtk_button_set_label(GTK_BUTTON(v->nein), mail ? "Später senden" : "Abbrechen");
}

static void on_dd_weg(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	on_weg_gewaehlt(user_data);
}

static void on_weiterer_weg(GtkButton *button, gpointer user_data) {
	Versand *v = user_data;
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(v->fenster));
	SondDokument *d = sond_schriftverkehr_laden_dokument(v->client, v->d->id, NULL);
	Danach danach = v->danach;

	if (!d)
		return;
	v->danach = (Danach) { NULL, NULL, NULL };
	weg_fenster(parent, v->client, d, v->akte_id, danach);
	gtk_window_destroy(GTK_WINDOW(v->fenster));
}

/* Empfänger und Betreff der abgelegten Nachricht (g_free) */
static gchar* mail_angaben(const gchar *eml) {
	gchar *inhalt = NULL;
	gsize laenge = 0;
	g_autoptr(GBytes) nachricht = NULL;
	g_autofree gchar *an = NULL, *betreff = NULL, *name = NULL;

	if (!eml || !g_file_get_contents(eml, &inhalt, &laenge, NULL))
		return g_strdup("Die abgelegte E-Mail ist nicht erreichbar.");
	nachricht = g_bytes_new_take(inhalt, laenge);
	an = sond_mail_an(nachricht, &betreff);
	name = g_path_get_basename(eml);

	return g_strdup_printf("An: %s\nBetreff: %s\nDatei: %s", an ? an : "?",
			betreff ? betreff : "", name);
}

/* offene Aufträge der Akte, je mit den Fristen, die damit erledigt wären */
static void diktate_laden(Versand *v, GtkWidget *box) {
	GPtrArray *liste = sond_aufgabe_der_akte(v->client, v->akte_id, NULL);
	GHashTable *konten = kal_sb_konten_laden(v->client);

	for (guint i = 0; liste && i < liste->len; i++) {
		SondAufgabe *a = g_ptr_array_index(liste, i);
		g_autoptr(GString) text = NULL;
		GtkWidget *haken = NULL;

		if ((g_strcmp0(a->art, SOND_AUFGABE_AUFTRAG) != 0
				&& g_strcmp0(a->art, SOND_AUFGABE_DIKTAT) != 0)
				|| !sond_aufgabe_offen(a))
			continue;
		text = g_string_new(NULL);
		g_string_printf(text, "%s \"%s\"%s", a->art, a->text ? a->text : "",
				a->gruende ? ", damit erledigt:" : "");
		for (guint g = 0; a->gruende && a->gruende[g]; g++) {
			SondGraphNode *node = sond_client_load_node(v->client,
					g_ascii_strtoll(a->gruende[g], NULL, 10), NULL);

			if (node) {
				g_autofree gchar *satz = sond_aufgabe_grund_satz(node, konten);

				g_string_append_printf(text, "\n%s", satz);
				g_object_unref(node);
			}
		}
		haken = gtk_check_button_new_with_label(text->str);
		gtk_box_append(GTK_BOX(box), haken);
		g_ptr_array_add(v->diktate, g_ptr_array_steal_index(liste, i));
		g_ptr_array_add(v->diktate_haken, haken);
		i--;
	}
	g_hash_table_destroy(konten);
	g_clear_pointer(&liste, g_ptr_array_unref);
}

static void aufgaben_laden(Versand *v, GtkWidget *box) {
	GPtrArray *liste = sond_schriftverkehr_liste(v->client, v->akte_id, NULL);
	GHashTable *verfuegungen = liste ?
			sond_schriftverkehr_verfuegungen(v->client, liste, NULL) : NULL;

	for (guint i = 0; verfuegungen && i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);
		GPtrArray *punkte = g_hash_table_lookup(verfuegungen, &d->id);

		for (guint k = 0; punkte && k < punkte->len; k++) {
			SondVerfuegung *p = g_ptr_array_index(punkte, k);
			g_autofree gchar *tag = NULL, *text = NULL;
			GtkWidget *haken = NULL;

			if (g_strcmp0(p->stand, SOND_VERFUEGUNG_OFFEN) != 0
					|| (g_strcmp0(p->art, SOND_VERFUEGUNG_ANTWORT) != 0
							&& g_strcmp0(p->art, SOND_VERFUEGUNG_DURCHSCHRIFT) != 0
							&& g_strcmp0(p->art, SOND_AUFGABE_VORLAGE) != 0
							&& g_strcmp0(p->art, SOND_AUFGABE_DURCHSCHRIFT) != 0))
				continue;
			if (!v->aufgaben->len)
				gtk_box_append(GTK_BOX(box), text_label("Damit ausgeführt:"));
			tag = sond_zeitpunkt_anzeige(d->datum);
			text = g_strdup_printf("%s (Eingang %s%s%s)", p->art, tag,
					d->von_name ? " von " : "", d->von_name ? d->von_name : "");
			haken = gtk_check_button_new_with_label(text);
			gtk_box_append(GTK_BOX(box), haken);
			g_ptr_array_add(v->aufgaben, g_ptr_array_steal_index(punkte, k));
			g_ptr_array_add(v->aufgaben_haken, haken);
			k--;
		}
	}
	if (verfuegungen)
		g_hash_table_destroy(verfuegungen);
	g_clear_pointer(&liste, g_ptr_array_unref);
}

void sond_versand_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, gint64 an_id, const gchar *weg, SondAusgangFertig fertig,
		gpointer user_data, GDestroyNotify frei) {
	Versand *v = NULL;
	GtkWidget *box = NULL, *grid = NULL, *zeile_weg = NULL, *weiterer = NULL;
	g_autoptr(GPtrArray) offen = g_ptr_array_new();
	GtkStringList *namen = NULL;
	guint vorwahl = 0;

	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (sond_empfaenger_offen(e))
			g_ptr_array_add(offen, e);
	}
	if (!offen->len) {
		if (erster_empfaenger(d) && sond_dokument_pdf(d) && akte_id > 0)
			weg_fenster(parent, client, d, akte_id, (Danach) { fertig, user_data, frei });
		else {
			GtkAlertDialog *dialog = gtk_alert_dialog_new("Es ist nichts zu versenden.");

			gtk_alert_dialog_set_detail(dialog, "Dem Schreiben fehlt ein Empfänger, eine "
					"PDF-Datei oder die Akte.");
			gtk_alert_dialog_show(dialog, parent);
			g_object_unref(dialog);
			sond_dokument_free(d);
			if (frei)
				frei(user_data);
		}

		return;
	}

	v = g_new0(Versand, 1);
	v->client = g_object_ref(client);
	v->d = d;
	v->danach = (Danach) { fertig, user_data, frei };
	v->akte_id = akte_id;
	v->offen = g_ptr_array_ref(offen);
	v->aufgaben = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
	v->aufgaben_haken = g_ptr_array_new();
	v->diktate = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	v->diktate_haken = g_ptr_array_new();
	v->durchschrift_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	if (sond_dokument_mail(d) && akte_id > 0) {
		g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL;

		if (sond_mail_verzeichnisse(client, akte_id, &akte_dir, &vorlagen_dir, NULL))
			v->eml = g_build_filename(akte_dir, sond_dokument_mail(d), NULL);
	}

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_box_append(GTK_BOX(box), text_label(sond_dokument_titel(d)));
	schon_versandt_zeigen(d, box);
	namen = gtk_string_list_new(NULL);
	for (guint i = offen->len; i > 0; i--) {
		SondEmpfaenger *e = g_ptr_array_index(offen, i - 1);

		if ((!an_id || e->an_id == an_id) && (!weg || g_strcmp0(e->weg, weg) == 0))
			vorwahl = i - 1;
	}
	for (guint i = 0; i < offen->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(offen, i);
		g_autofree gchar *text = g_strdup_printf("%s an %s", e->weg, e->name ? e->name : "?");

		gtk_string_list_append(namen, text);
	}
	zeile_weg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	v->dd_weg = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(v->dd_weg), vorwahl);
	gtk_widget_set_hexpand(v->dd_weg, TRUE);
	gtk_box_append(GTK_BOX(zeile_weg), v->dd_weg);
	weiterer = gtk_button_new_with_label("Weiterer Weg …");
	gtk_widget_set_visible(weiterer, sond_dokument_pdf(d) != NULL && akte_id > 0);
	g_signal_connect(weiterer, "clicked", G_CALLBACK(on_weiterer_weg), v);
	gtk_box_append(GTK_BOX(zeile_weg), weiterer);
	gtk_box_append(GTK_BOX(box), zeile_weg);
	for (guint i = 0; d->anlagen && i < d->anlagen->len; i++) {
		const SondAnlage *anlage = g_ptr_array_index(d->anlagen, i);
		g_autofree gchar *text = g_strdup_printf("Beizufügen: %s",
				anlage->datei ? anlage->datei : "?");

		gtk_box_append(GTK_BOX(box), text_label(text));
	}

	{
		g_autofree gchar *angaben = mail_angaben(v->eml);

		v->mail = text_label(angaben);
		gtk_box_append(GTK_BOX(box), v->mail);
	}
	grid = gtk_grid_new();
	v->angaben = grid;
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	{
		g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
		g_autofree gchar *uhr = g_date_time_format(jetzt, "%H:%M");

		v->datum = datum_heute();
		zeile(grid, 0, "Versanddatum", v->datum);
		v->zeit = gtk_entry_new();
		gtk_editable_set_text(GTK_EDITABLE(v->zeit), uhr);
		zeile(grid, 1, "Uhrzeit", v->zeit);
	}
	v->ausfertigungen = gtk_entry_new();
	zeile(grid, 2, "Ausfertigungen", v->ausfertigungen);
	v->abschriften = gtk_entry_new();
	zeile(grid, 3, "Abschriften", v->abschriften);
	gtk_box_append(GTK_BOX(box), grid);
	/* nur, wenn es eine PDF zum Beifügen gibt */
	if (akte_id > 0 && sond_dokument_pdf(d))
		v->dd_durchschrift = durchschrift_wahl(v);
	if (v->dd_durchschrift) {
		GtkWidget *zeile_ds = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

		gtk_box_append(GTK_BOX(zeile_ds), gtk_label_new("Durchschrift an"));
		gtk_widget_set_hexpand(v->dd_durchschrift, TRUE);
		gtk_box_append(GTK_BOX(zeile_ds), v->dd_durchschrift);
		gtk_box_append(GTK_BOX(box), zeile_ds);
	}
	if (akte_id > 0) {
		aufgaben_laden(v, box);
		diktate_laden(v, box);
	}

	v->fenster = fenster_bauen(parent, "Versand", box, "Vermerken", &v->status, &v->ja,
			&v->nein);
	g_object_set_data_full(G_OBJECT(v->fenster), "daten", v, versand_free);
	g_signal_connect(v->ja, "clicked", G_CALLBACK(on_versenden), v);
	g_signal_connect(v->nein, "clicked", G_CALLBACK(on_abbrechen), v->fenster);
	g_signal_connect(v->dd_weg, "notify::selected", G_CALLBACK(on_dd_weg), v);
	on_weg_gewaehlt(v);
	gtk_window_present(GTK_WINDOW(v->fenster));
}

/* ---- Zurücknehmen -------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	GtkWindow *parent;
} Zurueck;

static void zurueck_free(Zurueck *z) {
	danach_ende(&z->danach);
	g_clear_object(&z->client);
	g_clear_object(&z->parent);
	sond_dokument_free(z->d);
	g_free(z);
}

/* was beim Zurücknehmen gelöscht wird: alles außer dem Entwurf */
static gboolean wird_geloescht(const SondDokument *d, const gchar *datei) {
	return g_strcmp0(datei, sond_dokument_entwurf(d)) != 0;
}

static void on_zurueck_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Zurueck *z = user_data;
	GError *error = NULL;
	g_auto(GStrv) dateien = g_strdupv(z->d->dateien);
	g_autofree gchar *entwurf = g_strdup(sond_dokument_entwurf(z->d));
	g_autofree gchar *dir = NULL, *vorlagen_dir = NULL;
	gboolean ok = FALSE;

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) != 1) {
		zurueck_free(z);

		return;
	}
	/* erst die Datenbank: scheitert sie, bleiben die Dateien. Eine E-Mail ohne Entwurf wird
	 * ganz verworfen. */
	if (sond_mail_verzeichnisse(z->client, z->akte_id, &dir, &vorlagen_dir, &error))
		ok = entwurf ? sond_schriftverkehr_zuruecknehmen(z->client, z->d, &error) :
				sond_schriftverkehr_loeschen(z->client, z->d->id, &error);
	if (!ok) {
		melden(z->parent, "Nicht zurückgenommen", &error);
		zurueck_free(z);

		return;
	}
	for (guint i = 0; dateien && dateien[i]; i++) {
		g_autofree gchar *pfad = g_build_filename(dir, dateien[i], NULL);

		if (g_strcmp0(dateien[i], entwurf) != 0 && sond_exists(pfad)
				&& !sond_remove(pfad, &error))
			melden(z->parent, "Zurückgenommen, aber eine Datei ist noch da", &error);
	}
	if (z->danach.fertig)
		z->danach.fertig(z->danach.user_data);
	zurueck_free(z);
}

void sond_ausgang_zuruecknehmen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, SondAusgangFertig fertig, gpointer user_data, GDestroyNotify frei) {
	static const gchar *knoepfe[] = { "Abbrechen", "Zurücknehmen", NULL };
	Zurueck *z = g_new0(Zurueck, 1);
	gboolean entwurf = sond_dokument_entwurf(d) != NULL;
	GtkAlertDialog *dialog = gtk_alert_dialog_new(entwurf ? "Ausfertigung zurücknehmen?" :
			"E-Mail verwerfen?");
	g_autoptr(GString) text = g_string_new(entwurf ?
			"Das Schreiben ist dann wieder Entwurf. Gelöscht wird:" :
			"Die E-Mail ist noch nicht versandt. Gelöscht wird:");

	for (guint i = 0; d->dateien && d->dateien[i]; i++)
		if (wird_geloescht(d, d->dateien[i]))
			g_string_append_printf(text, "\n%s", d->dateien[i]);
	z->client = g_object_ref(client);
	z->d = d;
	z->danach = (Danach) { fertig, user_data, frei };
	z->akte_id = akte_id;
	z->parent = parent ? g_object_ref(parent) : NULL;
	gtk_alert_dialog_set_detail(dialog, text->str);
	gtk_alert_dialog_set_buttons(dialog, knoepfe);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_choose(dialog, parent, NULL, on_zurueck_antwort, z);
	g_object_unref(dialog);
}
