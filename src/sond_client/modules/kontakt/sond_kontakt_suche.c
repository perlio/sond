/*
 sond (sond_kontakt_suche.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_suche.h"
#include "sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_db.h"

#include <string.h>

#define MAX_TREFFER 60

/* Auswahl beim Anlegen */
static const gchar *ART_NAMEN[] = { "Art wählen", "Person", "Organisation", NULL };
static const gchar *ART_KUERZEL[] = { "", "P", "O" };

typedef struct {
    SondClient *client;
    GtkWindow *fenster;
    GtkWidget *e_suche;
    GtkWidget *liste;
    GtkWidget *hinweis;
    const gchar *nur_art;       /* NULL: Personen und Organisationen */
    GtkWidget *dd_art;
    GtkWidget *e_titel;
    GtkWidget *e_vorname;
    GtkWidget *e_name;
    gchar *gewarnt;             /* Name, zu dem schon vor einer Dublette gewarnt wurde */
    KontaktGewaehlt gewaehlt;
    gpointer user_data;
} Suche;

static void suche_free(gpointer data) {
    Suche *s = data;

    g_object_unref(s->client);
    g_free(s->gewarnt);
    g_free(s);
}

static gchar* eingabe(GtkWidget *entry) {
    return g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry))));
}

/* Fenster schließen, dann melden */
static void waehlen(Suche *s, gint64 id, const gchar *name) {
    KontaktGewaehlt gewaehlt = s->gewaehlt;
    gpointer daten = s->user_data;
    gchar *kopie = g_strdup(name);

    gtk_window_destroy(s->fenster);     /* gibt s frei */
    gewaehlt(id, kopie, daten);
    g_free(kopie);
}

/* Kontakte mit Name @name (Muster mit '*') und gegebenenfalls Vorname; NULL bei Fehler */
static GPtrArray* suchen(Suche *s, const gchar *name, const gchar *vorname, GError **error) {
    SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();

    c->label = g_strdup("Kontakt");
    c->limit = MAX_TREFFER;
    sond_graph_node_search_criteria_add_property_filter(c, "name", name);
    if (s->nur_art != NULL)
        sond_graph_node_search_criteria_add_property_filter(c, "art", s->nur_art);
    if (vorname != NULL && vorname[0] != '\0')
        sond_graph_node_search_criteria_add_property_filter(c, "vorname", vorname);

    GPtrArray *nodes = sond_client_search_nodes(s->client, c, error);

    sond_graph_node_search_criteria_free(c);

    return nodes;
}

/* Trefferliste: Name mit Behörde, darunter die Anschrift */
static void treffer_zeigen(Suche *s, GPtrArray *nodes) {
    KontaktUmfeld *u = kontakt_umfeld_new();
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
    for (guint i = 0; i < nodes->len; i++) {
        SondGraphNode *n = g_ptr_array_index(nodes, i);
        gint64 id = sond_graph_node_get_id(n);

        kontakt_umfeld_merken(u, n);
        g_array_append_val(ids, id);
    }
    if (ids->len > 0)
        kontakt_umfeld_laden(u, s->client, ids, NULL);   /* ohne Kanten nur die Namen */

    for (guint i = 0; i < nodes->len; i++) {
        gint64 id = sond_graph_node_get_id(g_ptr_array_index(nodes, i));
        GArray *kette = kontakt_kette(u, id);
        gchar *name = kontakt_name(u, kette);
        gchar *anschrift = kontakt_anschrift_text(kontakt_anschrift_suchen(u, kette, 0));
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        GtkWidget *oben = gtk_label_new(name);
        GtkWidget *unten = gtk_label_new(anschrift);

        gtk_label_set_xalign(GTK_LABEL(oben), 0.0f);
        gtk_label_set_xalign(GTK_LABEL(unten), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(oben), PANGO_ELLIPSIZE_END);
        gtk_label_set_ellipsize(GTK_LABEL(unten), PANGO_ELLIPSIZE_END);
        gtk_widget_add_css_class(unten, "dim-label");
        gtk_box_append(GTK_BOX(box), oben);
        gtk_box_append(GTK_BOX(box), unten);
        gtk_widget_set_margin_start(box, 6);
        gtk_widget_set_margin_end(box, 6);
        g_object_set_data(G_OBJECT(box), "kontakt", GSIZE_TO_POINTER((gsize)id));
        g_object_set_data_full(G_OBJECT(box), "name", g_strdup(name), g_free);
        gtk_list_box_append(GTK_LIST_BOX(s->liste), box);

        g_free(anschrift);
        g_free(name);
        g_array_unref(kette);
    }
    g_array_unref(ids);
    kontakt_umfeld_free(u);
}

static void on_suchen(GtkWidget *widget, gpointer user_data) {
    Suche *s = user_data;
    gchar *text = eingabe(s->e_suche);
    GError *error = NULL;

    if (text[0] == '\0') {
        g_free(text);

        return;
    }

    gchar *muster = g_strdup_printf("*%s*", text);
    GPtrArray *nodes = suchen(s, muster, NULL, &error);
    gchar *leer = strrchr(text, ' ');

    /* nichts als Name gefunden: "Vorname Name" versuchen */
    if (nodes != NULL && nodes->len == 0 && leer != NULL) {
        gchar *vor = g_strdup_printf("*%.*s*", (int)(leer - text), text);
        gchar *nach = g_strdup_printf("*%s*", leer + 1);

        g_ptr_array_unref(nodes);
        nodes = suchen(s, nach, vor, &error);
        g_free(vor);
        g_free(nach);
    }

    if (nodes == NULL) {
        gchar *grund = kal_fehlertext(error);

        gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
        gtk_label_set_text(GTK_LABEL(s->hinweis), grund);
        g_free(grund);
        g_clear_error(&error);
    } else {
        gtk_label_set_text(GTK_LABEL(s->hinweis), nodes->len == 0 ? "Kein Treffer"
                : (nodes->len >= MAX_TREFFER ? "Nur die ersten Treffer – bitte genauer suchen" : ""));
        treffer_zeigen(s, nodes);
        g_ptr_array_unref(nodes);
    }
    g_free(muster);
    g_free(text);
}

static void on_treffer(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
    GtkWidget *box = gtk_list_box_row_get_child(row);
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(box), "kontakt"));

    waehlen(user_data, id, g_object_get_data(G_OBJECT(box), "name"));
}

static const gchar* art_gewaehlt(const Suche *s) {
    return ART_KUERZEL[MIN(gtk_drop_down_get_selected(GTK_DROP_DOWN(s->dd_art)), G_N_ELEMENTS(ART_KUERZEL) - 1)];
}

/* Titel und Vorname nur bei Personen */
static void on_art_gewaehlt(GObject *dd, GParamSpec *pspec, gpointer user_data) {
    Suche *s = user_data;
    gboolean person = strcmp(art_gewaehlt(s), "O") != 0;

    gtk_widget_set_sensitive(s->e_titel, person);
    gtk_widget_set_sensitive(s->e_vorname, person);
}

static void on_anlegen_clicked(GtkButton *button, gpointer user_data) {
    Suche *s = user_data;
    const gchar *art = art_gewaehlt(s);
    gboolean person = strcmp(art, "O") != 0;
    gchar *titel = person ? eingabe(s->e_titel) : g_strdup("");
    gchar *vorname = person ? eingabe(s->e_vorname) : g_strdup("");
    gchar *name = eingabe(s->e_name);
    gchar *schluessel = g_strdup_printf("%s|%s", vorname, name);
    GError *error = NULL;
    gboolean anlegen = name[0] != '\0' && art[0] != '\0';

    if (name[0] == '\0')
        gtk_label_set_text(GTK_LABEL(s->hinweis), "Zum Anlegen fehlt der Name.");
    else if (art[0] == '\0')
        gtk_label_set_text(GTK_LABEL(s->hinweis), "Bitte wählen: Person oder Organisation.");
    else if (g_strcmp0(schluessel, s->gewarnt) != 0) {
        GPtrArray *nodes = suchen(s, name, vorname, &error);

        if (nodes == NULL) {
            gchar *grund = kal_fehlertext(error);

            gtk_label_set_text(GTK_LABEL(s->hinweis), grund);
            g_free(grund);
            g_clear_error(&error);
            anlegen = FALSE;
        } else {
            if (nodes->len > 0) {
                treffer_zeigen(s, nodes);
                gtk_label_set_text(GTK_LABEL(s->hinweis), "Den Namen gibt es schon (Liste oben). "
                        "Noch einmal \"Anlegen\", um trotzdem anzulegen.");
                g_free(s->gewarnt);
                s->gewarnt = g_strdup(schluessel);
                anlegen = FALSE;
            }
            g_ptr_array_unref(nodes);
        }
    }

    if (anlegen) {
        SondGraphNode *neu = sond_graph_node_new();

        sond_graph_node_set_label(neu, "Kontakt");
        sond_graph_node_set_property_string(neu, "art", art);
        sond_graph_node_set_property_string(neu, "name", name);
        if (vorname[0] != '\0')
            sond_graph_node_set_property_string(neu, "vorname", vorname);
        if (titel[0] != '\0')
            sond_graph_node_set_property_string(neu, "titel", titel);

        if (sond_client_save_node(s->client, neu, &error)) {
            gchar *voll = g_strdup_printf("%s%s%s%s%s", titel, titel[0] != '\0' ? " " : "", vorname,
                    vorname[0] != '\0' ? " " : "", name);

            waehlen(s, sond_graph_node_get_id(neu), voll);
            g_free(voll);
        } else {
            gchar *grund = kal_fehlertext(error);

            gtk_label_set_text(GTK_LABEL(s->hinweis), grund);
            g_free(grund);
            g_clear_error(&error);
        }
        g_object_unref(neu);
    }

    g_free(schluessel);
    g_free(titel);
    g_free(vorname);
    g_free(name);
}

static GtkWidget* entry_neu(const gchar *platzhalter, gint zeichen) {
    GtkWidget *entry = gtk_entry_new();

    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), platzhalter);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), zeichen);

    return entry;
}

void sond_kontakt_suche(GtkWindow *parent, SondClient *client, const gchar *titel, const gchar *nur_art,
        KontaktGewaehlt gewaehlt, gpointer user_data) {
    Suche *s = g_new0(Suche, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *knopf = gtk_button_new_with_label("Suchen");
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *neu = gtk_expander_new("Neuen Kontakt anlegen");
    GtkWidget *neu_zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *anlegen = gtk_button_new_with_label("Anlegen");

    s->client = g_object_ref(client);
    s->nur_art = nur_art;     /* Zeichenkettenkonstante des Aufrufers */
    s->gewaehlt = gewaehlt;
    s->user_data = user_data;
    s->fenster = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(s->fenster, titel);
    gtk_window_set_default_size(s->fenster, 660, 520);
    gtk_window_set_transient_for(s->fenster, parent);
    gtk_window_set_modal(s->fenster, TRUE);
    gtk_window_set_destroy_with_parent(s->fenster, TRUE);
    g_object_set_data_full(G_OBJECT(s->fenster), "kontaktsuche", s, suche_free);

    s->e_suche = entry_neu("Name, auch ein Teil davon", 30);
    gtk_widget_set_hexpand(s->e_suche, TRUE);
    gtk_box_append(GTK_BOX(zeile), s->e_suche);
    gtk_box_append(GTK_BOX(zeile), knopf);
    gtk_box_append(GTK_BOX(box), zeile);

    s->liste = gtk_list_box_new();
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    s->hinweis = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(s->hinweis), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(s->hinweis), TRUE);
    gtk_box_append(GTK_BOX(box), s->hinweis);

    s->e_titel = entry_neu("Titel", 6);
    s->e_vorname = entry_neu("Vorname", 12);
    s->e_name = entry_neu("Name (auch Firma, Behörde)", 22);
    gtk_widget_set_hexpand(s->e_name, TRUE);
    s->dd_art = gtk_drop_down_new_from_strings(ART_NAMEN);
    gtk_box_append(GTK_BOX(neu_zeile), s->dd_art);
    gtk_box_append(GTK_BOX(neu_zeile), s->e_titel);
    gtk_box_append(GTK_BOX(neu_zeile), s->e_vorname);
    gtk_box_append(GTK_BOX(neu_zeile), s->e_name);
    gtk_box_append(GTK_BOX(neu_zeile), anlegen);
    gtk_expander_set_child(GTK_EXPANDER(neu), neu_zeile);
    gtk_box_append(GTK_BOX(box), neu);

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_window_set_child(s->fenster, box);

    g_signal_connect(s->dd_art, "notify::selected", G_CALLBACK(on_art_gewaehlt), s);
    if (nur_art != NULL) {
        gtk_drop_down_set_selected(GTK_DROP_DOWN(s->dd_art), strcmp(nur_art, "O") == 0 ? 2 : 1);
        gtk_widget_set_sensitive(s->dd_art, FALSE);
    }
    g_signal_connect(s->e_suche, "activate", G_CALLBACK(on_suchen), s);
    g_signal_connect(knopf, "clicked", G_CALLBACK(on_suchen), s);
    g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_treffer), s);
    g_signal_connect(anlegen, "clicked", G_CALLBACK(on_anlegen_clicked), s);
    gtk_window_present(s->fenster);
}
