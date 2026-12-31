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

#include "sond_ausgang_fenster.h"

#include <string.h>

#include "sond_ausfertigen.h"
#include "sond_schriftverkehr_server.h"
#include "../rvg/sond_rvg_beleg.h"
#include "sond_schreiben_fenster.h"
#include "sond_mail_fenster.h"
#include "sond_drucken.h"
#include "sond_durchschrift.h"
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

/* "An: ..." */
static void adressat_zeigen(const SondDokument *d, GtkWidget *box) {
	g_autoptr(GString) an = g_string_new(NULL);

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
}

/* ---- Ausfertigen --------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	gchar *dir;
	gchar *odt, *pdf, *pdf_relativ;
	gchar *briefbogen;                      /* NULL: es gibt keinen */
	gchar *ohne, *ohne_relativ;             /* die PDF ohne Briefkopf, mit Briefbogen */
	gchar *iso, *deutsch;
	gchar *nummer;                          /* Rechnung: ihre Nummer */
	guint wege;
	GtkWidget *haken[SOND_WEGE];
	GtkWidget *fenster, *datum, *status, *ja, *nein;
	gchar *vermerk;                 /* der in den Brief kommt */
	gboolean hat_feld;              /* der Entwurf hat {{vermerk}} */
	GtkWidget *l_vermerk;
	GPtrArray *anlagen, *anlage_haken;      /* was zum Ankreuzen steht */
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
	g_free(a->briefbogen);
	g_free(a->ohne);
	g_free(a->ohne_relativ);
	g_free(a->iso);
	g_free(a->deutsch);
	g_free(a->nummer);
	g_free(a->vermerk);
	g_clear_pointer(&a->anlagen, g_ptr_array_unref);
	g_clear_pointer(&a->anlage_haken, g_ptr_array_unref);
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
	g_clear_pointer(&a->ohne, g_free);
	g_clear_pointer(&a->ohne_relativ, g_free);
	for (guint i = 1; !a->pdf; i++) {
		g_autofree gchar *datei = i == 1 ? g_strdup(basis) :
				sond_filename_add_counter(basis, i, TRUE);
		g_autofree gchar *stamm = g_strndup(datei, strlen(datei) - 4);
		g_autofree gchar *ohne = g_strconcat(stamm, SOND_PDF_OHNE, NULL);
		g_autofree gchar *pfad = g_build_filename(a->dir, SOND_ORDNER_AUSGANG, datei, NULL);
		g_autofree gchar *pfad_ohne = g_build_filename(a->dir, SOND_ORDNER_AUSGANG, ohne, NULL);

		if (sond_exists(pfad) || sond_exists(pfad_ohne))
			continue;
		a->pdf = g_steal_pointer(&pfad);
		a->pdf_relativ = g_strconcat(SOND_ORDNER_AUSGANG, "/", datei, NULL);
		if (a->briefbogen) {
			a->ohne = g_steal_pointer(&pfad_ohne);
			a->ohne_relativ = g_strconcat(SOND_ORDNER_AUSGANG, "/", ohne, NULL);
		}
	}
}

static void pdfs_loeschen(Ausfertigen *a) {
	sond_remove(a->pdf, NULL);
	if (a->ohne)
		sond_remove(a->ohne, NULL);
}

/* LibreOffice braucht einige Sekunden: nicht im Hauptthread */
static void umwandeln_thread(GTask *task, gpointer source, gpointer data,
		GCancellable *cancellable) {
	Ausfertigen *a = data;
	GError *error = NULL;
	gboolean ok = sond_ausfertigen_pdf(a->odt, a->deutsch, a->vermerk, a->nummer,
			a->ohne ? a->ohne : a->pdf, &error);

	if (ok && a->ohne) {
		ok = sond_ausfertigen_briefkopf(a->ohne, a->briefbogen, a->pdf, &error);
		if (!ok)
			sond_remove(a->ohne, NULL);
	}
	if (ok)
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

static void gesperrt(Ausfertigen *a, gboolean laeuft) {
	gtk_widget_set_sensitive(a->ja, !laeuft);
	gtk_widget_set_sensitive(a->nein, !laeuft);
	gtk_window_set_deletable(GTK_WINDOW(a->fenster), !laeuft);
}

static void nummer_zurueck(Ausfertigen *a) {
	if (a->d->rechnung && a->iso)
		sond_rvg_beleg_nummer_zurueck(a->client, a->akte_id, a->d,
				(guint) g_ascii_strtoull(a->iso, NULL, 10));
}

/* die PDF ist da: speichern, dann folgt der Versand */
static void ausgefertigt(Ausfertigen *a) {
	GError *error = NULL;

	gesperrt(a, FALSE);
	if (!sond_schriftverkehr_ausfertigen(a->client, a->d, a->pdf_relativ, a->ohne_relativ,
			a->iso, a->wege, &error)) {
		pdfs_loeschen(a);
		nummer_zurueck(a);
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	/* ohne Buchung bleibt die Rechnung Entwurf */
	if (a->d->rechnung && !sond_rvg_beleg_buchen(a->client, a->akte_id, a->d, a->iso,
			a->pdf_relativ, &error)) {
		if (sond_schriftverkehr_zuruecknehmen(a->client, a->d, NULL)) {
			pdfs_loeschen(a);
			nummer_zurueck(a);
		}
		status_setzen(a->status, "Nicht ins Aktenkonto gebucht", &error);

		return;
	}
	if (a->danach.fertig)
		a->danach.fertig(a->danach.user_data);
	/* das Versandfenster übernimmt Dokument und Aufruf */
	if (a->wege) {
		Danach danach = a->danach;

		a->danach = (Danach) { NULL, NULL, NULL };
		sond_versand_fenster_zeigen(gtk_window_get_transient_for(GTK_WINDOW(a->fenster)),
				a->client, g_steal_pointer(&a->d), a->akte_id, 0, NULL, danach.fertig,
				danach.user_data, danach.frei);
	}
	gtk_window_destroy(GTK_WINDOW(a->fenster));
}

static void on_umgewandelt(GObject *source, GAsyncResult *result, gpointer user_data) {
	Ausfertigen *a = user_data;
	GError *error = NULL;

	if (!g_task_propagate_boolean(G_TASK(result), &error)) {
		gesperrt(a, FALSE);
		nummer_zurueck(a);
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	gtk_label_set_text(GTK_LABEL(a->status), "");
	ausgefertigt(a);
}

/* was die angehakten Wege in den Brief schreiben */
static void vermerk_zeigen(Ausfertigen *a) {
	SondEmpfaenger *erster = erster_empfaenger(a->d);
	g_autofree gchar *vermerk = NULL, *text = NULL, *im_entwurf = NULL;

	if (!erster)
		return;
	vermerk = sond_vermerk_bilden(wege_gewaehlt(a->haken), erster->anschrift);
	if (a->hat_feld)
		text = vermerk[0] ? g_strdup_printf("Vermerk im Brief: %s", vermerk) :
				g_strdup("Kein Vermerk im Brief");
	else {
		/* ohne Feld steht im Brief, was beim Anlegen hineinkam */
		im_entwurf = sond_versandvermerk(erster->anschrift);
		if (g_strcmp0(vermerk, im_entwurf ? im_entwurf : "") != 0)
			text = g_strdup_printf("Achtung: Der Entwurf hat kein Feld {{vermerk}}, im Brief "
					"bleibt es bei %s.", im_entwurf ? im_entwurf : "keinem Vermerk");
	}
	gtk_label_set_text(GTK_LABEL(a->l_vermerk), text ? text : "");
}

static void on_weg_haken(GtkCheckButton *haken, gpointer user_data) {
	vermerk_zeigen(user_data);
}

static void anlage_frei(gpointer data) {
	SondAnlage *an = data;

	g_free(an->datei);
	g_free(an);
}

static void anlage_anbieten(Ausfertigen *a, GtkWidget *box, gint64 id, const gchar *datei,
		const gchar *titel, gboolean gewaehlt) {
	SondAnlage *an = g_new0(SondAnlage, 1);
	GtkWidget *haken = gtk_check_button_new_with_label(titel);

	an->id = id;
	an->datei = g_strdup(datei);
	g_ptr_array_add(a->anlagen, an);
	g_ptr_array_add(a->anlage_haken, haken);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(haken), gewaehlt);
	gtk_widget_set_tooltip_text(haken, datei);
	gtk_box_append(GTK_BOX(box), haken);
}

/* die PDF-Dokumente der Akte zum Ankreuzen; schon Beigefügtes steht oben, angekreuzt */
static gboolean anlagen_zeigen(Ausfertigen *a, GtkWidget *box, GError **error) {
	g_autoptr(GPtrArray) liste = sond_schriftverkehr_liste(a->client, a->akte_id, error);

	if (!liste)
		return FALSE;
	a->anlagen = g_ptr_array_new_with_free_func(anlage_frei);
	a->anlage_haken = g_ptr_array_new();
	for (guint i = 0; a->d->anlagen && i < a->d->anlagen->len; i++) {
		const SondAnlage *an = g_ptr_array_index(a->d->anlagen, i);
		g_autofree gchar *name = an->datei ? g_path_get_basename(an->datei) : g_strdup("?");

		anlage_anbieten(a, box, an->id, an->datei, name, TRUE);
	}
	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);
		const gchar *pdf = sond_dokument_pdf(d);
		gboolean schon = !pdf || d->id == a->d->id;
		g_autofree gchar *tag = NULL, *titel = NULL;

		for (guint k = 0; !schon && k < a->anlagen->len; k++)
			schon = ((SondAnlage*) g_ptr_array_index(a->anlagen, k))->id == d->id;
		if (schon)
			continue;
		tag = sond_zeitpunkt_tag(d->datum);
		titel = g_strdup_printf("%s%s%s", tag ? tag : "", tag ? "  " : "",
				sond_dokument_titel(d));
		anlage_anbieten(a, box, d->id, pdf, titel, FALSE);
	}

	return TRUE;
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
	if (a->d->rechnung) {
		g_clear_pointer(&a->nummer, g_free);
		a->nummer = sond_rvg_beleg_nummer(a->client, a->akte_id, a->d,
				(guint) g_ascii_strtoull(a->iso, NULL, 10), &error);
		if (!a->nummer) {
			status_setzen(a->status, "Nicht ausgefertigt", &error);

			return;
		}
	}
	pdf_ziel(a);
	g_clear_pointer(&a->d->anlagen, g_ptr_array_unref);
	for (guint i = 0; i < a->anlage_haken->len; i++) {
		const SondAnlage *an = g_ptr_array_index(a->anlagen, i);

		if (gtk_check_button_get_active(GTK_CHECK_BUTTON(
				g_ptr_array_index(a->anlage_haken, i))))
			sond_dokument_anlage_anhaengen(a->d, an->id, an->datei);
	}
	g_clear_pointer(&a->vermerk, g_free);
	{
		SondEmpfaenger *erster = erster_empfaenger(a->d);

		a->vermerk = sond_vermerk_bilden(a->wege, erster ? erster->anschrift : NULL);
	}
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

	a->briefbogen = g_build_filename(vorlagen_dir, "Briefbogen.pdf", NULL);
	if (!sond_exists(a->briefbogen))
		g_clear_pointer(&a->briefbogen, g_free);

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_box_append(GTK_BOX(box), text_label(entwurf));
	gtk_box_append(GTK_BOX(box), text_label(a->briefbogen ? "Mit Briefbogen.pdf aus Vorlagen" :
			"Ohne Briefkopf: in Vorlagen liegt keine Briefbogen.pdf"));
	adressat_zeigen(d, box);
	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	a->datum = datum_heute();
	zeile(grid, 0, "Briefdatum", a->datum);
	{
		SondEmpfaenger *erster = erster_empfaenger(d);

		/* ohne Empfänger gibt es nichts zu versenden */
		if (erster) {
			zeile(grid, 1, "Versand",
					wege_haken(a->haken, sond_versandwege(erster->anschrift)));
			a->hat_feld = sond_ausfertigen_hat_feld(a->odt, "vermerk");
			a->l_vermerk = text_label("");
			zeile(grid, 2, "", a->l_vermerk);
			for (guint w = 0; w < SOND_WEGE; w++)
				g_signal_connect(a->haken[w], "toggled", G_CALLBACK(on_weg_haken), a);
			vermerk_zeigen(a);
		}
	}
	gtk_box_append(GTK_BOX(box), grid);
	{
		GtkWidget *haken_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		GtkWidget *scroll = gtk_scrolled_window_new();

		gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), haken_box);
		gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
		gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 140);
		gtk_box_append(GTK_BOX(box), text_label("Anlagen"));
		gtk_box_append(GTK_BOX(box), scroll);
		if (!anlagen_zeigen(a, haken_box, &error)) {
			melden(parent, "Ausfertigen nicht möglich", &error);
			g_object_ref_sink(box);
			g_object_unref(box);
			ausfertigen_free(a);

			return;
		}
	}
	a->fenster = fenster_bauen(parent, "Ausfertigen", box, "Ausfertigen", &a->status, &a->ja,
			&a->nein);
	g_object_set_data_full(G_OBJECT(a->fenster), "daten", a, ausfertigen_free);
	g_signal_connect(a->ja, "clicked", G_CALLBACK(on_ausfertigen), a);
	g_signal_connect(a->nein, "clicked", G_CALLBACK(on_abbrechen), a->fenster);
	gtk_window_present(GTK_WINDOW(a->fenster));
}

/* ---- erneut versenden -------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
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

static void on_weg_weiter(GtkButton *button, gpointer user_data) {
	Wege *w = user_data;
	SondDokument *d = NULL;
	GError *error = NULL;
	guint wege = wege_gewaehlt(w->haken);

	if (!wege) {
		gtk_label_set_text(GTK_LABEL(w->status), "Es ist kein Versandweg angekreuzt.");

		return;
	}
	if (!sond_schriftverkehr_wege(w->client, w->d, wege, &error)
			|| !(d = sond_schriftverkehr_laden_dokument(w->client, w->d->id, &error))) {
		status_setzen(w->status, "Nicht gespeichert", &error);

		return;
	}
	if (w->danach.fertig)
		w->danach.fertig(w->danach.user_data);

	Danach danach = w->danach;

	w->danach = (Danach) { NULL, NULL, NULL };
	sond_versand_fenster_zeigen(gtk_window_get_transient_for(GTK_WINDOW(w->fenster)),
			w->client, d, w->akte_id, 0, NULL, danach.fertig, danach.user_data, danach.frei);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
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
	w->fenster = fenster_bauen(parent, "Erneut versenden", box, "Weiter", &w->status, &w->ja,
			&w->nein);
	g_object_set_data_full(G_OBJECT(w->fenster), "daten", w, wege_free);
	g_signal_connect(w->ja, "clicked", G_CALLBACK(on_weg_weiter), w);
	g_signal_connect(w->nein, "clicked", G_CALLBACK(on_abbrechen), w->fenster);
	gtk_window_present(GTK_WINDOW(w->fenster));
}

/* ---- Eingangsbestätigung (beA) -------------------------------------------------------------- */

/* @quelle nach Ausgang/ kopieren, nach der PDF benannt; relativ zur Aktenbibliothek (g_free) */
static gchar* bestaetigung_ablegen(SondClient *client, gint64 akte_id, const SondDokument *d,
		const gchar *quelle, GError **error) {
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *pdf = NULL, *basis = NULL;
	g_autofree gchar *ordner = NULL;
	const gchar *endung = strrchr(quelle, '.');

	if (!sond_dokument_pdf(d)
			|| !sond_mail_verzeichnisse(client, akte_id, &akte_dir, &vorlagen_dir, error))
		return NULL;
	pdf = g_path_get_basename(sond_dokument_pdf(d));
	pdf[strlen(pdf) - 4] = '\0';
	basis = g_strconcat(pdf, " Eingangsbest\303\244tigung", endung ? endung : "", NULL);
	ordner = g_build_filename(akte_dir, SOND_ORDNER_AUSGANG, NULL);
	if (!sond_import_ordner_anlegen(akte_dir, error))
		return NULL;
	for (guint i = 1;; i++) {
		g_autofree gchar *name = i == 1 ? g_strdup(basis) :
				sond_filename_add_counter(basis, i, TRUE);
		g_autofree gchar *ziel = g_build_filename(ordner, name, NULL);

		if (sond_exists(ziel))
			continue;

		return sond_copy(quelle, ziel, FALSE, error) ?
				g_strconcat(SOND_ORDNER_AUSGANG, "/", name, NULL) : NULL;
	}
}

typedef struct {
	SondClient *client;
	SondDokument *d;
	gint64 akte_id, an_id;
	GtkWindow *parent;
	Danach danach;
} Nachtrag;

/* der Empfänger @an_id ohne Bestätigung, bei 0 der erste */
static SondEmpfaenger* ohne_bestaetigung(const SondDokument *d, gint64 an_id) {
	for (guint i = 0; an_id && d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (e->an_id == an_id && e->datum && !e->bestaetigung && g_strcmp0(e->weg, "beA") == 0)
			return e;
	}

	return sond_dokument_bestaetigung_offen(d);
}

static void on_nachtrag_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	Nachtrag *n = user_data;
	g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
	SondEmpfaenger *e = ohne_bestaetigung(n->d, n->an_id);
	GError *error = NULL;

	if (file && e) {
		g_autofree gchar *quelle = g_file_get_path(file);

		e->bestaetigung = bestaetigung_ablegen(n->client, n->akte_id, n->d, quelle, &error);
		if (!e->bestaetigung
				|| !sond_schriftverkehr_bestaetigung(n->client, n->d->id, e, &error))
			melden(n->parent, "Eingangsbest\303\244tigung nicht abgelegt", &error);
		else if (n->danach.fertig)
			n->danach.fertig(n->danach.user_data);
	}
	danach_ende(&n->danach);
	g_clear_object(&n->client);
	g_clear_object(&n->parent);
	sond_dokument_free(n->d);
	g_free(n);
}

void sond_ausgang_bestaetigung(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, gint64 an_id, SondAusgangFertig fertig, gpointer user_data,
		GDestroyNotify frei) {
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();
	SondEmpfaenger *e = ohne_bestaetigung(d, an_id);
	g_autofree gchar *titel = g_strdup_printf("Eingangsbest\303\244tigung: %s",
			e && e->name ? e->name : "?");
	Nachtrag *n = g_new0(Nachtrag, 1);

	n->client = g_object_ref(client);
	n->d = d;
	n->akte_id = akte_id;
	n->an_id = an_id;
	n->parent = parent ? g_object_ref(parent) : NULL;
	n->danach = (Danach) { fertig, user_data, frei };
	gtk_file_dialog_set_title(dialog, titel);
	gtk_file_dialog_open(dialog, parent, NULL, on_nachtrag_gewaehlt, n);
}

/* ---- Drucken -------------------------------------------------------------------------------- */

gboolean sond_ausgang_drucken(GtkWindow *parent, SondClient *client, const SondDokument *d,
		gint64 akte_id, const gchar *weg, gboolean mit_auswahl, GError **error) {
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL;
	g_autoptr(GStrvBuilder) pfade = g_strv_builder_new();
	g_auto(GStrv) anlagen = NULL, dateien = NULL;
	/* das Original auf den Briefbogen; sonst die Fassung mit gedrucktem Briefkopf */
	const gchar *ohne = g_strcmp0(weg, "Post") == 0 || g_strcmp0(weg, "Übergabe") == 0 ?
			sond_dokument_pdf_ohne(d) : NULL;

	if (!mit_auswahl && !sond_drucken_eingerichtet()) {
		sond_drucken_einstellungen(parent);
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
				"Bitte erst den Drucker einrichten.");

		return FALSE;
	}
	if (!sond_mail_verzeichnisse(client, akte_id, &akte_dir, &vorlagen_dir, error)
			|| !(anlagen = sond_mail_anlagen(client, d, error)))
		return FALSE;
	g_strv_builder_take(pfade, g_build_filename(akte_dir,
			ohne ? ohne : sond_dokument_pdf(d), NULL));
	g_strv_builder_addv(pfade, (const gchar**) anlagen);
	dateien = g_strv_builder_end(pfade);

	return mit_auswahl ? sond_drucken(parent, (const gchar* const*) dateien, error) :
			sond_drucken_direkt((const gchar* const*) dateien, ohne != NULL, error);
}

/* ---- Versand ------------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	GPtrArray *offen;       /* offene Empfänger, gehören d */
	gchar *eml;             /* absoluter Pfad der wartenden E-Mail */
	GtkWidget *dd_weg;
	GtkWidget *mail;        /* Empfänger und Betreff der E-Mail */
	GtkWidget *angaben;     /* Versand von Hand */
	GtkWidget *drucken;     /* nur bei Papier */
	GtkWidget *bereit, *l_best, *k_best;   /* nur bei beA */
	gchar *bestaetigung;    /* gewählte Datei, noch nicht abgelegt */
	GtkWidget *durchschrift;       /* NULL: keine PDF zum Beifügen */
	GtkWidget *fenster, *datum, *zeit, *ausfertigungen, *abschriften, *status, *ja, *nein;
	/* was zu vermerken ist */
	GPtrArray *versand;
	gchar *gesendet_betreff;        /* nur nach dem Senden */
} Versand;

static void versand_free(gpointer data) {
	Versand *v = data;

	danach_ende(&v->danach);
	g_clear_object(&v->client);
	sond_dokument_free(v->d);
	g_free(v->eml);
	g_ptr_array_unref(v->offen);
	g_clear_pointer(&v->versand, g_ptr_array_unref);
	g_free(v->gesendet_betreff);
	g_free(v->bestaetigung);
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
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(v->fenster));
	GError *error = NULL;

	/* eigene Kopie: beim Vermerken werden die Empfänger neu geladen */
	SondEmpfaenger *mail_an = NULL;

	if (v->gesendet_betreff && v->versand->len) {
		const SondEmpfaenger *e = g_ptr_array_index(v->versand, 0);
		SondGraphEdge *edge = sond_empfaenger_in_kante(e, 0);

		mail_an = sond_empfaenger_aus_kante(edge);
		g_object_unref(edge);
		mail_an->an_id = e->an_id;
		g_free(mail_an->von);
		mail_an->von = g_strdup(sond_client_get_user_id(v->client));
	}
	if (!sond_schriftverkehr_versenden(v->client, v->d, v->versand, &error)) {
		sond_empfaenger_free(mail_an);
		/* ein Teil kann gespeichert sein: neu öffnen zeigt den Stand */
		melden(parent, "Versand nicht (vollständig) vermerkt", &error);
		schliessen(v);

		return;
	}
	if (mail_an && v->akte_id > 0 && sond_dokument_pdf(v->d)
			&& !sond_schriftverkehr_begleitmail(v->client, v->akte_id, v->d, mail_an,
					v->gesendet_betreff, &error))
		melden(parent, "Versandt, aber die E-Mail hat keinen eigenen Eintrag", &error);
	sond_empfaenger_free(mail_an);
	if (!v->durchschrift
			|| !gtk_check_button_get_active(GTK_CHECK_BUTTON(v->durchschrift))) {
		schliessen(v);

		return;
	}

	/* die Aufrufe gehen an das Durchschrift-Fenster mit */
	Danach danach = v->danach;
	g_autoptr(SondClient) client = g_object_ref(v->client);
	gint64 akte_id = v->akte_id, dokument_id = v->d->id;

	v->danach = (Danach) { NULL, NULL, NULL };
	gtk_window_destroy(GTK_WINDOW(v->fenster));
	if (danach.fertig)
		danach.fertig(danach.user_data);
	sond_durchschrift_fenster(parent, client, akte_id, dokument_id, danach.fertig,
			danach.user_data, danach.frei);
}

/* Betreff der gesendeten Fassung, "" wenn sie nicht lesbar ist (g_free) */
static gchar* betreff_lesen(const gchar *eml) {
	gchar *inhalt = NULL, *betreff = NULL;
	gsize laenge = 0;

	if (g_file_get_contents(eml, &inhalt, &laenge, NULL)) {
		g_autoptr(GBytes) nachricht = g_bytes_new_take(inhalt, laenge);
		g_autofree gchar *an = sond_mail_an(nachricht, &betreff);
	}

	return betreff ? betreff : g_strdup("");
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

/* PDF und Anlagen, absolut; NULL nach einer Meldung in der Statuszeile */
static gchar** versand_dateien(Versand *v, gchar **akte_dir, gchar **vorlagen_dir) {
	g_autoptr(GStrvBuilder) pfade = g_strv_builder_new();
	g_auto(GStrv) anlagen = NULL;
	GError *error = NULL;

	if (sond_mail_verzeichnisse(v->client, v->akte_id, akte_dir, vorlagen_dir, &error))
		anlagen = sond_mail_anlagen(v->client, v->d, &error);
	if (!anlagen) {
		status_setzen(v->status, "Die Dateien sind nicht erreichbar", &error);

		return NULL;
	}
	g_strv_builder_take(pfade, g_build_filename(*akte_dir, sond_dokument_pdf(v->d), NULL));
	g_strv_builder_addv(pfade, (const gchar**) anlagen);

	return g_strv_builder_end(pfade);
}

static void on_weg_gewaehlt(Versand *v);

static void on_versenden(GtkButton *button, gpointer user_data);

/* die geschriebene E-Mail ablegen und senden; scheitert das Senden, wartet sie am Schreiben */
static void on_mail_erzeugt(GBytes *nachricht, gpointer user_data) {
	Versand *v = user_data;
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *stamm = NULL, *rel = NULL;
	const gchar *pdf = sond_dokument_pdf(v->d);
	GError *error = NULL;

	if (!nachricht)
		return;
	if (sond_mail_verzeichnisse(v->client, v->akte_id, &akte_dir, &vorlagen_dir, &error)) {
		g_autofree gchar *name = g_path_get_basename(pdf);

		stamm = g_str_has_suffix(name, ".pdf") ? g_strndup(name, strlen(name) - 4) :
				g_strdup(name);
		if (sond_mail_ablegen(akte_dir, SOND_ORDNER_AUSGANG, stamm, nachricht, &rel, &error)
				&& !sond_schriftverkehr_mail_anhaengen(v->client, v->d, rel, &error)) {
			g_autofree gchar *pfad = g_build_filename(akte_dir, rel, NULL);

			sond_remove(pfad, NULL);
		}
	}
	if (error) {
		status_setzen(v->status, "E-Mail nicht abgelegt", &error);

		return;
	}
	g_free(v->eml);
	v->eml = g_build_filename(akte_dir, rel, NULL);
	{
		g_autofree gchar *angaben = mail_angaben(v->eml);

		gtk_label_set_text(GTK_LABEL(v->mail), angaben);
	}
	on_weg_gewaehlt(v);
	on_versenden(NULL, v);
}

static void mail_schreiben(Versand *v) {
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *text = NULL, *adresse = NULL;
	g_auto(GStrv) dateien = versand_dateien(v, &akte_dir, &vorlagen_dir);

	if (!dateien)
		return;
	adresse = sond_mail_adresse(v->client, v->d);
	text = sond_mail_begleittext(vorlagen_dir);
	sond_mail_fenster(GTK_WINDOW(v->fenster), adresse, v->d->betreff, text,
			(const gchar* const*) dateien, on_mail_erzeugt, v);
}

static void versand_drucken(Versand *v, gboolean mit_auswahl) {
	SondEmpfaenger *e = gewaehlter_weg(v);
	GError *error = NULL;

	gtk_label_set_text(GTK_LABEL(v->status), "");
	if (!sond_ausgang_drucken(GTK_WINDOW(v->fenster), v->client, v->d, v->akte_id,
			e ? e->weg : NULL, mit_auswahl, &error)) {
		if (error)
			status_setzen(v->status, "Nicht gedruckt", &error);
	} else if (!mit_auswahl)
		gtk_label_set_text(GTK_LABEL(v->status), "An den Drucker gesendet.");
}

static void on_drucken(GtkButton *button, gpointer user_data) {
	versand_drucken(user_data, FALSE);
}

static void on_drucken_auswahl(GtkButton *button, gpointer user_data) {
	versand_drucken(user_data, TRUE);
}

static void on_drucker_einrichten(GtkButton *button, gpointer user_data) {
	sond_drucken_einstellungen(GTK_WINDOW(((Versand*) user_data)->fenster));
}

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
		if (v->bestaetigung && g_strcmp0(wahl->weg, "beA") == 0) {
			g_free(wahl->bestaetigung);
			wahl->bestaetigung = bestaetigung_ablegen(v->client, v->akte_id, v->d,
					v->bestaetigung, &error);
			if (!wahl->bestaetigung) {
				status_setzen(v->status, "Eingangsbest\303\244tigung nicht abgelegt", &error);

				return;
			}
		}
		g_ptr_array_add(v->versand, wahl);
		versand_abschliessen(v);

		return;
	}

	if (!v->eml && sond_dokument_pdf(v->d)) {
		mail_schreiben(v);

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
	g_free(v->gesendet_betreff);
	v->gesendet_betreff = betreff_lesen(v->eml);
	versand_abschliessen(v);
}

/* PDF und Anlagen in einem Ordner, aus dem man sie in einem Zug ins beA zieht */
static void on_bereitstellen(GtkButton *button, gpointer user_data) {
	Versand *v = user_data;
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *name = NULL, *dir = NULL;
	g_auto(GStrv) dateien = versand_dateien(v, &akte_dir, &vorlagen_dir);
	g_autofree gchar *text = NULL;
	GError *error = NULL;

	if (!dateien)
		return;
	name = g_path_get_basename(sond_dokument_pdf(v->d));
	name[strlen(name) - 4] = '\0';
	dir = g_build_filename(g_get_tmp_dir(), "sond-beA", name, NULL);
	/* was von früher darin liegt, ginge sonst mit hinaus */
	if (sond_exists(dir) && !sond_rmdir_r(dir, &error)) {
		status_setzen(v->status, "Ordner nicht geleert", &error);

		return;
	}
	if (!sond_mkdir_with_parents(dir, &error)) {
		status_setzen(v->status, "Ordner nicht angelegt", &error);

		return;
	}
	for (guint i = 0; dateien[i]; i++) {
		g_autofree gchar *datei = g_path_get_basename(dateien[i]);
		g_autofree gchar *ziel = g_build_filename(dir, datei, NULL);

		for (guint k = 2; sond_exists(ziel); k++) {
			g_autofree gchar *anders = sond_filename_add_counter(datei, k, TRUE);

			g_free(ziel);
			ziel = g_build_filename(dir, anders, NULL);
		}
		if (!sond_copy(dateien[i], ziel, FALSE, &error)) {
			status_setzen(v->status, "Nicht bereitgestellt", &error);

			return;
		}
	}
	text = g_strdup_printf("Die Dateien liegen in %s", dir);
	gtk_label_set_text(GTK_LABEL(v->status), text);
	{
		g_autoptr(GFile) file = g_file_new_for_path(dir);
		g_autoptr(GtkFileLauncher) starter = gtk_file_launcher_new(file);

		gtk_file_launcher_launch(starter, GTK_WINDOW(v->fenster), NULL, NULL, NULL);
	}
}

static void on_best_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWindow *fenster = user_data;
	g_autoptr(GFile) file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);
	Versand *v = g_object_get_data(G_OBJECT(fenster), "daten");

	if (file && v) {
		g_autofree gchar *name = g_file_get_basename(file);

		g_free(v->bestaetigung);
		v->bestaetigung = g_file_get_path(file);
		gtk_label_set_text(GTK_LABEL(v->l_best), name);
	}
	g_object_unref(fenster);
}

static void on_best_waehlen(GtkButton *button, gpointer user_data) {
	Versand *v = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_set_title(dialog, "Eingangsbest\303\244tigung");
	gtk_file_dialog_open(dialog, GTK_WINDOW(v->fenster), NULL, on_best_gewaehlt,
			g_object_ref(v->fenster));
}

static void on_weg_gewaehlt(Versand *v) {
	SondEmpfaenger *e = gewaehlter_weg(v);
	gboolean mail = e && ist_mail(e);
	gboolean papier = FALSE;

	for (guint w = 0; e && w < SOND_WEGE; w++)
		if (g_strcmp0(e->weg, sond_weg_namen[w]) == 0)
			papier = (SOND_WEGE_PAPIER >> w) & 1;
	gtk_widget_set_visible(v->mail, mail && v->eml);
	gtk_widget_set_visible(v->angaben, !mail);
	gtk_widget_set_visible(v->drucken,
			papier && v->akte_id > 0 && sond_dokument_pdf(v->d) != NULL);
	{
		gboolean bea = e && g_strcmp0(e->weg, "beA") == 0 && v->akte_id > 0
				&& sond_dokument_pdf(v->d) != NULL;

		gtk_widget_set_visible(v->bereit, bea);
		gtk_widget_set_visible(v->k_best, bea);
		gtk_widget_set_visible(v->l_best, bea);
	}
	gtk_button_set_label(GTK_BUTTON(v->ja), !mail ? "Vermerken" :
			v->eml || !sond_dokument_pdf(v->d) ? "Senden" : "E-Mail schreiben …");
}

static void on_dd_weg(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	on_weg_gewaehlt(user_data);
}

void sond_versand_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, gint64 an_id, const gchar *weg, SondAusgangFertig fertig,
		gpointer user_data, GDestroyNotify frei) {
	Versand *v = NULL;
	GtkWidget *box = NULL, *grid = NULL, *zeile_weg = NULL;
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
	/* ein einziger offener Weg wird nur genannt */
	if (offen->len == 1) {
		GtkWidget *nur = text_label(gtk_string_list_get_string(namen, 0));

		gtk_widget_set_hexpand(nur, TRUE);
		gtk_widget_set_visible(v->dd_weg, FALSE);
		gtk_box_append(GTK_BOX(zeile_weg), nur);
	}
	v->drucken = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	{
		static const struct {
			const gchar *text;
			void (*auf)(GtkButton*, gpointer);
		} knoepfe[] = { { "Drucken", on_drucken }, { "Mit Auswahl …", on_drucken_auswahl },
				{ "Drucker …", on_drucker_einrichten } };

		for (guint i = 0; i < G_N_ELEMENTS(knoepfe); i++) {
			GtkWidget *knopf = gtk_button_new_with_label(knoepfe[i].text);

			g_signal_connect(knopf, "clicked", G_CALLBACK(knoepfe[i].auf), v);
			gtk_box_append(GTK_BOX(v->drucken), knopf);
		}
	}
	gtk_box_append(GTK_BOX(zeile_weg), v->drucken);
	v->bereit = gtk_button_new_with_label("Dateien bereitstellen");
	g_signal_connect(v->bereit, "clicked", G_CALLBACK(on_bereitstellen), v);
	gtk_box_append(GTK_BOX(zeile_weg), v->bereit);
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
	v->k_best = gtk_button_new_with_label("Eingangsbest\303\244tigung \342\200\246");
	gtk_widget_set_halign(v->k_best, GTK_ALIGN_START);
	g_signal_connect(v->k_best, "clicked", G_CALLBACK(on_best_waehlen), v);
	v->l_best = text_label("noch keine gew\303\244hlt");
	gtk_grid_attach(GTK_GRID(grid), v->k_best, 0, 4, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), v->l_best, 1, 4, 1, 1);
	gtk_box_append(GTK_BOX(box), grid);
	/* nur, wenn es eine PDF zum Beifügen gibt */
	if (akte_id > 0 && sond_dokument_pdf(d))
		v->durchschrift = gtk_check_button_new_with_label("danach Durchschrift …");
	if (v->durchschrift)
		gtk_box_append(GTK_BOX(box), v->durchschrift);
	v->fenster = fenster_bauen(parent, "Versand", box, "Vermerken", &v->status, &v->ja,
			&v->nein);
	g_object_set_data_full(G_OBJECT(v->fenster), "daten", v, versand_free);
	g_signal_connect(v->ja, "clicked", G_CALLBACK(on_versenden), v);
	g_signal_connect(v->nein, "clicked", G_CALLBACK(on_abbrechen), v->fenster);
	g_signal_connect(v->dd_weg, "notify::selected", G_CALLBACK(on_dd_weg), v);
	on_weg_gewaehlt(v);
	gtk_window_present(GTK_WINDOW(v->fenster));
}

/* ---- Zurücknehmen und Verwerfen ------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	GtkWindow *parent;
	gboolean verwerfen;     /* ein Entwurf: samt Dateien weg */
} Zurueck;

static void zurueck_free(Zurueck *z) {
	danach_ende(&z->danach);
	g_clear_object(&z->client);
	g_clear_object(&z->parent);
	sond_dokument_free(z->d);
	g_free(z);
}

/* was gelöscht wird: beim Verwerfen alles, beim Zurücknehmen alles außer dem Entwurf */
static gboolean wird_geloescht(const SondDokument *d, const gchar *datei, gboolean verwerfen) {
	return verwerfen || g_strcmp0(datei, sond_dokument_entwurf(d)) != 0;
}

static void on_zurueck_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Zurueck *z = user_data;
	GError *error = NULL;
	g_auto(GStrv) dateien = g_strdupv(z->d->dateien);
	g_autofree gchar *entwurf = z->verwerfen ? NULL : g_strdup(sond_dokument_entwurf(z->d));
	g_autofree gchar *dir = NULL, *vorlagen_dir = NULL;
	gboolean ok = FALSE;

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) != 1) {
		zurueck_free(z);

		return;
	}
	/* erst die Datenbank: scheitert sie, bleiben die Dateien. Eine E-Mail ohne Entwurf wird
	 * ganz verworfen. */
	if (sond_mail_verzeichnisse(z->client, z->akte_id, &dir, &vorlagen_dir, &error)) {
		/* ein in LibreOffice offener Entwurf ließe sich nicht löschen */
		for (guint i = 0; z->verwerfen && dateien && dateien[i] && !error; i++) {
			g_autofree gchar *pfad = g_build_filename(dir, dateien[i], NULL);

			if (sond_ausfertigen_offen(pfad))
				g_set_error(&error, G_IO_ERROR, G_IO_ERROR_FAILED,
						"Bitte zuerst schließen: %s", dateien[i]);
		}
		if (!error) {
			/* eine vom gescheiterten Ausfertigen behaltene Nummer geht möglichst zurück */
			if (z->verwerfen && z->d->rechnungsnummer)
				sond_rvg_beleg_nummer_zurueck(z->client, z->akte_id, z->d,
						(guint) g_ascii_strtoull(z->d->rechnungsnummer, NULL, 10));
			ok = entwurf ? sond_schriftverkehr_zuruecknehmen(z->client, z->d, &error) :
					sond_schriftverkehr_loeschen(z->client, z->d->id, &error);
		}
	}
	if (!ok) {
		melden(z->parent, z->verwerfen ? "Nicht verworfen" : "Nicht zurückgenommen", &error);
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
	static const gchar *zurueck[] = { "Abbrechen", "Zurücknehmen", NULL };
	static const gchar *weg[] = { "Abbrechen", "Verwerfen", NULL };
	Zurueck *z = g_new0(Zurueck, 1);
	gboolean verwerfen = g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0;
	gboolean entwurf = sond_dokument_entwurf(d) != NULL;

	/* gebucht: dafür gibt es nur das Storno */
	if (d->rechnung && !verwerfen) {
		sond_dokument_free(d);
		g_free(z);
		if (frei)
			frei(user_data);

		return;
	}
	GtkAlertDialog *dialog = gtk_alert_dialog_new(verwerfen ? "Entwurf verwerfen?" :
			entwurf ? "Ausfertigung zurücknehmen?" : "E-Mail verwerfen?");
	g_autoptr(GString) text = g_string_new(verwerfen ? "Gelöscht wird:" :
			entwurf ? "Das Schreiben ist dann wieder Entwurf. Gelöscht wird:" :
			"Die E-Mail ist noch nicht versandt. Gelöscht wird:");

	for (guint i = 0; d->dateien && d->dateien[i]; i++)
		if (wird_geloescht(d, d->dateien[i], verwerfen))
			g_string_append_printf(text, "\n%s", d->dateien[i]);
	if (verwerfen && d->rechnungsnummer)
		g_string_append_printf(text, "\n\nDie Nummer %s ist schon vergeben. Ist inzwischen eine "
				"weitere vergeben, bleibt sie unbenutzt.", d->rechnungsnummer);
	z->verwerfen = verwerfen;
	z->client = g_object_ref(client);
	z->d = d;
	z->danach = (Danach) { fertig, user_data, frei };
	z->akte_id = akte_id;
	z->parent = parent ? g_object_ref(parent) : NULL;
	gtk_alert_dialog_set_detail(dialog, text->str);
	gtk_alert_dialog_set_buttons(dialog, verwerfen ? weg : zurueck);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_choose(dialog, parent, NULL, on_zurueck_antwort, z);
	g_object_unref(dialog);
}
