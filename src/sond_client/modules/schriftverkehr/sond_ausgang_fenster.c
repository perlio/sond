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
#include "../kontakt/sond_kontakt_daten.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_file_helper.h"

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

/* Aktenbibliothek im SeaDrive (g_free) */
static gchar* akte_verzeichnis(SondClient *client, guint lfd_nr, guint year, GError **error) {
	g_autofree gchar *root = sond_client_find_seadrive_root(client, error);
	g_autofree gchar *name = NULL;

	if (!root)
		return NULL;
	name = sond_akten_library_name(lfd_nr, year);

	return sond_import_find_library_dir(root, name, error);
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

/* ---- Ausfertigen --------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gchar *dir;
	gchar *odt, *pdf, *pdf_relativ;
	gchar *iso, *deutsch;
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

static void on_umgewandelt(GObject *source, GAsyncResult *result, gpointer user_data) {
	Ausfertigen *a = user_data;
	GError *error = NULL;

	gesperrt(a, FALSE);
	if (!g_task_propagate_boolean(G_TASK(result), &error)) {
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	if (!sond_schriftverkehr_ausfertigen(a->client, a->d, a->pdf_relativ, a->iso, &error)) {
		sond_remove(a->pdf, NULL);
		status_setzen(a->status, "Nicht ausgefertigt", &error);

		return;
	}
	if (a->danach.fertig)
		a->danach.fertig(a->danach.user_data);
	gtk_window_destroy(GTK_WINDOW(a->fenster));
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
		guint lfd_nr, guint year, SondAusgangFertig fertig, gpointer user_data,
		GDestroyNotify frei) {
	Ausfertigen *a = g_new0(Ausfertigen, 1);
	GtkWidget *box = NULL, *grid = NULL;
	const gchar *entwurf = sond_dokument_entwurf(d);
	GError *error = NULL;
	g_autofree gchar *kopf = NULL;

	a->client = g_object_ref(client);
	a->d = d;
	a->danach = (Danach) { fertig, user_data, frei };
	a->dir = akte_verzeichnis(client, lfd_nr, year, &error);
	if (a->dir && entwurf)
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
	kopf = g_strconcat(entwurf, d->an_name ? "\nan " : "", d->an_name ? d->an_name : "", NULL);
	gtk_box_append(GTK_BOX(box), text_label(kopf));
	grid = gtk_grid_new();
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	a->datum = datum_heute();
	zeile(grid, 0, "Briefdatum", a->datum);
	gtk_box_append(GTK_BOX(box), grid);
	a->fenster = fenster_bauen(parent, "Ausfertigen", box, "Ausfertigen", &a->status, &a->ja,
			&a->nein);
	g_object_set_data_full(G_OBJECT(a->fenster), "daten", a, ausfertigen_free);
	g_signal_connect(a->ja, "clicked", G_CALLBACK(on_ausfertigen), a);
	g_signal_connect(a->nein, "clicked", G_CALLBACK(on_abbrechen), a->fenster);
	gtk_window_present(GTK_WINDOW(a->fenster));
}

/* ---- Versand ------------------------------------------------------------------------------- */

/* Reihenfolge wie die Bits von SondVersandweg */
static const gchar *WEGE[] = { "beA", "Post", "Fax", "E-Mail", "Übergabe", NULL };
#define WEG_EMAIL 3

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	gint64 akte_id;
	GPtrArray *aufgaben;    /* offene SondVerfuegung */
	GPtrArray *aufgaben_haken;
	GPtrArray *diktate;     /* offene Aufträge (SondAufgabe) */
	GPtrArray *diktate_haken;
	GtkWidget *wege[G_N_ELEMENTS(WEGE) - 1];
	GtkWidget *dd_durchschrift;    /* NULL: keine Beteiligten zur Wahl */
	GArray *durchschrift_ids;      /* Kontakt je Eintrag ab der zweiten Stelle */
	GtkWidget *fenster, *datum, *zeit, *ausfertigungen, *abschriften, *status, *ja, *nein;
	/* was zu vermerken ist, während das Mail-Fenster offen ist */
	GPtrArray *versand, *neue;
} Versand;

static void versand_free(gpointer data) {
	Versand *v = data;

	danach_ende(&v->danach);
	g_clear_object(&v->client);
	sond_dokument_free(v->d);
	g_ptr_array_unref(v->aufgaben);
	g_ptr_array_unref(v->aufgaben_haken);
	g_ptr_array_unref(v->diktate);
	g_ptr_array_unref(v->diktate_haken);
	g_array_unref(v->durchschrift_ids);
	g_clear_pointer(&v->versand, g_ptr_array_unref);
	g_clear_pointer(&v->neue, g_ptr_array_unref);
	g_free(v);
}

/* je Adressat eine Kante, für die Anschrift der neuen Wege */
static GPtrArray* adressaten(const SondDokument *d) {
	GPtrArray *liste = g_ptr_array_new();

	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);
		gboolean da = FALSE;

		for (guint k = 0; !da && k < liste->len; k++)
			da = ((SondEmpfaenger*) g_ptr_array_index(liste, k))->an_id == e->an_id;
		if (!da)
			g_ptr_array_add(liste, e);
	}

	return liste;
}

/* Adressat(en) und was schon hinausgegangen ist */
/* solange nichts versandt ist: die Wege laut Vermerk im Schreiben ankreuzen */
static void wege_vorwaehlen(Versand *v) {
	g_autoptr(GPtrArray) an = adressaten(v->d);
	guint wege = 0;

	for (guint i = 0; v->d->empfaenger && i < v->d->empfaenger->len; i++)
		if (((SondEmpfaenger*) g_ptr_array_index(v->d->empfaenger, i))->datum)
			return;
	if (!an->len)
		return;
	wege = sond_versandwege(((SondEmpfaenger*) g_ptr_array_index(an, 0))->anschrift);
	for (guint w = 0; w < G_N_ELEMENTS(v->wege); w++)
		gtk_check_button_set_active(GTK_CHECK_BUTTON(v->wege[w]), (wege >> w) & 1);
}

static void adressat_zeigen(Versand *v, GtkWidget *box) {
	g_autoptr(GPtrArray) an = adressaten(v->d);

	for (guint i = 0; i < an->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(an, i);
		g_autofree gchar *text = g_strdup_printf("An: %s", e->name ? e->name : "?");
		GtkWidget *label = text_label(text);

		if (e->anschrift)
			gtk_widget_set_tooltip_text(label, e->anschrift);
		gtk_box_append(GTK_BOX(box), label);
		g_autofree gchar *vermerk = sond_versandvermerk(e->anschrift);

		if (vermerk) {
			g_autofree gchar *zeile = g_strdup_printf("Vermerk im Schreiben: %s", vermerk);

			gtk_box_append(GTK_BOX(box), text_label(zeile));
		}
	}
	for (guint i = 0; v->d->empfaenger && i < v->d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(v->d->empfaenger, i);
		g_autofree gchar *tag = NULL, *text = NULL;

		if (!e->datum)
			continue;
		tag = sond_zeitpunkt_anzeige(e->datum);
		text = g_strdup_printf("Schon versandt%s%s am %s", e->weg ? " per " : "",
				e->weg ? e->weg : "", tag);
		gtk_box_append(GTK_BOX(box), text_label(text));
	}
}

/* die Versandvermerke aus den angekreuzten Wegen: je Adressat erst die noch leere Kante,
 * für weitere Wege neue (@neue gehören dem Aufrufer) */
static GPtrArray* vermerke(Versand *v, const gchar *iso, const gchar *zeit, const gchar *ausf,
		const gchar *abschr, GPtrArray *neue) {
	GPtrArray *versand = g_ptr_array_new();
	g_autoptr(GPtrArray) an = adressaten(v->d);

	for (guint i = 0; i < an->len; i++) {
		SondEmpfaenger *adressat = g_ptr_array_index(an, i);
		SondEmpfaenger *leer = NULL;

		for (guint k = 0; !leer && k < v->d->empfaenger->len; k++) {
			SondEmpfaenger *e = g_ptr_array_index(v->d->empfaenger, k);

			if (e->an_id == adressat->an_id && !e->datum)
				leer = e;
		}
		for (guint w = 0; w < G_N_ELEMENTS(v->wege); w++) {
			SondEmpfaenger *e = leer;

			if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(v->wege[w])))
				continue;
			leer = NULL;
			if (!e) {
				e = g_new0(SondEmpfaenger, 1);
				e->an_id = adressat->an_id;
				e->name = g_strdup(adressat->name);
				e->anschrift = g_strdup(adressat->anschrift);
				g_ptr_array_add(neue, e);
			}
			g_free(e->weg);
			e->weg = g_strdup(WEGE[w]);
			g_free(e->datum);
			e->datum = sond_zeitpunkt(iso, zeit);
			g_free(e->ausfertigungen);
			e->ausfertigungen = ausf[0] ? g_strdup(ausf) : NULL;
			g_free(e->abschriften);
			e->abschriften = abschr[0] ? g_strdup(abschr) : NULL;
			g_ptr_array_add(versand, e);
		}
	}

	return versand;
}

/* "Durchschrift an": die übrigen Beteiligten, Mandanten zuerst; NULL, wenn es keinen gibt */
static GtkWidget* durchschrift_wahl(Versand *v) {
	GPtrArray *beteiligte = sond_client_load_edges(v->client, v->akte_id, "Beteiligter", FALSE,
			NULL);
	g_autoptr(GPtrArray) an = adressaten(v->d);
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
			for (guint k = 0; !schon && k < an->len; k++)
				schon = ((SondEmpfaenger*) g_ptr_array_index(an, k))->an_id == id;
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

/* die vorbereiteten Vermerke speichern, Aufgaben abhaken, Fenster schließen */
static void versand_abschliessen(gpointer user_data) {
	Versand *v = user_data;
	g_autoptr(GString) offen = g_string_new(NULL);
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(v->fenster));
	GError *error = NULL;

	if (!sond_schriftverkehr_versenden(v->client, v->d, v->versand, &error)) {
		/* ein Teil kann gespeichert sein: neu öffnen zeigt den Stand */
		melden(parent, "Versand nicht (vollständig) vermerkt", &error);
		if (v->danach.fertig)
			v->danach.fertig(v->danach.user_data);
		gtk_window_destroy(GTK_WINDOW(v->fenster));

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
	if (v->danach.fertig)
		v->danach.fertig(v->danach.user_data);
	gtk_window_destroy(GTK_WINDOW(v->fenster));
}

/* offene Vorlagen und Durchschriften der Akte; Fehler: ohne Angebot */
static void on_versenden(GtkButton *button, gpointer user_data) {
	Versand *v = user_data;
	g_autofree gchar *iso = NULL, *zeit = NULL;
	g_autofree gchar *ausf = g_strstrip(g_strdup(
			gtk_editable_get_text(GTK_EDITABLE(v->ausfertigungen))));
	g_autofree gchar *abschr = g_strstrip(g_strdup(
			gtk_editable_get_text(GTK_EDITABLE(v->abschriften))));

	if (!datum_lesen(v->datum, &iso, NULL)) {
		gtk_label_set_text(GTK_LABEL(v->status), "Das Datum ist nicht lesbar.");

		return;
	}
	zeit = kal_zeit_zu_text(gtk_editable_get_text(GTK_EDITABLE(v->zeit)));
	if (!zeit) {
		gtk_label_set_text(GTK_LABEL(v->status), "Die Uhrzeit ist nicht lesbar (HH:MM).");

		return;
	}
	g_clear_pointer(&v->versand, g_ptr_array_unref);
	g_clear_pointer(&v->neue, g_ptr_array_unref);
	v->neue = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	v->versand = vermerke(v, iso, zeit, ausf, abschr, v->neue);
	if (!v->versand->len) {
		gtk_label_set_text(GTK_LABEL(v->status), "Es ist kein Weg angekreuzt.");

		return;
	}
	/* E-Mail: erst senden, dann vermerken */
	if (gtk_check_button_get_active(GTK_CHECK_BUTTON(v->wege[WEG_EMAIL]))
			&& v->akte_id > 0 && sond_dokument_pdf(v->d)) {
		g_autoptr(GString) hinweis = g_string_new("Danach werden vermerkt:");

		for (guint w = 0; w < G_N_ELEMENTS(v->wege); w++)
			if (gtk_check_button_get_active(GTK_CHECK_BUTTON(v->wege[w])))
				g_string_append_printf(hinweis, " %s", WEGE[w]);
		sond_mail_fenster(GTK_WINDOW(v->fenster), v->client, v->akte_id, v->d, hinweis->str,
				versand_abschliessen, v);

		return;
	}
	versand_abschliessen(v);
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
		gint64 akte_id, SondAusgangFertig fertig, gpointer user_data, GDestroyNotify frei) {
	Versand *v = g_new0(Versand, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();

	v->client = g_object_ref(client);
	v->d = d;
	v->danach = (Danach) { fertig, user_data, frei };
	v->akte_id = akte_id;
	v->aufgaben = g_ptr_array_new_with_free_func((GDestroyNotify) sond_verfuegung_free);
	v->aufgaben_haken = g_ptr_array_new();
	v->diktate = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	v->diktate_haken = g_ptr_array_new();
	v->durchschrift_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	adressat_zeigen(v, box);
	for (guint i = 0; d->anlagen && i < d->anlagen->len; i++) {
		const SondAnlage *anlage = g_ptr_array_index(d->anlagen, i);
		g_autofree gchar *text = g_strdup_printf("Beizufügen: %s",
				anlage->datei ? anlage->datei : "?");

		gtk_box_append(GTK_BOX(box), text_label(text));
	}

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	{
		GtkWidget *wege = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
		g_autofree gchar *uhr = g_date_time_format(jetzt, "%H:%M");

		for (guint w = 0; w < G_N_ELEMENTS(v->wege); w++) {
			v->wege[w] = gtk_check_button_new_with_label(WEGE[w]);
			gtk_box_append(GTK_BOX(wege), v->wege[w]);
		}
		wege_vorwaehlen(v);
		zeile(grid, 0, "Weg", wege);
		v->datum = datum_heute();
		zeile(grid, 1, "Versanddatum", v->datum);
		v->zeit = gtk_entry_new();
		gtk_editable_set_text(GTK_EDITABLE(v->zeit), uhr);
		zeile(grid, 2, "Uhrzeit", v->zeit);
	}
	v->ausfertigungen = gtk_entry_new();
	zeile(grid, 3, "Ausfertigungen", v->ausfertigungen);
	v->abschriften = gtk_entry_new();
	zeile(grid, 4, "Abschriften", v->abschriften);
	/* nur, wenn es eine PDF zum Beifügen gibt */
	if (akte_id > 0 && sond_dokument_pdf(d))
		v->dd_durchschrift = durchschrift_wahl(v);
	if (v->dd_durchschrift)
		zeile(grid, 5, "Durchschrift an", v->dd_durchschrift);
	gtk_box_append(GTK_BOX(box), grid);
	if (akte_id > 0) {
		aufgaben_laden(v, box);
		diktate_laden(v, box);
	}

	v->fenster = fenster_bauen(parent, "Versand vermerken", box, "Vermerken", &v->status, &v->ja,
			&v->nein);
	g_object_set_data_full(G_OBJECT(v->fenster), "daten", v, versand_free);
	g_signal_connect(v->ja, "clicked", G_CALLBACK(on_versenden), v);
	g_signal_connect(v->nein, "clicked", G_CALLBACK(on_abbrechen), v->fenster);
	gtk_window_present(GTK_WINDOW(v->fenster));
}

/* ---- Zurücknehmen -------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	SondDokument *d;
	Danach danach;
	guint lfd_nr, year;
	GtkWindow *parent;
} Zurueck;

static void zurueck_free(Zurueck *z) {
	danach_ende(&z->danach);
	g_clear_object(&z->client);
	g_clear_object(&z->parent);
	sond_dokument_free(z->d);
	g_free(z);
}

static void on_zurueck_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Zurueck *z = user_data;
	GError *error = NULL;
	g_autofree gchar *pdf = g_strdup(sond_dokument_pdf(z->d));
	g_autofree gchar *dir = NULL;

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) != 1) {
		zurueck_free(z);

		return;
	}
	/* erst die Datenbank: scheitert sie, bleibt die PDF */
	dir = akte_verzeichnis(z->client, z->lfd_nr, z->year, &error);
	if (!dir || !sond_schriftverkehr_zuruecknehmen(z->client, z->d, &error)) {
		melden(z->parent, "Nicht zurückgenommen", &error);
		zurueck_free(z);

		return;
	}
	if (pdf) {
		g_autofree gchar *pfad = g_build_filename(dir, pdf, NULL);

		if (sond_exists(pfad) && !sond_remove(pfad, &error))
			melden(z->parent, "Zurückgenommen, aber die PDF ist noch da", &error);
	}
	if (z->danach.fertig)
		z->danach.fertig(z->danach.user_data);
	zurueck_free(z);
}

void sond_ausgang_zuruecknehmen(GtkWindow *parent, SondClient *client, SondDokument *d,
		guint lfd_nr, guint year, SondAusgangFertig fertig, gpointer user_data,
		GDestroyNotify frei) {
	static const gchar *knoepfe[] = { "Abbrechen", "Zurücknehmen", NULL };
	Zurueck *z = g_new0(Zurueck, 1);
	GtkAlertDialog *dialog = gtk_alert_dialog_new("Ausfertigung zurücknehmen?");
	const gchar *pdf = sond_dokument_pdf(d);
	g_autofree gchar *text = g_strdup_printf("Das Schreiben ist dann wieder Entwurf. "
			"Gelöscht wird: %s", pdf ? pdf : "-");

	z->client = g_object_ref(client);
	z->d = d;
	z->danach = (Danach) { fertig, user_data, frei };
	z->lfd_nr = lfd_nr;
	z->year = year;
	z->parent = parent ? g_object_ref(parent) : NULL;
	gtk_alert_dialog_set_detail(dialog, text);
	gtk_alert_dialog_set_buttons(dialog, knoepfe);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_choose(dialog, parent, NULL, on_zurueck_antwort, z);
	g_object_unref(dialog);
}
