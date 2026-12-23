/*
 sond (sond_akte_beteiligte.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akte_beteiligte.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kontakt/sond_kontakt_fenster.h"

#include <string.h>

#define BREITE_ROLLE 24
#define BREITE_NAME 40
#define BREITE_TELEFON 18

/* ========================================================================
 * Anzeige
 * ======================================================================== */

typedef struct {
    gint rang;
    gchar *rolle;
    gchar *name;
    gchar *anschrift;
    gchar *telefon;
    gchar *tooltip;
    gint64 kontakt_id;
} Zeile;

static void zeile_free(gpointer data) {
    Zeile *z = data;

    g_free(z->rolle);
    g_free(z->name);
    g_free(z->anschrift);
    g_free(z->telefon);
    g_free(z->tooltip);
    g_free(z);
}

/* Mandanten, Gegner, deren Bevollmächtigte, Versicherung, Behörden und Gerichte, ohne Rolle */
static gint rang(const gchar *rolle) {
    static const gchar *vorne[] = { "Mandant", "Gegner", "gegnerischer Bevollmächtigter",
            "Rechtsschutzversicherung" };

    for (guint i = 0; i < G_N_ELEMENTS(vorne); i++) {
        if (strcmp(rolle, vorne[i]) == 0)
            return (gint)i;
    }

    return rolle[0] != '\0' ? G_N_ELEMENTS(vorne) : G_N_ELEMENTS(vorne) + 1;
}

static gint zeile_vergleich(gconstpointer a, gconstpointer b) {
    const Zeile *x = *(Zeile* const*)a;
    const Zeile *y = *(Zeile* const*)b;
    gint cmp = x->rang - y->rang;

    if (cmp == 0)
        cmp = g_utf8_collate(x->rolle, y->rolle);

    return cmp != 0 ? cmp : g_utf8_collate(x->name, y->name);
}

static void tooltip_zeile(GString *tip, const gchar *kopf, const gchar *text) {
    if (text == NULL || text[0] == '\0')
        return;
    if (tip->len > 0)
        g_string_append_c(tip, '\n');
    if (kopf != NULL)
        g_string_append_printf(tip, "%s: ", kopf);
    g_string_append(tip, text);
}

static Zeile* zeile_neu(const KontaktUmfeld *u, const SondClientEdgeNode *beteiligt) {
    Zeile *z = g_new0(Zeile, 1);
    GArray *ids = kontakt_kette(u, sond_graph_node_get_id(beteiligt->node));
    gchar *rolle = kontakt_kante_wert(beteiligt->edge, "rolle");
    gchar *instanz = kontakt_kante_wert(beteiligt->edge, "instanz");
    gchar *wunsch = kontakt_kante_wert(beteiligt->edge, "anschrift");
    GString *tip = g_string_new(NULL);
    static const gchar *kanten_felder[][2] = { { "betreff1", NULL }, { "betreff2", NULL }, { "betreff3", NULL },
            { "vermerk", "Vermerk" }, { "zusatzzeile", "Zusatz" } };
    static const gchar *verwendungen[][2] = { { "telefon", "Telefon" }, { "mobil", "Mobil" }, { "fax", "Fax" } };

    z->kontakt_id = sond_graph_node_get_id(beteiligt->node);
    z->rang = rang(rolle);
    z->rolle = instanz[0] != '\0' ? g_strdup_printf("%s, %s. Instanz", rolle, instanz) : g_strdup(rolle);
    z->name = kontakt_name(u, ids);
    z->anschrift = kontakt_anschrift_text(kontakt_anschrift_suchen(u, ids, g_ascii_strtoll(wunsch, NULL, 10)));

    tooltip_zeile(tip, NULL, z->name);
    for (guint i = 0; i < G_N_ELEMENTS(kanten_felder); i++) {
        gchar *wert = kontakt_kante_wert(beteiligt->edge, kanten_felder[i][0]);

        tooltip_zeile(tip, kanten_felder[i][1], wert);
        g_free(wert);
    }
    for (guint i = 0; i < G_N_ELEMENTS(verwendungen); i++) {
        GPtrArray *liste = kontakt_nummern(u, ids, verwendungen[i][0]);
        GString *alle = g_string_new(NULL);

        for (guint k = 0; k < liste->len; k++)
            kontakt_teil_anhaengen(alle, ", ", g_ptr_array_index(liste, k));
        tooltip_zeile(tip, verwendungen[i][1], alle->str);
        /* in der Spalte: die erste Telefonnummer, ohne eine solche die erste Mobilnummer */
        if (z->telefon == NULL && i < 2 && liste->len > 0)
            z->telefon = g_strdup(g_ptr_array_index(liste, 0));
        g_string_free(alle, TRUE);
        g_ptr_array_unref(liste);
    }

    gchar *email = kontakt_email(u, ids);
    gchar *notiz = kontakt_wert(beteiligt->node, "notiz");

    tooltip_zeile(tip, "E-Mail", email);
    tooltip_zeile(tip, "Notiz", notiz);
    z->tooltip = g_string_free(tip, FALSE);
    if (z->telefon == NULL)
        z->telefon = g_strdup("");

    g_free(email);
    g_free(notiz);
    g_free(rolle);
    g_free(instanz);
    g_free(wunsch);
    g_array_unref(ids);

    return z;
}

static GtkWidget* feld(const gchar *text, gint zeichen, gboolean dehnen) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(label, dehnen);

    return label;
}

static void hinweis(GtkWidget *liste, const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_margin_start(label, 6);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_list_box_append(GTK_LIST_BOX(liste), label);
}

/* Doppelklick: Kontaktfenster */
static void on_zeile_pressed(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y, gpointer user_data) {
    GtkWidget *box = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    GtkWidget *liste = user_data;
    SondClient *client = g_object_get_data(G_OBJECT(liste), "client");
    GtkRoot *root = gtk_widget_get_root(liste);
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(box), "kontakt"));

    if (n_press == 2 && client != NULL && id > 0)
        sond_kontakt_fenster_zeigen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, client, id);
}

static void zeile_anhaengen(GtkWidget *liste, const Zeile *z) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *mitte = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *anschrift = feld(z->anschrift, BREITE_NAME, TRUE);

    gtk_box_append(GTK_BOX(box), feld(z->rolle, BREITE_ROLLE, FALSE));
    gtk_box_append(GTK_BOX(mitte), feld(z->name, BREITE_NAME, TRUE));
    gtk_widget_add_css_class(anschrift, "dim-label");
    gtk_box_append(GTK_BOX(mitte), anschrift);
    gtk_widget_set_hexpand(mitte, TRUE);
    gtk_box_append(GTK_BOX(box), mitte);
    gtk_box_append(GTK_BOX(box), feld(z->telefon, BREITE_TELEFON, FALSE));
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 3);
    gtk_widget_set_margin_bottom(box, 3);
    gtk_widget_set_tooltip_text(box, z->tooltip);

    GtkGesture *klick = gtk_gesture_click_new();

    g_object_set_data(G_OBJECT(box), "kontakt", GSIZE_TO_POINTER((gsize)z->kontakt_id));
    g_signal_connect(klick, "pressed", G_CALLBACK(on_zeile_pressed), liste);
    gtk_widget_add_controller(box, GTK_EVENT_CONTROLLER(klick));
    gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

GtkWidget* sond_akte_beteiligte_new(void) {
    GtkWidget *liste = gtk_list_box_new();

    gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_NONE);

    return liste;
}

void sond_akte_beteiligte_laden(GtkWidget *liste, SondClient *client, gint64 akte_id) {
    GError *error = NULL;
    KontaktUmfeld *u;

    gtk_list_box_remove_all(GTK_LIST_BOX(liste));
    g_object_set_data_full(G_OBJECT(liste), "client", g_object_ref(client), g_object_unref);
    if (akte_id <= 0)
        return;

    GPtrArray *beteiligte = sond_client_load_edges(client, akte_id, "Beteiligter", FALSE, &error);

    if (beteiligte == NULL) {
        hinweis(liste, "Beteiligte konnten nicht geladen werden.");
        g_clear_error(&error);

        return;
    }
    if (beteiligte->len == 0) {
        hinweis(liste, "Keine Beteiligten");
        g_ptr_array_unref(beteiligte);

        return;
    }

    u = kontakt_umfeld_new();

    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < beteiligte->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
        gint64 id = sond_graph_node_get_id(en->node);

        if (kontakt_knoten(u, id) == NULL)
            g_array_append_val(ids, id);
        kontakt_umfeld_merken(u, en->node);
    }

    if (!kontakt_umfeld_laden(u, client, ids, &error)) {
        /* Namen stehen trotzdem in der Liste, nur ohne Anschrift und Nummern */
        hinweis(liste, "Anschriften und Nummern konnten nicht geladen werden.");
        g_clear_error(&error);
    }

    GPtrArray *zeilen = g_ptr_array_new_with_free_func(zeile_free);

    for (guint i = 0; i < beteiligte->len; i++)
        g_ptr_array_add(zeilen, zeile_neu(u, g_ptr_array_index(beteiligte, i)));
    g_ptr_array_sort(zeilen, zeile_vergleich);
    for (guint i = 0; i < zeilen->len; i++)
        zeile_anhaengen(liste, g_ptr_array_index(zeilen, i));

    g_ptr_array_unref(zeilen);
    g_array_unref(ids);
    kontakt_umfeld_free(u);
    g_ptr_array_unref(beteiligte);
}
