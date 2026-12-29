/*
 sond (sond_schreiben_fenster.c) - Akten, Beweisstücke, Unterlagen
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
 * Neues Schreiben: Datei aus der Vorlage in der Aktenbibliothek, Knoten. Scheitert das Eintragen
 * in die Datenbank, wird die Datei wieder entfernt. {{datum}} bleibt bis zum Ausfertigen stehen.
 */

#include "../vorrat/sond_aufgabe_server.h"
#include "sond_schreiben_fenster.h"

#include <string.h>
#include <glib/gstdio.h>

#include "sond_dokument.h"
#include "sond_schriftverkehr_server.h"
#include "../sond_odt.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../akte/sond_akte_beteiligte_fenster.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_file_helper.h"

#define VORLAGE_STANDARD "Schreiben.ott"
#define VORLAGE_DURCHSCHRIFT "Durchschrift.ott"
#define VORLAGE_DURCHSCHRIFT_EINGANG "Durchschrift Eingang.ott"

typedef struct {
	SondClient *client;
	gint64 akte_id;
	gint64 aufgabe_id;          /* Auftrag, dessen Ergebnis das Schreiben ist, 0 = keiner */
	SondSchreibenFertig fertig;
	gpointer user_data;
	GDestroyNotify frei;
	gchar *akte_dir;            /* Aktenbibliothek */
	gchar *vorlagen_dir;
	gchar *zeichen;             /* "23/26 KR" */
	gchar *akte;                /* "23/26 Kurzbezeichnung" */
	GPtrArray *beteiligte;      /* SondClientEdgeNode */
	gchar *an_name;             /* des gewählten Empfängers */
	SondDokument *original;     /* Anschreiben zur Durchschrift dieses Dokuments, sonst NULL */
	GtkWidget *fenster;
	GtkWidget *dd_an, *tv_anschrift, *tv_anrede, *tv_betreff, *dd_vorlage, *status;
	GtkStringList *vorlagen;
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	if (f->frei)
		f->frei(f->user_data);
	g_clear_object(&f->client);
	g_clear_pointer(&f->beteiligte, g_ptr_array_unref);
	g_free(f->akte_dir);
	g_free(f->vorlagen_dir);
	g_free(f->zeichen);
	g_free(f->akte);
	g_free(f->an_name);
	sond_dokument_free(f->original);
	g_free(f);
}

static void melden(Fenster *f, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(f->status), text);
}

static void fehler_melden(Fenster *f, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	melden(f, text);
	g_clear_error(error);
}

static gchar* view_text(GtkWidget *view) {
	GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
	GtkTextIter von, bis;

	gtk_text_buffer_get_bounds(puffer, &von, &bis);

	return g_strstrip(gtk_text_buffer_get_text(puffer, &von, &bis, FALSE));
}

static void view_setzen(GtkWidget *view, const gchar *text) {
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), text, -1);
}

static SondClientEdgeNode* empfaenger_gewaehlt(Fenster *f) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->dd_an));

	return i < f->beteiligte->len ? g_ptr_array_index(f->beteiligte, i) : NULL;
}

gchar* sond_schreiben_betreffzeilen(SondGraphEdge *edge) {
	static const gchar *keys[] = { "betreff1", "betreff2", "betreff3" };
	GString *s = g_string_new(NULL);

	for (guint i = 0; i < G_N_ELEMENTS(keys); i++) {
		g_autofree gchar *wert = kontakt_kante_wert(edge, keys[i]);

		kontakt_teil_anhaengen(s, "\n", wert);
	}

	return g_string_free(s, FALSE);
}

static void on_empfaenger(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Fenster *f = user_data;
	SondClientEdgeNode *en = empfaenger_gewaehlt(f);
	g_autofree gchar *block = NULL, *anrede = NULL;
	GError *error = NULL;

	g_clear_pointer(&f->an_name, g_free);
	view_setzen(f->tv_anschrift, "");
	view_setzen(f->tv_anrede, "");
	view_setzen(f->tv_betreff, "");
	if (!en)
		return;
	{
		g_autofree gchar *zeilen = sond_schreiben_betreffzeilen(en->edge);

		view_setzen(f->tv_betreff, zeilen);
	}
	if (!sond_akte_beteiligte_anschreiben(f->client, sond_graph_node_get_id(en->node), en->edge,
			&f->an_name, &block, &anrede, &error)) {
		fehler_melden(f, "Anschrift nicht geladen", &error);

		return;
	}
	view_setzen(f->tv_anschrift, block);
	view_setzen(f->tv_anrede, anrede);
	melden(f, "");
}

/* Platzhalter der Vorlage */
typedef struct {
	const gchar *anschrift, *anrede, *betreffzeilen, *unser, *akte;
	/* nur Anschreiben zur Durchschrift */
	const gchar *durchschrift_an, *durchschrift_vom;
} Werte;

static gchar* wert_fuer(const gchar *name, gpointer data) {
	const Werte *w = data;
	const struct {
		const gchar *name, *wert;
	} alle[] = { { "anschrift", w->anschrift }, { "anrede", w->anrede }, { "betreffzeilen", w->betreffzeilen },
			{ "unser_zeichen", w->unser },
			{ "akte", w->akte }, { "durchschrift_an", w->durchschrift_an },
			{ "durchschrift_vom", w->durchschrift_vom } };

	for (guint i = 0; i < G_N_ELEMENTS(alle); i++)
		if (strcmp(name, alle[i].name) == 0)
			return g_strdup(alle[i].wert ? alle[i].wert : "");

	return NULL;
}

/* freier Pfad in Entwürfe/; @relativ bekommt den Teil ab der Bibliothek */
static gchar* ziel_bilden(Fenster *f, const gchar *name, gchar **relativ) {
	for (guint i = 1; ; i++) {
		g_autofree gchar *datei = i == 1 ? g_strdup(name) : sond_filename_add_counter(name, i, TRUE);
		gchar *pfad = g_build_filename(f->akte_dir, SOND_DOKUMENT_ORDNER, datei, NULL);

		if (!sond_exists(pfad)) {
			*relativ = g_strconcat(SOND_DOKUMENT_ORDNER, "/", datei, NULL);

			return pfad;
		}
		g_free(pfad);
	}
}

static void oeffnen(Fenster *f, const gchar *pfad) {
	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, gtk_window_get_transient_for(GTK_WINDOW(f->fenster)), NULL,
			NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

/* Datei aus @vorlage und Knoten; @d bekommt Art, Datum, Empfänger und Datei. Rückgabe: Pfad
 * der Datei (g_free), NULL bei Fehler */
static gchar* anlegen(Fenster *f, SondDokument *d, const gchar *vorlage, Werte *werte,
		GError **error) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *ordner = g_build_filename(f->akte_dir, SOND_DOKUMENT_ORDNER, NULL);
	g_autofree gchar *dateiname = NULL, *relativ = NULL;
	gchar *ziel = NULL;
	SondOdtFuellung fuellung = { wert_fuer, NULL, NULL, NULL, werte };

	if (!sond_import_ordner_anlegen(f->akte_dir, error)
			|| !sond_mkdir_with_parents(ordner, error))
		return NULL;
	d->datum = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
	{
		g_autofree gchar *tag = sond_zeitpunkt_tag(d->datum);

		dateiname = sond_dokument_dateiname(tag, d->an_name, NULL);
	}
	ziel = ziel_bilden(f, dateiname, &relativ);
	sond_dokument_datei_anhaengen(d, relativ);

	if (!sond_odt_erstellen(vorlage, ziel, &fuellung, error))
		g_clear_pointer(&ziel, g_free);
	else if (!sond_schriftverkehr_eintragen(f->client, f->akte_id, d, error)) {
		sond_remove(ziel, NULL);
		g_clear_pointer(&ziel, g_free);
	}

	return ziel;
}

/* Betreff, Anlage und Platzhalter eines Anschreibens zur Durchschrift; @vom bis zum Anlegen halten
 * (g_free) */
static void als_durchschrift(SondDokument *d, const SondDokument *original, Werte *werte,
		gchar **vom) {
	*vom = sond_zeitpunkt_anzeige(original->datum);
	if (strlen(*vom) > 10)      /* im Text ohne Uhrzeit */
		(*vom)[10] = '\0';
	g_free(d->betreff);
	d->betreff = g_strconcat("Durchschrift: ", sond_dokument_titel(original), NULL);
	sond_dokument_anlage_anhaengen(d, original->id, sond_dokument_pdf(original));
	werte->durchschrift_vom = *vom;
	if (g_strcmp0(original->richtung, "eingang") == 0)      /* hier ist es der Absender */
		werte->durchschrift_an = original->von_name ? original->von_name : "Absender unbekannt";
	else
		werte->durchschrift_an = original->an_name ? original->an_name : "";
}

static void on_erstellen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	SondClientEdgeNode *en = empfaenger_gewaehlt(f);
	guint v = gtk_drop_down_get_selected(GTK_DROP_DOWN(f->dd_vorlage));
	g_autofree gchar *anschrift = view_text(f->tv_anschrift);
	g_autofree gchar *anrede = view_text(f->tv_anrede);
	g_autofree gchar *zeilen = NULL, *vorlage = NULL, *ziel = NULL, *vom = NULL;
	SondDokument *d = NULL;
	GError *error = NULL;

	if (!en) {
		melden(f, "Der Empfänger fehlt.");

		return;
	}
	if (v >= g_list_model_get_n_items(G_LIST_MODEL(f->vorlagen))) {
		melden(f, "Es ist keine Vorlage gewählt.");

		return;
	}
	zeilen = sond_schreiben_betreffzeilen(en->edge);
	vorlage = g_build_filename(f->vorlagen_dir, gtk_string_list_get_string(f->vorlagen, v), NULL);

	d = sond_dokument_new();
	/* für die Liste in einer Zeile */
	d->betreff = g_strdelimit(g_strdup(zeilen), "\n", ' ');
	d->an_id = sond_graph_node_get_id(en->node);
	d->an_name = g_strdup(f->an_name);
	d->anschrift = g_strdup(anschrift);

	Werte werte = { anschrift, anrede, zeilen, f->zeichen, f->akte, NULL, NULL };

	if (f->original)
		als_durchschrift(d, f->original, &werte, &vom);
	ziel = anlegen(f, d, vorlage, &werte, &error);
	if (ziel && f->aufgabe_id > 0
			&& !sond_aufgabe_server_ergebnis(f->client, f->aufgabe_id, d->id, &error))
		fehler_melden(f, "Das Schreiben ist angelegt, aber nicht am Auftrag vermerkt", &error);
	g_clear_error(&error);
	sond_dokument_free(d);
	if (!ziel) {
		fehler_melden(f, "Schreiben nicht angelegt", &error);

		return;
	}

	oeffnen(f, ziel);
	if (f->fertig)
		f->fertig(f->user_data);
	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

static gint namen_vergleich(gconstpointer a, gconstpointer b) {
	return g_utf8_collate(*(const gchar* const*) a, *(const gchar* const*) b);
}

/* alle .ott im Ordner; ist keine da, wird eine einfache angelegt (@neu) */
static gboolean vorlagen_laden(Fenster *f, gboolean *neu, GError **error) {
	static const gchar *absaetze[] = { "Kanzlei – Briefkopf in dieser Vorlage anpassen", "",
			"{{anschrift}}", "", "{{datum}}", "Unser Zeichen: {{unser_zeichen}}",
			"", "{{betreffzeilen}}", "", "{{anrede}}", "", "", "",
			"Mit freundlichen Grüßen", "", "", "Rechtsanwalt" };
	g_autoptr(GPtrArray) namen = g_ptr_array_new_with_free_func(g_free);
	const gchar *name = NULL;
	GDir *dir = NULL;

	*neu = FALSE;
	if (!sond_mkdir_with_parents(f->vorlagen_dir, error))
		return FALSE;
	dir = g_dir_open(f->vorlagen_dir, 0, error);
	if (!dir)
		return FALSE;
	while ((name = g_dir_read_name(dir))) {
		g_autofree gchar *klein = g_ascii_strdown(name, -1);

		if (g_str_has_suffix(klein, ".ott"))
			g_ptr_array_add(namen, g_strdup(name));
	}
	g_dir_close(dir);

	if (!namen->len) {
		g_autofree gchar *pfad = g_build_filename(f->vorlagen_dir, VORLAGE_STANDARD, NULL);

		if (!sond_odt_vorlage_schreiben(pfad, absaetze, G_N_ELEMENTS(absaetze), error))
			return FALSE;
		g_ptr_array_add(namen, g_strdup(VORLAGE_STANDARD));
		*neu = TRUE;
	}
	g_ptr_array_sort(namen, namen_vergleich);
	/* die Standardvorlage zuerst: sie ist vorgewählt */
	for (guint i = 0; i < namen->len; i++)
		if (g_strcmp0(g_ptr_array_index(namen, i), VORLAGE_STANDARD) == 0)
			g_ptr_array_insert(namen, 0, g_ptr_array_steal_index(namen, i));
	for (guint i = 0; i < namen->len; i++)
		gtk_string_list_append(f->vorlagen, g_ptr_array_index(namen, i));

	return TRUE;
}

/* Aktenbibliothek, Vorlagenordner, Zeichen der Akte und Beteiligte */
static gboolean akte_laden(Fenster *f, GtkStringList *namen, GError **error) {
	guint lfd_nr = 0, year = 0;
	g_autofree gchar *root = NULL, *bibliothek = NULL, *akte_name = NULL, *vorlagen_lib = NULL,
			*regnr = NULL, *kurz = NULL;
	g_autoptr(SondGraphNode) akte = NULL;
	GPtrArray *sb = NULL;
	GString *zeichen = NULL;

	akte = sond_client_load_node(f->client, f->akte_id, error);
	if (!akte)
		return FALSE;
	{
		/* regnr: Jahr, laufende Nummer */
		GPtrArray *nr = sond_graph_node_get_property(akte, "regnr");

		if (nr && nr->len >= 2) {
			year = (guint) g_ascii_strtoull(g_ptr_array_index(nr, 0), NULL, 10);
			lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(nr, 1), NULL, 10);
		}
		if (nr)
			g_ptr_array_unref(nr);
	}
	if (!year) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Die Akte hat keine Registernummer");

		return FALSE;
	}
	root = sond_client_find_seadrive_root(f->client, error);
	if (!root)
		return FALSE;
	akte_name = sond_akten_library_name(lfd_nr, year);
	f->akte_dir = sond_import_find_library_dir(root, akte_name, error);
	if (!f->akte_dir)
		return FALSE;
	bibliothek = sond_schriftverkehr_bibliothek(f->client, error);
	if (!bibliothek)
		return FALSE;
	vorlagen_lib = sond_import_find_library_dir(root, bibliothek, error);
	if (!vorlagen_lib)
		return FALSE;
	f->vorlagen_dir = g_build_filename(vorlagen_lib, SOND_SCHRIFTVERKEHR_VORLAGEN, NULL);

	regnr = sond_akten_regnr_anzeige(lfd_nr, year);
	kurz = sond_graph_node_get_property_string(akte, "kurzb");
	f->akte = g_strconcat(regnr, kurz ? " " : "", kurz, NULL);
	zeichen = g_string_new(regnr);
	sb = sond_graph_node_get_property(akte, "sb");
	for (guint i = 0; sb && i < sb->len; i++) {
		g_string_append(zeichen, i ? "/" : " ");
		g_string_append(zeichen, g_ptr_array_index(sb, i));
	}
	if (sb)
		g_ptr_array_unref(sb);
	f->zeichen = g_string_free(zeichen, FALSE);

	f->beteiligte = sond_client_load_edges(f->client, f->akte_id, "Beteiligter", FALSE, error);
	if (!f->beteiligte)
		return FALSE;
	for (guint i = 0; i < f->beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(f->beteiligte, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		g_autofree gchar *name = kontakt_wert(en->node, "name");
		g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
		g_autofree gchar *eintrag = g_strconcat(rolle, rolle[0] ? ": " : "", vorname,
				vorname[0] ? " " : "", name, NULL);

		gtk_string_list_append(namen, eintrag);
	}

	return TRUE;
}

static void zeile(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, nr, 1, 1);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_grid_attach(GTK_GRID(grid), feld, 1, nr, 1, 1);
}

static GtkWidget* textfeld(GtkWidget *grid, gint nr, const gchar *name, gint hoehe) {
	GtkWidget *view = gtk_text_view_new();
	GtkWidget *rahmen = gtk_scrolled_window_new();

	/* nur Vorschau; geändert wird am Beteiligten */
	gtk_widget_set_sensitive(view, FALSE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rahmen), view);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(rahmen), TRUE);
	gtk_widget_set_size_request(rahmen, -1, hoehe);
	zeile(grid, nr, name, rahmen);

	return view;
}

static void vorwaehlen(Fenster *f, gint64 an_id, const gchar *rolle) {
	guint wahl = GTK_INVALID_LIST_POSITION;

	for (guint i = 0; i < f->beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(f->beteiligte, i);
		g_autofree gchar *r = kontakt_kante_wert(en->edge, "rolle");

		if (an_id > 0 && sond_graph_node_get_id(en->node) == an_id) {
			wahl = i;
			break;
		}
		if (rolle && wahl == GTK_INVALID_LIST_POSITION && g_str_has_prefix(r, rolle))
			wahl = i;
	}
	if (wahl != GTK_INVALID_LIST_POSITION)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(f->dd_an), wahl);
}

void sond_schreiben_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, const gchar *rolle, SondSchreibenFertig fertig, gpointer user_data, GDestroyNotify frei) {
	sond_schreiben_fenster_zur_aufgabe(parent, client, akte_id, an_id, rolle, 0, fertig,
			user_data, frei);
}

static gboolean durchschrift_vorlage_waehlen(Fenster *f, GError **error);

/* übernimmt @original */
static void fenster_oeffnen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, const gchar *rolle, gint64 aufgabe_id, SondDokument *original,
		SondSchreibenFertig fertig, gpointer user_data, GDestroyNotify frei) {
	Fenster *f = g_new0(Fenster, 1);
	GtkStringList *namen = gtk_string_list_new(NULL);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
	GtkWidget *erstellen = gtk_button_new_with_label("Erstellen");
	gboolean neue_vorlage = FALSE;
	GError *error = NULL;
	gboolean ok = FALSE;

	f->client = g_object_ref(client);
	f->akte_id = akte_id;
	f->aufgabe_id = aufgabe_id;
	f->original = original;
	f->fertig = fertig;
	f->user_data = user_data;
	f->frei = frei;
	f->vorlagen = gtk_string_list_new(NULL);
	ok = akte_laden(f, namen, &error) && vorlagen_laden(f, &neue_vorlage, &error);
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Neues Schreiben nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);
		g_object_unref(namen);
		g_object_unref(f->vorlagen);
		fenster_free(f);

		return;
	}

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	f->dd_an = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	vorwaehlen(f, an_id, rolle);
	zeile(grid, 0, "Empfänger", f->dd_an);
	f->tv_anschrift = textfeld(grid, 1, "Anschriftfeld", 120);
	f->tv_anrede = textfeld(grid, 2, "Briefanrede", 44);
	f->tv_betreff = textfeld(grid, 3, "Betreffzeilen", 64);
	f->dd_vorlage = gtk_drop_down_new(G_LIST_MODEL(f->vorlagen), NULL);
	zeile(grid, 4, "Vorlage", f->dd_vorlage);
	gtk_box_append(GTK_BOX(box), grid);

	f->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->status), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(f->status), 60);
	gtk_box_append(GTK_BOX(box), f->status);

	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	gtk_widget_add_css_class(erstellen, "suggested-action");
	gtk_box_append(GTK_BOX(fuss), abbrechen);
	gtk_box_append(GTK_BOX(fuss), erstellen);
	gtk_box_append(GTK_BOX(box), fuss);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);

	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Neues Schreiben");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 560, -1);
	gtk_window_set_transient_for(GTK_WINDOW(f->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(f->fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(f->fenster), TRUE);
	gtk_window_set_child(GTK_WINDOW(f->fenster), box);
	g_object_set_data_full(G_OBJECT(f->fenster), "daten", f, fenster_free);

	if (f->original && !durchschrift_vorlage_waehlen(f, &error))
		fehler_melden(f, "Vorlage zur Durchschrift fehlt", &error);
	g_signal_connect(f->dd_an, "notify::selected", G_CALLBACK(on_empfaenger), f);
	g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen), f);
	g_signal_connect(erstellen, "clicked", G_CALLBACK(on_erstellen), f);
	on_empfaenger(NULL, NULL, f);
	if (neue_vorlage)
		melden(f, "Es gab noch keine Vorlage: " VORLAGE_STANDARD " wurde im Ordner Vorlagen angelegt "
				"und kann dort angepasst werden.");
	else if (!f->beteiligte->len)
		melden(f, "Die Akte hat noch keine Beteiligten.");

	gtk_window_present(GTK_WINDOW(f->fenster));
}

/* legt die Vorlage für das Anschreiben an, wenn sie fehlt */
static gboolean durchschrift_vorlage(const gchar *pfad, GError **error) {
	static const gchar *absaetze[] = { "Kanzlei – Briefkopf in dieser Vorlage anpassen", "",
			"{{anschrift}}", "", "{{datum}}", "Unser Zeichen: {{unser_zeichen}}", "",
			"{{betreffzeilen}}", "", "{{anrede}}", "",
			"anbei erhalten Sie eine Durchschrift unseres Schreibens an {{durchschrift_an}} "
			"vom {{durchschrift_vom}} zur Kenntnisnahme.", "", "Mit freundlichen Grüßen",
			"", "", "Rechtsanwalt" };

	return sond_exists(pfad)
			|| sond_odt_vorlage_schreiben(pfad, absaetze, G_N_ELEMENTS(absaetze), error);
}

/* dasselbe für ein eingegangenes Schreiben */
static gboolean durchschrift_vorlage_eingang(const gchar *pfad, GError **error) {
	static const gchar *absaetze[] = { "Kanzlei – Briefkopf in dieser Vorlage anpassen", "",
			"{{anschrift}}", "", "{{datum}}", "Unser Zeichen: {{unser_zeichen}}", "",
			"{{betreffzeilen}}", "", "{{anrede}}", "",
			"anbei erhalten Sie zur Kenntnisnahme eine Durchschrift des hier am "
			"{{durchschrift_vom}} eingegangenen Schreibens ({{durchschrift_an}}).", "",
			"Mit freundlichen Grüßen", "", "", "Rechtsanwalt" };

	return sond_exists(pfad)
			|| sond_odt_vorlage_schreiben(pfad, absaetze, G_N_ELEMENTS(absaetze), error);
}

/* die zum Original passende Vorlage, bei Bedarf angelegt (g_free) */
static gchar* durchschrift_vorlage_pfad(Fenster *f, const SondDokument *original,
		GError **error) {
	gboolean eingang = g_strcmp0(original->richtung, "eingang") == 0;
	g_autofree gchar *pfad = g_build_filename(f->vorlagen_dir,
			eingang ? VORLAGE_DURCHSCHRIFT_EINGANG : VORLAGE_DURCHSCHRIFT, NULL);

	if (!(eingang ? durchschrift_vorlage_eingang(pfad, error) :
			durchschrift_vorlage(pfad, error)))
		return NULL;

	return g_steal_pointer(&pfad);
}

static gboolean durchschrift_vorlage_waehlen(Fenster *f, GError **error) {
	g_autofree gchar *pfad = durchschrift_vorlage_pfad(f, f->original, error);
	g_autofree gchar *name = pfad ? g_path_get_basename(pfad) : NULL;
	guint n = g_list_model_get_n_items(G_LIST_MODEL(f->vorlagen));
	guint i = 0;

	if (!pfad)
		return FALSE;
	while (i < n && g_strcmp0(gtk_string_list_get_string(f->vorlagen, i), name) != 0)
		i++;
	if (i == n)
		gtk_string_list_append(f->vorlagen, name);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(f->dd_vorlage), i);

	return TRUE;
}

gchar* sond_schreiben_durchschrift(SondClient *client, gint64 akte_id, gint64 an_id,
		const SondDokument *original, gint64 *neu_id, GError **error) {
	Fenster *f = g_new0(Fenster, 1);
	GtkStringList *namen = gtk_string_list_new(NULL);
	SondClientEdgeNode *en = NULL;
	g_autofree gchar *block = NULL, *anrede = NULL, *zeilen = NULL, *vorlage = NULL,
			*vom = NULL;
	gchar *ziel = NULL;
	gboolean neu = FALSE;
	SondDokument *d = NULL;

	f->client = g_object_ref(client);
	f->akte_id = akte_id;
	f->vorlagen = gtk_string_list_new(NULL);
	/* vorlagen_laden legt bei Bedarf auch die Standardvorlage an */
	if (!akte_laden(f, namen, error) || !vorlagen_laden(f, &neu, error))
		goto ende;
	for (guint i = 0; !en && i < f->beteiligte->len; i++) {
		SondClientEdgeNode *kandidat = g_ptr_array_index(f->beteiligte, i);

		if (sond_graph_node_get_id(kandidat->node) == an_id)
			en = kandidat;
	}
	if (!en) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				"Der Empfänger ist nicht mehr an der Akte beteiligt.");
		goto ende;
	}
	vorlage = durchschrift_vorlage_pfad(f, original, error);
	if (!vorlage
			|| !sond_akte_beteiligte_anschreiben(client, an_id, en->edge, &f->an_name, &block,
					&anrede, error))
		goto ende;

	zeilen = sond_schreiben_betreffzeilen(en->edge);
	d = sond_dokument_new();
	d->an_id = an_id;
	d->an_name = g_strdup(f->an_name);
	d->anschrift = g_strdup(block);

	Werte werte = { block, anrede, zeilen, f->zeichen, f->akte, NULL, NULL };

	als_durchschrift(d, original, &werte, &vom);
	ziel = anlegen(f, d, vorlage, &werte, error);
	if (ziel && neu_id)
		*neu_id = d->id;
	sond_dokument_free(d);

ende:
	g_object_unref(namen);
	g_object_unref(f->vorlagen);
	fenster_free(f);

	return ziel;
}

void sond_schreiben_fenster_zur_aufgabe(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, const gchar *rolle, gint64 aufgabe_id, SondSchreibenFertig fertig,
		gpointer user_data, GDestroyNotify frei) {
	fenster_oeffnen(parent, client, akte_id, an_id, rolle, aufgabe_id, NULL, fertig, user_data,
			frei);
}

void sond_schreiben_fenster_durchschrift(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, gint64 aufgabe_id, SondSchreibenFertig fertig,
		gpointer user_data, GDestroyNotify frei) {
	GError *error = NULL;
	SondDokument *original = sond_schriftverkehr_laden_dokument(client, original_id, &error);

	if (!original || !sond_dokument_pdf(original)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) :
				g_strdup("Das Dokument hat keine PDF-Datei.");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Durchschrift nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);
		sond_dokument_free(original);
		if (frei)
			frei(user_data);

		return;
	}
	fenster_oeffnen(parent, client, akte_id, an_id, NULL, aufgabe_id, original, fertig,
			user_data, frei);
}
