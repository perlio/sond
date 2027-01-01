/*
 sond (sond_rvg_ordner.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#include "sond_rvg_ordner.h"

#include <string.h>

#include "sond_rvg.h"
#include "sond_rvg_konto.h"
#include "../../sond_client_auffrischen.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../schriftverkehr/sond_mail_fenster.h"
#include "../../../sond_graph/sond_graph_db.h"

#define JE_ANFRAGE 200      /* Kanten so vieler Rechnungen auf einmal */

typedef struct {
	SondClient *client;
	GtkWidget *seite, *liste, *dd_jahr, *summe, *hinweis;
	GtkWidget *btn_oeffnen;
	GPtrArray *zeilen;          /* Zeile*, alle Jahre, neueste zuerst */
	GStrv jahre;                /* zur Auswahl, Index 0 = "alle" */
	gboolean laedt, fuellt;
	SondAuffrischen *auffrischen;
} Ordner;

typedef struct {
	SondRechnung *r;
	gint64 akte_id;             /* 0: keine */
	gchar *akte_text;
} Zeile;

static void zeile_free(gpointer data) {
	Zeile *z = data;

	sond_rechnung_free(z->r);
	g_free(z->akte_text);
	g_free(z);
}

static void ordner_free(gpointer data) {
	Ordner *o = data;

	sond_auffrischen_free(o->auffrischen);
	g_clear_object(&o->client);
	g_ptr_array_unref(o->zeilen);
	g_strfreev(o->jahre);
	g_free(o);
}

static gint neueste_zuerst(gconstpointer a, gconstpointer b) {
	const Zeile *x = *(const Zeile *const *) a, *y = *(const Zeile *const *) b;
	gint v = g_strcmp0(y->r->datum, x->r->datum);

	return v ? v : g_strcmp0(y->r->nummer, x->r->nummer);
}

static void akte_setzen(Zeile *z, SondGraphNode *akte) {
	z->akte_id = sond_graph_node_get_id(akte);
	g_free(z->akte_text);
	z->akte_text = kal_akte_text(akte);
}

/* die Akten an den Rechnungen nachtragen */
static gboolean akten_zuordnen(Ordner *o, GError **error) {
	g_autoptr(GHashTable) nach_id = g_hash_table_new(g_int64_hash, g_int64_equal);

	for (guint i = 0; i < o->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(o->zeilen, i);

		g_hash_table_insert(nach_id, &z->r->id, z);
	}
	for (guint von = 0; von < o->zeilen->len; von += JE_ANFRAGE) {
		gint64 ids[JE_ANFRAGE];
		guint n = MIN(o->zeilen->len - von, JE_ANFRAGE);

		for (guint i = 0; i < n; i++)
			ids[i] = ((Zeile*) g_ptr_array_index(o->zeilen, von + i))->r->id;

		g_autoptr(GPtrArray) kanten = sond_client_load_edges_multi(o->client, ids, n,
				SOND_RECHNUNG_KANTE, TRUE, error);

		if (!kanten)
			return FALSE;
		for (guint i = 0; i < kanten->len; i++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
			gint64 id = sond_graph_edge_get_target_id(en->edge);
			Zeile *z = g_hash_table_lookup(nach_id, &id);

			if (z && en->node)
				akte_setzen(z, en->node);
		}
	}

	return TRUE;
}

static Zeile* gewaehlt(Ordner *o) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(o->liste));

	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL;
}

static void knoepfe(Ordner *o) {
	Zeile *z = gewaehlt(o);

	gtk_widget_set_sensitive(o->btn_oeffnen, z && z->akte_id > 0 && z->r->datei);
}

static GtkWidget* spalte(const gchar *text, gint zeichen, gboolean dehnen, gfloat xalign) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), xalign);
	gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(label, dehnen);

	return label;
}

static GtkWidget* reihe(const gchar *nummer, const gchar *datum, const gchar *akte,
		const gchar *empfaenger, const gchar *brutto, const gchar *stand) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	gtk_box_append(GTK_BOX(box), spalte(nummer, 12, FALSE, 0));
	gtk_box_append(GTK_BOX(box), spalte(datum, 10, FALSE, 0));
	gtk_box_append(GTK_BOX(box), spalte(akte, 28, TRUE, 0));
	gtk_box_append(GTK_BOX(box), spalte(empfaenger, 24, TRUE, 0));
	gtk_box_append(GTK_BOX(box), spalte(brutto, 12, FALSE, 1));
	gtk_box_append(GTK_BOX(box), spalte(stand, 22, FALSE, 0));

	return box;
}

/* die Liste zum gewählten Jahr, darunter die Summen */
static void zeigen(Ordner *o) {
	guint wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(o->dd_jahr));
	const gchar *jahr = wahl > 0 && wahl < g_strv_length(o->jahre) ? o->jahre[wahl] : NULL;
	gint64 netto = 0, ust = 0, brutto = 0;
	guint anzahl = 0;

	gtk_list_box_remove_all(GTK_LIST_BOX(o->liste));
	for (guint i = 0; i < o->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(o->zeilen, i);
		const SondRechnung *r = z->r;

		if (jahr && !(r->datum && g_str_has_prefix(r->datum, jahr)))
			continue;

		g_autofree gchar *datum = kal_datum_anzeige(r->datum);
		g_autofree gchar *betrag = sond_rvg_betrag_text(sond_rechnung_brutto(r));
		g_autofree gchar *stand = r->storniert ? g_strconcat("storniert: ", r->storniert, NULL) :
				r->bezug ? g_strconcat("Storno zu ", r->bezug, NULL) : g_strdup("");
		GtkWidget *box = reihe(r->nummer ? r->nummer : "", datum, z->akte_text,
				r->empfaenger ? r->empfaenger : "", betrag, stand);

		g_object_set_data(G_OBJECT(box), "zeile", z);    /* lebt in o->zeilen */
		g_object_set_data(G_OBJECT(box), SOND_AUFFRISCHEN_SCHLUESSEL,
				GSIZE_TO_POINTER((gsize) r->id));
		gtk_list_box_append(GTK_LIST_BOX(o->liste), box);
		netto += r->netto;
		ust += r->ust;
		brutto += sond_rechnung_brutto(r);
		anzahl++;
	}

	g_autofree gchar *n = sond_rvg_betrag_text(netto);
	g_autofree gchar *u = sond_rvg_betrag_text(ust);
	g_autofree gchar *b = sond_rvg_betrag_text(brutto);
	g_autofree gchar *text = anzahl ? g_strdup_printf("%u Belege    Netto %s €    USt %s €    "
			"Brutto %s €", anzahl, n, u, b) : g_strdup("Keine Rechnungen");

	gtk_label_set_text(GTK_LABEL(o->summe), text);
	knoepfe(o);
}

/* die Jahre der Rechnungen, neuestes zuerst; die bisherige Wahl bleibt, sonst das neueste */
static void jahre_fuellen(Ordner *o) {
	GStrvBuilder *builder = g_strv_builder_new();
	guint alt = gtk_drop_down_get_selected(GTK_DROP_DOWN(o->dd_jahr));
	g_autofree gchar *bisher = o->jahre && alt < g_strv_length(o->jahre) ?
			g_strdup(o->jahre[alt]) : NULL;
	gchar letztes[5] = "";
	guint wahl = 0, n = 1;

	g_strv_builder_add(builder, "alle Jahre");
	for (guint i = 0; i < o->zeilen->len; i++) {
		const Zeile *z = g_ptr_array_index(o->zeilen, i);

		if (!z->r->datum || strlen(z->r->datum) < 4 || !strncmp(z->r->datum, letztes, 4))
			continue;
		g_strlcpy(letztes, z->r->datum, sizeof(letztes));
		g_strv_builder_add(builder, letztes);
		if (bisher && !strcmp(bisher, letztes))
			wahl = n;
		n++;
	}
	if (!wahl && g_strcmp0(bisher, "alle Jahre") && n > 1)
		wahl = 1;
	g_strfreev(o->jahre);
	o->jahre = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);

	o->fuellt = TRUE;
	g_autoptr(GtkStringList) namen = gtk_string_list_new((const char* const*) o->jahre);

	gtk_drop_down_set_model(GTK_DROP_DOWN(o->dd_jahr), G_LIST_MODEL(namen));
	gtk_drop_down_set_selected(GTK_DROP_DOWN(o->dd_jahr), wahl);
	o->fuellt = FALSE;
}

static void laden_jetzt(Ordner *o) {
	SondGraphNodeSearchCriteria *c = NULL;
	GPtrArray *knoten = NULL;
	GError *error = NULL;

	gtk_label_set_text(GTK_LABEL(o->hinweis), "");
	gtk_list_box_remove_all(GTK_LIST_BOX(o->liste));
	gtk_label_set_text(GTK_LABEL(o->summe), "");
	g_ptr_array_set_size(o->zeilen, 0);
	knoepfe(o);
	/* öffnet bei Bedarf den Anmeldedialog */
	if (!sond_client_login(o->client, NULL)) {
		gtk_label_set_text(GTK_LABEL(o->hinweis), "Nicht angemeldet");

		return;
	}

	c = sond_graph_node_search_criteria_new();
	c->label = g_strdup(SOND_RECHNUNG_LABEL);
	c->limit = 0;
	knoten = sond_client_search_nodes(o->client, c, &error);
	sond_graph_node_search_criteria_free(c);
	if (knoten) {
		for (guint i = 0; i < knoten->len; i++) {
			Zeile *z = g_new0(Zeile, 1);

			z->r = sond_rechnung_aus_knoten(g_ptr_array_index(knoten, i));
			z->akte_text = g_strdup("ohne Akte");
			g_ptr_array_add(o->zeilen, z);
		}
		g_ptr_array_unref(knoten);
	}
	if (!knoten || !akten_zuordnen(o, &error)) {
		g_autofree gchar *grund = kal_fehlertext(error);
		g_autofree gchar *text = g_strdup_printf("Rechnungen nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(o->hinweis), text);
		g_clear_error(&error);
		g_ptr_array_set_size(o->zeilen, 0);

		return;
	}
	g_ptr_array_sort(o->zeilen, neueste_zuerst);
	jahre_fuellen(o);
	zeigen(o);
}

/* während des Anmeldedialogs kann erneut geladen werden sollen */
static void laden(Ordner *o) {
	if (o->laedt)
		return;
	o->laedt = TRUE;
	laden_jetzt(o);
	o->laedt = FALSE;
}

static GtkWindow* fenster_von(Ordner *o) {
	GtkRoot *root = gtk_widget_get_root(o->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void melden(Ordner *o, const gchar *text) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	gtk_alert_dialog_show(dialog, fenster_von(o));
	g_object_unref(dialog);
}

static void oeffnen(Ordner *o) {
	Zeile *z = gewaehlt(o);
	GError *error = NULL;
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *pfad = NULL;

	if (!z || z->akte_id <= 0 || !z->r->datei)
		return;
	if (!sond_mail_verzeichnisse(o->client, z->akte_id, &akte_dir, &vorlagen_dir, &error)) {
		g_autofree gchar *grund = kal_fehlertext(error);
		g_autofree gchar *text = g_strdup_printf("Nicht geöffnet: %s", grund);

		melden(o, text);
		g_clear_error(&error);

		return;
	}
	pfad = g_build_filename(akte_dir, z->r->datei, NULL);
	if (!g_file_test(pfad, G_FILE_TEST_EXISTS)) {
		melden(o, "Die Datei ist nicht (mehr) da.");

		return;
	}

	g_autoptr(GFile) file = g_file_new_for_path(pfad);
	g_autoptr(GtkFileLauncher) launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, fenster_von(o), NULL, NULL, NULL);
}

static void on_oeffnen(GtkButton *button, gpointer user_data) {
	oeffnen(user_data);
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	oeffnen(user_data);
}

static void auffrischen(gpointer user_data) {
	laden(user_data);
}

static void on_jahr(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Ordner *o = user_data;

	if (!o->fuellt)
		zeigen(o);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;
	knoepfe(user_data);
}

static gboolean laden_im_leerlauf(gpointer seite) {
	laden(g_object_get_data(seite, "ordner"));

	return G_SOURCE_REMOVE;
}

/* bei jedem Anzeigen frisch */
static void on_map(GtkWidget *seite, gpointer user_data) {
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, laden_im_leerlauf, g_object_ref(seite),
			g_object_unref);
}

static GtkWidget* knopf(Ordner *o, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, o);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

GtkWidget* sond_rvg_ordner_new(SondClient *client) {
	Ordner *o = g_new0(Ordner, 1);
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *titel = gtk_label_new("Rechnungen");
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *scroll = gtk_scrolled_window_new();

	o->client = g_object_ref(client);
	o->zeilen = g_ptr_array_new_with_free_func(zeile_free);
	o->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(o->seite, 12);
	gtk_widget_set_margin_bottom(o->seite, 12);
	gtk_widget_set_margin_start(o->seite, 12);
	gtk_widget_set_margin_end(o->seite, 12);

	gtk_widget_add_css_class(titel, "heading");
	gtk_box_append(GTK_BOX(kopf), titel);
	o->dd_jahr = gtk_drop_down_new(NULL, NULL);
	gtk_box_append(GTK_BOX(kopf), o->dd_jahr);
	gtk_box_append(GTK_BOX(o->seite), kopf);

	gtk_box_append(GTK_BOX(o->seite),
			reihe("Nummer", "Datum", "Akte", "Empfänger", "Brutto €", ""));
	o->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(o->liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(o->liste), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), o->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(o->seite), scroll);

	o->summe = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(o->summe), 1.0f);
	gtk_box_append(GTK_BOX(o->seite), o->summe);

	o->btn_oeffnen = knopf(o, leiste, "Öffnen", G_CALLBACK(on_oeffnen));
	o->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(o->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), o->hinweis);
	gtk_box_append(GTK_BOX(o->seite), leiste);

	g_signal_connect(o->liste, "selected-rows-changed", G_CALLBACK(on_auswahl), o);
	g_signal_connect(o->liste, "row-activated", G_CALLBACK(on_aktiviert), o);
	g_signal_connect(o->dd_jahr, "notify::selected", G_CALLBACK(on_jahr), o);
	g_object_set_data_full(G_OBJECT(o->seite), "ordner", o, ordner_free);
	g_signal_connect(o->seite, "map", G_CALLBACK(on_map), NULL);
	knoepfe(o);
	o->auffrischen = sond_auffrischen_new(client, o->seite, NULL, o->liste, NULL, auffrischen, o);

	return o->seite;
}
