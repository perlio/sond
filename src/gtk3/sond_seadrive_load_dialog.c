/*
 sond (sond_seadrive_load_dialog.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_seadrive_load_dialog.h"

#ifdef _WIN32

#include <windows.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "../seadrive/sond_seadrive_core.h"
#include "../sond_log_and_error.h"
#include "sond_dialoge.h"

void sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed)
{
    gchar *text = sond_seadrive_pin_failures_text(failed);

    if (!text)
        return;

    display_message(parent, "SeaDrive\n\n", text, NULL);
    g_free(text);
}

/* ------------------------------------------------------------------ */
/*  Laden nicht geladener Dateien vor einer Aktion                     */
/* ------------------------------------------------------------------ */

/* sond_seadrive_load_sync() lädt die nicht geladenen Dateien (Öffnen, Kopieren, Auszug, Export,
 * Indizieren ...) und zeigt EIN modales Fenster mit Fortschritt (Dateien und Volumen in der
 * Titelzeile) und "Abbrechen". Es schließt sich selbst, sobald alle Downloads beendet sind.
 * Das Fenster zu schließen (X, Esc) wirkt wie "Abbrechen". Den Zustand führt der Kern
 * (SondSeadriveLoadJob, sond_seadrive_core.c); hier steht nur das Fenster. */

#define LOAD_TICK_MS 300

typedef struct {
    SondSeadriveLoadJob *job; /* NULL, sobald load_sync beendet ist */
    GMainLoop *loop;
    GtkWidget *dialog;        /* NULL, wenn das Fenster zerstört ist */
    GtkWidget *button;
    GtkWidget *agg_label;
    GtkWidget *agg_bar;
    GPtrArray *labels; /* je Eintrag (nur ohne Sammelanzeige) */
    GPtrArray *bars;
    guint      timer;
    gint       refs;   /* load_sync und der Timer halten je eine Referenz */
} LoadDlg;

//Der Timer darf auch nach dem Ende von sond_seadrive_load_sync nicht ins Leere greifen
static void load_dlg_unref(gpointer data)
{
    LoadDlg *dlg = (LoadDlg *) data;

    if (!g_atomic_int_dec_and_test(&dlg->refs))
        return;

    g_main_loop_unref(dlg->loop);
    if (dlg->labels)
        g_ptr_array_free(dlg->labels, TRUE);
    if (dlg->bars)
        g_ptr_array_free(dlg->bars, TRUE);
    g_free(dlg);
}

static void load_dlg_update(LoadDlg *dlg)
{
    guint n = sond_seadrive_load_job_n_entries(dlg->job);
    guint done = sond_seadrive_load_job_n_done(dlg->job);
    guint64 loaded = sond_seadrive_load_job_loaded_bytes(dlg->job);
    guint64 total = sond_seadrive_load_job_total_bytes(dlg->job);
    gchar *loaded_str = g_format_size(loaded);
    gchar *total_str = g_format_size(total);
    gchar *title = NULL;

    if (n == 1)
        title = g_strdup_printf("Download läuft – %s von %s", loaded_str,
                total_str);
    else
        title = g_strdup_printf("Download läuft – %s von %s (%u von %u Dateien)",
                loaded_str, total_str, done, n);
    gtk_window_set_title(GTK_WINDOW(dlg->dialog), title);
    g_free(title);
    g_free(loaded_str);
    g_free(total_str);

    if (dlg->agg_bar) {
        gchar *text = g_strdup_printf("%u von %u Dateien", done, n);
        gdouble fraction = total ? (gdouble) loaded / (gdouble) total :
                (n ? (gdouble) done / n : 1.0);

        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(dlg->agg_bar), fraction);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(dlg->agg_bar), text);
        g_free(text);

        return;
    }

    for (guint i = 0; i < n; i++) {
        SondSeadriveLoadEntry const *entry = sond_seadrive_load_job_entry(dlg->job, i);
        GtkProgressBar *bar = g_ptr_array_index(dlg->bars, i);

        if (entry->done) {
            gtk_progress_bar_set_fraction(bar, entry->ok ? 1.0 : 0.0);
            gtk_progress_bar_set_text(bar, entry->ok ? "fertig" : "nicht geladen");
        } else {
            gchar *on_disk = g_format_size(entry->on_disk);
            gchar *size = g_format_size(entry->file_size);
            gchar *text = g_strdup_printf("%s von %s", on_disk, size);

            gtk_progress_bar_set_fraction(bar, entry->file_size ?
                    MIN((gdouble) entry->on_disk / (gdouble) entry->file_size, 1.0) : 0.0);
            gtk_progress_bar_set_text(bar, text);
            g_free(on_disk);
            g_free(size);
            g_free(text);
        }
    }
}

static gboolean load_dlg_tick(gpointer data)
{
    LoadDlg *dlg = (LoadDlg *) data;

    if (!dlg->job) //load_sync ist schon beendet
        return G_SOURCE_REMOVE;

    sond_seadrive_load_job_poll(dlg->job);

    //Wurde das Fenster von außen zerstört, abbrechen statt darauf zuzugreifen
    if (!dlg->dialog)
        sond_seadrive_load_job_cancel(dlg->job);
    else
        load_dlg_update(dlg);

    if (sond_seadrive_load_job_all_done(dlg->job)) {
        dlg->timer = 0;
        g_main_loop_quit(dlg->loop);

        return G_SOURCE_REMOVE;
    }

    return G_SOURCE_CONTINUE;
}

//Abbrechen-Knopf, X und Esc
static void load_dlg_response(GtkDialog *dialog, gint response, gpointer data)
{
    LoadDlg *dlg = (LoadDlg *) data;

    (void) dialog;
    (void) response;

    if (sond_seadrive_load_job_cancelled(dlg->job))
        return;

    sond_seadrive_load_job_cancel(dlg->job);
    for (guint i = 0; dlg->labels && i < dlg->labels->len; i++)
        gtk_label_set_text(GTK_LABEL(g_ptr_array_index(dlg->labels, i)),
                "Wird abgebrochen...");
    if (dlg->agg_label)
        gtk_label_set_text(GTK_LABEL(dlg->agg_label), "Wird abgebrochen...");
    gtk_widget_set_sensitive(dlg->button, FALSE);
}

static GtkWidget *load_dlg_new_bar(void)
{
    GtkWidget *bar = gtk_progress_bar_new();

    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(bar), TRUE);

    return bar;
}

//gescheiterte Downloads gesammelt melden
static void load_dlg_report_failed(GtkWindow *parent, GPtrArray *failed)
{
    GString *text = g_string_new(NULL);

    if (failed->len == 1)
        g_string_append_printf(text, "%s - Download gescheitert",
                (const gchar *) g_ptr_array_index(failed, 0));
    else {
        g_string_append_printf(text,
                "%u Dateien - Download gescheitert:\n", failed->len);
        for (guint i = 0; i < MIN(failed->len, 5); i++)
            g_string_append_printf(text, "\n%s",
                    (const gchar *) g_ptr_array_index(failed, i));
        if (failed->len > 5)
            g_string_append_printf(text, "\n... und %u weitere",
                    failed->len - 5);
    }
    display_message(GTK_WIDGET(parent), text->str, NULL);
    g_string_free(text, TRUE);
}

/*
 * sond_seadrive_load_sync:
 * Lädt die nicht geladenen Dateien aus full_paths und wartet (verschachtelte Hauptschleife,
 * das modale Fenster bleibt bedienbar), bis alle geladen sind. TRUE: alle lokal, der Aufrufer
 * macht weiter. FALSE: der Nutzer hat abgebrochen oder Downloads sind gescheitert (schon
 * gemeldet), der Aufrufer bricht ab. Für Abläufe mit Zwischenschritten (Dialoge,
 * Dateiauswahl), die sich nicht einfach erneut starten lassen.
 */
gboolean sond_seadrive_load_sync(GtkWindow *parent, GPtrArray *full_paths)
{
    SondSeadriveLoadJob *job = sond_seadrive_load_job_new(full_paths);
    LoadDlg *dlg = NULL;
    GtkWidget *scrolled_window;
    GtkWidget *vbox;
    GPtrArray *failed;
    gboolean ok;
    guint n;

    if (!job)
        return TRUE; /* nichts zu laden */

    dlg = g_new0(LoadDlg, 1);
    dlg->refs = 1;
    dlg->job = job;
    dlg->loop = g_main_loop_new(NULL, FALSE);
    n = sond_seadrive_load_job_n_entries(job);

    dlg->dialog = gtk_dialog_new_with_buttons("Download läuft", parent,
            GTK_DIALOG_MODAL, NULL, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dlg->dialog), 460, -1);

    /* Bei vielen Dateien sollen trotzdem alle Fortschrittszeilen einsehbar
     * bleiben, ohne dass der Dialog über den Bildschirm hinaus wächst: Liste
     * in einem GtkScrolledWindow mit fester Maximalhöhe. */
    scrolled_window = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_window),
            GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(
            GTK_SCROLLED_WINDOW(scrolled_window), 60);
    gtk_scrolled_window_set_max_content_height(
            GTK_SCROLLED_WINDOW(scrolled_window), 320);
    gtk_scrolled_window_set_propagate_natural_height(
            GTK_SCROLLED_WINDOW(scrolled_window), TRUE);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 12);

    if (sond_seadrive_load_job_is_aggregate(job)) {
        gchar *text = g_strdup_printf("%u Dateien werden geladen", n);

        dlg->agg_label = gtk_label_new(text);
        g_free(text);
        gtk_widget_set_halign(dlg->agg_label, GTK_ALIGN_START);
        gtk_box_pack_start(GTK_BOX(vbox), dlg->agg_label, FALSE, FALSE, 0);
        dlg->agg_bar = load_dlg_new_bar();
        gtk_box_pack_start(GTK_BOX(vbox), dlg->agg_bar, FALSE, FALSE, 0);
    } else {
        dlg->labels = g_ptr_array_new();
        dlg->bars = g_ptr_array_new();

        for (guint i = 0; i < n; i++) {
            gchar *basename = g_path_get_basename(
                    sond_seadrive_load_job_entry(job, i)->full_path);
            GtkWidget *label = gtk_label_new(basename);
            GtkWidget *bar = load_dlg_new_bar();

            //lange Namen (E-Mail, ZIP) in der Mitte kürzen: ein umbrechendes Etikett
            //wird höher als gemeldet und schiebt den Balken aus dem Fenster
            gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_MIDDLE);
            gtk_label_set_max_width_chars(GTK_LABEL(label), 50);
            gtk_widget_set_tooltip_text(label, basename);
            gtk_widget_set_halign(label, GTK_ALIGN_START);
            g_free(basename);
            gtk_box_pack_start(GTK_BOX(vbox), label, FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);
            g_ptr_array_add(dlg->labels, label);
            g_ptr_array_add(dlg->bars, bar);
        }
    }

    gtk_container_add(GTK_CONTAINER(scrolled_window), vbox);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(
            GTK_DIALOG(dlg->dialog))), scrolled_window);

    dlg->button = gtk_dialog_add_button(GTK_DIALOG(dlg->dialog), "Abbrechen",
            GTK_RESPONSE_CANCEL);
    g_signal_connect(dlg->dialog, "response", G_CALLBACK(load_dlg_response), dlg);
    g_signal_connect(dlg->dialog, "destroy", G_CALLBACK(gtk_widget_destroyed),
            &dlg->dialog);

    gtk_widget_show_all(dlg->dialog);
    load_dlg_update(dlg); /* initiale Anzeige */

    if (!sond_seadrive_load_job_all_done(job)) {
        g_atomic_int_inc(&dlg->refs); //gibt load_dlg_unref() beim Entfernen des Timers frei
        dlg->timer = g_timeout_add_full(G_PRIORITY_DEFAULT, LOAD_TICK_MS,
                load_dlg_tick, dlg, load_dlg_unref);
        g_main_loop_run(dlg->loop);
    }

    if (dlg->timer)
        g_source_remove(dlg->timer);
    if (dlg->dialog) {
        g_signal_handlers_disconnect_by_data(dlg->dialog, dlg);
        gtk_widget_destroy(dlg->dialog);
    }

    failed = sond_seadrive_load_job_take_failed(job);
    if (!sond_seadrive_load_job_cancelled(job) && failed->len > 0)
        load_dlg_report_failed(parent, failed);
    ok = !sond_seadrive_load_job_cancelled(job) && failed->len == 0;

    g_ptr_array_unref(failed);
    dlg->job = NULL;
    sond_seadrive_load_job_free(job);
    load_dlg_unref(dlg);

    return ok;
}

gboolean sond_seadrive_load_file_sync(GtkWindow *parent, const gchar *full_path)
{
    GPtrArray *arr;
    gboolean ok;

    if (!full_path)
        return TRUE;

    arr = g_ptr_array_new();
    g_ptr_array_add(arr, (gpointer) full_path);
    ok = sond_seadrive_load_sync(parent, arr);
    g_ptr_array_free(arr, TRUE);

    return ok;
}

#endif /* _WIN32 */
