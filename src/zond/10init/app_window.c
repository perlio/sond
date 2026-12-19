/*
 zond (app_window.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2020  pelo america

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
#include <mupdf/fitz.h>

#include "../../gtk3/sond_dialoge.h"
#include "../../gtk3/sond_treeviewfm.h"
#include "../../seadrive/sond_seadrive_core.h"
#include "../../seadrive/sond_seadrive_core.h"
#include "../../sond_log_and_error.h"
#include "../zond_init.h"
#include "../../znd/zond_dbase.h"
#include "../../viewer/viewer_session.h"
#include "../zond_treeview.h"
#include "../zond_tree_store.h"
#include "../zond_treeviewfm.h"

#include "../../znd/dbase_zond.h"
#include "../20allgemein/project.h"
#include "../20allgemein/suchen.h"

#include "headerbar.h"
#include "app_window.h"

/* =============================================================================
 * KONSTANTEN
 * ========================================================================== */

#define APP_WINDOW_DEFAULT_WIDTH   800
#define APP_WINDOW_DEFAULT_HEIGHT  1000
#define PANED_LEFT_WIDTH           400
#define PANED_TREES_HEIGHT         750
#define TEXTVIEW_WINDOW_MIN_WIDTH  400
#define TEXTVIEW_WINDOW_MIN_HEIGHT 250
#define MIN_SEARCH_TEXT_LENGTH     3

/* =============================================================================
 * HILFS-FUNKTIONEN
 * ========================================================================== */

static void show_error_message(GtkWidget *window, const gchar *context,
		const gchar *error_msg) {
	display_message(window, context, error_msg, NULL);
}

/* =============================================================================
 * CALLBACK-FUNKTIONEN - FENSTER
 * ========================================================================== */

/* Hinweis beim Beenden von zond: SeaDrive lädt noch hoch, der Rechner sollte nicht
 * ausgeschaltet werden. Prüft direkt die in dieser Sitzung geänderten oder neuen Dateien
 * unter root; nur bei offenen Uploads erscheint etwas (nicht feststellbar: kein Hinweis). */
static void hinweis_uploads_offen(Projekt *zond, gchar const *root) {
#ifdef _WIN32
	gchar *text = NULL;
	gint offen = 0;

	if (!root || zond->app.start_time <= 0)
		return;

	offen = sond_seadrive_count_unsynced(root, zond->app.start_time);
	if (offen <= 0)
		return;

	text = g_strdup_printf("SeaDrive hat noch %d geänderte Datei(en) nicht hochgeladen.\n\n"
			"Bitte den Rechner erst ausschalten, wenn SeaDrive fertig ist.", offen);
	display_message(zond->win.app_window, "Noch nicht alles hochgeladen\n\n", text, NULL);
	g_free(text);
#else
	(void) zond;
	(void) root;
#endif
}

static gboolean cb_delete_event(GtkWidget *app_window, GdkEvent *event,
		gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;
	GError *error = NULL;
	gchar *root = NULL;
	gint rc = 0;

#ifdef _WIN32
	//Wurzel merken, solange das Projekt offen ist (danach ist der Baum leer)
	if (zond->trees.treeview[BAUM_FS] &&
			sond_treeviewfm_is_seadrive_path(
					SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS])))
		root = g_strdup(sond_treeviewfm_get_root(
				SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS])));
#endif

	rc = project_close(zond, &error);

	if (rc == -1) {
		show_error_message(zond->win.app_window,
				"Fehler beim Schließen des Projekts -\n\n"
				"Bei Aufruf projekt_schliessen:\n",
				error->message);
		g_error_free(error);
		g_free(root);
		return TRUE;
	} else if (rc == 1) {
		g_free(root);
		return TRUE;
	}

	//nach dem Speichern des Projekts prüfen: die gespeicherte Datei zählt mit
	hinweis_uploads_offen(zond, root);
	g_free(root);

	g_application_quit(G_APPLICATION(
			gtk_window_get_application(GTK_WINDOW(zond->win.app_window))));

	return TRUE;
}

static gboolean cb_button_event(GtkWidget *app_window, GdkEvent *event,
		gpointer data) {
	((Projekt*) data)->win.state = event->button.state;
	((Projekt*) data)->app.viewer_session->state = event->button.state;
	return FALSE;
}

/* =============================================================================
 * CALLBACK-FUNKTIONEN - TEXTVIEW
 * ========================================================================== */

static void cb_text_buffer_changed(GtkTextBuffer *buffer, gpointer data) {
	Projekt *zond = (Projekt*) data;
	GtkTextIter start, end;
	GError *error = NULL;
	gchar *text = NULL;
	gint rc = 0;

	gtk_text_buffer_get_bounds(buffer, &start, &end);
	text = gtk_text_buffer_get_text(buffer, &start, &end, FALSE);

	rc = zond_dbase_update_text(zond->proj.dbase_zond->zond_dbase_work,
			(zond->trees.node_id_textview) ? zond->trees.node_id_textview : zond->trees.node_id_act,
					text, &error);
	g_free(text);

	if (rc) {
		show_error_message(zond->win.app_window,
				"Fehler beim Speichern des Textes:\n\n"
				"Bei Aufruf zond_dbase_update_text:\n",
				error->message);
		g_error_free(error);
	}
}

static gboolean cb_textview_focus_in(GtkWidget *textview, GdkEvent *event,
		gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;

	zond->trees.text_buffer_changed_signal = g_signal_connect(
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview)),
			"changed",
			G_CALLBACK(cb_text_buffer_changed),
			zond);

	return FALSE;
}

static gboolean cb_textview_focus_out(GtkWidget *textview, GdkEvent *event,
		gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;

	if (zond->trees.text_buffer_changed_signal) {
		g_signal_handler_disconnect(
				gtk_text_view_get_buffer(GTK_TEXT_VIEW(textview)),
				zond->trees.text_buffer_changed_signal);
		zond->trees.text_buffer_changed_signal = 0;
	}

	if (zond->trees.baum_zuletzt != KEIN_BAUM)
		gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[zond->trees.baum_zuletzt]));

	return FALSE;
}

static void cb_pin_button_toggled(GtkToggleButton* toggle, gpointer user_data) {
	Projekt* zond = (Projekt*) user_data;

	if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zond->trees.textview_pin_button))) {
		if (zond->trees.baum_zuletzt == BAUM_FS)
			gtk_widget_set_sensitive(zond->trees.textview, FALSE);
		zond->trees.node_id_textview = zond->trees.node_id_act;

		gtk_widget_set_sensitive(zond->trees.textview_jump_button, FALSE);

		zond_treeview_load_textview(zond);
	}
}

static void cb_jump_button_clicked(GtkButton *button, gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;
	GtkTreeIter *iter = NULL;

	if (!zond->trees.node_id_textview)
		return;

	iter = zond_tree_store_get_iter_by_node_id(
			ZOND_TREE_STORE(gtk_tree_view_get_model(
					GTK_TREE_VIEW(zond->trees.treeview[BAUM_AUSWERTUNG]))),
			zond->trees.node_id_textview);
	if (!iter)
		iter = zond_tree_store_get_iter_by_node_id(
				ZOND_TREE_STORE(gtk_tree_view_get_model(
						GTK_TREE_VIEW(zond->trees.treeview[BAUM_INHALT]))),
				zond->trees.node_id_textview);

	if (!iter)
		return;

	Baum baum_target = zond_tree_store_get_root(
			zond_tree_store_get_tree_store(iter));

	if (baum_target == BAUM_AUSWERTUNG &&
			gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zond->win.fs_button)))
		gtk_toggle_button_set_active(
				GTK_TOGGLE_BUTTON(zond->win.fs_button), FALSE);

	sond_treeview_expand_to_row(zond->trees.treeview[baum_target], iter);
	sond_treeview_set_cursor(zond->trees.treeview[baum_target], iter);
	gtk_widget_grab_focus(GTK_WIDGET(zond->trees.treeview[baum_target]));
	gtk_tree_iter_free(iter);
}

/* =============================================================================
 * CALLBACK-FUNKTIONEN - TREEVIEW
 * ========================================================================== */

Baum zond_baum_aktuell(Projekt *zond) {
	GtkWidget *focus = NULL;

	if (!zond->win.app_window)
		return KEIN_BAUM;

	//GtkWindow behält sein Fokus-Widget, auch wenn ein anderes Fenster aktiv ist
	focus = gtk_window_get_focus(GTK_WINDOW(zond->win.app_window));
	if (!focus)
		return KEIN_BAUM;

	for (Baum baum = BAUM_FS; baum < NUM_BAUM; baum++)
#if GTK_MAJOR_VERSION >= 4
		//GTK4: den Fokus hat eine Zelle im Baum, nicht der Baum selbst
		if (gtk_widget_is_ancestor(focus, GTK_WIDGET(zond->trees.treeview[baum]))
				|| focus == GTK_WIDGET(zond->trees.treeview[baum]))
#else
		if (focus == GTK_WIDGET(zond->trees.treeview[baum]))
#endif
			return baum;

	//Menü-Popover (GTK4-Menüleiste) hält den Fokus - gemeint ist der Baum davor
	if (gtk_widget_get_ancestor(focus, GTK_TYPE_POPOVER_MENU))
		return zond->trees.baum_zuletzt;

	return KEIN_BAUM;
}

static gboolean cb_treeview_focus_out(GtkWidget *treeview, GdkEvent *event,
		gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;
	Baum baum = (Baum) sond_treeview_get_id(SOND_TREEVIEW(treeview));

	if (zond->trees.cursor_changed_signal) {
		g_signal_handler_disconnect(treeview, zond->trees.cursor_changed_signal);
		zond->trees.cursor_changed_signal = 0;
	}

	g_object_set(sond_treeview_get_cell_renderer_text(zond->trees.treeview[baum]),
			"editable", FALSE, NULL);

	return FALSE;
}

static gboolean cb_treeview_focus_in(GtkWidget *treeview, GdkEvent *event,
		gpointer user_data) {
	Projekt *zond = (Projekt*) user_data;
	Baum baum = (Baum) sond_treeview_get_id(SOND_TREEVIEW(treeview));

	if (baum != BAUM_FS && !zond->trees.cursor_changed_signal) {
		zond->trees.cursor_changed_signal =
				g_signal_connect(treeview, "cursor-changed",
						G_CALLBACK(zond_treeview_cursor_changed), zond);

		g_signal_emit_by_name(treeview, "cursor-changed", user_data, NULL);
	}

	if (baum == BAUM_FS &&
			!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zond->trees.textview_pin_button)))
		gtk_widget_set_sensitive(zond->trees.textview, FALSE);

	//Wechsel von einem anderen Baum: nur ein Baum trägt eine Markierung
	if (baum != zond->trees.baum_zuletzt) {
		GtkTreePath *path = NULL;

		if (zond->trees.baum_zuletzt != KEIN_BAUM)
			gtk_tree_selection_unselect_all(
					zond->trees.selection[zond->trees.baum_zuletzt]);

		gtk_tree_view_get_cursor(GTK_TREE_VIEW(treeview), &path, NULL);
		if (path) {
			gtk_tree_selection_select_path(zond->trees.selection[baum], path);
			gtk_tree_path_free(path);
		}
	}

	zond->trees.baum_zuletzt = baum;

	g_object_set(
			sond_treeview_get_cell_renderer_text(zond->trees.treeview[baum]),
			"editable", TRUE, NULL);

	return FALSE;
}

/* Druckbares Zeichen im Baum: Suchfeld öffnen und das Zeichen dort als
 * Anfang des Suchbegriffs eintragen (sonst ginge es verloren, weil das
 * Suchfeld beim Tastendruck noch keinen Fokus hat) */
static gboolean cb_treeview_key_press(GtkEventControllerKey *ctrl,
		guint keyval, guint keycode, GdkModifierType state, gpointer data) {
	Projekt *zond = (Projekt*) data;
	GtkWidget *entry = NULL;
	gunichar c = 0;
	gchar zeichen[7] = { 0 };

	if (state & (GDK_CONTROL_MASK | GDK_MOD1_MASK))
		return FALSE;

	//auch Umlaute; Leerzeichen und Steuerzeichen bleiben beim Baum
	c = gdk_keyval_to_unicode(keyval);
	if (!c || !g_unichar_isprint(c) || g_unichar_isspace(c))
		return FALSE;

	gtk_popover_popup(GTK_POPOVER(zond->win.popover));

	entry = g_object_get_data(G_OBJECT(zond->win.popover), "entry");
	g_unichar_to_utf8(c, zeichen);
	gtk_entry_set_text(GTK_ENTRY(entry), zeichen);
	gtk_entry_grab_focus_without_selecting(GTK_ENTRY(entry));
	gtk_editable_set_position(GTK_EDITABLE(entry), -1);

	return TRUE;
}

/* =============================================================================
 * CALLBACK-FUNKTIONEN - SUCHE
 * ========================================================================== */

static void cb_entry_search(GtkWidget *entry, gpointer data) {
	Projekt *zond = (Projekt*) data;
	const gchar *text = NULL;
	gchar *search_text = NULL;
	GError *error = NULL;
	gint rc = 0;

	text = gtk_entry_get_text(GTK_ENTRY(entry));

	if (!text || strlen(text) < MIN_SEARCH_TEXT_LENGTH)
		return;

	search_text = g_strconcat("%", text, "%", NULL);
	rc = suchen_treeviews(zond, search_text, &error);
	g_free(search_text);

	if (rc) {
		show_error_message(zond->win.app_window,
				"Fehler bei der Suche -\n\n"
				"Bei Aufruf suchen_treeviews:\n",
				error->message);
		g_error_free(error);
	}

	gtk_popover_popdown(GTK_POPOVER(zond->win.popover));
}

/* =============================================================================
 * INITIALISIERUNGS-FUNKTIONEN
 * ========================================================================== */

static void init_treeviews(Projekt *zond) {
	zond->trees.treeview[BAUM_FS] = SOND_TREEVIEW(zond_treeviewfm_new(zond));
	zond->trees.treeview[BAUM_INHALT] = SOND_TREEVIEW(
			zond_treeview_new(zond, (gint) BAUM_INHALT));
	zond->trees.treeview[BAUM_AUSWERTUNG] = SOND_TREEVIEW(
			zond_treeview_new(zond, (gint) BAUM_AUSWERTUNG));

	gtk_widget_set_hexpand(GTK_WIDGET(zond->trees.treeview[BAUM_INHALT]), FALSE);
	gtk_widget_set_hexpand(GTK_WIDGET(zond->trees.treeview[BAUM_AUSWERTUNG]), FALSE);

	for (Baum baum = BAUM_FS; baum < NUM_BAUM; baum++) {
		zond->trees.selection[baum] = gtk_tree_view_get_selection(
				GTK_TREE_VIEW(zond->trees.treeview[baum]));

		g_signal_connect(zond->trees.treeview[baum], "focus-in-event",
				G_CALLBACK(cb_treeview_focus_in), zond);
		g_signal_connect(zond->trees.treeview[baum], "focus-out-event",
				G_CALLBACK(cb_treeview_focus_out), zond);

		GtkEventController *key_ctrl =
				gtk_event_controller_key_new(GTK_WIDGET(zond->trees.treeview[baum]));
		g_signal_connect(key_ctrl, "key-pressed",
				G_CALLBACK(cb_treeview_key_press), zond);
		gtk_event_controller_set_propagation_phase(key_ctrl, GTK_PHASE_BUBBLE);

		g_object_set_data(G_OBJECT(zond->trees.treeview[baum]),
				"key-controller", key_ctrl);
	}
}

static GtkWidget* create_scrolled_window(GtkWidget *child) {
	GtkWidget *swindow = gtk_scrolled_window_new(NULL, NULL);

	if (child)
		gtk_container_add(GTK_CONTAINER(swindow), child);

	return swindow;
}

static void init_search_popover(Projekt *zond) {
	GtkWidget *entry_search = NULL;

	zond->win.popover = gtk_popover_new(GTK_WIDGET(zond->trees.treeview[BAUM_INHALT]));
	entry_search = gtk_entry_new();
	gtk_widget_show(entry_search);
	gtk_container_add(GTK_CONTAINER(zond->win.popover), entry_search);
	g_object_set_data(G_OBJECT(zond->win.popover), "entry", entry_search);

	g_signal_connect(entry_search, "activate",
			G_CALLBACK(cb_entry_search), zond);
}

static void init_treeview_layout(Projekt *zond) {
	/*
	 * Struktur:
	 *
	 *  vpaned  (oben: Trees, unten: Textview)
	 *  ├── pack1: hpaned_outer  (horizontale Aufteilung der Trees)
	 *  │   ├── pack1: swindow_baum_fs       (show/hide per FS-Toggle)
	 *  │   └── pack2: hpaned_inner
	 *  │       ├── pack1: swindow_baum_inhalt   (immer sichtbar)
	 *  │       └── pack2: swindow_baum_ausw     (show/hide per FS-Toggle)
	 *  └── pack2: vbox_textview
	 *      ├── hbox_buttons (pin, jump)
	 *      └── swindow_textview
	 */

	/* --- vpaned als äußerster Container --- */
	GtkWidget *vpaned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
	gtk_paned_set_position(GTK_PANED(vpaned), PANED_TREES_HEIGHT);
	gtk_box_pack_start(GTK_BOX(
			gtk_bin_get_child(GTK_BIN(zond->win.app_window))),
			vpaned, TRUE, TRUE, 0);

	/* --- hpaned_outer: FS-Tree | (INHALT + AUSWERTUNG) --- */
	zond->win.hpaned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_paned_set_position(GTK_PANED(zond->win.hpaned), PANED_LEFT_WIDTH);
	gtk_paned_pack1(GTK_PANED(vpaned), zond->win.hpaned, TRUE, TRUE);

	/* swindow_baum_fs — pack1 von hpaned_outer, im FS-Modus sichtbar */
	GtkWidget *swindow_baum_fs = create_scrolled_window(
			GTK_WIDGET(zond->trees.treeview[BAUM_FS]));
	gtk_paned_pack1(GTK_PANED(zond->win.hpaned), swindow_baum_fs, FALSE, TRUE);
	g_object_set_data(G_OBJECT(zond->win.hpaned), "swindow-fs", swindow_baum_fs);

	/* --- hpaned_inner: INHALT | AUSWERTUNG --- */
	GtkWidget *hpaned_inner = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	/* keine explizite Position — GTK teilt bei resize=TRUE automatisch auf */
	gtk_paned_pack2(GTK_PANED(zond->win.hpaned), hpaned_inner, TRUE, TRUE);

	/* swindow_baum_inhalt — immer sichtbar, resize=TRUE */
	GtkWidget *swindow_baum_inhalt = create_scrolled_window(
			GTK_WIDGET(zond->trees.treeview[BAUM_INHALT]));
	gtk_paned_pack1(GTK_PANED(hpaned_inner), swindow_baum_inhalt, TRUE, TRUE);

	/* swindow_baum_auswertung — im Normal-Modus sichtbar, resize=TRUE */
	GtkWidget *swindow_baum_ausw = create_scrolled_window(
			GTK_WIDGET(zond->trees.treeview[BAUM_AUSWERTUNG]));
	gtk_paned_pack2(GTK_PANED(hpaned_inner), swindow_baum_ausw, TRUE, TRUE);
	g_object_set_data(G_OBJECT(zond->win.hpaned), "swindow-auswertung", swindow_baum_ausw);

	/* Anfangszustand: Normal-Modus — FS versteckt, AUSWERTUNG sichtbar */
	gtk_widget_hide(swindow_baum_fs);

	/* --- vbox_textview: Buttons + Textview --- */
	GtkWidget *hbox_textview = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_paned_pack2(GTK_PANED(vpaned), hbox_textview, FALSE, TRUE);

	GtkWidget *vbox_textview_buttons = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_box_pack_start(GTK_BOX(hbox_textview), vbox_textview_buttons,
			FALSE, FALSE, 0);

	zond->trees.textview_pin_button = gtk_toggle_button_new();
	gtk_button_set_image(GTK_BUTTON(zond->trees.textview_pin_button),
			gtk_image_new_from_icon_name("media-record",
					GTK_ICON_SIZE_SMALL_TOOLBAR));
	gtk_button_set_relief(GTK_BUTTON(zond->trees.textview_pin_button),
			GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(zond->trees.textview_pin_button,
			"Pin Textfenster");
	g_signal_connect(zond->trees.textview_pin_button, "toggled",
			G_CALLBACK(cb_pin_button_toggled), zond);
	gtk_box_pack_start(GTK_BOX(vbox_textview_buttons),
			zond->trees.textview_pin_button, FALSE, FALSE, 0);

	zond->trees.textview_jump_button = gtk_button_new();
	gtk_button_set_image(GTK_BUTTON(zond->trees.textview_jump_button),
			gtk_image_new_from_icon_name("go-jump",
					GTK_ICON_SIZE_SMALL_TOOLBAR));
	gtk_button_set_relief(GTK_BUTTON(zond->trees.textview_jump_button),
			GTK_RELIEF_NONE);
	gtk_widget_set_tooltip_text(zond->trees.textview_jump_button,
			"Zur angepinnten Row springen");
	g_signal_connect(zond->trees.textview_jump_button, "clicked",
			G_CALLBACK(cb_jump_button_clicked), zond);
	gtk_box_pack_start(GTK_BOX(vbox_textview_buttons),
			zond->trees.textview_jump_button, FALSE, FALSE, 0);
	gtk_widget_set_sensitive(zond->trees.textview_jump_button, FALSE);

	GtkWidget *swindow_textview = create_scrolled_window(NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(swindow_textview),
			GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
	gtk_box_pack_start(GTK_BOX(hbox_textview), swindow_textview,
			TRUE, TRUE, 0);

	zond->trees.textview = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(zond->trees.textview), GTK_WRAP_WORD);
	gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(zond->trees.textview), FALSE);

	g_object_bind_property(zond->trees.textview, "sensitive",
	        zond->trees.textview_pin_button, "sensitive",
	        G_BINDING_SYNC_CREATE);

	g_signal_connect(zond->trees.textview, "focus-in-event",
			G_CALLBACK(cb_textview_focus_in), zond);
	g_signal_connect(zond->trees.textview, "focus-out-event",
			G_CALLBACK(cb_textview_focus_out), zond);

	GtkTextIter text_iter = { 0 };
	gtk_text_buffer_get_end_iter(
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview)),
			&text_iter);
	gtk_text_buffer_create_mark(
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview)),
			"ende-text", &text_iter, FALSE);

	gtk_container_add(GTK_CONTAINER(swindow_textview),
			GTK_WIDGET(zond->trees.textview));
}

static void init_statusbar(Projekt *zond, GtkWidget *vbox) {
	zond->win.label_status = GTK_LABEL(gtk_label_new(""));
	gtk_label_set_ellipsize(zond->win.label_status, PANGO_ELLIPSIZE_END);
	gtk_label_set_xalign(zond->win.label_status, 0.02);
	gtk_box_pack_end(GTK_BOX(vbox), GTK_WIDGET(zond->win.label_status),
			FALSE, FALSE, 0);
}

/* =============================================================================
 * HAUPT-INITIALISIERUNGS-FUNKTION
 * ========================================================================== */

#ifdef _WIN32
static void cb_seadrive_status_app_window(SondTreeviewFM *stvfm,
		guint pending_down, guint pending_up,
		gpointer user_data) {
	GtkLabel *label = GTK_LABEL(user_data);
	gchar *text = NULL;
	if (!sond_treeviewfm_is_seadrive_path(stvfm)) {
		gtk_label_set_text(label, "");
		return;
	}
	if (pending_down == 0 && pending_up == 0)
		text = g_strdup("SeaDrive: ✓");
	else {
		GString *s = g_string_new("SeaDrive:");
		if (pending_down > 0) g_string_append_printf(s, " ↓ %u", pending_down);
		if (pending_up   > 0) g_string_append_printf(s, " ↑ %u", pending_up);
		text = g_string_free(s, FALSE);
	}
	gtk_label_set_text(label, text);
	g_free(text);
}

/* Stößt ein Neuzeichnen von BAUM_INHALT/BAUM_AUSWERTUNG an, wenn sich der
 * SeaDrive-Status in BAUM_FS ändert (Datei-Badges dort werden ja aus
 * derselben, vom Watcher gepflegten seadrive_file_badges-Hashtable
 * gelesen, s. zond_treeview_get_seadrive_badge()). Reines Neuzeichnen
 * sichtbarer Zeilen - kein DB-Zugriff, kein spürbarer Overhead. */
static void cb_seadrive_status_redraw_other_trees(SondTreeviewFM *stvfm,
		guint pending_down, guint pending_up, gpointer user_data) {
	Projekt *zond = user_data;
	if (zond->trees.treeview[BAUM_INHALT]) {
		zond_treeview_seadrive_invalidate(
				ZOND_TREEVIEW(zond->trees.treeview[BAUM_INHALT]));
		gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[BAUM_INHALT]));
	}
	if (zond->trees.treeview[BAUM_AUSWERTUNG]) {
		zond_treeview_seadrive_invalidate(
				ZOND_TREEVIEW(zond->trees.treeview[BAUM_AUSWERTUNG]));
		gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[BAUM_AUSWERTUNG]));
	}
}
#endif

void init_app_window(Projekt *zond) {
	GtkWidget *vbox = NULL;

	zond->trees.baum_zuletzt = KEIN_BAUM;

	zond->win.app_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size(GTK_WINDOW(zond->win.app_window),
			APP_WINDOW_DEFAULT_WIDTH, APP_WINDOW_DEFAULT_HEIGHT);

	init_headerbar(zond);

	vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_container_add(GTK_CONTAINER(zond->win.app_window), vbox);

	init_treeviews(zond);

#ifdef _WIN32
	{
		GtkWidget *label_seadrive = g_object_get_data(
				G_OBJECT(zond->win.app_window), "seadrive-label");
		if (label_seadrive)
			g_signal_connect(
					zond->trees.treeview[BAUM_FS], "seadrive-status",
					G_CALLBACK(cb_seadrive_status_app_window),
					label_seadrive);

		g_signal_connect(
				zond->trees.treeview[BAUM_FS], "seadrive-status",
				G_CALLBACK(cb_seadrive_status_redraw_other_trees), zond);
	}
#endif

	init_treeview_layout(zond);

	g_signal_connect(zond->win.app_window, "button-press-event",
			G_CALLBACK(cb_button_event), zond);
	g_signal_connect(zond->win.app_window, "button-release-event",
			G_CALLBACK(cb_button_event), zond);

	init_search_popover(zond);
	init_statusbar(zond, vbox);

	g_signal_connect(zond->win.app_window, "delete-event",
			G_CALLBACK(cb_delete_event), zond);

	gtk_widget_set_sensitive(GTK_WIDGET(zond->trees.textview), FALSE);
	gtk_text_buffer_set_text(
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview)), "", -1);
}
