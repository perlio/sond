/*
 sond (sond_fristwarnung.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_fristwarnung.h"

#include <string.h>

#include "sond_aufgabe_server.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

#define PRUEFEN_ALLE 3          /* Sekunden; kostet nur etwas, wenn ein neuer Tag beginnt */
#define NACH_FEHLER 100         /* so viele Takte warten */

typedef struct {
	GtkWindow *fenster;
	SondClient *client;
	guint quelle;
	guint warten;
	gchar *gezeigt;         /* Tag der letzten Prüfung */
} Warnung;

static void warnung_free(gpointer data) {
	Warnung *w = data;

	if (w->quelle)
		g_source_remove(w->quelle);
	g_clear_object(&w->client);
	g_free(w->gezeigt);
	g_free(w);
}

/* ---- Drucken ------------------------------------------------------------------------------- */

typedef struct {
	gchar *text;
	PangoLayout *layout;
	GArray *seiten;         /* erste Zeile je Seite */
} Druck;

static void druck_free(gpointer data) {
	Druck *d = data;

	g_free(d->text);
	g_clear_object(&d->layout);
	g_array_unref(d->seiten);
	g_free(d);
}

static void on_druck_beginn(GtkPrintOperation *op, GtkPrintContext *context, gpointer user_data) {
	Druck *d = user_data;
	PangoFontDescription *schrift = pango_font_description_from_string("Sans 11");
	gdouble hoehe = gtk_print_context_get_height(context);
	gdouble oben = 0;
	gint zeile = 0;

	d->layout = gtk_print_context_create_pango_layout(context);
	pango_layout_set_font_description(d->layout, schrift);
	pango_font_description_free(schrift);
	pango_layout_set_width(d->layout,
			(gint) (gtk_print_context_get_width(context) * PANGO_SCALE));
	pango_layout_set_text(d->layout, d->text, -1);

	g_array_append_val(d->seiten, zeile);
	for (zeile = 0; zeile < pango_layout_get_line_count(d->layout); zeile++) {
		PangoRectangle mass;

		pango_layout_line_get_extents(pango_layout_get_line_readonly(d->layout, zeile), NULL,
				&mass);
		if (oben > 0 && oben + (gdouble) mass.height / PANGO_SCALE > hoehe) {
			g_array_append_val(d->seiten, zeile);
			oben = 0;
		}
		oben += (gdouble) mass.height / PANGO_SCALE;
	}
	gtk_print_operation_set_n_pages(op, d->seiten->len);
}

static void on_druck_seite(GtkPrintOperation *op, GtkPrintContext *context, gint seite,
		gpointer user_data) {
	Druck *d = user_data;
	cairo_t *cr = gtk_print_context_get_cairo_context(context);
	gint von = g_array_index(d->seiten, gint, seite);
	gint bis = seite + 1 < (gint) d->seiten->len ? g_array_index(d->seiten, gint, seite + 1) :
			pango_layout_get_line_count(d->layout);
	gdouble oben = 0;

	for (gint i = von; i < bis; i++) {
		PangoLayoutLine *zeile = pango_layout_get_line_readonly(d->layout, i);
		PangoRectangle mass;

		pango_layout_line_get_extents(zeile, NULL, &mass);
		cairo_move_to(cr, 0, oben - (gdouble) mass.y / PANGO_SCALE);
		pango_cairo_show_layout_line(cr, zeile);
		oben += (gdouble) mass.height / PANGO_SCALE;
	}
}

static void on_drucken(GtkButton *button, gpointer user_data) {
	GtkWindow *fenster = user_data;
	GtkPrintOperation *op = gtk_print_operation_new();
	Druck *d = g_new0(Druck, 1);
	GError *error = NULL;

	d->text = g_strdup(g_object_get_data(G_OBJECT(fenster), "text"));
	d->seiten = g_array_new(FALSE, FALSE, sizeof(gint));
	g_object_set_data_full(G_OBJECT(op), "druck", d, druck_free);
	g_signal_connect(op, "begin-print", G_CALLBACK(on_druck_beginn), d);
	g_signal_connect(op, "draw-page", G_CALLBACK(on_druck_seite), d);
	gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, fenster, &error);
	if (error) {
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht gedruckt: %s", error->message);

		gtk_alert_dialog_show(dialog, fenster);
		g_object_unref(dialog);
		g_clear_error(&error);
	}
	g_object_unref(op);
}

/* ---- Prüfen und zeigen --------------------------------------------------------------------- */

typedef struct {
	gint64 id;
	gchar *ende;            /* "JJJJ-MM-TT" */
	gchar *grund;
} Frist;

static void frist_free(gpointer data) {
	Frist *f = data;

	g_free(f->ende);
	g_free(f->grund);
	g_free(f);
}

static gint nach_ende(gconstpointer a, gconstpointer b) {
	return g_strcmp0((*(Frist* const*) a)->ende, (*(Frist* const*) b)->ende);
}

/* die nicht erledigten Fristen mit Ablauf bis @heute, älteste zuerst; NULL bei Fehler */
static GPtrArray* fristen_laden(SondClient *client, const gchar *heute, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;
	GPtrArray *liste = NULL;

	criteria->label = g_strdup("Termin");
	criteria->limit = 0;
	sond_graph_node_search_criteria_add_property_filter(criteria, "typ", "Frist");
	knoten = sond_client_search_nodes(client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);

		return NULL;
	}
	liste = g_ptr_array_new_with_free_func(frist_free);
	for (guint i = 0; knoten && i < knoten->len; i++) {
		SondGraphNode *node = g_ptr_array_index(knoten, i);
		g_autofree gchar *ende = sond_graph_node_get_property_string(node, "ende");
		g_autofree gchar *erledigt = sond_graph_node_get_property_string(node, "erledigt_am");
		Frist *f = NULL;

		if (erledigt || !ende || strncmp(ende, heute, 10) > 0)
			continue;
		f = g_new0(Frist, 1);
		f->id = sond_graph_node_get_id(node);
		f->ende = g_strndup(ende, 10);
		f->grund = sond_graph_node_get_property_string(node, "grund");
		if (!f->grund)
			f->grund = sond_graph_node_get_property_string(node, "titel");
		g_ptr_array_add(liste, f);
	}
	if (knoten)
		g_ptr_array_unref(knoten);
	g_ptr_array_sort(liste, nach_ende);

	return liste;
}

/* "69/26 Kurz (AB)", ohne lesbare Akte "ohne Akte" */
static gchar* akte_der_frist(SondClient *client, gint64 frist_id) {
	GPtrArray *kanten = sond_client_load_edges(client, frist_id, "Termin", TRUE, NULL);
	gchar *text = NULL;

	if (kanten && kanten->len) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, 0);
		g_autofree gchar *akte = kal_akte_text(en->node);
		g_autofree gchar *sb = sond_graph_node_get_property_string(en->node, "sb");

		text = sb ? g_strdup_printf("%s (%s)", akte, sb) : g_strdup(akte);
	}
	g_clear_pointer(&kanten, g_ptr_array_unref);

	return text ? text : g_strdup("ohne Akte");
}

/* an wen ein offener Auftrag zu der Frist ging, sonst NULL (gehört @aufgaben) */
static const gchar* auftrag_an(GPtrArray *aufgaben, gint64 frist_id) {
	for (guint i = 0; aufgaben && i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		for (guint g = 0; a->gruende && a->gruende[g]; g++)
			if (g_ascii_strtoll(a->gruende[g], NULL, 10) == frist_id)
				return a->fuer;
	}

	return NULL;
}

static void zeigen(Warnung *w, const gchar *titel, const gchar *zeilen) {
	GtkWidget *fenster = gtk_window_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *kopf = gtk_label_new(titel);
	GtkWidget *label = gtk_label_new(zeilen);
	GtkWidget *button = NULL;

	gtk_window_set_title(GTK_WINDOW(fenster), "Fristen");
	gtk_window_set_default_size(GTK_WINDOW(fenster), 720, 420);
	gtk_window_set_modal(GTK_WINDOW(fenster), TRUE);
	gtk_window_set_transient_for(GTK_WINDOW(fenster), w->fenster);
	g_object_set_data_full(G_OBJECT(fenster), "text",
			g_strdup_printf("%s\n\n%s", titel, zeilen), g_free);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);

	gtk_widget_add_css_class(kopf, "heading");
	gtk_widget_add_css_class(kopf, "error");
	gtk_label_set_xalign(GTK_LABEL(kopf), 0.0f);
	gtk_box_append(GTK_BOX(box), kopf);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_selectable(GTK_LABEL(label), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), label);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(box), scroll);

	button = gtk_button_new_with_label("Drucken …");
	g_signal_connect(button, "clicked", G_CALLBACK(on_drucken), fenster);
	gtk_box_append(GTK_BOX(leiste), button);
	button = gtk_button_new_with_label("Schließen");
	g_signal_connect_swapped(button, "clicked", G_CALLBACK(gtk_window_destroy), fenster);
	gtk_box_append(GTK_BOX(leiste), button);
	gtk_box_append(GTK_BOX(box), leiste);

	gtk_window_set_child(GTK_WINDOW(fenster), box);
	gtk_window_present(GTK_WINDOW(fenster));
}

/* FALSE, wenn nicht gelesen werden konnte */
static gboolean pruefen(Warnung *w, const gchar *heute) {
	GPtrArray *fristen = fristen_laden(w->client, heute, NULL);
	GPtrArray *aufgaben = NULL;
	g_autoptr(GString) zeilen = g_string_new(NULL);

	if (!fristen)
		return FALSE;
	if (fristen->len)
		aufgaben = sond_aufgabe_offene(w->client, NULL);
	for (guint i = 0; i < fristen->len; i++) {
		Frist *f = g_ptr_array_index(fristen, i);
		g_autofree gchar *akte = akte_der_frist(w->client, f->id);
		g_autofree gchar *datum = kal_datum_anzeige(f->ende);
		const gchar *an = auftrag_an(aufgaben, f->id);

		g_string_append_printf(zeilen, "%s%s  %s: %s%s%s%s", zeilen->len ? "\n" : "", datum,
				akte, f->grund ? f->grund : "Frist", an ? " – Auftrag an " : "",
				an ? an : "", an ? " läuft" : "");
	}
	if (fristen->len) {
		g_autofree gchar *datum = kal_datum_anzeige(heute);
		g_autofree gchar *titel = g_strdup_printf(
				"Nicht erledigte Fristen, die bis heute (%s) ablaufen: %u", datum,
				fristen->len);

		zeigen(w, titel, zeilen->str);
	}
	g_clear_pointer(&aufgaben, g_ptr_array_unref);
	g_ptr_array_unref(fristen);

	return TRUE;
}

static gboolean takt(gpointer user_data) {
	Warnung *w = user_data;
	g_autofree gchar *heute = NULL;

	if (!sond_client_is_logged_in(w->client))
		return G_SOURCE_CONTINUE;
	if (w->warten) {
		w->warten--;

		return G_SOURCE_CONTINUE;
	}
	heute = kal_heute_iso();
	if (g_strcmp0(heute, w->gezeigt) == 0)
		return G_SOURCE_CONTINUE;
	/* vorab merken: die Abfrage kann die Hauptschleife drehen */
	g_free(w->gezeigt);
	w->gezeigt = g_strdup(heute);
	sond_client_hintergrund_beginn(w->client);
	if (!pruefen(w, heute)) {
		g_clear_pointer(&w->gezeigt, g_free);
		w->warten = NACH_FEHLER;
	}
	sond_client_hintergrund_ende(w->client);

	return G_SOURCE_CONTINUE;
}

void sond_fristwarnung_starten(GtkWindow *fenster, SondClient *client) {
	Warnung *w = g_new0(Warnung, 1);

	w->fenster = fenster;
	w->client = g_object_ref(client);
	w->quelle = g_timeout_add_seconds(PRUEFEN_ALLE, takt, w);
	g_object_set_data_full(G_OBJECT(fenster), "fristwarnung", w, warnung_free);
}
