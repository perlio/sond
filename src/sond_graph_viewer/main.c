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

/* Graph-Viewer: zeigt Knoten und Kanten der Graph-DB, nur lesend.
 * Aufruf: sond_graph_viewer [--conf Datei]
 * Die Datei hat dieselbe Gruppe [mariadb] wie SondServer.conf (host, port,
 * database, username); password_file ist optional, sonst fragt der Viewer.
 * ssl_verify=false schaltet die Zertifikatsprüfung ab (lokaler Server ohne TLS). */

#include "viewer_window.h"

#include "../sond_log_and_error.h"

#include <gtk/gtk.h>
#include <string.h>
#include <mariadb/mysql.h>

typedef struct {
    gchar *host;
    guint port;
    gchar *database;
    gchar *user;
    gchar *passfile;
    gboolean ssl_verify;
    gchar *password;
    gchar *conf;
    GtkApplication *app;
    GtkWidget *pw_window;
    GtkWidget *pw_entry;
    GtkWidget *pw_info;
} Config;

static void config_free(Config *c) {
    g_free(c->host);
    g_free(c->database);
    g_free(c->user);
    g_free(c->passfile);
    if (c->password != NULL) {
        memset(c->password, 0, strlen(c->password));
        g_free(c->password);
    }
    g_free(c->conf);
    g_free(c);
}

static gboolean config_load(Config *c, GError **error) {
    GKeyFile *kf = g_key_file_new();

    if (!g_key_file_load_from_file(kf, c->conf, G_KEY_FILE_NONE, error)) {
        g_key_file_free(kf);
        return FALSE;
    }

    c->host = g_key_file_get_string(kf, "mariadb", "host", NULL);
    if (c->host == NULL)
        c->host = g_strdup("localhost");
    c->port = (guint)g_key_file_get_integer(kf, "mariadb", "port", NULL);
    if (c->port == 0)
        c->port = 3306;
    c->database = g_key_file_get_string(kf, "mariadb", "database", error);
    c->user = (c->database != NULL) ? g_key_file_get_string(kf, "mariadb", "username", error) : NULL;
    c->passfile = g_key_file_get_string(kf, "mariadb", "password_file", NULL);
    /* Ohne Angabe wird das Serverzertifikat geprüft (so verlangt es libmariadb ab 3.4);
     * "ssl_verify=false" nur für einen lokalen Test-Server ohne TLS. */
    c->ssl_verify = !g_key_file_has_key(kf, "mariadb", "ssl_verify", NULL) ||
            g_key_file_get_boolean(kf, "mariadb", "ssl_verify", NULL);
    g_key_file_free(kf);

    return c->database != NULL && c->user != NULL;
}

static gchar* read_password_file(const gchar *path, GError **error) {
    gchar *content = NULL;

    if (!g_file_get_contents(path, &content, NULL, error))
        return NULL;

    return g_strstrip(content);
}

/* Verbindung öffnen und die Sitzung auf "nur lesend" stellen */
static MYSQL* connect_db(Config *c, GError **error) {
    MYSQL *conn = mysql_init(NULL);

    mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    if (!c->ssl_verify) {
        my_bool verify = 0;

        mysql_options(conn, MYSQL_OPT_SSL_VERIFY_SERVER_CERT, &verify);
    }
    if (mysql_real_connect(conn, c->host, c->user, c->password, c->database, c->port, NULL, 0) == NULL) {
        g_set_error(error, g_quark_from_static_string("graph-viewer"), 1,
                "Verbindung zu %s:%u fehlgeschlagen: %s", c->host, c->port, mysql_error(conn));
        mysql_close(conn);
        return NULL;
    }

    if (mysql_query(conn, "SET SESSION TRANSACTION READ ONLY")) {
        g_set_error(error, g_quark_from_static_string("graph-viewer"), 2,
                "Schreibschutz konnte nicht gesetzt werden: %s", mysql_error(conn));
        mysql_close(conn);
        return NULL;
    }

    return conn;
}

static void start_viewer(Config *c) {
    GError *error = NULL;
    MYSQL *conn = connect_db(c, &error);

    if (conn == NULL) {
        if (c->pw_info != NULL) {
            gtk_label_set_text(GTK_LABEL(c->pw_info), error->message);
            g_clear_error(&error);
            return;
        }
        g_printerr("%s\n", error->message);
        g_clear_error(&error);
        g_application_quit(G_APPLICATION(c->app));
        return;
    }

    if (c->pw_window != NULL) {
        GtkWidget *pw_window = c->pw_window;

        c->pw_window = NULL;
        c->pw_info = NULL;
        gtk_window_destroy(GTK_WINDOW(pw_window));
    }

    gchar *info = g_strdup_printf("%s@%s:%u/%s, nur lesend", c->user, c->host, c->port, c->database);
    GraphViewer *viewer = graph_viewer_new(c->app, conn, info);

    g_free(info);
    (void)viewer;
}

static void on_pw_ok(GtkWidget *widget, gpointer data) {
    Config *c = data;

    g_free(c->password);
    c->password = g_strdup(gtk_editable_get_text(GTK_EDITABLE(c->pw_entry)));
    start_viewer(c);
}

static void on_pw_close(GtkWidget *widget, gpointer data) {
    Config *c = data;

    if (c->pw_window != NULL) {
        c->pw_window = NULL;
        g_application_quit(G_APPLICATION(c->app));
    }
}

static void ask_password(Config *c) {
    c->pw_window = gtk_application_window_new(c->app);
    gtk_window_set_title(GTK_WINDOW(c->pw_window), "Graph-Viewer: Anmeldung");
    gtk_window_set_resizable(GTK_WINDOW(c->pw_window), FALSE);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gchar *text = g_strdup_printf("Passwort für %s@%s:%u/%s", c->user, c->host, c->port, c->database);
    GtkWidget *label = gtk_label_new(text);
    GtkWidget *ok = gtk_button_new_with_label("Verbinden");

    g_free(text);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);

    c->pw_entry = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(c->pw_entry), TRUE);
    c->pw_info = gtk_label_new("");
    gtk_label_set_wrap(GTK_LABEL(c->pw_info), TRUE);
    gtk_widget_set_size_request(c->pw_info, 360, -1);

    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), c->pw_entry);
    gtk_box_append(GTK_BOX(box), c->pw_info);
    gtk_box_append(GTK_BOX(box), ok);
    gtk_window_set_child(GTK_WINDOW(c->pw_window), box);

    g_signal_connect(ok, "clicked", G_CALLBACK(on_pw_ok), c);
    g_signal_connect(c->pw_entry, "activate", G_CALLBACK(on_pw_ok), c);
    g_signal_connect(c->pw_window, "destroy", G_CALLBACK(on_pw_close), c);
    gtk_window_present(GTK_WINDOW(c->pw_window));
    gtk_widget_grab_focus(c->pw_entry);
}

static void on_activate(GtkApplication *app, gpointer data) {
    Config *c = data;
    GError *error = NULL;

    if (c->pw_window != NULL || gtk_application_get_windows(app) != NULL)
        return;

    if (!config_load(c, &error)) {
        g_printerr("Konfiguration %s: %s\n", c->conf, error ? error->message : "unvollständig");
        g_clear_error(&error);
        return;
    }

    if (c->passfile != NULL) {
        c->password = read_password_file(c->passfile, &error);
        if (c->password == NULL) {
            g_printerr("Passwortdatei %s: %s\n", c->passfile, error ? error->message : "leer");
            g_clear_error(&error);
            return;
        }
        g_application_hold(G_APPLICATION(app));
        start_viewer(c);
        g_application_release(G_APPLICATION(app));
        return;
    }

    ask_password(c);
}

int main(int argc, char **argv) {
    Config *c = g_new0(Config, 1);
    gchar *prog_argv[2] = {argv[0], NULL};

    c->conf = g_strdup("sond_graph_viewer.conf");
    for (int i = 1; i + 1 < argc; i++) {
        if (g_strcmp0(argv[i], "--conf") == 0) {
            g_free(c->conf);
            c->conf = g_strdup(argv[i + 1]);
        }
    }

    c->app = gtk_application_new("de.sond.GraphViewer", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(c->app, "activate", G_CALLBACK(on_activate), c);

    int status = g_application_run(G_APPLICATION(c->app), 1, prog_argv);

    g_object_unref(c->app);
    config_free(c);

    return status;
}
