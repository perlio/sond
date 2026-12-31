/*
 sond (main.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_client.h"
#include "sond_client_window.h"
#include "sond_login_dialog.h"
#include "sond_fenster_fokus.h"
#include "sond_client_kennung.h"
#include "../sond_log_and_error.h"

#include <gtk/gtk.h>

/* Ob in diesem Prozess schon einmal eine Anmeldung gelungen ist: nur dann kann
 * eine Sitzung "abgelaufen" sein, beim ersten Login nach dem Start entfällt
 * der Hinweis. */
static gboolean had_login = FALSE;

static gboolean on_login_needed(SondClient *client, gpointer user_data) {
    const gchar *message = had_login ? (const gchar *)user_data : NULL;

    GApplication *app = g_application_get_default();
    GtkWindow *ueber = app ? gtk_application_get_active_window(GTK_APPLICATION(app)) : NULL;

    /* beim Start hat noch kein Fenster den Fokus */
    if (!ueber && app && gtk_application_get_windows(GTK_APPLICATION(app)))
        ueber = gtk_application_get_windows(GTK_APPLICATION(app))->data;

    LoginResult *login_result = sond_login_dialog_show(ueber,
                                                        sond_client_get_server_url(client),
                                                        message);

    if (!login_result || !login_result->success) {
        LOG_INFO("Ohne Verbindung\n");
        login_result_free(login_result);
        return FALSE;
    }

    sond_client_set_auth(client, login_result->username, login_result->session_token,
    		login_result->seafile_token, login_result->seafile_url);
    had_login = TRUE;

    login_result_free(login_result);
    return TRUE;
}

static void on_auth_failed(SondClient *client, gpointer user_data) {
    LOG_ERROR("Auth failed - session expired\n");
}

static void beim_start(gpointer user_data) {
    sond_client_verbinden(SOND_CLIENT(user_data));
}

static void on_activate(GtkApplication *app, gpointer user_data) {
    SondClient *client = SOND_CLIENT(user_data);
    GList *fenster = gtk_application_get_windows(app);
    SondClientWindow *window = NULL;

    sond_fenster_fokus_init();

    /* Ein zweiter Start des Programms aktiviert diese Instanz erneut: das vorhandene Fenster
     * nach vorn holen, kein zweites bauen (auch nicht, während ein Dialog offen ist). */
    if (fenster) {
        gtk_window_present(GTK_WINDOW(fenster->data));

        return;
    }

    window = sond_client_window_new(app, client);
    gtk_window_present(GTK_WINDOW(window));
    g_idle_add_once(beim_start, client);
}

int main(int argc, char *argv[]) {
    gchar *config_file = "SondClient.conf";
    
    logging_init("sond_client");
    install_crash_handler();
    
    gtk_init();
    
    if (argc > 1) {
        config_file = argv[1];
    }
    
    LOG_INFO("Starting SOND Client...\n");
    LOG_INFO("Config: %s\n", config_file);
    
    GError *error = NULL;
    SondClient *client = sond_client_new(config_file, &error);
    
    if (!client) {
        LOG_ERROR("Failed to create client: %s\n", error->message);
        g_error_free(error);
        return 1;
    }
    
    g_autofree gchar *verzeichnis = g_build_filename(g_get_user_config_dir(), "sond", NULL);
    g_autofree gchar *kennung = sond_client_kennung(verzeichnis);

    sond_client_set_kennung(client, kennung);

    sond_client_set_login_callback(client, on_login_needed, 
                                    "Session abgelaufen. Bitte erneut anmelden.");
    
    sond_client_set_auth_failed_callback(client, on_auth_failed, NULL);
    
    GtkApplication *app = gtk_application_new("de.rubarth-krieger.sond",
                                               G_APPLICATION_DEFAULT_FLAGS);
    
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), client);
    
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    
    g_object_unref(app);
    g_object_unref(client);
    
    return status;
}
