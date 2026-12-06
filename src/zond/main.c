/*
 zond (main.c) - Akten, Beweisstücke, Unterlagen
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

#include <gtk/gtk.h>

#ifdef _WIN32
#include <stdio.h> /* _setmaxstdio() */
#endif

#include "../gtk3/sond_dialoge.h"
#include "../sond_log_and_error.h"
#include "zond_init.h"
#include "20allgemein/project.h"
#include "20allgemein/password_dialog.h"
#include "../sond_password.h"

//Wert der Kommandozeilenoption --akte-projekt (vom Client; s. Projekt.app.akte_projekt)
static gchar *akte_projekt_opt = NULL;

//Titel und Untertitel der Titelzeile (--akte-titel, --akte-untertitel; vom Client)
static gchar *akte_titel_opt = NULL;
static gchar *akte_untertitel_opt = NULL;

static GOptionEntry optionen[] = {
	{ "akte-projekt", 0, 0, G_OPTION_ARG_FILENAME, &akte_projekt_opt,
			"Projektdatei einer Akte; zond öffnet nur dieses Projekt (vom Client gestartet)",
			"DATEI" },
	{ "akte-titel", 0, 0, G_OPTION_ARG_STRING, &akte_titel_opt,
			"Titel der Titelzeile (RegNr und Bezeichnung der Akte)", "TEXT" },
	{ "akte-untertitel", 0, 0, G_OPTION_ARG_STRING, &akte_untertitel_opt,
			"Untertitel der Titelzeile (Gegenstand der Akte)", "TEXT" },
	{ NULL, 0, 0, 0, NULL, NULL, NULL }
};

/**
 * Callback: Application startup
 *
 * Wird einmal beim Start der Anwendung aufgerufen.
 * Hier werden einmalige Initialisierungen vorgenommen.
 */
static void cb_startup(GApplication *app, gpointer user_data) {
    Projekt *zond = (Projekt*) user_data;

	zond->app.start_time = g_get_real_time() / G_USEC_PER_SEC;

	//Akten-Modus (Option --akte-projekt): Pfad mit '/' wie bei Dateien, die zond sonst bekommt
	if (akte_projekt_opt) {
		zond->app.akte_projekt = g_strdup(akte_projekt_opt);
		g_strdelimit(zond->app.akte_projekt, "\\", '/');
	}
	zond->app.akte_titel = g_strdup(akte_titel_opt);
	zond->app.akte_untertitel = g_strdup(akte_untertitel_opt);

	zond_init(GTK_APPLICATION(app), zond);

	//Passwortdialog für geschützte ZIP-Einträge und PDFs (Hauptthread)
	sond_password_set_prompt_func(zond_password_dialog, zond);

	LOG_INFO("zond gestartet");

	return;
}

/**
 * Callback: Application activate
 *
 * Wird aufgerufen wenn die Anwendung aktiviert wird.
 * Beim ersten Start oder wenn die Anwendung erneut gestartet wird
 * während sie bereits läuft.
 */
static void cb_activate(GApplication *app, gpointer user_data) {
    Projekt *zond = (Projekt*) user_data;

	//Akten-Modus: das eine Projekt öffnen; gelingt das nicht, ist zond zu nichts nütze
	if (zond->app.akte_projekt && !zond_project_is_open(zond)) {
		GError *error = NULL;

		if (project_open(zond, zond->app.akte_projekt, FALSE, &error) == -1) {
			display_message(zond->win.app_window, "Fehler - Projekt kann nicht geöffnet werden\n\n",
					error ? error->message : "unbekannt", NULL);
			g_clear_error(&error);
			g_application_quit(app);

			return;
		}
	}

	gtk_window_present(GTK_WINDOW(zond->win.app_window));

	return;
}

/**
 * Callback: Application open
 *
 * Wird aufgerufen wenn Dateien beim Start übergeben werden.
 * Z.B. beim Doppelklick auf eine .zond Datei.
 */
static void cb_open(GApplication *app, GFile **files, gint n_files,
                    const gchar *hint, gpointer user_data) {
	gint rc = 0;
	GError *error = NULL;
	gchar *uri = NULL;
	gchar *uri_unesc = NULL;

    Projekt *zond = (Projekt*) user_data;

	//Akten-Modus: kein anderes Projekt
	if (zond->app.akte_projekt) {
		gtk_window_present(GTK_WINDOW(zond->win.app_window));

		return;
	}

	uri = g_file_get_uri(files[0]);
	uri_unesc = g_uri_unescape_string(uri, NULL);
	g_free(uri);

	rc = project_open(zond, uri_unesc + 8, FALSE, &error);
	g_free(uri_unesc);

	gtk_window_present(GTK_WINDOW(zond->win.app_window));

	if (rc == -1) {
		display_message(zond->win.app_window, "Fehler - Projekt kann nicht geöffnet werden\n\n",
				error->message, NULL);
		g_error_free(error);
	}

	return;
}

static void cb_shutdown(GApplication *app, gpointer user_data) {
    Projekt *zond = (Projekt*) user_data;

    LOG_INFO("Application wird beendet - Cleanup läuft...");
    zond_cleanup(zond);
}

/**
 * Haupteinstiegspunkt der Anwendung
 */
int main(int argc, char **argv) {
	GtkApplication *app = NULL;
	Projekt zond = { 0 };
	gint status = 0;

#ifdef _WIN32
	/* Nutzer-Fund 2026-10: "_fdopen: Too many open files" aus sond_fopen()
	 * beim Öffnen eines Auszugs mit sehr vielen Dateien - die Windows-CRT
	 * begrenzt die Anzahl gleichzeitig offener "lowio"-Deskriptoren
	 * (_open_osfhandle()/_fdopen() - NICHT das viel höhere Win32-HANDLE-
	 * Limit) standardmäßig auf 512. _setmaxstdio() hebt das auf das
	 * CRT-Maximum von 8192 an - muss einmalig und so früh wie möglich im
	 * Programm passieren, bevor irgendwo Dateien geöffnet werden. */
	_setmaxstdio(8192);
#endif

	/* Akten-Modus: eine eigene Instanz, auch wenn ein normales zond läuft. Sonst übergäbe ein zweiter
	 * Start seine Datei an die laufende Instanz und beendete sich, und der Client könnte den Prozess
	 * nicht mehr dem Projekt zuordnen. */
	{
		GApplicationFlags flags = G_APPLICATION_HANDLES_OPEN;

		for (gint i = 1; i < argc; i++)
			if (g_str_has_prefix(argv[i], "--akte-projekt"))
				flags |= G_APPLICATION_NON_UNIQUE;

		//ApplicationApp erzeugen
		app = gtk_application_new("de.perlio.zond", flags);
	}
	g_application_add_main_option_entries(G_APPLICATION(app), optionen);

    // Callbacks registrieren
    g_signal_connect(app, "startup", G_CALLBACK(cb_startup), &zond);
    g_signal_connect(app, "activate", G_CALLBACK(cb_activate), &zond);
    g_signal_connect(app, "open", G_CALLBACK(cb_open), &zond);
    g_signal_connect(app, "shutdown", G_CALLBACK(cb_shutdown), &zond);

	logging_init("zond");
	install_crash_handler();

	status = g_application_run(G_APPLICATION(app), argc, argv);

	g_object_unref(app);
	g_free(akte_projekt_opt);
	g_free(akte_titel_opt);
	g_free(akte_untertitel_opt);
	g_free(zond.app.akte_projekt);
	g_free(zond.app.akte_titel);
	g_free(zond.app.akte_untertitel);

	LOG_INFO("zond beendet");
	logging_cleanup();

	return status;
}
