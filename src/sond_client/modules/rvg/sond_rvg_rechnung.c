/*
 sond (sond_rvg_rechnung.c) - Akten, Beweisstücke, Unterlagen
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

/*
 * Rechnung erstellen: Die Nummer wird erst vergeben, wenn Berechnung, Rechnungsordner und Vorlage
 * in Ordnung sind (Probelauf), damit kein Fehlversuch eine Nummer verbraucht.
 */

#include "sond_rvg_rechnung.h"

#include <string.h>
#include <glib/gstdio.h>

#include "sond_rvg_datei.h"
#include "sond_rvg_nummer.h"
#include "sond_rvg_odt.h"
#include "../sond_import.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../../../gtk4/sond_datum_feld.h"

#define VORLAGE "Vorlage.ott"
#define VORLAGE_ALT "Vorlage.odt"   /* falls schon angepasst */

typedef struct {
	GtkWindow *parent;          /* Erfassungsfenster */
	GtkWindow *fenster;
	SondClient *client;
	const SondRvgAbrechnung *abr;
	GHashTable *abgewaehlt;
	gchar *akte;
	GPtrArray *anschriften;     /* Empfängerblöcke zur Auswahl */
	GtkWidget *empfaenger;      /* GtkTextView */
	GtkWidget *zeitraum;
	GtkWidget *datum;
	GtkWidget *status;
} Dialog;

static void dialog_free(gpointer data) {
	Dialog *d = data;

	g_object_unref(d->client);
	g_ptr_array_unref(d->anschriften);
	g_free(d->akte);
	g_free(d);
}

gboolean sond_rvg_rechnung_erstellt(GtkWindow *parent) {
	return g_object_get_data(G_OBJECT(parent), "rvg-rechnung") != NULL;
}

static void melden(Dialog *d, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(d->status), text);
}

static void oeffnen(Dialog *d, const gchar *pfad) {
	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, d->fenster, NULL, NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

static void ordner_zeigen(Dialog *d, const gchar *pfad) {
	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_open_containing_folder(launcher, d->fenster, NULL, NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

gchar* sond_rvg_rechnungsordner(SondClient *client, const gchar *bibliothek, GError **error) {
	gchar *root = sond_client_find_seadrive_root(client, error);
	gchar *ordner = NULL;

	if (!root)
		return NULL;
	ordner = sond_import_find_library_dir(root, bibliothek, error);
	g_free(root);

	return ordner;
}

static void erstellen(Dialog *d, gboolean entwurf) {
	GError *error = NULL;
	SondRvgErgebnis *erg = NULL;
	SondRvgEinstellungen e = { 0 };
	SondRvgRechnung r = { 0 };
	GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger));
	GtkTextIter a, b;
	gchar *empfaenger = NULL, *datum = NULL, *ordner = NULL, *vorlage = NULL, *probe = NULL,
			*tmp = NULL, *nummer = NULL, *ziel = NULL, *jahr_ordner = NULL, *name = NULL;
	GDate tag;
	guint jahr = 0;

	gtk_text_buffer_get_bounds(puffer, &a, &b);
	empfaenger = g_strstrip(gtk_text_buffer_get_text(puffer, &a, &b, FALSE));
	g_date_clear(&tag, 1);
	if (!sond_datum_feld_parse(gtk_editable_get_text(GTK_EDITABLE(d->datum)), &tag)) {
		melden(d, "Das Rechnungsdatum ist nicht lesbar.");
		goto ende;
	}
	if (!entwurf && !empfaenger[0]) {
		melden(d, "Der Empfänger fehlt.");
		goto ende;
	}
	jahr = g_date_get_year(&tag);
	datum = g_strdup_printf("%02u.%02u.%04u", g_date_get_day(&tag), g_date_get_month(&tag), jahr);

	erg = sond_rvg_berechnen(d->abr, &error);
	if (!erg)
		goto fehler;
	if (!erg->zeilen->len) {
		melden(d, "Die Abrechnung hat noch keine Positionen.");
		goto ende;
	}
	if (!sond_rvg_einstellungen_laden(d->client, jahr, &e, &error))
		goto fehler;
	ordner = sond_rvg_rechnungsordner(d->client, e.bibliothek, &error);
	if (!ordner)
		goto fehler;

	vorlage = g_build_filename(ordner, VORLAGE, NULL);
	if (!g_file_test(vorlage, G_FILE_TEST_EXISTS)) {
		gchar *alt = g_build_filename(ordner, VORLAGE_ALT, NULL);

		if (g_file_test(alt, G_FILE_TEST_EXISTS)) {
			g_free(vorlage);
			vorlage = alt;
		} else {
			g_free(alt);
			if (!sond_rvg_odt_vorlage_schreiben(vorlage, &error))
				goto fehler;
			ordner_zeigen(d, vorlage);
			melden(d, "Im Rechnungsordner gab es noch keine Vorlage. " VORLAGE " wurde angelegt: "
					"bitte mit Rechtsklick → Bearbeiten öffnen (ein Doppelklick erzeugt nur eine "
					"Kopie), Briefkopf, Bankverbindung und Steuernummer anpassen, speichern und "
					"erneut erstellen.");
			goto ende;
		}
	}

	r = (SondRvgRechnung) { "ENTWURF", datum, empfaenger, d->akte,
			gtk_editable_get_text(GTK_EDITABLE(d->zeitraum)) };

	/* Probelauf bzw. Entwurf */
	tmp = g_dir_make_tmp("sond-rvg-XXXXXX", &error);
	if (!tmp)
		goto fehler;
	probe = g_build_filename(tmp, "Rechnung-Entwurf.odt", NULL);
	if (!sond_rvg_odt_erstellen(vorlage, probe, &r, d->abr, erg, &error))
		goto fehler;
	if (entwurf) {
		oeffnen(d, probe);
		melden(d, "Entwurf geöffnet, ohne Rechnungsnummer.");
		goto ende;
	}
	g_remove(probe);
	g_rmdir(tmp);

	jahr_ordner = g_strdup_printf("%s%c%u", ordner, G_DIR_SEPARATOR, jahr);
	if (g_mkdir_with_parents(jahr_ordner, 0700) != 0) {
		melden(d, "Der Jahresordner konnte nicht angelegt werden.");
		goto ende;
	}

	nummer = sond_rvg_nummer_vergeben(d->client, jahr, &error);
	if (!nummer)
		goto fehler;
	r.nummer = nummer;

	/* "2027-0001 (Akte 23-26).odt" */
	name = g_strndup(d->akte, strcspn(d->akte, " "));
	g_strdelimit(name, "/\\:*?\"<>|", '-');
	{
		gchar *nr = g_strdelimit(g_strdup(nummer), "/\\:*?\"<>|", '-');
		gchar *datei = g_strdup_printf("%s (Akte %s).odt", nr, name);

		ziel = g_build_filename(jahr_ordner, datei, NULL);
		g_free(datei);
		g_free(nr);
	}
	if (!sond_rvg_odt_erstellen(vorlage, ziel, &r, d->abr, erg, &error)) {
		gchar *text = g_strdup_printf("Die Nummer %s wurde vergeben, die Datei aber nicht "
				"geschrieben:\n%s", nummer, error->message);

		melden(d, text);
		g_free(text);
		goto ende;
	}

	/* die Eingaben daneben, zum Wiederladen */
	{
		gchar *stamm = g_strndup(ziel, strlen(ziel) - strlen(".odt"));
		gchar *json = g_strconcat(stamm, ".json", NULL);

		if (!sond_rvg_datei_schreiben(json, d->abr, d->abgewaehlt, &r, &error)) {
			gchar *text = g_strdup_printf("Rechnung %s erstellt, die Eingabedatei aber nicht "
					"geschrieben:\n%s", nummer, error->message);

			oeffnen(d, ziel);
			g_object_set_data_full(G_OBJECT(d->parent), "rvg-rechnung", g_strdup(nummer), g_free);
			melden(d, text);
			g_free(text);
			g_free(json);
			g_free(stamm);
			goto ende;
		}
		g_free(json);
		g_free(stamm);
	}

	/* Übergabe an die (noch fehlende) Textverwaltung: bisher nur öffnen */
	oeffnen(d, ziel);
	g_object_set_data_full(G_OBJECT(d->parent), "rvg-rechnung", g_strdup(nummer), g_free);
	{
		gchar *text = g_strdup_printf("Rechnung %s erstellt:\n%s", nummer, ziel);

		melden(d, text);
		g_free(text);
	}
	goto ende;

fehler:
	melden(d, error ? error->message : "unbekannter Fehler");

ende:
	g_clear_error(&error);
	if (erg)
		sond_rvg_ergebnis_free(erg);
	sond_rvg_einstellungen_leeren(&e);
	g_free(empfaenger);
	g_free(datum);
	g_free(ordner);
	g_free(vorlage);
	g_free(probe);
	g_free(tmp);
	g_free(nummer);
	g_free(ziel);
	g_free(jahr_ordner);
	g_free(name);
}

static void on_entwurf(GtkButton *button, gpointer user_data) {
	erstellen(user_data, TRUE);
}

static void on_nochmal_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
	GtkWindow *fenster = user_data;
	Dialog *d = g_object_get_data(G_OBJECT(fenster), "rechnung");

	if (d && gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, NULL) == 1)
		erstellen(d, FALSE);
	g_object_unref(fenster);
}

static void on_erstellen(GtkButton *button, gpointer user_data) {
	Dialog *d = user_data;
	const gchar *nummer = g_object_get_data(G_OBJECT(d->parent), "rvg-rechnung");
	const gchar *knoepfe[] = { "Zurück", "Neue Nummer vergeben", NULL };
	GtkAlertDialog *frage = NULL;

	if (!nummer) {
		erstellen(d, FALSE);

		return;
	}

	frage = gtk_alert_dialog_new("Es wurde schon die Rechnung %s erstellt.", nummer);
	gtk_alert_dialog_set_buttons(frage, knoepfe);
	gtk_alert_dialog_set_cancel_button(frage, 0);
	gtk_alert_dialog_set_default_button(frage, 0);
	gtk_alert_dialog_choose(frage, d->fenster, NULL, on_nochmal_antwort, g_object_ref(d->fenster));
	g_object_unref(frage);
}

static void on_schliessen(GtkButton *button, gpointer user_data) {
	Dialog *d = user_data;

	gtk_window_close(d->fenster);
}

static void on_empfaenger_gewaehlt(GObject *auswahl, GParamSpec *pspec, gpointer user_data) {
	Dialog *d = user_data;
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(auswahl));

	if (i < d->anschriften->len)
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger)),
				g_ptr_array_index(d->anschriften, i), -1);
}

/* Name und Anschrift der Beteiligten; Mandanten und Rechtsschutz zuerst */
static void beteiligte_laden(Dialog *d, gint64 akte_id, GtkStringList *namen) {
	GError *error = NULL;
	GPtrArray *beteiligte = NULL;
	KontaktUmfeld *u = NULL;
	GArray *ids = NULL;
	guint vorn = 0;

	if (akte_id <= 0)
		return;
	beteiligte = sond_client_load_edges(d->client, akte_id, "Beteiligter", FALSE, &error);
	if (!beteiligte) {
		g_clear_error(&error);

		return;
	}

	u = kontakt_umfeld_new();
	ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	for (guint i = 0; i < beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
		gint64 id = sond_graph_node_get_id(en->node);

		if (kontakt_knoten(u, id) == NULL)
			g_array_append_val(ids, id);
		kontakt_umfeld_merken(u, en->node);
	}
	if (!kontakt_umfeld_laden(u, d->client, ids, &error))
		g_clear_error(&error); /* dann ohne Anschriften */

	for (guint i = 0; i < beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
		GArray *kette = kontakt_kette(u, sond_graph_node_get_id(en->node));
		gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		gchar *wunsch = kontakt_kante_wert(en->edge, "anschrift");
		gchar *wer = kontakt_name(u, kette);
		GPtrArray *anschriften = kontakt_anschriften(u, kette,
				g_ascii_strtoll(wunsch, NULL, 10));
		gboolean zuerst = strcmp(rolle, "Mandant") == 0
				|| strcmp(rolle, "Rechtsschutzversicherung") == 0;

		/* je Erreichbarkeit ein Eintrag zur Auswahl, ohne Anschrift einer mit dem Namen */
		for (guint k = 0; k < MAX(anschriften->len, 1); k++) {
			const gchar *anschrift = k < anschriften->len ? g_ptr_array_index(anschriften, k) : "";
			gchar **teile = g_strsplit(anschrift, ", ", -1);
			gchar *zeilen = g_strjoinv("\n", teile);
			gchar *block = zeilen[0] ? g_strdup_printf("%s\n%s", wer, zeilen) : g_strdup(wer);
			gchar *eintrag = anschriften->len > 1 ?
					g_strdup_printf("%s: %s – %s", rolle, wer, anschrift) :
					g_strdup_printf("%s: %s", rolle, wer);

			if (zuerst) {
				const gchar *neu[] = { eintrag, NULL };

				gtk_string_list_splice(namen, vorn, 0, neu);
				g_ptr_array_insert(d->anschriften, vorn++, block);
			} else {
				gtk_string_list_append(namen, eintrag);
				g_ptr_array_add(d->anschriften, block);
			}

			g_free(eintrag);
			g_free(zeilen);
			g_strfreev(teile);
		}

		g_ptr_array_unref(anschriften);
		g_free(wer);
		g_free(wunsch);
		g_free(rolle);
		g_array_unref(kette);
	}

	kontakt_umfeld_free(u);
	g_ptr_array_unref(beteiligte);
}

/* "vom ältesten Auftrag bis heute" */
static gchar* zeitraum_vorschlag(const SondRvgAbrechnung *abr, const gchar *heute) {
	guint32 erster = 0;

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

		if (a->auftrag && (!erster || a->auftrag < erster))
			erster = a->auftrag;
	}

	return erster ?
			g_strdup_printf("%02u.%02u.%04u – %s", erster % 100, erster / 100 % 100,
					erster / 10000, heute) :
			g_strdup(heute);
}

static GtkWidget* zeile(GtkWidget *box, const gchar *name, GtkWidget *feld) {
	GtkWidget *z = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *l = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
	gtk_label_set_width_chars(GTK_LABEL(l), 18);
	gtk_widget_set_valign(l, GTK_ALIGN_START);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_box_append(GTK_BOX(z), l);
	gtk_box_append(GTK_BOX(z), feld);
	gtk_box_append(GTK_BOX(box), z);

	return z;
}

static GtkWidget* knopf(GtkWidget *box, const gchar *name, GCallback cb, Dialog *d) {
	GtkWidget *k = gtk_button_new_with_label(name);

	g_signal_connect(k, "clicked", cb, d);
	gtk_box_append(GTK_BOX(box), k);

	return k;
}

void sond_rvg_rechnung_dialog(GtkWindow *parent, SondClient *client, const SondRvgAbrechnung *abr,
		GHashTable *abgewaehlt, gint64 akte_id, const gchar *akte, const gchar *empfaenger,
		const gchar *leistungszeitraum) {
	Dialog *d = g_new0(Dialog, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *auswahl = NULL;
	GtkStringList *namen = gtk_string_list_new(NULL);
	GDateTime *jetzt = g_date_time_new_now_local();
	gchar *heute = g_date_time_format(jetzt, "%d.%m.%Y");
	gchar *zeitraum = zeitraum_vorschlag(abr, heute);

	d->parent = parent;
	d->client = g_object_ref(client);
	d->abr = abr;
	d->abgewaehlt = abgewaehlt;
	d->akte = g_strdup(akte);
	d->anschriften = g_ptr_array_new_with_free_func(g_free);
	beteiligte_laden(d, akte_id, namen);

	auswahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	d->empfaenger = gtk_text_view_new();
	d->zeitraum = gtk_entry_new();
	d->datum = sond_datum_feld_new();
	d->status = gtk_label_new("");

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d->empfaenger);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_widget_set_size_request(scroll, -1, 110);
	gtk_editable_set_text(GTK_EDITABLE(d->zeitraum), zeitraum);
	gtk_editable_set_text(GTK_EDITABLE(d->datum), heute);
	gtk_label_set_xalign(GTK_LABEL(d->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
	gtk_label_set_wrap_mode(GTK_LABEL(d->status), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(d->status), 60);
	gtk_label_set_selectable(GTK_LABEL(d->status), TRUE);

	zeile(box, "Beteiligte", auswahl);
	zeile(box, "Empfänger", scroll);
	zeile(box, "Leistungszeitraum", d->zeitraum);
	zeile(box, "Rechnungsdatum", d->datum);
	gtk_box_append(GTK_BOX(box), d->status);

	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	knopf(fuss, "Entwurf ansehen", G_CALLBACK(on_entwurf), d);
	knopf(fuss, "Rechnung erstellen", G_CALLBACK(on_erstellen), d);
	knopf(fuss, "Schließen", G_CALLBACK(on_schliessen), d);
	gtk_box_append(GTK_BOX(box), fuss);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);

	g_signal_connect(auswahl, "notify::selected", G_CALLBACK(on_empfaenger_gewaehlt), d);
	on_empfaenger_gewaehlt(G_OBJECT(auswahl), NULL, d);
	/* aus einer geladenen Eingabedatei */
	if (empfaenger && empfaenger[0])
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger)),
				empfaenger, -1);
	if (leistungszeitraum && leistungszeitraum[0])
		gtk_editable_set_text(GTK_EDITABLE(d->zeitraum), leistungszeitraum);

	d->fenster = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(d->fenster, "Rechnung erstellen");
	gtk_window_set_default_size(d->fenster, 620, -1);
	gtk_window_set_transient_for(d->fenster, parent);
	gtk_window_set_modal(d->fenster, TRUE);
	gtk_window_set_destroy_with_parent(d->fenster, TRUE);
	gtk_window_set_child(d->fenster, box);
	g_object_set_data_full(G_OBJECT(d->fenster), "rechnung", d, dialog_free);
	gtk_window_present(d->fenster);

	g_free(zeitraum);
	g_free(heute);
	g_date_time_unref(jetzt);
}

/* ---------------------------------------------------------------------------------------- */
/* Verwaltung                                                                               */

typedef struct {
	SondClient *client;
	GtkWidget *format;
	GtkWidget *bibliothek;
	GtkWidget *letzte;
	GtkWidget *letzte_name;
	GtkWidget *status;
	guint jahr;
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	g_object_unref(s->client);
	g_free(s);
}

static void on_seite_zeigen(GtkWidget *widget, gpointer user_data) {
	Seite *s = user_data;
	SondRvgEinstellungen e = { 0 };
	GError *error = NULL;
	GDateTime *jetzt = g_date_time_new_now_local();
	gchar *text = NULL;

	s->jahr = g_date_time_get_year(jetzt);
	g_date_time_unref(jetzt);
	if (!sond_rvg_einstellungen_laden(s->client, s->jahr, &e, &error)) {
		gtk_label_set_text(GTK_LABEL(s->status), error ? error->message : "nicht geladen");
		g_clear_error(&error);
		s->jahr = 0; /* dann nicht speichern */

		return;
	}
	gtk_editable_set_text(GTK_EDITABLE(s->format), e.format);
	gtk_editable_set_text(GTK_EDITABLE(s->bibliothek), e.bibliothek);
	text = g_strdup_printf("%u", e.letzte);
	gtk_editable_set_text(GTK_EDITABLE(s->letzte), text);
	g_free(text);
	text = g_strdup_printf("Letzte Nummer %u", s->jahr);
	gtk_label_set_text(GTK_LABEL(s->letzte_name), text);
	g_free(text);
	gtk_label_set_text(GTK_LABEL(s->status), "");
	sond_rvg_einstellungen_leeren(&e);
}

static void on_seite_speichern(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	SondRvgEinstellungen e = { 0 };
	GError *error = NULL;
	guint64 letzte = 0;

	if (!s->jahr)
		return;
	e.format = (gchar*) gtk_editable_get_text(GTK_EDITABLE(s->format));
	e.bibliothek = (gchar*) gtk_editable_get_text(GTK_EDITABLE(s->bibliothek));
	if (!strchr(e.format, 'N') || !e.bibliothek[0]
			|| !g_ascii_string_to_unsigned(gtk_editable_get_text(GTK_EDITABLE(s->letzte)), 10, 0,
					1000000, &letzte, NULL)) {
		gtk_label_set_text(GTK_LABEL(s->status),
				"Das Format braucht N, die Bibliothek einen Namen, die Nummer eine Zahl.");

		return;
	}
	e.letzte = (guint) letzte;
	if (sond_rvg_einstellungen_speichern(s->client, s->jahr, &e, &error))
		gtk_label_set_text(GTK_LABEL(s->status), "Gespeichert.");
	else
		gtk_label_set_text(GTK_LABEL(s->status), error ? error->message : "nicht gespeichert");
	g_clear_error(&error);
}

GtkWidget* sond_rvg_einstellungen_seite_new(SondClient *client) {
	Seite *s = g_new0(Seite, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *speichern = gtk_button_new_with_label("Speichern");
	GtkWidget *z = NULL;

	s->client = g_object_ref(client);
	s->format = gtk_entry_new();
	s->bibliothek = gtk_entry_new();
	s->letzte = gtk_entry_new();
	s->status = gtk_label_new("");

	zeile(box, "Nummernformat", s->format);
	gtk_widget_set_tooltip_text(s->format, "JJJJ oder JJ = Jahr, NNNN = laufende Nummer");
	zeile(box, "Seafile-Bibliothek", s->bibliothek);
	z = zeile(box, "Letzte Nummer", s->letzte);
	s->letzte_name = gtk_widget_get_first_child(z);

	gtk_widget_set_halign(speichern, GTK_ALIGN_START);
	g_signal_connect(speichern, "clicked", G_CALLBACK(on_seite_speichern), s);
	gtk_box_append(GTK_BOX(box), speichern);
	gtk_label_set_xalign(GTK_LABEL(s->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(s->status), TRUE);
	gtk_box_append(GTK_BOX(box), s->status);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);

	g_signal_connect(box, "map", G_CALLBACK(on_seite_zeigen), s);
	g_object_set_data_full(G_OBJECT(box), "seite", s, seite_free);

	return box;
}
