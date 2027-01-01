/*
 sond (sond_login_dialog.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_login_dialog.h"
#include "../sond_log_and_error.h"

#include <gdk/gdk.h>
#include <glib/gstdio.h>
#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

/* Konstanten für User-Config */
#define CONFIG_GROUP_AUTH "auth"
#define CONFIG_KEY_LAST_USERNAME "last_username"

void login_result_free(LoginResult *result) {
    if (!result) return;
    
    g_free(result->username);
    g_free(result->session_token);
    g_free(result->seafile_token);
    g_free(result->seafile_url);
    g_free(result);
}

/* ===== Config-Verwaltung (statische Funktionen) ===== */

static gchar* get_config_file_path(void) {
    /* Config-Datei ist im Projektverzeichnis */
    return g_strdup("SondClient.conf");
}

static gboolean save_last_username(const gchar *username) {
    if (!username || strlen(username) == 0) {
        LOG_WARN("Attempted to save empty username\n");
        return FALSE;
    }
    
    gchar *config_path = get_config_file_path();
    GKeyFile *keyfile = g_key_file_new();
    GError *error = NULL;
    gboolean success = FALSE;
    
    /* Bestehende Config laden */
    if (!g_key_file_load_from_file(keyfile, config_path, 
                                    G_KEY_FILE_KEEP_COMMENTS, &error)) {
        LOG_WARN("Failed to load config file %s: %s\n",
                   config_path, error ? error->message : "unknown error");
        g_clear_error(&error);
        g_key_file_free(keyfile);
        g_free(config_path);
        return FALSE;
    }
    
    /* Username in [auth] Sektion setzen */
    g_key_file_set_string(keyfile, CONFIG_GROUP_AUTH, 
                         CONFIG_KEY_LAST_USERNAME, username);
    
    /* Speichern */
    if (!g_key_file_save_to_file(keyfile, config_path, &error)) {
        LOG_ERROR("Failed to save last username to %s: %s\n",
                 config_path, error ? error->message : "unknown error");
        g_clear_error(&error);
    } else {
        LOG_INFO("Saved last username to config: %s\n", username);
        success = TRUE;
    }
    
    g_key_file_free(keyfile);
    g_free(config_path);
    
    return success;
}

static gchar* load_last_username(void) {
    gchar *config_path = get_config_file_path();
    GKeyFile *keyfile = g_key_file_new();
    GError *error = NULL;
    gchar *username = NULL;
    
    /* Config-Datei laden */
    if (!g_key_file_load_from_file(keyfile, config_path, 
                                    G_KEY_FILE_NONE, &error)) {
        LOG_WARN("Failed to load config file %s: %s\n",
                   config_path, error ? error->message : "unknown error");
        g_clear_error(&error);
        goto cleanup;
    }
    
    /* Username laden */
    username = g_key_file_get_string(keyfile, CONFIG_GROUP_AUTH,
                                     CONFIG_KEY_LAST_USERNAME, &error);
    
    if (!username) {
        if (error && error->code != G_KEY_FILE_ERROR_KEY_NOT_FOUND) {
            LOG_WARN("Error loading last username: %s\n", error->message);
        }
        g_clear_error(&error);
    } else {
        LOG_INFO("Loaded last username from config: %s\n", username);
    }
    
cleanup:
    g_key_file_free(keyfile);
    g_free(config_path);
    
    return username;
}

typedef struct {
    GtkWidget *username_entry;
    GtkWidget *password_entry;
    GtkWidget *error_label;
    GtkWidget *grid, *anmelden, *erneut;
    const gchar *server_url;
    const gchar *meldung;       /* vom Aufrufer, sobald der Server erreichbar ist */
    SoupSession *pruefung;
    GCancellable *abbruch;
    LoginResult *result;
    GMainLoop *loop;
    gboolean weg;
} LoginDialogData;

typedef enum { SERVER_PRUEFEN, SERVER_DA, SERVER_WEG } ServerStand;

#define PRUEFEN_SEKUNDEN 5
#define ANMELDEN_SEKUNDEN 15

/* @grund: nur bei SERVER_WEG */
static void stand_zeigen(LoginDialogData *data, ServerStand stand, const gchar *grund) {
    g_autofree gchar *text = NULL;

    if (stand == SERVER_PRUEFEN)
        text = g_strdup("Verbindung zum Server wird geprüft …");
    else if (stand == SERVER_WEG)
        text = g_strdup_printf("Der Server ist nicht erreichbar.\n%s", grund);
    else
        text = g_strdup(data->meldung ? data->meldung : "");
    gtk_label_set_text(GTK_LABEL(data->error_label), text);
    gtk_widget_set_visible(data->grid, stand == SERVER_DA);
    gtk_widget_set_visible(data->anmelden, stand == SERVER_DA);
    gtk_widget_set_visible(data->erneut, stand == SERVER_WEG);

    if (stand == SERVER_DA) {
        const gchar *name = gtk_editable_get_text(GTK_EDITABLE(data->username_entry));

        gtk_widget_grab_focus(*name ? data->password_entry : data->username_entry);
    }
}

static void on_geprueft(GObject *quelle, GAsyncResult *ergebnis, gpointer user_data) {
    GError *error = NULL;
    GBytes *antwort = soup_session_send_and_read_finish(SOUP_SESSION(quelle), ergebnis, &error);
    SoupMessage *msg = NULL;
    guint status = 0;
    LoginDialogData *data = user_data;

    /* das Fenster ist schon zu: data gilt nicht mehr */
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        g_clear_error(&error);
        return;
    }
    if (!antwort) {
        stand_zeigen(data, SERVER_WEG, error ? error->message : "Unbekannter Fehler");
        g_clear_error(&error);
        return;
    }
    g_bytes_unref(antwort);

    msg = soup_session_get_async_result_message(SOUP_SESSION(quelle), ergebnis);
    status = soup_message_get_status(msg);
    /* ein Proxy antwortet auch, wenn der Server dahinter fehlt */
    if (status >= 502 && status <= 504) {
        g_autofree gchar *grund = g_strdup_printf("HTTP %u", status);

        stand_zeigen(data, SERVER_WEG, grund);
    } else
        stand_zeigen(data, SERVER_DA, NULL);
}

/* irgendeine Antwort genügt: angemeldet wird erst mit "Anmelden" */
static void server_pruefen(LoginDialogData *data) {
    g_autofree gchar *url = g_strdup_printf("%s/auth/validate", data->server_url);
    SoupMessage *msg = soup_message_new("GET", url);

    if (!msg) {
        stand_zeigen(data, SERVER_WEG, "Die Adresse des Servers ist ungültig.");
        return;
    }
    stand_zeigen(data, SERVER_PRUEFEN, NULL);
    soup_session_send_and_read_async(data->pruefung, msg, G_PRIORITY_DEFAULT,
            data->abbruch, on_geprueft, data);
    g_object_unref(msg);
}

static void on_erneut_clicked(GtkButton *button, LoginDialogData *data) {
    server_pruefen(data);
}

static void on_login_clicked(GtkButton *button, LoginDialogData *data) {
    const gchar *username = gtk_editable_get_text(GTK_EDITABLE(data->username_entry));
    const gchar *password = gtk_editable_get_text(GTK_EDITABLE(data->password_entry));
    
    if (!username || strlen(username) == 0) {
        gtk_label_set_text(GTK_LABEL(data->error_label), "Bitte Username eingeben");
        return;
    }
    
    if (!password || strlen(password) == 0) {
        gtk_label_set_text(GTK_LABEL(data->error_label), "Bitte Passwort eingeben");
        return;
    }
    
    gtk_label_set_text(GTK_LABEL(data->error_label), "Authentifiziere...");
    
    /* POST /auth/login */
    gchar *url = g_strdup_printf("%s/auth/login", data->server_url);
    
    SoupSession *session = soup_session_new();

    soup_session_set_timeout(session, ANMELDEN_SEKUNDEN);
    SoupMessage *msg = soup_message_new("POST", url);
    g_free(url);
    
    /* JSON Body erstellen */
    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "username");
    json_builder_add_string_value(builder, username);
    json_builder_set_member_name(builder, "password");
    json_builder_add_string_value(builder, password);
    json_builder_end_object(builder);
    
    JsonGenerator *generator = json_generator_new();
    JsonNode *root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    gchar *json_body = json_generator_to_data(generator, NULL);
    
    soup_message_set_request_body_from_bytes(msg, "application/json",
        g_bytes_new_take(json_body, strlen(json_body)));
    
    GError *error = NULL;
    GBytes *response = soup_session_send_and_read(session, msg, NULL, &error);
    
    if (!response) {
        stand_zeigen(data, SERVER_WEG, error ? error->message : "Unbekannter Fehler");
        if (error) g_error_free(error);
        json_node_free(root);
        g_object_unref(generator);
        g_object_unref(builder);
        g_object_unref(msg);
        g_object_unref(session);
        return;
    }
    
    guint status = soup_message_get_status(msg);
    
    if (status != 200) {
        gsize size;
        const gchar *body = g_bytes_get_data(response, &size);
        
        /* Versuche Fehlermeldung zu parsen */
        JsonParser *parser = json_parser_new();
        gchar *error_msg = "Login fehlgeschlagen";
        
        if (json_parser_load_from_data(parser, body, size, NULL)) {
            JsonNode *root_node = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root_node);
            
            if (json_object_has_member(obj, "error")) {
                error_msg = g_strdup(json_object_get_string_member(obj, "error"));
            }
        }
        
        gtk_label_set_text(GTK_LABEL(data->error_label), error_msg);
        
        g_object_unref(parser);
        g_bytes_unref(response);
        json_node_free(root);
        g_object_unref(generator);
        g_object_unref(builder);
        g_object_unref(msg);
        g_object_unref(session);
        return;
    }
    
    /* Erfolg! Response parsen */
    gsize size;
    const gchar *response_data = g_bytes_get_data(response, &size);
    
    JsonParser *parser = json_parser_new();
    
    if (json_parser_load_from_data(parser, response_data, size, NULL)) {
        JsonNode *root_node = json_parser_get_root(parser);
        JsonObject *obj = json_node_get_object(root_node);
        
        if (json_object_has_member(obj, "data")) {
            JsonObject *data_obj = json_object_get_object_member(obj, "data");
            
            const gchar *session_token = json_object_has_member(data_obj, "session_token") ?
                json_object_get_string_member(data_obj, "session_token") : NULL;
            const gchar *seafile_token = json_object_has_member(data_obj, "seafile_token") ?
                json_object_get_string_member(data_obj, "seafile_token") : NULL;
			const gchar *seafile_url = json_object_has_member(data_obj, "seafile_url") ?
                json_object_get_string_member(data_obj, "seafile_url") : NULL;
            
            /* LoginResult erstellen */
            data->result = g_new0(LoginResult, 1);
            data->result->success = TRUE;
            data->result->username = g_strdup(username);
            data->result->seafile_token = g_strdup(seafile_token);
            data->result->session_token = g_strdup(session_token);
            data->result->seafile_url = g_strdup(seafile_url);
            
            /* Username für nächstes Mal speichern */
            save_last_username(username);
            
            LOG_INFO("Login successful for user '%s'\n", username);
        }
    }
    
    g_object_unref(parser);
    g_bytes_unref(response);
    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);
    g_object_unref(msg);
    g_object_unref(session);
    
    /* Dialog schließen */
    if (data->loop) {
        g_main_loop_quit(data->loop);
    }
}

static void on_cancel_clicked(GtkButton *button, LoginDialogData *data) {
    /* ohne Verbindung → Ergebnis bleibt NULL */
    if (data->loop) {
        g_main_loop_quit(data->loop);
    }
}

/* X wirkt wie "Ohne Verbindung arbeiten": zerstört wird nach der Schleife */
static gboolean on_dialog_schliessen(GtkWindow *fenster, LoginDialogData *data) {
    g_main_loop_quit(data->loop);

    return TRUE;
}

/* mit dem Hauptfenster untergegangen: nicht weiter warten */
static void on_dialog_weg(GtkWidget *fenster, LoginDialogData *data) {
    data->weg = TRUE;
    g_main_loop_quit(data->loop);
}

LoginResult* sond_login_dialog_show(GtkWindow *parent,
                                     const gchar *server_url,
                                     const gchar *error_message) {
    LoginDialogData data = {0};
    data.server_url = server_url;
    data.result = NULL;
    data.meldung = error_message;
    data.abbruch = g_cancellable_new();
    data.pruefung = soup_session_new();
    soup_session_set_timeout(data.pruefung, PRUEFEN_SEKUNDEN);
    
    /* Dialog erstellen */
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "SOND - Login");
    gtk_window_set_default_size(GTK_WINDOW(dialog), 400, 250);
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(dialog), parent);
        gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    }
    
    /* Content Box */
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 15);
    gtk_widget_set_margin_start(vbox, 30);
    gtk_widget_set_margin_end(vbox, 30);
    gtk_widget_set_margin_top(vbox, 30);
    gtk_widget_set_margin_bottom(vbox, 30);
    gtk_window_set_child(GTK_WINDOW(dialog), vbox);
    
    /* Titel */
    GtkWidget *title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(title), "<span size='large' weight='bold'>Anmelden</span>");
    gtk_box_append(GTK_BOX(vbox), title);
    
    /* Stand der Verbindung bzw. Fehlermeldung */
    data.error_label = gtk_label_new("");
    gtk_label_set_max_width_chars(GTK_LABEL(data.error_label), 40);
    gtk_label_set_wrap(GTK_LABEL(data.error_label), TRUE);
    gtk_widget_add_css_class(data.error_label, "error");
    gtk_box_append(GTK_BOX(vbox), data.error_label);
    
    /* Grid für Felder */
    GtkWidget *grid = gtk_grid_new();
    data.grid = grid;
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_box_append(GTK_BOX(vbox), grid);
    
    /* Username */
    GtkWidget *username_label = gtk_label_new("Benutzername:");
    gtk_widget_set_halign(username_label, GTK_ALIGN_END);
    gtk_grid_attach(GTK_GRID(grid), username_label, 0, 0, 1, 1);
    
    data.username_entry = gtk_entry_new();
    gtk_widget_set_hexpand(data.username_entry, TRUE);
    
    /* Letzten Username laden und vorschlagen */
    gchar *last_username = load_last_username();
    if (last_username) {
        gtk_editable_set_text(GTK_EDITABLE(data.username_entry), last_username);
        g_free(last_username);
    }
    
    gtk_grid_attach(GTK_GRID(grid), data.username_entry, 1, 0, 1, 1);
    
    /* Password */
    GtkWidget *password_label = gtk_label_new("Passwort:");
    gtk_widget_set_halign(password_label, GTK_ALIGN_END);
    gtk_grid_attach(GTK_GRID(grid), password_label, 0, 1, 1, 1);
    
    data.password_entry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(data.password_entry), TRUE);
    gtk_widget_set_hexpand(data.password_entry, TRUE);
    gtk_grid_attach(GTK_GRID(grid), data.password_entry, 1, 1, 1, 1);
    
    /* Button Box */
    GtkWidget *button_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_halign(button_box, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(vbox), button_box);
    
    GtkWidget *cancel_button = gtk_button_new_with_label("Ohne Verbindung arbeiten");
    g_signal_connect(cancel_button, "clicked", G_CALLBACK(on_cancel_clicked), &data);
    gtk_box_append(GTK_BOX(button_box), cancel_button);
    
    data.erneut = gtk_button_new_with_label("Erneut versuchen");
    gtk_widget_add_css_class(data.erneut, "suggested-action");
    g_signal_connect(data.erneut, "clicked", G_CALLBACK(on_erneut_clicked), &data);
    gtk_box_append(GTK_BOX(button_box), data.erneut);

    GtkWidget *login_button = gtk_button_new_with_label("Anmelden");
    data.anmelden = login_button;
    gtk_widget_add_css_class(login_button, "suggested-action");
    g_signal_connect(login_button, "clicked", G_CALLBACK(on_login_clicked), &data);
    gtk_box_append(GTK_BOX(button_box), login_button);
    
    /* Enter-Taste im Password-Feld löst Login aus */
    g_signal_connect_swapped(data.password_entry, "activate",
                             G_CALLBACK(gtk_widget_activate), login_button);
    
    data.loop = g_main_loop_new(NULL, FALSE);
    g_signal_connect(dialog, "close-request", G_CALLBACK(on_dialog_schliessen), &data);
    g_signal_connect(dialog, "destroy", G_CALLBACK(on_dialog_weg), &data);

    /* Dialog zeigen */
    gtk_window_present(GTK_WINDOW(dialog));

    server_pruefen(&data);

    /* Modal Event Loop */
    g_main_loop_run(data.loop);
    g_main_loop_unref(data.loop);
    g_cancellable_cancel(data.abbruch);
    g_object_unref(data.abbruch);
    g_object_unref(data.pruefung);
    
    if (!data.weg) {
        g_signal_handlers_disconnect_by_data(dialog, &data);
        /* Fokus explizit wegnehmen, BEVOR der Dialog zerstört wird: Nach
         * Enter im Passwort-Feld (oder Klick auf "Anmelden") hält i.d.R.
         * noch das password_entry (bzw. der Button) den Fokus. Wird das
         * Fenster mit einem fokussierten Widget zerstört, synthetisiert
         * GTK4 dafür kein korrektes focus-out-Event ("GtkText - did not
         * receive a focus-out event"-Warnung). */
        gtk_window_set_focus(GTK_WINDOW(dialog), NULL);
    
        /* Dialog schließen */
        gtk_window_destroy(GTK_WINDOW(dialog));
    }
    
    /* Verarbeite Events damit Dialog wirklich verschwindet */
    while (g_main_context_pending(NULL)) {
        g_main_context_iteration(NULL, FALSE);
    }
    
    return data.result;
}
