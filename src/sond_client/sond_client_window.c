/*
 sond (sond_client_window.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_client_window.h"
#include "sond_module.h"
#include "modules/akte/sond_module_akte.h"
#include "modules/verwaltung/sond_module_verwaltung.h"
#include "modules/projekt/sond_module_projekt.h"
#include "modules/kalender/sond_module_kalender.h"
#include "modules/kontakt/sond_module_kontakte.h"
#include "modules/sond_module_buero.h"
#include "modules/buch/sond_module_buch.h"
#include "modules/vorrat/sond_fristwarnung.h"
#include "modules/nachricht/sond_nachricht_leiste.h"
#include "modules/rvg/sond_uhr.h"
#include "modules/sond_akten_kopie.h"
#include "../sond_log_and_error.h"

struct _SondClientWindow {
    GtkApplicationWindow parent_instance;
    
    SondClient *client;
    
    /* UI-Elemente */
    GtkWidget *main_stack;
    GtkWidget *umschalter;
    GtkWidget *anmeldung;       /* Zustand in der Titelleiste; Klick meldet an */
    GtkWidget *teilung;         /* Module links, Nachrichten rechts */
    GtkWidget *leiste;
    GtkWidget *nachrichten;     /* Knopf in der Titelleiste */
    gint leiste_breite;
    
    /* Module */
    GtkWidget *module_akte;
    GtkWidget *module_verwaltung;
    GtkWidget *module_projekt;
    GtkWidget *module_kalender;
    GtkWidget *module_kontakte;
    GtkWidget *module_buero;
};

G_DEFINE_TYPE(SondClientWindow, sond_client_window, GTK_TYPE_APPLICATION_WINDOW)

static void on_modul_gewechselt(GObject *stack, GParamSpec *pspec, gpointer user_data) {
    SondClientWindow *window = user_data;
    const gchar *module_name = gtk_stack_get_visible_child_name(GTK_STACK(stack));

    if (!g_strcmp0(module_name, "akte"))
        sond_module_akte_focus_entry(window->module_akte);
    else if (!g_strcmp0(module_name, "projekt"))
        sond_module_projekt_focus_entry(window->module_projekt);
    else if (!g_strcmp0(module_name, "kontakte"))
        sond_module_kontakte_focus_entry(window->module_kontakte);
}

/* ohne Verbindung ist nur "Projekt" nutzbar */
static void zustand_zeigen(SondClientWindow *self) {
    gboolean ohne = sond_client_ist_ohne_verbindung(self->client);
    gboolean angemeldet = sond_client_is_logged_in(self->client);
    gboolean weg = !ohne && !sond_client_ist_verbunden(self->client);
    GListModel *seiten = G_LIST_MODEL(gtk_stack_get_pages(GTK_STACK(self->main_stack)));
    GtkWidget *knopf = gtk_widget_get_first_child(self->umschalter);

    /* die Knöpfe des Umschalters stehen in der Reihenfolge der Seiten */
    for (guint i = 0; knopf; i++, knopf = gtk_widget_get_next_sibling(knopf)) {
        GtkStackPage *seite = g_list_model_get_item(seiten, i);

        gtk_widget_set_sensitive(knopf,
                !ohne || !g_strcmp0(gtk_stack_page_get_name(seite), "projekt"));
        g_object_unref(seite);
    }
    g_object_unref(seiten);
    if (ohne)
        gtk_stack_set_visible_child_name(GTK_STACK(self->main_stack), "projekt");

    if (weg) {
        gtk_button_set_label(GTK_BUTTON(self->anmeldung), "Keine Verbindung");
        gtk_widget_add_css_class(self->anmeldung, "error");
    } else
        gtk_widget_remove_css_class(self->anmeldung, "error");

    if (weg)
        ;
    else if (angemeldet) {
        g_autofree gchar *text = g_strdup_printf("Angemeldet: %s",
                sond_client_get_user_id(self->client));

        gtk_button_set_label(GTK_BUTTON(self->anmeldung), text);
    } else
        gtk_button_set_label(GTK_BUTTON(self->anmeldung),
                ohne ? "Ohne Verbindung – anmelden" : "Anmelden");
    gtk_widget_set_tooltip_text(self->anmeldung,
            weg ? "Der Server antwortet nicht. Klicken, um es sofort erneut zu versuchen." : NULL);
    gtk_widget_set_sensitive(self->anmeldung, weg || !angemeldet);
}

static gboolean zustand_spaeter(gpointer user_data) {
    if (gtk_window_get_child(GTK_WINDOW(user_data)))
        zustand_zeigen(SOND_CLIENT_WINDOW(user_data));

    return G_SOURCE_REMOVE;
}

/* kommt mitten aus einer Anfrage eines Moduls: erst danach umschalten */
static void on_zustand(SondClient *client, gpointer user_data) {
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, zustand_spaeter, g_object_ref(user_data),
            g_object_unref);
}

static void on_anmeldung_clicked(GtkButton *button, gpointer user_data) {
    SondClient *client = SOND_CLIENT_WINDOW(user_data)->client;

    if (!sond_client_ist_verbunden(client) && !sond_client_ist_ohne_verbindung(client))
        sond_client_verbindung_pruefen(client);
    else
        sond_client_verbinden(client);
}

/* Leiste "Nachrichten": offen und Breite je Arbeitsplatz */
static gchar* leiste_datei(void) {
    return g_build_filename(g_get_user_config_dir(), "sond", "nachrichten.ini", NULL);
}

static gboolean breite_setzen(gpointer user_data) {
    SondClientWindow *self = user_data;
    gint ganz = self->teilung ? gtk_widget_get_width(self->teilung) : 0;

    /* beim Start ist das Fenster noch nicht angeordnet: später noch einmal */
    if (ganz <= 0)
        return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->nachrichten));
    if (ganz > self->leiste_breite)
        gtk_paned_set_position(GTK_PANED(self->teilung), ganz - self->leiste_breite);

    return G_SOURCE_REMOVE;
}

static void breite_merken(SondClientWindow *self) {
    gint breite = gtk_widget_get_mapped(self->leiste) ? gtk_widget_get_width(self->leiste) : 0;

    /* gtk_widget_get_width() zählt die Ränder nicht mit */
    if (breite > 0)
        self->leiste_breite = breite + 12;
}

static void on_nachrichten_toggled(GtkToggleButton *knopf, gpointer user_data) {
    SondClientWindow *self = user_data;
    gboolean offen = gtk_toggle_button_get_active(knopf);

    if (!offen)
        breite_merken(self);
    gtk_widget_set_visible(self->leiste, offen);
    if (offen)
        g_timeout_add_full(G_PRIORITY_LOW, 50, breite_setzen, g_object_ref(self), g_object_unref);
}

static void on_ungelesen(guint anzahl, gpointer user_data) {
    SondClientWindow *self = user_data;
    g_autofree gchar *text = anzahl ? g_strdup_printf("Nachrichten (%u)", anzahl) :
            g_strdup("Nachrichten");

    gtk_button_set_label(GTK_BUTTON(self->nachrichten), text);
    if (anzahl)
        gtk_widget_add_css_class(self->nachrichten, "suggested-action");
    else
        gtk_widget_remove_css_class(self->nachrichten, "suggested-action");
}

static void leiste_laden(SondClientWindow *self) {
    g_autoptr(GKeyFile) datei = g_key_file_new();
    g_autofree gchar *pfad = leiste_datei();

    g_key_file_load_from_file(datei, pfad, G_KEY_FILE_NONE, NULL);
    self->leiste_breite = g_key_file_get_integer(datei, "leiste", "breite", NULL);
    if (self->leiste_breite <= 0)
        self->leiste_breite = 300;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(self->nachrichten),
            g_key_file_get_boolean(datei, "leiste", "offen", NULL));
}

static void leiste_speichern(SondClientWindow *self) {
    g_autoptr(GKeyFile) datei = g_key_file_new();
    g_autofree gchar *pfad = leiste_datei();
    g_autofree gchar *ordner = g_path_get_dirname(pfad);

    breite_merken(self);
    g_key_file_set_integer(datei, "leiste", "breite", self->leiste_breite);
    g_key_file_set_boolean(datei, "leiste", "offen",
            gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->nachrichten)));
    g_mkdir_with_parents(ordner, 0700);
    g_key_file_save_to_file(datei, pfad, NULL);
}

/* Schließen des Clients: alle Module führen ihr "Abbrechen" aus (s. sond_module.h) */
static gboolean on_close_request(GtkWindow *window, gpointer user_data) {
    SondClientWindow *self = SOND_CLIENT_WINDOW(window);

    (void) user_data;

    /* beim Beenden wird nicht mehr nach der Anmeldung gefragt */
    sond_client_hintergrund_beginn(self->client);
    leiste_speichern(self);
    sond_module_abort_stack(GTK_STACK(self->main_stack));

    return FALSE;   //Schließen fortsetzen
}

static void sond_client_window_init(SondClientWindow *self) {
    /* Fenster-Eigenschaften */
    gtk_window_set_title(GTK_WINDOW(self), "SOND Client");
    g_signal_connect(self, "close-request", G_CALLBACK(on_close_request), NULL);
    gtk_window_set_default_size(GTK_WINDOW(self), 1024, 768);
    
    /* Haupt-Layout: Vertical Box */
    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(self), main_box);
    
    /* Header Bar */
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(header), TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(self), header);
    
    /* Stack für Module */
    self->main_stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(self->main_stack), 
                                   GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
    gtk_widget_set_vexpand(self->main_stack, TRUE);
    self->teilung = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_widget_set_vexpand(self->teilung, TRUE);
    gtk_paned_set_start_child(GTK_PANED(self->teilung), self->main_stack);
    gtk_paned_set_resize_start_child(GTK_PANED(self->teilung), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(self->teilung), FALSE);
    gtk_box_append(GTK_BOX(main_box), self->teilung);
    g_signal_connect(self->main_stack, "notify::visible-child-name",
                     G_CALLBACK(on_modul_gewechselt), self);

    /* Modul-Umschalter in der Titelleiste; zeigt die Seiten mit Titel */
    GtkWidget *umschalter = gtk_stack_switcher_new();
    self->umschalter = umschalter;
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(umschalter), GTK_STACK(self->main_stack));
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), umschalter);

    self->anmeldung = gtk_button_new_with_label("Anmelden");
    gtk_button_set_has_frame(GTK_BUTTON(self->anmeldung), FALSE);
    g_signal_connect(self->anmeldung, "clicked", G_CALLBACK(on_anmeldung_clicked), self);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), self->anmeldung);

    self->nachrichten = gtk_toggle_button_new_with_label("Nachrichten");
    g_signal_connect(self->nachrichten, "toggled", G_CALLBACK(on_nachrichten_toggled), self);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), self->nachrichten);
    
    /* Platzhalter für leere Ansicht */
    GtkWidget *welcome = gtk_label_new("Bitte wählen Sie ein Modul aus.");
    gtk_stack_add_named(GTK_STACK(self->main_stack), welcome, "welcome");
}

static void sond_client_window_class_init(SondClientWindowClass *klass) {
}

SondClientWindow* sond_client_window_new(GtkApplication *app, SondClient *client) {
    SondClientWindow *window = g_object_new(SOND_TYPE_CLIENT_WINDOW,
                                             "application", app,
                                             NULL);
    
    window->client = g_object_ref(client);
    
    /* Büro: Import, Eingangskorb, Schreibtisch, Ausgang */
    window->module_buero = sond_module_buero_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_buero, "buero", "Büro");

    /* Akte-Modul erstellen */
    window->module_akte = sond_module_akte_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_akte, "akte", "Akte");

    gtk_stack_add_titled(GTK_STACK(window->main_stack), sond_module_buch_new(client), "buch",
            "Buchhaltung");

    /* Kalender-Modul erstellen */
    window->module_kalender = sond_module_kalender_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_kalender, "kalender", "Kalender");

    /* Kontakte-Modul erstellen */
    window->module_kontakte = sond_module_kontakte_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_kontakte, "kontakte", "Kontakte");

    /* Projekt-Modul erstellen (verwaltet auch die Schreibberechtigung der Akten) */
    window->module_projekt = sond_module_projekt_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_projekt, "projekt", "Projekt");

    /* Verwaltungs-Modul erstellen */
    window->module_verwaltung = sond_module_verwaltung_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_verwaltung, "verwaltung", "Verwaltung");

    gtk_header_bar_pack_end(GTK_HEADER_BAR(gtk_window_get_titlebar(GTK_WINDOW(window))),
            sond_uhr_knopf_new(client));
    g_object_set_data_full(G_OBJECT(window), "akten-kopie", sond_akten_kopie_starten(client),
            (GDestroyNotify) sond_ereignisse_free);
    window->leiste = sond_nachricht_leiste_new(client, on_ungelesen, window);
    gtk_widget_set_visible(window->leiste, FALSE);
    gtk_paned_set_end_child(GTK_PANED(window->teilung), window->leiste);
    gtk_paned_set_resize_end_child(GTK_PANED(window->teilung), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(window->teilung), FALSE);
    leiste_laden(window);

    sond_fristwarnung_starten(GTK_WINDOW(window), client);
    g_signal_connect_object(client, "zustand", G_CALLBACK(on_zustand), window,
            G_CONNECT_DEFAULT);

    return window;
}
