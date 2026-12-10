/*
 sond (sond_seadrive.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_seadrive_gtk3.h"

#ifdef _WIN32

#include <windows.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "sond_seadrive_core.h"
#include "sond_seadrive_win.h"
#include "../gtk3/sond_treeview.h"
#include "../gtk3/sond_treeviewfm_private.h"
#include "../sond_fileparts.h"
#include "../sond_file_helper.h"
#include "../sond_log_and_error.h"
#include "../sond_mime.h"
#include "../gtk3/sond_dialoge.h"

void sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed)
{
    gchar *text = sond_seadrive_pin_failures_text(failed);

    if (!text)
        return;

    display_message(parent, "SeaDrive\n\n", text, NULL);
    g_free(text);
}
/* ------------------------------------------------------------------ */
/*  Hydrierung im Hintergrund: der Kern liegt in sond_seadrive_core.c  */
/* ------------------------------------------------------------------ */

typedef struct {
    GWeakRef parent; /* Fenster für die Fehlermeldung, kann leer sein */
} HydrateNotify;

static void hydrate_notify_failed(const gchar *full_path, const gchar *message,
        gpointer user_data)
{
    HydrateNotify *notify = (HydrateNotify *) user_data;
    GtkWidget *parent = g_weak_ref_get(&notify->parent);

    (void) message;

    if (parent) {
        gchar *base = g_path_get_basename(full_path);
        gchar *text = g_strdup_printf("%s - Download gescheitert", base);

        display_message(parent, text, NULL);
        g_free(text);
        g_free(base);
        g_object_unref(parent);
    }
}

static void hydrate_notify_free(gpointer user_data)
{
    HydrateNotify *notify = (HydrateNotify *) user_data;

    g_weak_ref_clear(&notify->parent);
    g_free(notify);
}

void sond_seadrive_hydrate_async_notify(const gchar *full_path,
        GtkWindow *parent)
{
    HydrateNotify *notify = NULL;

    if (parent) {
        notify = g_new0(HydrateNotify, 1);
        g_weak_ref_init(&notify->parent, parent);
    }

    sond_seadrive_hydrate_start(full_path, FALSE,
            notify ? hydrate_notify_failed : NULL, notify,
            notify ? hydrate_notify_free : NULL);
}

void sond_seadrive_hydrate_async(const gchar *full_path)
{
    sond_seadrive_hydrate_async_notify(full_path, NULL);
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

/* ------------------------------------------------------------------ */
/*  Internal: build full UTF-8 path from stvfm_item                   */
/* ------------------------------------------------------------------ */

static gchar *stvfm_item_get_full_path(SondTVFMItem *stvfm_item)
{
    const gchar *root;
    const gchar *rel;
    SondFilePart *sfp;

    root = sond_treeviewfm_get_root(sond_tvfm_item_get_stvfm(stvfm_item));
    if (!root)
        return NULL;

    /* fs dirs: path_or_section holds relative path */
    rel = sond_tvfm_item_get_path_or_section(stvfm_item);
    if (rel && *rel)
        return g_strconcat(root, "/", rel, NULL);

    /* fs leaf files (auch eingebettete Teile - Mime-Parts, ZIP-Einträge,
     * PDF-Seiten): path_or_section ist NULL, sfp gibt zunächst nur den
     * eigenen (bei eingebetteten Teilen ggf. rein internen/synthetischen)
     * Pfad des jeweiligen Teils her.
     *
     * Pin-/Hydrierungsstatus gehören zur realen Datei als Ganzem, nicht zum
     * einzelnen Teil: für einen Teil mit Parent (Mime-Part/ZIP-Eintrag/
     * PDF-Seite) ergäbe der eigene sfp-Pfad einen nicht-existenten Pfad, und
     * sond_seadrive_set_pin_state() schlüge wirkungslos fehl. Deshalb wie
     * beim SeaDrive-Badge (render_file_icon()) zum obersten Vorfahren
     * hochlaufen und dessen Pfad verwenden. */
    sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);
    if (sfp) {
        const gchar *sfp_path;

        while (sond_file_part_get_parent(sfp))
            sfp = sond_file_part_get_parent(sfp);

        sfp_path = sond_file_part_get_path(sfp);
        if (sfp_path && *sfp_path)
            return g_strconcat(root, "/", sfp_path, NULL);
    }

    /* root directory itself */
    return g_strdup(root);
}

/* ------------------------------------------------------------------ */
/*  Auswahl einsammeln (die Regeln stehen in sond_seadrive_pin_apply)  */
/* ------------------------------------------------------------------ */

typedef struct {
    GPtrArray *items;   /* SondSeadrivePinItem*, s. sond_seadrive_core.h */
    guint      skipped; /* Abschnitte in Containern (nur bei Pin entfernen/Cache leeren) */
    guint      pin_state;
} PinForeachData;

static void collect_pin_item(SondTVFMItem *stvfm_item, PinForeachData *pd)
{
    SondFilePart *sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);
    gchar *full_path = NULL;

    /* Einträge mit Abschnitt (in PDF/ZIP/Mail) haben keinen Pfad: Pin entfernen und
     * Cache leeren wirken nicht auf sie, beim Pinnen werden sie ignoriert. */
    if (sfp != NULL && sond_tvfm_item_get_path_or_section(stvfm_item) != NULL) {
        if (pd->pin_state != STVFM_PIN_STATE_PINNED)
            pd->skipped++;
        return;
    }

    full_path = stvfm_item_get_full_path(stvfm_item);
    if (!full_path)
        return;

    sond_seadrive_pin_items_add(pd->items, full_path,
            sond_tvfm_item_get_item_type(stvfm_item) == SOND_TVFM_ITEM_TYPE_DIR,
            sfp != NULL && sond_file_part_get_parent(sfp) != NULL);
    g_free(full_path);
}

static gint seadrive_pin_foreach(SondTreeview *stv, GtkTreeIter *iter,
                                 gpointer data, GError **error)
{
    SondTVFMItem *item = NULL;
    (void)error;
    gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(stv)),
                       iter, 0, &item, -1);
    if (item) {
        collect_pin_item(item, (PinForeachData*) data);
        g_object_unref(item);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/*  Public: apply to root directory ("Gesamtes Projekt")               */
/* ------------------------------------------------------------------ */

/* Öffentlich, da nur vom Hauptmenü (win.sd-*-all, headerbar.c) aus
 * erreichbar - die Aktion betrifft immer die Projekt-Wurzel unabhängig von
 * Selektion/Rechtsklick-Ziel und gehört damit nicht in ein Kontextmenü,
 * s. sond_seadrive.h. */
void sond_treeviewfm_seadrive_pin_root(SondTreeviewFM *stvfm, guint pin_state)
{
    const gchar *root = sond_treeviewfm_get_root(stvfm);
    GPtrArray *items = NULL;
    GPtrArray *failed = NULL;

    if (!root)
        return;

    items = sond_seadrive_pin_items_new();
    failed = g_ptr_array_new_with_free_func(g_free);
    sond_seadrive_pin_items_add(items, root, TRUE, FALSE);
    sond_seadrive_pin_apply(items, pin_state, root, sond_file_part_release_handles,
            failed);
    sond_seadrive_pin_report_failures(gtk_widget_get_toplevel(GTK_WIDGET(stvfm)),
            failed);
    g_ptr_array_unref(failed);
    g_ptr_array_unref(items);
}

/* ------------------------------------------------------------------ */
/*  Public: apply to current selection ("Auswahl")                    */
/* ------------------------------------------------------------------ */

/* Wendet pin_state auf die aktuelle Selektion in stvfm an (rekursiv bei
 * ausgewählten Ordnern, s. seadrive_pin_foreach()/apply_pin_state_to_item()).
 * Öffentlich, da auch vom globalen Hauptmenü aus genutzt ("Projekt >
 * SeaDrive > .../Auswahl", win.sd-*-sel in headerbar.c), wenn BAUM_FS
 * der aktuelle Baum ist (s. zond_baum_aktuell(), app_window.c). */
void sond_treeviewfm_seadrive_pin_selection(SondTreeviewFM *stvfm,
        guint pin_state)
{
    GError *error = NULL;

    if (!gtk_tree_selection_count_selected_rows(
            gtk_tree_view_get_selection(GTK_TREE_VIEW(stvfm)))) {
        display_message(gtk_widget_get_toplevel(GTK_WIDGET(stvfm)),
                        "Keine Punkte ausgewaehlt", NULL);
        return;
    }

    PinForeachData pd = { sond_seadrive_pin_items_new(), 0, pin_state };
    GPtrArray *failed = g_ptr_array_new_with_free_func(g_free);

    gint rc = sond_treeview_selection_foreach(SOND_TREEVIEW(stvfm),
                  seadrive_pin_foreach, &pd, &error);
    if (rc == -1) {
        display_message(gtk_widget_get_toplevel(GTK_WIDGET(stvfm)),
                        "SeaDrive: Fehler\n\n",
                        error ? error->message : "", NULL);
        g_clear_error(&error);
    }

    pd.skipped += sond_seadrive_pin_apply(pd.items, pin_state,
            sond_treeviewfm_get_root(stvfm), sond_file_part_release_handles, failed);

    if (pd.skipped > 0)
        display_message(gtk_widget_get_toplevel(GTK_WIDGET(stvfm)),
                "Teile von Dateien wurden übersprungen.\n\n"
                "Pin entfernen und Cache leeren wirken nur auf ganze Dateien.",
                NULL);

    //gescheiterte Einträge gesammelt melden
    sond_seadrive_pin_report_failures(gtk_widget_get_toplevel(GTK_WIDGET(stvfm)),
            failed);
    g_ptr_array_unref(failed);
    g_ptr_array_unref(pd.items);

    /* Bei UNSPECIFIED/UNPINNED ändert sich das PINNED-Attribut sofort
     * (synchron), das Overlay-Icon muss also sofort neu gezeichnet werden.
     * Bei PINNED dagegen bleibt die Datei i.d.R. zunächst weiter "offline"
     * (RECALL_ON_DATA_ACCESS) - SeaDrive lädt sie erst im Hintergrund
     * herunter. Das Icon würde also ohnehin noch "nicht lokal" zeigen; der
     * spätere Wechsel auf "gepinnt" kommt automatisch über den Watcher-
     * Thread (FILE_NOTIFY_CHANGE_ATTRIBUTES -> sond_treeviewfm_seadrive_
     * item_hydrated() -> queue_draw), ein sofortiges Neuzeichnen hier wäre
     * also nur ein unnötiger Zwischenschritt. */
    if (pin_state != STVFM_PIN_STATE_PINNED)
        gtk_widget_queue_draw(GTK_WIDGET(stvfm));
}

/* ------------------------------------------------------------------ */
/*  GSimpleAction-Callback (ersetzt seadrive_menu_activate)           */
/* ------------------------------------------------------------------ */

static void seadrive_action_activate(GSimpleAction *action, GVariant *parameter,
        gpointer data)
{
    SondTreeviewFM *stvfm = SOND_TREEVIEWFM(data);
    guint pin_state = (guint) GPOINTER_TO_INT(
            g_object_get_data(G_OBJECT(action), "pin_state"));

    /* Im Kontextmenü gibt es nur "Auswahl" - "Gesamtes Projekt"
     * (sond_treeviewfm_seadrive_pin_root()) ist nur über das Hauptmenü
     * erreichbar, s. sond_treeviewfm_seadrive_init_contextmenu(). */
    sond_treeviewfm_seadrive_pin_selection(stvfm, pin_state);
}

/* ------------------------------------------------------------------ */
/*  Public: attach SeaDrive submenu to context menu                   */
/* ------------------------------------------------------------------ */

void sond_treeviewfm_seadrive_init_contextmenu(SondTreeviewFM *stvfm)
{
    /* Nur noch Aktionen registrieren - GMenu-Sections wurden
     * bereits in sond_treeviewfm_class_init aufgebaut. */
    GSimpleActionGroup *ag = sond_treeview_get_action_group(SOND_TREEVIEW(stvfm));

    /* Die "-all"-Varianten (wirken auf die Projekt-Wurzel, unabhängig von
     * Selektion/Rechtsklick-Ziel) gibt es nur im Hauptmenü (win.sd-*-all,
     * headerbar.c) - hier im Kontextmenü bewusst nur "Auswahl", s.
     * sond_treeviewfm.c (add_base_menu) und sond_seadrive.h. */
    struct { const gchar *name; guint pin_state; } actions[] = {
        { "sd-pin-sel",     STVFM_PIN_STATE_PINNED      },
        { "sd-unspec-sel",  STVFM_PIN_STATE_UNSPECIFIED },
        { "sd-unpin-sel",   STVFM_PIN_STATE_UNPINNED    },
    };

    for (guint i = 0; i < G_N_ELEMENTS(actions); i++) {
        GSimpleAction *act = g_simple_action_new(actions[i].name, NULL);
        g_object_set_data(G_OBJECT(act), "pin_state",
                GINT_TO_POINTER((gint) actions[i].pin_state));
        g_signal_connect(act, "activate",
                G_CALLBACK(seadrive_action_activate), stvfm);
        g_action_map_add_action(G_ACTION_MAP(ag), G_ACTION(act));
        g_object_unref(act);
    }
}

/* Graut die "Auswahl"-SeaDrive-Einträge im Kontextmenü von stvfm ein/aus.
 * Von project_set_widgets_sensitive() (project.c) aufgerufen, wenn ein
 * Projekt geöffnet/geschlossen wird bzw. sich herausstellt, ob dessen
 * Wurzel überhaupt ein SeaDrive-Verzeichnis ist (sond_treeviewfm_is_
 * seadrive_path()) - ohne SeaDrive-Projekt sollen die Menüpunkte nicht
 * anwählbar sein statt wirkungslos. */
void sond_treeviewfm_seadrive_set_contextmenu_sensitive(SondTreeviewFM *stvfm,
        gboolean sensitive)
{
    GSimpleActionGroup *ag = sond_treeview_get_action_group(SOND_TREEVIEW(stvfm));
    const gchar *names[] = { "sd-pin-sel", "sd-unspec-sel", "sd-unpin-sel" };

    for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
        GAction *a = g_action_map_lookup_action(G_ACTION_MAP(ag), names[i]);
        if (a)
            g_simple_action_set_enabled(G_SIMPLE_ACTION(a), sensitive);
    }
}

void
sond_treeviewfm_seadrive_item_hydrated(SondTreeviewFM *stvfm,
		const gchar *full_path) {
	GtkTreeIter iter = { 0 };
	SondTVFMItem *stvfm_item = NULL;
	SondTVFMItemPrivate *stvfm_item_priv = NULL;
	SondFilePart *sfp_old = NULL;
	SondFilePart *sfp_new = NULL;
	const gchar *rel_path = NULL;
	int rc = 0;
	SondTVFMItemType type = 0;

	const gchar *root = sond_treeviewfm_get_root(stvfm);
	if (!root || !full_path)
		return;

	/* relativen Pfad ermitteln */
	gsize root_len = strlen(root);
	if (!g_str_has_prefix(full_path, root))
		return;
	rel_path = full_path + root_len;
	if (*rel_path == '/' || *rel_path == '\\')
		rel_path++;
	if (!*rel_path)
		return;

	/* Knoten im sichtbaren Baum suchen - nicht expandieren */
	rc = sond_treeviewfm_file_part_visible(stvfm, NULL, rel_path, FALSE,
			&iter, NULL);
	if (rc != 1)
		return; /* nicht sichtbar - wird beim nächsten Expandieren korrekt geladen */

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm)),
			&iter, 0, &stvfm_item, -1);
	if (!stvfm_item)
		return;

	stvfm_item_priv = sond_tvfm_item_get_priv(stvfm_item);
	sfp_old = stvfm_item_priv->sond_file_part;
	type = stvfm_item_priv->type;
	g_object_unref(stvfm_item);

	/* Nur korrigieren wenn Item als einfaches LEAF geladen wurde
	 * (d.h. es war offline beim Laden und wurde nicht auf Kinder geprüft) */
	if (type != SOND_TVFM_ITEM_TYPE_LEAF ||
			!SOND_IS_FILE_PART_LEAF(sfp_old))
		return;

	/* Altes sfp aus arr_opened_files entfernen damit sond_file_part_create
	 * nicht das alte LEAF zurückgibt anstatt ein neues PDF/ZIP/GMessage zu erstellen */
	GPtrArray *arr = sond_file_part_get_arr_opened_files(
			sond_file_part_get_parent(sfp_old));
	if (arr)
		g_ptr_array_remove_fast(arr, sfp_old);

	/* Neues sfp mit korrektem Typ erstellen */
	GError* error = NULL;
	sfp_new = sond_file_part_create(sond_file_part_get_parent(sfp_old),
			rel_path, &error);

	if (!sfp_new) {
		LOG_WARN("SondFilePart kann nicht geöffnet werden:\n%s",
				error->message);
		g_error_free(error);

		return;
	}

	/* Altes Item im Baum durch neues ersetzen */
	SondTVFMItem *stvfm_item_new = sond_tvfm_item_create(stvfm, sfp_new, NULL);
	g_object_unref(sfp_new);

	gtk_tree_store_set(
			GTK_TREE_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm))),
			&iter, 0, stvfm_item_new, -1);

	SondTVFMItemPrivate *new_priv =
			sond_tvfm_item_get_priv(stvfm_item_new);

	/* Falls jetzt Kinder möglich: Dummy-Kind einfügen */
	if (new_priv->has_children) {
		GtkTreeIter iter_dummy = { 0 };
		gtk_tree_store_insert(GTK_TREE_STORE(
				gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm))),
				&iter_dummy, &iter, -1);
	}

	g_object_unref(stvfm_item_new);

	gtk_widget_queue_draw(GTK_WIDGET(stvfm));
}

void
sond_treeviewfm_seadrive_item_dehydrated(SondTreeviewFM *stvfm,
		const gchar *full_path) {
	GtkTreeIter iter = { 0 };
	SondTVFMItem *stvfm_item = NULL;
	SondTVFMItemPrivate *stvfm_item_priv = NULL;
	SondFilePart *sfp_old = NULL;
	const gchar *rel_path = NULL;
	int rc = 0;

	const gchar *root = sond_treeviewfm_get_root(stvfm);
	if (!root || !full_path)
		return;

	/* relativen Pfad ermitteln */
	gsize root_len = strlen(root);
	if (!g_str_has_prefix(full_path, root))
		return;
	rel_path = full_path + root_len;
	if (*rel_path == '/' || *rel_path == '\\')
		rel_path++;
	if (!*rel_path)
		return;

	/* Knoten im sichtbaren Baum suchen - nicht expandieren */
	rc = sond_treeviewfm_file_part_visible(stvfm, NULL, rel_path, FALSE,
			&iter, NULL);
	if (rc != 1)
		return; /* nicht sichtbar */

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm)),
			&iter, 0, &stvfm_item, -1);
	if (!stvfm_item)
		return;

	stvfm_item_priv = sond_tvfm_item_get_priv(stvfm_item);
	sfp_old = stvfm_item_priv->sond_file_part;
	g_object_unref(stvfm_item);

	/* Nur korrigieren wenn Item ein durch Hydration entstandenes DIR ist:
	 * PDF als sfp, kein path_or_section (= Datei selbst, nicht Unterknoten).
	 * ZIP und E-Mail bleiben Container (auch nicht geladen mit Pfeil, s.
	 * sond_file_part_create_unread()); das Aufklappen lädt sie bei Bedarf neu. */
	if (stvfm_item_priv->type != SOND_TVFM_ITEM_TYPE_DIR ||
			!sfp_old ||
			stvfm_item_priv->path_or_section ||
			!SOND_IS_FILE_PART_PDF(sfp_old))
		return;

	/* Altes sfp zuerst aus arr_opened_files entfernen - VOR create_leaf,
	 * damit nicht das alte sfp zurückgegeben wird */
	{
		GPtrArray *arr = sond_file_part_get_arr_opened_files(
				sond_file_part_get_parent(sfp_old));
		if (arr)
			g_ptr_array_remove_fast(arr, sfp_old);
	}

	/* MIME-Typ aus Extension ermitteln - Datei ist jetzt offline */
	const gchar *mime_type = mime_from_extension(rel_path);
	if (!mime_type)
		mime_type = "application/octet-stream";

	/* Neues LEAF-sfp erstellen */
	SondFilePart *sfp_new = sond_file_part_create_leaf(
			rel_path,
			sond_file_part_get_parent(sfp_old),
			mime_type);
	if (!sfp_new)
		return;

	/* Alle Kinder aus dem Baum entfernen */
	{
		GtkTreeIter iter_child = { 0 };
		gboolean has_child = gtk_tree_model_iter_children(
				gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm)), &iter_child, &iter);
		while (has_child)
			has_child = gtk_tree_store_remove(
					GTK_TREE_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm))),
					&iter_child);
	}

	/* Neues LEAF-Item erstellen und im Baum ersetzen */
	SondTVFMItem *stvfm_item_new = sond_tvfm_item_create(stvfm, sfp_new, NULL);
	g_object_unref(sfp_new);

	gtk_tree_store_set(
			GTK_TREE_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(stvfm))),
			&iter, 0, stvfm_item_new, -1);

	g_object_unref(stvfm_item_new);

	gtk_widget_queue_draw(GTK_WIDGET(stvfm));
}

/* ------------------------------------------------------------------ */
/*  Anbindung des Watchers (sond_seadrive_watcher.c) an das Widget     */
/* ------------------------------------------------------------------ */

static void watcher_changed_cb(SondSeadriveWatcher *w, gpointer user_data) {
	(void) w;

	gtk_widget_queue_draw(GTK_WIDGET(user_data));
}

static void watcher_status_cb(SondSeadriveWatcher *w, guint pending_down,
		guint pending_up, gpointer user_data) {
	SondTreeviewFM *stvfm = SOND_TREEVIEWFM(user_data);

	(void) w;

	g_signal_emit(stvfm, SOND_TREEVIEWFM_GET_CLASS(stvfm)->signal_seadrive_status, 0,
			pending_down, pending_up);
}

static void watcher_hydrated_cb(SondSeadriveWatcher *w, const gchar *path,
		gpointer user_data) {
	(void) w;

	sond_treeviewfm_seadrive_item_hydrated(SOND_TREEVIEWFM(user_data), path);
}

static void watcher_dehydrated_cb(SondSeadriveWatcher *w, const gchar *path,
		gpointer user_data) {
	(void) w;

	sond_treeviewfm_seadrive_item_dehydrated(SOND_TREEVIEWFM(user_data), path);
}

SondSeadriveBadge
sond_treeviewfm_seadrive_get_file_badge(SondTreeviewFM *stvfm,
		const gchar *file_full_path) {
	if (!stvfm)
		return SOND_SEADRIVE_BADGE_NONE;

	return sond_seadrive_watcher_get_file_badge(
			sond_treeviewfm_get_priv(stvfm)->seadrive_watcher, file_full_path);
}

SondSeadriveDirStatus
sond_treeviewfm_seadrive_get_dir_status(SondTreeviewFM *stvfm,
		const gchar *dir_path) {
	if (!stvfm)
		return SOND_SEADRIVE_DIR_STATUS_NONE;

	return sond_seadrive_watcher_get_dir_status(
			sond_treeviewfm_get_priv(stvfm)->seadrive_watcher, dir_path);
}

void
sond_treeviewfm_seadrive_start_watcher(SondTreeviewFM *stvfm) {
	SondTreeviewFMPrivate *p = sond_treeviewfm_get_priv(stvfm);
	SondSeadriveWatcher *w = NULL;

	if (p->seadrive_watcher || !p->root)
		return;

	w = sond_seadrive_watcher_new(p->root);
	g_signal_connect_object(w, "changed", G_CALLBACK(watcher_changed_cb), stvfm, 0);
	g_signal_connect_object(w, "status-changed", G_CALLBACK(watcher_status_cb), stvfm,
			0);
	g_signal_connect_object(w, "hydrated", G_CALLBACK(watcher_hydrated_cb), stvfm, 0);
	g_signal_connect_object(w, "dehydrated", G_CALLBACK(watcher_dehydrated_cb), stvfm,
			0);
	p->seadrive_watcher = w;
	sond_seadrive_watcher_start(w);
}

//Löst den Watcher vom Widget; danach kommen keine Signale mehr
static SondSeadriveWatcher*
seadrive_watcher_detach(SondTreeviewFM *stvfm) {
	SondTreeviewFMPrivate *p = sond_treeviewfm_get_priv(stvfm);
	SondSeadriveWatcher *w = p->seadrive_watcher;

	p->seadrive_watcher = NULL;
	if (w)
		g_signal_handlers_disconnect_by_data(w, stvfm);

	return w;
}

void
sond_treeviewfm_seadrive_stop_watcher(SondTreeviewFM *stvfm) {
	SondSeadriveWatcher *w = seadrive_watcher_detach(stvfm);

	if (!w)
		return;

	sond_seadrive_watcher_stop(w);
	g_object_unref(w);
}

/* Nicht-blockierende Variante für sond_treeviewfm_set_root() (Projekt
 * schließen oder wechseln); das Warten und die Freigabe der großen Tabellen
 * übernimmt der Reaper des Watchers. finalize() nutzt die blockierende Variante. */
void
sond_treeviewfm_seadrive_stop_watcher_async(SondTreeviewFM *stvfm) {
	SondSeadriveWatcher *w = seadrive_watcher_detach(stvfm);

	if (!w)
		return;

	sond_seadrive_watcher_stop_async(w);
	g_object_unref(w);
}

/* Der Zustand liegt im Watcher und ist mit ihm weg; hier nur noch die Anzeige
 * auf (0, 0) setzen. Aufgerufen von sond_treeviewfm_set_root(). */
void
sond_seadrive_reset_ground_truth(SondTreeviewFM *stvfm) {
	if (!stvfm)
		return;

	g_signal_emit(stvfm, SOND_TREEVIEWFM_GET_CLASS(stvfm)->signal_seadrive_status, 0,
			(guint) 0, (guint) 0);
}

#endif /* _WIN32 */
