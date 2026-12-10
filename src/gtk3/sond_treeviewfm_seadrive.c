/*
 sond (sond_treeviewfm_seadrive.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_treeviewfm_seadrive.h"

#ifdef _WIN32

#include <windows.h>
#include <glib.h>
#include <gtk/gtk.h>

#include "../seadrive/sond_seadrive_core.h"
#include "../seadrive/sond_seadrive_watcher.h"
#include "sond_seadrive_load_dialog.h"
#include "sond_treeview.h"
#include "sond_treeviewfm_private.h"
#include "../sond_fileparts.h"
#include "../sond_file_helper.h"
#include "../sond_log_and_error.h"
#include "../sond_mime.h"
#include "sond_dialoge.h"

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
