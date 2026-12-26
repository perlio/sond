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
#include "modules/schriftverkehr/sond_module_ausgang.h"
#include "../sond_log_and_error.h"

struct _SondClientWindow {
    GtkApplicationWindow parent_instance;
    
    SondClient *client;
    
    /* UI-Elemente */
    GtkWidget *main_stack;
    GtkWidget *module_selector;
    
    /* Module */
    GtkWidget *module_akte;
    GtkWidget *module_verwaltung;
    GtkWidget *module_projekt;
    GtkWidget *module_kalender;
    GtkWidget *module_kontakte;
    GtkWidget *module_eingang;
    GtkWidget *module_ausgang;
};

G_DEFINE_TYPE(SondClientWindow, sond_client_window, GTK_TYPE_APPLICATION_WINDOW)

static void on_module_button_clicked(GtkButton *button, SondClientWindow *window) {
    const gchar *module_name = (const gchar *)g_object_get_data(G_OBJECT(button), "module-name");
    
    if (module_name) {
        gtk_stack_set_visible_child_name(GTK_STACK(window->main_stack), module_name);
        if (!g_strcmp0(module_name, "akte"))
            sond_module_akte_focus_entry(window->module_akte);
        else if (!g_strcmp0(module_name, "projekt"))
            sond_module_projekt_focus_entry(window->module_projekt);
        else if (!g_strcmp0(module_name, "kontakte"))
            sond_module_kontakte_focus_entry(window->module_kontakte);
    }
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
    
    /* Modul-Auswahlleiste */
    GtkWidget *module_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_widget_set_margin_start(module_box, 10);
    gtk_widget_set_margin_end(module_box, 10);
    gtk_widget_set_margin_top(module_box, 10);
    gtk_widget_set_margin_bottom(module_box, 10);
    gtk_box_append(GTK_BOX(main_box), module_box);
    
    GtkWidget *label = gtk_label_new("Module:");
    gtk_box_append(GTK_BOX(module_box), label);
    
    /* Button für "Akte"-Modul */
    GtkWidget *btn_eingang = gtk_button_new_with_label("Eingang");
    g_object_set_data(G_OBJECT(btn_eingang), "module-name", (gpointer)"eingang");
    g_signal_connect(btn_eingang, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_eingang);

    GtkWidget *btn_ausgang = gtk_button_new_with_label("Ausgang");
    g_object_set_data(G_OBJECT(btn_ausgang), "module-name", (gpointer)"ausgang");
    g_signal_connect(btn_ausgang, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_ausgang);

    GtkWidget *btn_akte = gtk_button_new_with_label("Akte");
    g_object_set_data(G_OBJECT(btn_akte), "module-name", (gpointer)"akte");
    g_signal_connect(btn_akte, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_akte);

    /* Button für "Kalender"-Modul */
    GtkWidget *btn_kalender = gtk_button_new_with_label("Kalender");
    g_object_set_data(G_OBJECT(btn_kalender), "module-name", (gpointer)"kalender");
    g_signal_connect(btn_kalender, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_kalender);

    /* Button für "Kontakte"-Modul */
    GtkWidget *btn_kontakte = gtk_button_new_with_label("Kontakte");
    g_object_set_data(G_OBJECT(btn_kontakte), "module-name", (gpointer)"kontakte");
    g_signal_connect(btn_kontakte, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_kontakte);

    /* Button für "Projekt"-Modul */
    GtkWidget *btn_projekt = gtk_button_new_with_label("Projekt");
    g_object_set_data(G_OBJECT(btn_projekt), "module-name", (gpointer)"projekt");
    g_signal_connect(btn_projekt, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_projekt);

    /* Button für "Verwaltung"-Modul */
    GtkWidget *btn_verwaltung = gtk_button_new_with_label("Verwaltung");
    g_object_set_data(G_OBJECT(btn_verwaltung), "module-name", (gpointer)"verwaltung");
    g_signal_connect(btn_verwaltung, "clicked", G_CALLBACK(on_module_button_clicked), self);
    gtk_box_append(GTK_BOX(module_box), btn_verwaltung);

    /* Separator */
    GtkWidget *separator = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_append(GTK_BOX(main_box), separator);
    
    /* Stack für Module */
    self->main_stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(self->main_stack), 
                                   GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
    gtk_widget_set_vexpand(self->main_stack, TRUE);
    gtk_box_append(GTK_BOX(main_box), self->main_stack);
    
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
    
    /* Akte-Modul erstellen */
    window->module_akte = sond_module_akte_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_akte, "akte");

    /* Kalender-Modul erstellen */
    window->module_kalender = sond_module_kalender_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_kalender, "kalender");

    /* Kontakte-Modul erstellen */
    window->module_kontakte = sond_module_kontakte_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_kontakte, "kontakte");

    /* Eingangskorb */
    window->module_eingang = sond_module_eingang_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_eingang, "eingang");

    /* Ausgang und Ausgangsbuch */
    window->module_ausgang = sond_module_ausgang_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_ausgang, "ausgang");

    /* Projekt-Modul erstellen (verwaltet auch die Schreibberechtigung der Akten) */
    window->module_projekt = sond_module_projekt_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_projekt, "projekt");

    /* Verwaltungs-Modul erstellen */
    window->module_verwaltung = sond_module_verwaltung_new(client);
    gtk_stack_add_named(GTK_STACK(window->main_stack), window->module_verwaltung, "verwaltung");

    return window;
}
