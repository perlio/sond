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
#include "modules/schriftverkehr/sond_module_eingang.h"
#include "modules/vorrat/sond_module_vorrat.h"
#include "modules/vorrat/sond_fristwarnung.h"
#include "modules/schriftverkehr/sond_module_ausgang.h"
#include "../sond_log_and_error.h"

struct _SondClientWindow {
    GtkApplicationWindow parent_instance;
    
    SondClient *client;
    
    /* UI-Elemente */
    GtkWidget *main_stack;
    
    /* Module */
    GtkWidget *module_akte;
    GtkWidget *module_verwaltung;
    GtkWidget *module_projekt;
    GtkWidget *module_kalender;
    GtkWidget *module_kontakte;
    GtkWidget *module_eingang;
    GtkWidget *module_vorrat;
    GtkWidget *module_ausgang;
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

/* Schließen des Clients: alle Module führen ihr "Abbrechen" aus (s. sond_module.h) */
static gboolean on_close_request(GtkWindow *window, gpointer user_data) {
    SondClientWindow *self = SOND_CLIENT_WINDOW(window);

    (void) user_data;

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
    gtk_box_append(GTK_BOX(main_box), self->main_stack);
    g_signal_connect(self->main_stack, "notify::visible-child-name",
                     G_CALLBACK(on_modul_gewechselt), self);

    /* Modul-Umschalter in der Titelleiste; zeigt die Seiten mit Titel */
    GtkWidget *umschalter = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(umschalter), GTK_STACK(self->main_stack));
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), umschalter);
    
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
    
    /* Eingangskorb */
    window->module_eingang = sond_module_eingang_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_eingang, "eingang", "Eingang");

    /* Stapel und Aufträge */
    window->module_vorrat = sond_module_vorrat_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_vorrat, "vorrat",
            "Arbeitsvorrat");

    /* Ausgang und Ausgangsbuch */
    window->module_ausgang = sond_module_ausgang_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_ausgang, "ausgang", "Ausgang");

    /* Akte-Modul erstellen */
    window->module_akte = sond_module_akte_new(client);
    gtk_stack_add_titled(GTK_STACK(window->main_stack), window->module_akte, "akte", "Akte");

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

    sond_fristwarnung_starten(GTK_WINDOW(window), client);

    return window;
}
