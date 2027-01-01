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
#include "sond_kontakt_bearbeiten.h"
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
    GtkWidget *liste;
    GtkWidget *hinweis;
    GtkWidget *auswaehlen;
    const gchar *nur_art;       /* NULL: Personen und Organisationen */
    GtkWidget *dd_art;
    GtkWidget *e_titel;
    GtkWidget *e_vorname;
    GtkWidget *e_name;
    guint warten;               /* Zeitschaltung bis zur Suche nach der letzten Eingabe */
    KontaktGewaehlt gewaehlt;
    gpointer user_data;
    /* nur beim Feld im Formular */
    GtkWidget *feld_rahmen;     /* Trefferliste, sichtbar nur beim Suchen */
    gint64 feld_id;             /* zuletzt gewählt */
    gchar *feld_name;
    gboolean setzt;             /* Eingabe kommt vom Programm */
} Suche;

static void suche_free(gpointer data) {
    Suche *s = data;

    g_clear_handle_id(&s->warten, g_source_remove);
    g_object_unref(s->client);
    g_free(s->feld_name);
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

/* Kontakte, bei denen Name und Vorname (soweit angegeben) am Anfang eines Worts passen; NULL bei Fehler */
static GPtrArray* suchen(Suche *s, const gchar *name, const gchar *vorname, GError **error) {
    SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();
    g_autofree gchar *name_muster = g_strconcat("*", name, "*", NULL);
    g_autofree gchar *vor_muster = g_strconcat("*", vorname, "*", NULL);

    c->label = g_strdup("Kontakt");
    c->limit = 0;       /* ausgesiebt wird erst hier */
    if (name[0] != '\0')
        sond_graph_node_search_criteria_add_property_filter(c, "name", name_muster);
    if (vorname[0] != '\0')
        sond_graph_node_search_criteria_add_property_filter(c, "vorname", vor_muster);
    if (s->nur_art != NULL)
        sond_graph_node_search_criteria_add_property_filter(c, "art", s->nur_art);

    GPtrArray *nodes = sond_client_search_nodes(s->client, c, error);

    sond_graph_node_search_criteria_free(c);
    if (nodes == NULL)
        return NULL;

    GPtrArray *passend = g_ptr_array_new_with_free_func(g_object_unref);

    for (guint i = 0; i < nodes->len && passend->len < MAX_TREFFER; i++) {
        SondGraphNode *n = g_ptr_array_index(nodes, i);
        g_autofree gchar *n_name = kontakt_wert(n, "name");
        g_autofree gchar *n_vor = kontakt_wert(n, "vorname");

        if ((name[0] == '\0' || kontakt_wortanfang(n_name, name)) &&
                (vorname[0] == '\0' || kontakt_wortanfang(n_vor, vorname)))
            g_ptr_array_add(passend, g_object_ref(n));
    }
    g_ptr_array_unref(nodes);

    return passend;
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
        gchar *anschrift = kontakt_anschriften_text(u, kette, 0, "\n");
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

static const gchar* art_gewaehlt(const Suche *s) {
    return ART_KUERZEL[MIN(gtk_drop_down_get_selected(GTK_DROP_DOWN(s->dd_art)), G_N_ELEMENTS(ART_KUERZEL) - 1)];
}

/* Vorhandene Kontakte zum eingetippten Namen zeigen */
static void vorhandene_zeigen(Suche *s) {
    g_autofree gchar *name = eingabe(s->e_name);
    g_autofree gchar *vorname = gtk_widget_get_sensitive(s->e_vorname) ? eingabe(s->e_vorname) : g_strdup("");
    GError *error = NULL;

    g_clear_handle_id(&s->warten, g_source_remove);
    if (g_utf8_strlen(name, -1) < 2 && g_utf8_strlen(vorname, -1) < 2) {
        gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
        gtk_label_set_text(GTK_LABEL(s->hinweis), "");

        return;
    }

    GPtrArray *nodes = suchen(s, name, vorname, &error);

    if (nodes == NULL) {
        g_autofree gchar *grund = kal_fehlertext(error);

        gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
        gtk_label_set_text(GTK_LABEL(s->hinweis), grund);
        g_clear_error(&error);

        return;
    }
    gtk_label_set_text(GTK_LABEL(s->hinweis), nodes->len == 0 ? "Noch nicht vorhanden"
            : (nodes->len >= MAX_TREFFER ? "Nur die ersten Treffer" : "Vorhanden:"));
    treffer_zeigen(s, nodes);
    g_ptr_array_unref(nodes);
}

static gboolean on_gewartet(gpointer user_data) {
    Suche *s = user_data;

    s->warten = 0;
    vorhandene_zeigen(s);

    return G_SOURCE_REMOVE;
}

static void on_eingabe(GtkEditable *editable, gpointer user_data) {
    Suche *s = user_data;

    g_clear_handle_id(&s->warten, g_source_remove);
    s->warten = g_timeout_add(300, on_gewartet, s);
}

static void on_enter(GtkWidget *widget, gpointer user_data) {
    vorhandene_zeigen(user_data);
}

static void on_treffer(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
    GtkWidget *box = gtk_list_box_row_get_child(row);
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(box), "kontakt"));

    waehlen(user_data, id, g_object_get_data(G_OBJECT(box), "name"));
}

/* Titel und Vorname nur bei Personen */
static void on_art_gewaehlt(GObject *dd, GParamSpec *pspec, gpointer user_data) {
    Suche *s = user_data;
    gboolean person = strcmp(art_gewaehlt(s), "O") != 0;

    gtk_widget_set_sensitive(s->e_titel, person);
    gtk_widget_set_sensitive(s->e_vorname, person);
    on_eingabe(NULL, s);
}

/* das Kontaktfenster liegt über der Suche; nach "Abbrechen" steht sie noch da */
static void on_neu_angelegt(gint64 id, const gchar *name, gpointer user_data) {
    waehlen(user_data, id, name);
}

static void on_neu_clicked(GtkButton *button, gpointer user_data) {
    Suche *s = user_data;
    const gchar *art = art_gewaehlt(s);
    gboolean person = strcmp(art, "O") != 0;
    g_autofree gchar *titel = person ? eingabe(s->e_titel) : g_strdup("");
    g_autofree gchar *vorname = person ? eingabe(s->e_vorname) : g_strdup("");
    g_autofree gchar *name = eingabe(s->e_name);

    sond_kontakt_anlegen(s->fenster, s->client, art, s->nur_art != NULL, titel, vorname, name,
            on_neu_angelegt, s);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
    Suche *s = user_data;

    /* beim Schließen meldet die Liste noch eine Änderung, der Knopf ist dann schon weg */
    if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
        return;
    gtk_widget_set_sensitive(s->auswaehlen, gtk_list_box_get_selected_row(liste) != NULL);
}

static void on_auswaehlen_clicked(GtkButton *button, gpointer user_data) {
    Suche *s = user_data;
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));

    if (row != NULL)
        on_treffer(GTK_LIST_BOX(s->liste), row, s);
}

static void on_abbrechen_clicked(GtkButton *button, gpointer user_data) {
    Suche *s = user_data;

    gtk_window_destroy(s->fenster);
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
    GtkWidget *anlegen = gtk_button_new_with_label("Neuer Kontakt …");
    GtkWidget *scroll = gtk_scrolled_window_new();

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

    s->e_titel = entry_neu("Titel", 6);
    s->e_vorname = entry_neu("Vorname", 12);
    s->e_name = entry_neu("Name (auch Firma, Behörde)", 22);
    gtk_widget_set_hexpand(s->e_name, TRUE);
    s->dd_art = gtk_drop_down_new_from_strings(ART_NAMEN);
    gtk_box_append(GTK_BOX(zeile), s->dd_art);
    gtk_box_append(GTK_BOX(zeile), s->e_titel);
    gtk_box_append(GTK_BOX(zeile), s->e_vorname);
    gtk_box_append(GTK_BOX(zeile), s->e_name);
    gtk_box_append(GTK_BOX(zeile), anlegen);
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

    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");

    s->auswaehlen = gtk_button_new_with_label("Auswählen");
    gtk_widget_add_css_class(s->auswaehlen, "suggested-action");
    gtk_widget_set_sensitive(s->auswaehlen, FALSE);
    gtk_widget_set_halign(leiste, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(leiste), abbrechen);
    gtk_box_append(GTK_BOX(leiste), s->auswaehlen);
    gtk_box_append(GTK_BOX(box), leiste);
    g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen_clicked), s);
    g_signal_connect(s->auswaehlen, "clicked", G_CALLBACK(on_auswaehlen_clicked), s);
    g_signal_connect(s->liste, "selected-rows-changed", G_CALLBACK(on_auswahl), s);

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
    g_signal_connect(s->e_vorname, "changed", G_CALLBACK(on_eingabe), s);
    g_signal_connect(s->e_name, "changed", G_CALLBACK(on_eingabe), s);
    g_signal_connect(s->e_vorname, "activate", G_CALLBACK(on_enter), s);
    g_signal_connect(s->e_name, "activate", G_CALLBACK(on_enter), s);
    g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_treffer), s);
    g_signal_connect(anlegen, "clicked", G_CALLBACK(on_neu_clicked), s);
    gtk_window_present(s->fenster);
    gtk_widget_grab_focus(s->e_name);
}

/* ---- Feld im Formular ----------------------------------------------------------------------- */

void sond_kontakt_feld_setzen(GtkWidget *feld, gint64 kontakt_id, const gchar *name) {
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");

    g_clear_handle_id(&s->warten, g_source_remove);
    s->feld_id = kontakt_id;
    gchar *neu = g_strdup(name != NULL ? name : "");    /* @name kann feld_name selbst sein */

    g_free(s->feld_name);
    s->feld_name = neu;
    /* unverändert nicht neu setzen, der Aufruf kann aus "changed" des Felds kommen */
    if (g_strcmp0(gtk_editable_get_text(GTK_EDITABLE(s->e_name)), s->feld_name) != 0) {
        s->setzt = TRUE;
        gtk_editable_set_text(GTK_EDITABLE(s->e_name), s->feld_name);
        s->setzt = FALSE;
    }
    gtk_widget_set_visible(s->feld_rahmen, FALSE);
    gtk_label_set_text(GTK_LABEL(s->hinweis), "");
    gtk_widget_set_visible(s->hinweis, FALSE);
}

static void feld_melden(GtkWidget *feld, gint64 id, const gchar *name) {
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");
    g_autofree gchar *kopie = g_strdup(name);

    sond_kontakt_feld_setzen(feld, id, kopie);
    s->gewaehlt(id, kopie, s->user_data);
}

/* "Name" oder "Name, Vorname" */
static void feld_teile(Suche *s, gchar **name, gchar **vorname) {
    g_autofree gchar *text = eingabe(s->e_name);
    gchar **teile = g_strsplit(text, ",", 2);

    *name = g_strstrip(g_strdup(teile[0] != NULL ? teile[0] : ""));
    *vorname = g_strstrip(g_strdup(teile[0] != NULL && teile[1] != NULL ? teile[1] : ""));
    g_strfreev(teile);
}

static gboolean feld_suchen(gpointer user_data) {
    GtkWidget *feld = user_data;
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");
    g_autofree gchar *name = NULL;
    g_autofree gchar *vorname = NULL;
    GError *error = NULL;

    s->warten = 0;
    feld_teile(s, &name, &vorname);
    gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
    if (g_utf8_strlen(name, -1) < 2) {
        gtk_widget_set_visible(s->feld_rahmen, FALSE);

        return G_SOURCE_REMOVE;
    }

    GPtrArray *nodes = suchen(s, name, vorname, &error);

    if (nodes == NULL) {
        g_autofree gchar *grund = kal_fehlertext(error);

        gtk_label_set_text(GTK_LABEL(s->hinweis), grund);
        gtk_widget_set_visible(s->hinweis, TRUE);
        gtk_widget_set_visible(s->feld_rahmen, FALSE);
        g_clear_error(&error);

        return G_SOURCE_REMOVE;
    }
    treffer_zeigen(s, nodes);
    g_ptr_array_unref(nodes);

    /* ohne Treffer statt der leeren Liste ein Hinweis */
    gboolean leer = gtk_list_box_get_row_at_index(GTK_LIST_BOX(s->liste), 0) == NULL;

    gtk_label_set_text(GTK_LABEL(s->hinweis), leer ? "Kein Kontakt gefunden" : "");
    gtk_widget_set_visible(s->hinweis, leer);
    gtk_widget_set_visible(s->feld_rahmen, !leer);

    return G_SOURCE_REMOVE;
}

static void feld_eingabe(GtkEditable *editable, gpointer user_data) {
    GtkWidget *feld = user_data;
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");

    if (s->setzt)
        return;
    g_clear_handle_id(&s->warten, g_source_remove);

    /* wieder wie gewählt: dabei bleibt es */
    if (s->feld_id > 0 && g_strcmp0(gtk_editable_get_text(editable), s->feld_name) == 0) {
        gtk_widget_set_visible(s->feld_rahmen, FALSE);
        s->gewaehlt(s->feld_id, s->feld_name, s->user_data);

        return;
    }
    s->gewaehlt(0, NULL, s->user_data);
    s->warten = g_timeout_add(300, feld_suchen, feld);
}

static void feld_enter(GtkEntry *entry, gpointer user_data) {
    GtkWidget *feld = user_data;
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");

    g_clear_handle_id(&s->warten, g_source_remove);
    feld_suchen(feld);
}

static void feld_neu_angelegt(gint64 id, const gchar *name, gpointer user_data) {
    feld_melden(user_data, id, name);
}

static void feld_treffer(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
    GtkWidget *feld = user_data;
    GtkWidget *kind = gtk_list_box_row_get_child(row);
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(kind), "kontakt"));

    feld_melden(feld, id, g_object_get_data(G_OBJECT(kind), "name"));
}

/* vorbelegt mit der Eingabe, sofern sie nicht der schon gewählte Kontakt ist */
static void feld_neu(GtkButton *button, gpointer user_data) {
    GtkWidget *feld = user_data;
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");
    g_autofree gchar *name = NULL;
    g_autofree gchar *vorname = NULL;

    feld_teile(s, &name, &vorname);
    if (s->feld_id > 0 && g_strcmp0(gtk_editable_get_text(GTK_EDITABLE(s->e_name)), s->feld_name) == 0) {
        name[0] = '\0';
        vorname[0] = '\0';
    }
    sond_kontakt_anlegen(GTK_WINDOW(gtk_widget_get_root(feld)), s->client, "", FALSE, "", vorname, name,
            feld_neu_angelegt, feld);
}

void sond_kontakt_feld_fokus(GtkWidget *feld) {
    Suche *s = g_object_get_data(G_OBJECT(feld), "kontaktfeld");

    gtk_widget_grab_focus(s->e_name);
}

GtkWidget* sond_kontakt_feld_new(SondClient *client, KontaktGewaehlt gewaehlt, gpointer user_data) {
    Suche *s = g_new0(Suche, 1);
    GtkWidget *feld = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

    s->client = g_object_ref(client);
    s->gewaehlt = gewaehlt;
    s->user_data = user_data;
    s->feld_name = g_strdup("");
    g_object_set_data_full(G_OBJECT(feld), "kontaktfeld", s, suche_free);

    s->e_name = entry_neu("Suchen: Name oder Name, Vorname", 30);
    s->liste = gtk_list_box_new();
    s->feld_rahmen = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s->feld_rahmen), GTK_POLICY_NEVER,
            GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(s->feld_rahmen), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(s->feld_rahmen), 220);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(s->feld_rahmen), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s->feld_rahmen), s->liste);
    gtk_widget_set_visible(s->feld_rahmen, FALSE);
    s->hinweis = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(s->hinweis), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(s->hinweis), TRUE);
    gtk_widget_set_visible(s->hinweis, FALSE);
    GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *neu = gtk_button_new_with_label("Neuer Kontakt …");

    gtk_widget_set_hexpand(s->e_name, TRUE);
    gtk_box_append(GTK_BOX(zeile), s->e_name);
    gtk_box_append(GTK_BOX(zeile), neu);
    g_signal_connect(neu, "clicked", G_CALLBACK(feld_neu), feld);
    gtk_box_append(GTK_BOX(feld), zeile);
    gtk_box_append(GTK_BOX(feld), s->feld_rahmen);
    gtk_box_append(GTK_BOX(feld), s->hinweis);
    g_signal_connect(s->e_name, "changed", G_CALLBACK(feld_eingabe), feld);
    g_signal_connect(s->e_name, "activate", G_CALLBACK(feld_enter), feld);
    g_signal_connect(s->liste, "row-activated", G_CALLBACK(feld_treffer), feld);

    return feld;
}
