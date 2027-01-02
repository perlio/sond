/*
 sond (sond_akten_suche.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akten_suche.h"
#include "sond_akten_db.h"
#include "sond_akten_kopie.h"

#include <string.h>

#include "sond_akten.h"
#include "../../sond_graph/sond_graph_db.h"
#include "../../sond_graph/sond_graph_property.h"

/* Zeitgrenze beim Laden einer Akte (Sekunden), damit das Fenster bei toter Verbindung nicht
 * minutenlang steht */
#define SERVER_KURZ_TIMEOUT 5

/* Daten eines Suchfeldes */
typedef struct {
    SondClient *client;
    GtkWidget *entry;
    SondAkteGewaehltFunc gewaehlt;
    SondAkteUnbekanntFunc unbekannt;
    gpointer data;
    gchar *vorschlag;   /* Text, den das Feld zuletzt als Vorschlag erhielt */
} SucheCtx;

/* Callback-Daten für Suchergebnis-Dialog */
typedef struct {
    SucheCtx *c;
    GPtrArray *results;
    GtkWidget *dialog;
} SearchDialogData;

static void info_dialog(SucheCtx *c, const gchar *title, const gchar *message) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", title);
    GtkRoot *root = gtk_widget_get_root(c->entry);

    gtk_alert_dialog_set_detail(dialog, message);
    gtk_alert_dialog_set_modal(dialog, TRUE);
    gtk_alert_dialog_show(dialog, root && GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL);
    g_object_unref(dialog);
}

/* ------------------------------------------------------------------ */
/*  Stil der Eingabefelder                                             */
/* ------------------------------------------------------------------ */

static GtkCssProvider *stil_provider = NULL;
static gint stil_refs = 0;

void sond_akten_suche_stil_ref(void) {
    if (stil_refs++ > 0)
        return;

    stil_provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(stil_provider,
            "entry.widget-active {"
            "  background-color: #f0ffd0;"
            "  color: #000000;"
            "}"
            "entry.widget-inactive {"
            "  background-color: #f5f5f5;"
            "  color: #808080;"
            "}");
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
            GTK_STYLE_PROVIDER(stil_provider), GTK_STYLE_PROVIDER_PRIORITY_USER);
}

void sond_akten_suche_stil_unref(void) {
    if (stil_refs <= 0 || --stil_refs > 0)
        return;

    //der Provider ist global am Display registriert und muss wieder entfernt werden
    gtk_style_context_remove_provider_for_display(gdk_display_get_default(),
            GTK_STYLE_PROVIDER(stil_provider));
    g_clear_object(&stil_provider);
}

void sond_akten_suche_stil_apply(GtkWidget *widget, gboolean active) {
    if (!widget)
        return;

    gtk_widget_remove_css_class(widget, "widget-active");
    gtk_widget_remove_css_class(widget, "widget-inactive");
    gtk_widget_add_css_class(widget, active ? "widget-active" : "widget-inactive");
}

/* ------------------------------------------------------------------ */
/*  Suche                                                              */
/* ------------------------------------------------------------------ */

static void treffer_free(SondAkteTreffer *result) {
    if (!result)
        return;

    g_clear_object(&result->node);
    g_free(result->regnr_display);
    g_free(result->kurzbezeichnung);
    g_free(result->gegenstand);
    g_free(result->archiv);
    g_free(result);
}

static SondAkteTreffer* treffer_aus_eintrag(const SondAkteEintrag *e) {
    SondAkteTreffer *r = g_new0(SondAkteTreffer, 1);

    r->id = e->id;
    r->lfd_nr = e->lfd_nr;
    r->year = e->year;
    r->regnr_display = sond_akten_regnr_anzeige(e->lfd_nr, e->year);
    r->kurzbezeichnung = g_strdup(e->bezeichnung);
    r->gegenstand = g_strdup(e->gegenstand);
    r->zustand = e->zustand;
    r->archiv = g_strdup(e->archiv);

    return r;
}

/* gesucht wird immer in der lokalen Kopie, mit und ohne Verbindung */
static GPtrArray* lokal_suchen(const gchar *text) {
    GPtrArray *results = g_ptr_array_new_with_free_func((GDestroyNotify) treffer_free);
    g_autofree gchar *pfad = sond_akten_db_pfad();
    GError *error = NULL;
    GPtrArray *alle = sond_akten_db_lesen(pfad, &error);
    GPtrArray *treffer = NULL;

    if (!alle) {
        g_warning("%s", error->message);
        g_clear_error(&error);

        return results;
    }
    treffer = sond_akten_suchen(alle, text);
    for (guint i = 0; i < treffer->len; i++)
        g_ptr_array_add(results, treffer_aus_eintrag(g_ptr_array_index(treffer, i)));
    g_ptr_array_unref(treffer);
    g_ptr_array_unref(alle);

    return results;
}

/* angemeldet, notfalls jetzt; "ohne Verbindung arbeiten" bleibt dabei */
static gboolean angemeldet(SucheCtx *c) {
    if (sond_client_is_logged_in(c->client))
        return TRUE;

    return !sond_client_ist_ohne_verbindung(c->client) && sond_client_login(c->client, NULL);
}

static SondGraphNode* vom_server(SucheCtx *c, guint lfd_nr, guint year, GError **error) {
    guint alt = sond_client_set_io_timeout(c->client, SERVER_KURZ_TIMEOUT);
    SondGraphNode *node = sond_akten_suche_node_by_regnr(c->client, lfd_nr, year, error);

    sond_client_set_io_timeout(c->client, alt);

    return node;
}

/* Die gewählte Akte weitergeben: angemeldet mit dem Knoten und dem Stand vom Server */
static void waehlen(SucheCtx *c, SondAkteTreffer *r) {
    SondSucheServer server = SOND_SUCHE_SERVER_NICHT_BEFRAGT;

    if (angemeldet(c)) {
        GError *error = NULL;
        SondGraphNode *node = vom_server(c, r->lfd_nr, r->year, &error);

        if (node) {
            SondAkteEintrag *e = sond_akten_kopie_eintrag(node);

            server = SOND_SUCHE_SERVER_OK;
            g_set_object(&r->node, node);
            if (e) {
                g_free(r->kurzbezeichnung);
                r->kurzbezeichnung = g_strdup(e->bezeichnung);
                g_free(r->gegenstand);
                r->gegenstand = g_strdup(e->gegenstand);
                g_free(r->archiv);
                r->archiv = g_strdup(e->archiv);
                r->zustand = e->zustand;
                sond_akte_eintrag_free(e);
            }
            sond_akten_kopie_merken(node);
            g_object_unref(node);
        } else if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
            sond_akten_kopie_vergessen(r->id);
            info_dialog(c, "Akte nicht gefunden", "Diese Akte gibt es auf dem Server nicht mehr.");
            g_clear_error(&error);

            return;
        } else
            server = SOND_SUCHE_SERVER_FEHLER;
        g_clear_error(&error);
    } else if (sond_client_ist_ohne_verbindung(c->client))
        server = SOND_SUCHE_SERVER_FEHLER;

    if (c->gewaehlt)
        c->gewaehlt(r, server, c->data);
}

static void on_search_result_selected(GtkListBox *listbox, GtkListBoxRow *row,
        SearchDialogData *data) {
    GtkWidget *dialog = data->dialog;
    gint index = row ? gtk_list_box_row_get_index(row) : -1;

    (void) listbox;

    if (index < 0 || index >= (gint) data->results->len)
        return;

    waehlen(data->c, g_ptr_array_index(data->results, index));

    gtk_window_close(GTK_WINDOW(dialog));
}

static void dialog_daten_free(gpointer data) {
    SearchDialogData *d = data;

    g_ptr_array_unref(d->results);
    g_free(d);
}

static void ergebnisse_zeigen(SucheCtx *c, GPtrArray *results, const gchar *search_term) {
    GtkWidget *dialog = gtk_window_new();
    GtkWidget *scrolled = gtk_scrolled_window_new();
    GtkWidget *listbox = gtk_list_box_new();
    g_autofree gchar *title = g_strdup_printf("Aktensuche: \"%s\" (%u Ergebnisse)",
            search_term, results->len);
    SearchDialogData *data = g_new0(SearchDialogData, 1);

    gtk_window_set_title(GTK_WINDOW(dialog), title);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 600, 400);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(dialog),
            GTK_WINDOW(gtk_widget_get_root(c->entry)));
    gtk_window_set_child(GTK_WINDOW(dialog), scrolled);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), listbox);

    data->c = c;
    data->results = g_ptr_array_ref(results);
    data->dialog = dialog;
    g_object_set_data_full(G_OBJECT(dialog), "daten", data, dialog_daten_free);

    for (guint i = 0; i < results->len; i++) {
        SondAkteTreffer *result = g_ptr_array_index(results, i);
        g_autofree gchar *text = g_strdup_printf("%s - %s%s%s", result->regnr_display,
                result->kurzbezeichnung ? result->kurzbezeichnung : "",
                (result->gegenstand && *result->gegenstand) ? "  |  " : "",
                result->gegenstand ? result->gegenstand : "");
        GtkWidget *label = gtk_label_new(text);

        gtk_label_set_xalign(GTK_LABEL(label), 0.0);
        gtk_widget_set_margin_start(label, 10);
        gtk_widget_set_margin_end(label, 10);
        gtk_widget_set_margin_top(label, 5);
        gtk_widget_set_margin_bottom(label, 5);
        gtk_list_box_append(GTK_LIST_BOX(listbox), label);
    }

    g_signal_connect(listbox, "row-activated", G_CALLBACK(on_search_result_selected), data);
    gtk_window_present(GTK_WINDOW(dialog));
}

/* Nichts in der Kopie: bei einer Registernummer entscheidet der Server */
static void nichts_gefunden(SucheCtx *c, const gchar *such) {
    guint lfd_nr = 0;
    guint year = 0;
    g_autofree gchar *msg = g_strdup_printf("Keine Akten gefunden mit Suchbegriff: \"%s\"",
            such);

    if (sond_akten_ist_regnr(such) && sond_akten_parse_regnr(such, &lfd_nr, &year)
            && angemeldet(c)) {
        GError *error = NULL;
        SondGraphNode *node = vom_server(c, lfd_nr, year, &error);

        if (node) {
            SondAkteEintrag *e = sond_akten_kopie_eintrag(node);

            if (e) {
                SondAkteTreffer *r = treffer_aus_eintrag(e);

                waehlen(c, r);
                treffer_free(r);
                sond_akte_eintrag_free(e);
            }
            g_object_unref(node);
        } else if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND))
            info_dialog(c, "Server nicht erreichbar", error ? error->message : msg);
        else if (c->unbekannt)
            c->unbekannt(lfd_nr, year, c->data);
        else
            info_dialog(c, "Keine Ergebnisse", msg);
        g_clear_error(&error);

        return;
    }

    info_dialog(c, "Keine Ergebnisse", msg);
}

/* Ein einziger Treffer wird gleich gewählt, bei mehreren erscheint die Trefferliste */
static void such_ausfuehren(SucheCtx *c, const gchar *such) {
    GPtrArray *results = lokal_suchen(such);

    if (results->len == 1)
        waehlen(c, g_ptr_array_index(results, 0));
    else if (results->len > 1)
        ergebnisse_zeigen(c, results, such);
    else
        nichts_gefunden(c, such);

    g_ptr_array_unref(results);
}

/* ------------------------------------------------------------------ */
/*  Das Suchfeld                                                       */
/* ------------------------------------------------------------------ */

/* Enter im Suchfeld */
static void on_entry_activate(GtkEntry *entry, gpointer user_data) {
    SucheCtx *c = user_data;
    gchar *such = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry))));

    if (*such)
        such_ausfuehren(c, such);
    g_free(such);
}

static void ctx_free(gpointer data) {
    SucheCtx *c = data;

    g_clear_object(&c->client);
    g_free(c->vorschlag);
    g_free(c);
    sond_akten_suche_stil_unref();
}

GtkWidget* sond_akten_suche_new(SondClient *client) {
    GtkWidget *entry = gtk_entry_new();
    SucheCtx *c = g_new0(SucheCtx, 1);

    c->client = g_object_ref(client);
    c->entry = entry;

    sond_akten_suche_stil_ref();
    sond_akten_suche_stil_apply(entry, TRUE);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 32);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Aktennr. oder Suchtext, Enter");
    gtk_widget_set_tooltip_text(entry,
            "Registernummer (23/26, 2326 oder 126) oder Suchtext in Bezeichnung und Gegenstand, "
            "dann Enter");
    g_signal_connect(entry, "activate", G_CALLBACK(on_entry_activate), c);
    g_object_set_data_full(G_OBJECT(entry), "sond-akten-suche", c, ctx_free);

    return entry;
}

void sond_akten_suche_set_funcs(GtkWidget *suche, SondAkteGewaehltFunc gewaehlt,
        SondAkteUnbekanntFunc unbekannt, gpointer user_data) {
    SucheCtx *c = g_object_get_data(G_OBJECT(suche), "sond-akten-suche");

    g_return_if_fail(c != NULL);

    c->gewaehlt = gewaehlt;
    c->unbekannt = unbekannt;
    c->data = user_data;
}

void sond_akten_suche_set_aktiv(GtkWidget *suche, gboolean aktiv) {
    gtk_widget_set_sensitive(suche, aktiv);
    sond_akten_suche_stil_apply(suche, aktiv);
}

void sond_akten_suche_vorschlagen(GtkWidget *suche) {
    SucheCtx *c = g_object_get_data(G_OBJECT(suche), "sond-akten-suche");
    const gchar *text = NULL;
    guint lfd_nr = 0;
    guint year = 0;

    g_return_if_fail(c != NULL);

    if (!gtk_widget_get_sensitive(suche) || !sond_client_get_last_regnr(c->client, &lfd_nr, &year))
        return;

    //hat der Nutzer etwas anderes getippt, bleibt es stehen
    text = gtk_editable_get_text(GTK_EDITABLE(suche));
    if (*text && g_strcmp0(text, c->vorschlag))
        return;

    g_free(c->vorschlag);
    c->vorschlag = sond_akten_regnr_anzeige(lfd_nr, year);
    gtk_editable_set_text(GTK_EDITABLE(suche), c->vorschlag);
    gtk_editable_set_position(GTK_EDITABLE(suche), -1);
}

void sond_akten_suche_fokus(GtkWidget *suche) {
    //nur wenn das Feld bedienbar ist; sonst bleibt der Fokus, wo er ist
    if (gtk_widget_get_sensitive(suche))
        gtk_widget_grab_focus(suche);
}

/* ------------------------------------------------------------------ */
/*  Akte zur Registernummer                                            */
/* ------------------------------------------------------------------ */

SondGraphNode* sond_akten_suche_node_by_regnr(SondClient *client, guint lfd_nr, guint year,
        GError **error) {
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    gchar *year_str = g_strdup_printf("%u", year);
    gchar *lfdnr_str = g_strdup_printf("%u", lfd_nr);
    GPtrArray *nodes = NULL;
    SondGraphNode *result_node = NULL;

    criteria->label = g_strdup("Akte");

    //zwei Filter auf das Array "regnr": Jahr (Index 0) und laufende Nummer (Index 1)
    g_ptr_array_add(criteria->property_filters,
            sond_property_filter_new_with_index("regnr", year_str, 0));
    g_ptr_array_add(criteria->property_filters,
            sond_property_filter_new_with_index("regnr", lfdnr_str, 1));
    g_free(year_str);
    g_free(lfdnr_str);

    criteria->limit = 100;

    //Client-Methode verwenden (mit Auto-Login und Re-Login bei 401)
    nodes = sond_client_search_nodes(client, criteria, error);
    sond_graph_node_search_criteria_free(criteria);

    if (!nodes)
        return NULL;

    //ersten passenden Node finden
    for (guint i = 0; i < nodes->len; i++) {
        SondGraphNode *node = g_ptr_array_index(nodes, i);
        GPtrArray *regnr_values = sond_graph_node_get_property(node, "regnr");

        if (regnr_values && regnr_values->len == 2) {
            guint node_year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr_values, 0), NULL, 10);
            guint node_lfd = (guint) g_ascii_strtoull(g_ptr_array_index(regnr_values, 1), NULL, 10);

            if (node_lfd == lfd_nr && node_year == year) {
                result_node = g_object_ref(node);
                g_ptr_array_unref(regnr_values);
                break;
            }
        }
        if (regnr_values)
            g_ptr_array_unref(regnr_values);
    }

    g_ptr_array_unref(nodes);

    if (!result_node)
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                "Akte mit RegNr %u/%u nicht gefunden", lfd_nr, year);

    return result_node;
}
