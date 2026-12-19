/*
 sond (zond_treeview.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2022  pelo america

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

#include "zond_treeview.h"

#include <gtk/gtk.h>
#include <glib-object.h>

#include "../gtk3/sond_dialoge.h"
#include "../gtk3/sond_info_window.h"
#include "../misc_stdlib.h"
#include "../sond_fileparts.h"
#include "../sond_renderer.h"
#include "../sond_file_helper.h"
#include "../gtk3/sond_treeview.h"
#include "../sond_log_and_error.h"
#include "../sond_process_file.h"
#include "../sond_index.h"
#include "../sond_index_nodes.h"
#include "../sond_mime.h"
#include "../sond_password.h"
#include "../sond_icon_util.h"
#include "../gtk3/sond_seadrive_load_dialog.h"
#include "../gtk3/sond_treeviewfm_seadrive.h"

#include "zond_init.h"
#include "../znd/zond_dbase.h"
#include "zond_tree_store.h"
#include "zond_treeviewfm.h"
#include "../viewer/zond_pdf_document.h"

#include "10init/app_window.h"
#include "10init/headerbar.h"

#include "../znd/dbase_zond.h"
#include "zond_knoten.h"
#include "20allgemein/project.h"
#include "20allgemein/verwendung.h"

#include "../viewer/viewer.h"
#include "../viewer/viewer_ui.h"
#include "../viewer/document.h"

#include "../znd/anbindung.h"
#include "zond_indexsuche.h"

typedef struct {
	Projekt *zond;
	GHashTable *seadrive_agg; //node_id -> ZondSeadriveAgg, Cache der Strukturpunkte
	GHashTable *index_agg; //node_id -> ZondIndexAgg, Cache des Index-Status der Strukturpunkte
} ZondTreeviewPrivate;

/* SeaDrive-Zusammenfassung unter einem Strukturpunkt: je verschiedener
 * angebundener Datei ein Zähler. */
typedef struct {
	guint total;   //Dateien
	guint pinned;  //davon gepinnt (Badge PINNED oder PENDING)
	guint offline; //davon nicht gepinnt und nicht geladen (Badge OFFLINE)
} ZondSeadriveAgg;

/* Index-Zusammenfassung unter einem Strukturpunkt, je Anbindung gezählt. changes ist der
 * Zählerstand der Index-DB beim Berechnen: ändert sie sich, ist der Eintrag veraltet. */
typedef struct {
	SondIndexStatus status;
	gint changes;
} ZondIndexAgg;

G_DEFINE_TYPE_WITH_PRIVATE(ZondTreeview, zond_treeview, SOND_TYPE_TREEVIEW)

static gint zond_treeview_get_root(ZondTreeview *ztv, gint node_id, gint *root,
		GError **error) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	return zond_knoten_get_root(ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id,
			root, error);
}

static gint zond_treeview_get_filepart_and_section(ZondTreeview *ztv, GtkTreeIter *iter,
		gchar **file_part, gchar** section, GError **error);
static gint zond_treeview_get_filepart_for_node(ZondTreeview *ztv, gint node_id,
		gchar **file_part, gchar** section, GError **error);
static gboolean zond_treeview_seadrive_agg_get(ZondTreeview *ztv,
		GtkTreeIter *iter, ZondSeadriveAgg *out);

/* Ermittelt iter_parent für einen Klick in BAUM_AUSWERTUNG - deckt sowohl
 * den direkten Strukturpunkt-Treffer als auch das Hochklettern durch
 * Link-Ketten einheitlich ab (s. Definition unten). */
static gint zond_treeview_determine_iter_parent(ZondTreeview *ztv,
		GtkTreeIter *iter_click_start, GtkTreeIter *iter_parent,
		GError **error);

void zond_treeview_load_textview(Projekt* zond) {
	if (zond->trees.node_id_act == 0)
        gtk_text_buffer_set_text(
            gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview)), "", -1);
	else {
		GtkTextBuffer *buffer = NULL;
		GError* error = NULL;
		gint rc = 0;
		gchar* text = NULL;

		buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview));

		rc = zond_dbase_get_text(zond->proj.dbase_zond->zond_dbase_work, zond->trees.node_id_act,
				&text, &error);
		if (rc) {
			LOG_WARN("Node-Text konnte nicht geladen werden:\n%s", error->message);
			g_error_free(error);
		}

		if (text) {
			gtk_text_buffer_set_text(buffer, text, -1);
			gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(zond->trees.textview),
					gtk_text_buffer_get_mark(
							gtk_text_view_get_buffer(
									GTK_TEXT_VIEW(zond->trees.textview)),
							"ende-text"), 0.0,
					FALSE, 0.0, 0.0);
			g_free(text);
		} else
			gtk_text_buffer_set_text(buffer, "", -1);
	}

	return;
}

void zond_treeview_cursor_changed(ZondTreeview *treeview, gpointer user_data) {
	gint node_id = 0;
	GtkTreeIter iter = { 0, };

	Projekt *zond = (Projekt*) user_data;

    //wenn kein cursor gesetzt ist
    if (!sond_treeview_get_cursor(SOND_TREEVIEW(treeview), &iter)) {
        zond->trees.node_id_act = 0;

        if (!gtk_toggle_button_get_active(
        		GTK_TOGGLE_BUTTON(zond->trees.textview_pin_button))) {
    		GtkTextBuffer *buffer = NULL;

    		gtk_widget_set_sensitive(zond->trees.textview, FALSE);
            gtk_widget_set_sensitive(zond->trees.textview_jump_button, FALSE);

            buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(zond->trees.textview));
			gtk_text_buffer_set_text(buffer, "", -1);
        }

		return;
	}

    gtk_widget_set_sensitive(zond->trees.textview, TRUE);
    gtk_widget_set_sensitive(zond->trees.textview_jump_button,
    		gtk_toggle_button_get_active(
    				GTK_TOGGLE_BUTTON(zond->trees.textview_pin_button)));

    //node-id ermitteln
	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(treeview)),
			&iter, 2, &node_id, -1);

	//Wenn gleicher Knoten: direkt zurück
	if (node_id == zond->trees.node_id_act)
		return;

	// node_id_act setzen
	zond->trees.node_id_act = node_id;

	// Wenn textview gepint: nicht aktualisieren
	if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zond->trees.textview_pin_button))) {
		zond_treeview_load_textview(zond);

		zond->trees.node_id_textview = node_id;
    }

    return;
}

//Tiefe der Zeile, ab der gerade rekursiv aufgeklappt wird (Taste *, Menü), 0 =
//kein rekursives Aufklappen. Link-Kreise werden je Durchgang nach einer Ebene
//nicht weiter geöffnet, sonst endet es nie.
static gint rekursiv_aufklappen = 0;

static gboolean zond_treeview_test_expand_row(GtkTreeView *tree_view,
		GtkTreeIter *iter, GtkTreePath *path, gpointer data) {
	GtkTreeModel *model = NULL;
	GtkTreeIter cur = *iter;
	GtkTreeIter up = { 0 };
	gint node_id = 0;
	gint tiefe = gtk_tree_path_get_depth(path);

	if (!zond_tree_store_link_is_unloaded(iter))
		return FALSE;

	//Link vor dem Aufklappen laden, damit ein rekursives Aufklappen auch in
	//seine Kinder geht (GTK baut die Kinder erst nach diesem Signal auf)
	if (!rekursiv_aufklappen) {
		zond_tree_store_load_link(iter);

		return FALSE;
	}

	model = gtk_tree_view_get_model(tree_view);
	gtk_tree_model_get(model, iter, 2, &node_id, -1);

	//nur Vorfahren unterhalb der Startzeile dieses Durchgangs zählen: so wird
	//in jedem Durchgang gleich viel geöffnet (Startzeile plus eine Link-Ebene)
	while (--tiefe > rekursiv_aufklappen
			&& gtk_tree_model_iter_parent(model, &up, &cur)) {
		gint id = 0;

		gtk_tree_model_get(model, &up, 2, &id, -1);
		if (id == node_id)
			return TRUE;

		cur = up;
	}

	zond_tree_store_load_link(iter);

	return FALSE;
}

static void zond_treeview_expand_collapse_cursor_row(GtkTreeView *tree_view,
		gboolean logical, gboolean expand, gboolean open_all, gpointer data) {
	GtkTreePath *path = NULL;

	rekursiv_aufklappen = 0;
	if (expand && open_all) {
		gtk_tree_view_get_cursor(tree_view, &path, NULL);
		if (path) {
			rekursiv_aufklappen = gtk_tree_path_get_depth(path);
			gtk_tree_path_free(path);
		}
	}

	return;
}

static void zond_treeview_expand_collapse_cursor_row_after(
		GtkTreeView *tree_view, gboolean logical, gboolean expand,
		gboolean open_all, gpointer data) {
	rekursiv_aufklappen = 0;

	return;
}

void zond_treeview_expand_all(GtkTreeView *tv) {
	rekursiv_aufklappen = 1;
	gtk_tree_view_expand_all(tv);
	rekursiv_aufklappen = 0;

	return;
}

void zond_treeview_expand_row_rekursiv(GtkTreeView *tv, GtkTreePath *path) {
	rekursiv_aufklappen = gtk_tree_path_get_depth(path);
	gtk_tree_view_expand_row(tv, path, TRUE);
	rekursiv_aufklappen = 0;

	return;
}

static void zond_treeview_row_expanded(GtkTreeView *tree_view,
		GtkTreeIter *iter, GtkTreePath *path, gpointer data) {
	//link hat Kind das ist noch dummy: link laden
	if (zond_tree_store_link_is_unloaded(iter))
		zond_tree_store_load_link(iter);

	return;
}

static void zond_treeview_text_edited(SondTreeview *stv, GtkTreeIter *iter,
		gchar const *new_text) {
	gint rc = 0;
	GError *error = NULL;
	gint node_id = 0;

	ZondTreeview *ztv = ZOND_TREEVIEW(stv);

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(ztv)), iter, 2,
			&node_id, -1);

	rc = zond_dbase_update_node_text(
			ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id, new_text,
			&error);
	if (rc) {
		display_message(gtk_widget_get_toplevel(GTK_WIDGET(ztv)),
				"Knoten umbenennen nicht möglich\n\n", error->message, NULL);
		g_error_free(error);

		return;
	}

	zond_tree_store_set(iter, NULL, new_text, 0);

	return;
}

static void zond_treeview_render_node_text(GtkTreeViewColumn *column,
		GtkCellRenderer *renderer, GtkTreeModel *model, GtkTreeIter *iter,
		gpointer data) {
	gint rc = 0;
	gint node_id = 0;
	gchar *text = NULL;
	GError *error = NULL;

	ZondTreeview *ztv = (ZondTreeview*) data;
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (zond_tree_store_is_link(iter)) {
		gchar *label = NULL;
		gchar *markuptxt = NULL;

		// Retrieve the current label
		gtk_tree_model_get(model, iter, 1, &label, -1);

		/* label kann Nutzertext sein (Knoten umbenannt) und Zeichen wie
		 * '&' enthalten - ohne Escaping wirft gtk_cell_renderer das als
		 * ungültiges Pango-Markup weg (analog dem
		 * Tooltip-Fund in zond_treeview_query_tooltip()). */
		gchar *label_escaped = g_markup_escape_text(label, -1);
		g_free(label);

		markuptxt = g_strdup_printf("<i>%s</i>", label_escaped);
		g_free(label_escaped);

		if (zond_tree_store_get_link_head_nr(iter)) {
			markuptxt = add_string(g_strdup("<span foreground=\"purple\">"),
					markuptxt);
			markuptxt = add_string(markuptxt, g_strdup("</span>"));
		}

		g_object_set(renderer, "markup", markuptxt, NULL);
		g_free(markuptxt);
	}

	//Hintergrund icon rot wenn Text in textview
	gtk_tree_model_get(model, iter, 2, &node_id, -1);
	rc = zond_dbase_get_text(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
			node_id, &text, &error);
	if (rc) {
		gchar *text_label = NULL;
		text_label = g_strconcat("Fehler in treeviews_render_node_text -\n\n"
				"Bei Aufruf zond_dbase_get_text:\n", error->message, NULL);
		g_error_free(error);
		gtk_label_set_text(ztv_priv->zond->win.label_status, text_label);
		g_free(text_label);
		g_object_set(renderer, "background-set", FALSE, NULL);
	} else if (!text || !g_strcmp0(text, ""))
		g_object_set(renderer, "background-set", FALSE, NULL);
	else
		g_object_set(renderer, "background-set", TRUE, NULL);

	g_free(text);

	return;
}

static void zond_treeview_finalize(GObject *object) {
	ZondTreeviewPrivate *ztv_priv =
			zond_treeview_get_instance_private(ZOND_TREEVIEW(object));

	g_clear_pointer(&ztv_priv->seadrive_agg, g_hash_table_destroy);
	g_clear_pointer(&ztv_priv->index_agg, g_hash_table_destroy);

	G_OBJECT_CLASS(zond_treeview_parent_class)->finalize(object);
}

static void zond_treeview_class_init(ZondTreeviewClass *klass) {
	G_OBJECT_CLASS(klass)->finalize = zond_treeview_finalize;
	SOND_TREEVIEW_CLASS(klass)->render_text_cell =
			zond_treeview_render_node_text;
	SOND_TREEVIEW_CLASS(klass)->text_edited = zond_treeview_text_edited;

	SOND_TREEVIEW_CLASS(klass)->gmenu = g_menu_new();
	sond_treeview_add_base_menu(SOND_TREEVIEW_CLASS(klass)->gmenu);

	GMenu *gmenu = SOND_TREEVIEW_CLASS(klass)->gmenu;

	GMenu *sec_einf = g_menu_new();
	GMenu *sub_einf = g_menu_new();
	g_menu_append(sub_einf, "Gleiche Ebene", "stv.einf-ge");
	g_menu_append(sub_einf, "Unterebene",    "stv.einf-up");
	g_menu_append_submenu(sec_einf, "Punkt einf\u00fcgen", G_MENU_MODEL(sub_einf));
	g_object_unref(sub_einf);
	g_menu_prepend_section(gmenu, NULL, G_MENU_MODEL(sec_einf));
	g_object_unref(sec_einf);

	GMenu *sec_paste = g_menu_new();
	GMenu *sub_paste = g_menu_new();
	g_menu_append(sub_paste, "Gleiche Ebene", "stv.paste-ge");
	g_menu_append(sub_paste, "Unterebene",    "stv.paste-up");
	g_menu_append_submenu(sec_paste, "Einf\u00fcgen", G_MENU_MODEL(sub_paste));
	g_object_unref(sub_paste);
	GMenu *sub_paste_link = g_menu_new();
	g_menu_append(sub_paste_link, "Gleiche Ebene", "stv.paste-link-ge");
	g_menu_append(sub_paste_link, "Unterebene",    "stv.paste-link-up");
	g_menu_append_submenu(sec_paste, "Als Link einf\u00fcgen", G_MENU_MODEL(sub_paste_link));
	g_object_unref(sub_paste_link);
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_paste));
	g_object_unref(sec_paste);

	GMenu *sec_edit = g_menu_new();
	g_menu_append(sec_edit, "L\u00f6schen",            "stv.loeschen");
	g_menu_append(sec_edit, "Anbindung entfernen", "stv.anb-entf");
	g_menu_append(sec_edit, "Zu Ursprung springen","stv.jump");
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_edit));
	g_object_unref(sec_edit);

	/* "Index"-Untermenü: analog zum Hauptmenü (headerbar.c: "Projekt >
	 * Index > Erstellen/Durchsuchen"), hier aber - wie bei "SeaDrive" im
	 * Kontextmenü unten - bewusst nur "Auswahl" je Aktion, kein "Gesamtes
	 * Projekt" (gleiche Menüstruktur wie bei SeaDrive). Die Aktionen sind lokale
	 * stv.-Actions (s. zond_treeview_action_index_erstellen_auswahl/
	 * _indexsuche_auswahl unten), die den Baum als user_data haben und so wissen,
	 * ob BAUM_INHALT oder BAUM_AUSWERTUNG gemeint ist - eine gemeinsame win.-Action
	 * könnte das für zwei Bäume mit derselben (klassenweit geteilten)
	 * Menüstruktur nicht unterscheiden. */
	GMenu *sec_idx = g_menu_new();
	GMenu *sub_idx = g_menu_new();
	g_menu_append(sub_idx, "Erstellen",   "stv.index-erstellen-sel");
	g_menu_append(sub_idx, "Durchsuchen", "stv.indexsuche-sel");
	g_menu_append(sub_idx, "Löschen",     "stv.index-loeschen-sel");
	g_menu_append_submenu(sec_idx, "Index", G_MENU_MODEL(sub_idx));
	g_object_unref(sub_idx);
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_idx));
	g_object_unref(sec_idx);

	/* SeaDrive: eigenes Untermenü "SeaDrive" (damit klar ist, dass die drei
	 * Punkte zusammengehören), analog zu BAUM_FS (sond_treeviewfm.c) darin
	 * nur "Auswahl" - "Gesamtes Projekt" gibt es nur im Hauptmenü ("Projekt >
	 * SeaDrive", win.sd-*-all, headerbar.c), weil diese Aktion immer die ganze
	 * Projekt-Wurzel betrifft, unabhängig von der aktuellen Auswahl/dem
	 * Rechtsklick-Ziel, und daher nicht in ein Kontextmenü gehört.
	 * Menüpunkte werden ausgegraut, wenn das Projekt
	 * nicht auf einem SeaDrive-Pfad liegt, s. zond_treeview_seadrive_
	 * set_contextmenu_sensitive() (project.c). */
	GMenu *sec_sd = g_menu_new();
	GMenu *sub_sd = g_menu_new();
	g_menu_append(sub_sd, "Immer offline verfügbar",
			"stv.sd-pin-sel");
	g_menu_append(sub_sd, "Offline verfügbar aufheben",
			"stv.sd-unspec-sel");
	g_menu_append(sub_sd, "Cache leeren", "stv.sd-unpin-sel");
	g_menu_append_submenu(sec_sd, "SeaDrive", G_MENU_MODEL(sub_sd));
	g_object_unref(sub_sd);
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_sd));
	g_object_unref(sec_sd);

	/* Icon-Submenu: leer, wird bei erster Instanz befuellt */
	GMenu *sec_icon = g_menu_new();
	klass->gmenu_icons = g_menu_new();
	g_menu_append_submenu(sec_icon, "Icon \u00e4ndern", G_MENU_MODEL(klass->gmenu_icons));
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_icon));
	g_object_unref(sec_icon);

	GMenu *sec_oeffnen = g_menu_new();
	g_menu_append(sec_oeffnen, "Öffnen",        "stv.oeffnen(false)");
	g_menu_append(sec_oeffnen, "Öffnen mit",    "stv.oeffnen(true)");
	{
		GMenu *sub_neu = g_menu_new();

		g_menu_append(sub_neu, "Ganze Anbindung", "stv.oeffnen-neu('anbindung')");
		g_menu_append(sub_neu, "Auszug",          "stv.oeffnen-neu('auszug')");
		g_menu_append(sub_neu, "Nur Section",     "stv.oeffnen-neu('section')");
		g_menu_append_submenu(sec_oeffnen, "In neuem Fenster öffnen",
				G_MENU_MODEL(sub_neu));
		g_object_unref(sub_neu);
	}
	g_menu_append_section(gmenu, NULL, G_MENU_MODEL(sec_oeffnen));
	g_object_unref(sec_oeffnen);

	return;
}

static gboolean on_query_tooltip(GtkWidget  *widget,
                                  gint        x,
                                  gint        y,
                                  gboolean    keyboard_mode,
                                  GtkTooltip *tooltip,
                                  gpointer    data)
{
    GtkTreeView  *tree_view = GTK_TREE_VIEW(widget);
    GtkTreeModel *model;
    GtkTreeIter   iter;
    GtkTreePath  *path = NULL;
    gint          bx, by;
    gint node_id = 0;
    gchar* file_part = NULL;
    gchar* section = NULL;
    Anbindung anbindung = { 0 };
    gchar* anb_string = NULL;
    GError* error = NULL;
    gchar* markup = NULL;

    // Koordinaten umrechnen
    gtk_tree_view_convert_widget_to_bin_window_coords(tree_view, x, y, &bx, &by);

    // Row unter der Maus ermitteln
    if (!gtk_tree_view_get_path_at_pos(tree_view, bx, by, &path, NULL, NULL, NULL))
        return FALSE;

    model = gtk_tree_view_get_model(tree_view);
    gtk_tree_model_get_iter(model, &iter, path);
    gtk_tree_path_free(path);

	node_id = zond_treeview_get_filepart_and_section(
			ZOND_TREEVIEW(tree_view), &iter, &file_part, &section, &error);
	if (node_id == -1) {
		gchar *error_message_escaped =
				g_markup_escape_text(error->message, -1);
		markup = g_strdup_printf("Fehler: %s", error_message_escaped);
		g_free(error_message_escaped);
		g_error_free(error);

		gtk_tooltip_set_markup(tooltip, markup);
		g_free(markup);
	}
	else if (file_part) {
		if (section) {
			anbindung_parse_file_section(section, &anbindung);
			g_free(section);
			anb_string = anbindung_to_human_readable(&anbindung);
		}

		/* file_part/anb_string sind Dateipfad bzw. Anbindungstext und
		 * können Zeichen wie '&' enthalten - ohne Escaping bricht
		 * gtk_tooltip_set_markup() mit "Failed to set text ... from
	 * markup" ab und der Tooltip bleibt leer (z.B. bei der Datei
	 * "AdV Arrestanordnung - A&F GmbH.pdf"). */
		gchar *file_part_escaped = g_markup_escape_text(file_part, -1);
		g_free(file_part);

		// Markup zusammenbauen
		markup = g_strdup_printf("<small><tt>%s</tt></small>\n",
				file_part_escaped);
		g_free(file_part_escaped);

		if (anb_string) {
			gchar *anb_string_escaped =
					g_markup_escape_text(anb_string, -1);
			g_free(anb_string);
			markup = add_string(markup,
					g_strdup_printf("<small><tt>%s</tt></small>",
			anb_string_escaped));
			g_free(anb_string_escaped);
		}

		gtk_tooltip_set_markup(tooltip, markup);
	    g_free(markup);
	}
	else {
		//Strukturpunkt: SeaDrive-Zusammenfassung der Anbindungen darunter
		ZondSeadriveAgg agg = { 0 };

		if (!zond_treeview_seadrive_agg_get(ZOND_TREEVIEW(tree_view), &iter, &agg))
			return FALSE;

		markup = g_strdup_printf("<small>SeaDrive: %u Dateien, davon %u gepinnt "
				"und %u nur in der Cloud</small>", agg.total, agg.pinned,
				agg.offline);
		gtk_tooltip_set_markup(tooltip, markup);
		g_free(markup);
	}

    return TRUE;
}

/* Indizierungsstatus für das Overlay-Icon eines BAUM_INHALT/BAUM_AUSWERTUNG-
 * Knotens, ausgehend von bereits ermittelten file_part/section (s.
 * zond_treeview_get_filepart_and_section(), einzige Aufrufstelle ist
 * zond_treeview_render_icon() - ruft get_filepart_and_section() dort nur
 * EINMAL pro Zeile auf und nutzt das Ergebnis sowohl für dieses Index-
 * Badge als auch für das SeaDrive-Badge, statt für jedes einzeln erneut
 * dieselbe DB-Abfrage zu machen). file_part == NULL (reiner Gliederungs-/
 * Kategorieknoten) liefert NONE - kein Overlay. */
static SondIndexStatus zond_treeview_get_index_status_for_filepart(
		ZondTreeview *ztv, const gchar *file_part, const gchar *section) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	SondIndexCtx *index_ctx = NULL;
	gint von_seite = -1, bis_seite = -1;

	if (!file_part)
		return SOND_INDEX_STATUS_NONE;

	if (!ztv_priv->zond || !ztv_priv->zond->proj.wctx)
		return SOND_INDEX_STATUS_NONE;

	index_ctx = ztv_priv->zond->proj.wctx->index_ctx;
	if (!index_ctx)
		return SOND_INDEX_STATUS_NONE;

	/* angebundene E-Mail: Header + Inline-Teile */
	if (!section && !g_strcmp0(mime_from_extension(file_part), "message/rfc822"))
		return sond_index_nodes_message_status(index_ctx, file_part);

	if (section) {
		Anbindung anbindung = { 0 };

		anbindung_parse_file_section(section, &anbindung);
		//leere Section: ganze Datei
		if (!anbindung_is_empty(&anbindung)) {
			von_seite = anbindung.von.seite;
			bis_seite = anbindung_bis_seite(anbindung);
		}
	}

	return sond_index_nodes_status(index_ctx, file_part, von_seite, bis_seite);
}

/* SeaDrive-Badge (unten rechts) für einen BAUM_INHALT/BAUM_AUSWERTUNG-Knoten.
 * file_part ist ein zu BAUM_FS-root relativer Pfad, ggf. gefolgt von "//"
 * und einer internen Section (Anhang/ZIP-Eintrag/Seite) - Badges werden nur
 * für reale Dateien im Dateisystem geführt, deshalb nur der Teil vor einem
 * evtl. "//" verwendet. Nutzt denselben Ground-Truth-Hashtable-Lookup wie
 * BAUM_FS selbst (sond_treeviewfm_seadrive_get_file_badge()) - kein
 * zusätzlicher Dateizugriff nötig. */
static SondSeadriveBadge zond_treeview_get_seadrive_badge(ZondTreeview *ztv,
		const gchar *file_part) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	SondTreeviewFM *stvfm_fs = NULL;
	const gchar *root = NULL;
	const gchar *sep = NULL;
	gchar *rel = NULL;
	gchar *full_path = NULL;
	SondSeadriveBadge badge = SOND_SEADRIVE_BADGE_NONE;

	if (!file_part || !ztv_priv->zond || !ztv_priv->zond->trees.treeview[BAUM_FS])
		return SOND_SEADRIVE_BADGE_NONE;

	stvfm_fs = SOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS]);
	if (!sond_treeviewfm_is_seadrive_path(stvfm_fs))
		return SOND_SEADRIVE_BADGE_NONE;

	root = sond_treeviewfm_get_root(stvfm_fs);
	if (!root)
		return SOND_SEADRIVE_BADGE_NONE;

	sep = g_strstr_len(file_part, -1, "//");
	rel = sep ? g_strndup(file_part, sep - file_part) : g_strdup(file_part);

	full_path = g_strconcat(root, "/", rel, NULL);
	g_free(rel);

	badge = sond_treeviewfm_seadrive_get_file_badge(stvfm_fs, full_path);
	g_free(full_path);

	return badge;
}

/* Besucht die Knoten eines Zweigs. Pro Knoten wird func aufgerufen (model und iter gehören
 * zur Zeile): -1 = Fehler (Abbruch), 0 = in die Kinder absteigen, 1 = nicht absteigen.
 * Bei einer Link-Zeile wird in den Kindern des Originals (das eigentliche Ziel, ggf. in einem
 * anderen Store) weitergemacht, nicht in den gespiegelten: sie sind bei einer zugeklappten
 * Zeile noch nicht geladen, das Ergebnis soll nicht vom Aufklappen abhängen. visited
 * verhindert Endlosschleifen bei Link-Kreisen. ohne_start: func wird nicht für node selbst
 * aufgerufen, nur für die Nachkommen. */
typedef gint (*ZondTreeviewZweigFunc)(ZondTreeview *ztv, GtkTreeModel *model,
		GtkTreeIter *iter, gint node_id, gpointer data, GError **error);

static gint zond_treeview_zweig_walk(ZondTreeview *ztv, GtkTreeModel *model,
		GtkTreeIter *node, GHashTable *visited, gboolean ohne_start,
		ZondTreeviewZweigFunc func, gpointer data, GError **error) {
	GtkTreeIter start = *node;
	GtkTreeIter child = { 0 };
	GtkTreeModel *model_start = model;

	if (!ohne_start) {
		gint node_id = 0;
		gint rc = 0;

		gtk_tree_model_get(model, node, 2, &node_id, -1);
		rc = func(ztv, model, node, node_id, data, error);
		if (rc < 0)
			return -1;
		if (rc > 0)
			return 0;
	}

	if (zond_tree_store_is_link(&start)) {
		ZondTreeStore *store_target = NULL;

		zond_tree_store_get_iter_target(node, &start);
		if (g_hash_table_contains(visited, start.user_data))
			return 0;
		g_hash_table_add(visited, start.user_data);

		store_target = zond_tree_store_get_tree_store(&start);
		if (!store_target)
			return 0;
		model_start = GTK_TREE_MODEL(store_target);
	}

	if (!gtk_tree_model_iter_children(model_start, &child, &start))
		return 0;

	do {
		if (zond_treeview_zweig_walk(ztv, model_start, &child, visited, FALSE,
				func, data, error))
			return -1;
	} while (gtk_tree_model_iter_next(model_start, &child));

	return 0;
}

/* Wird für jede Anbindung (file_part, section) unter einem Strukturpunkt aufgerufen. */
typedef void (*ZondTreeviewAggFunc)(ZondTreeview *ztv, const gchar *file_part,
		const gchar *section, gpointer data);

typedef struct {
	ZondTreeviewAggFunc func;
	gpointer data;
} ZondTreeviewAggAdapter;

//Ein Knoten, dessen Anbindung sich nicht ermitteln lässt, zählt nicht und wird nicht betreten.
static gint zond_treeview_agg_besuchen(ZondTreeview *ztv, GtkTreeModel *model,
		GtkTreeIter *iter, gint node_id, gpointer data, GError **error) {
	ZondTreeviewAggAdapter *adapter = data;
	gchar *file_part = NULL;
	gchar *section = NULL;
	GError *error_node = NULL;

	if (zond_treeview_get_filepart_for_node(ztv, node_id, &file_part, &section,
			&error_node) == -1) {
		g_clear_error(&error_node);

		return 1;
	}

	if (file_part)
		adapter->func(ztv, file_part, section, adapter->data);
	g_free(file_part);
	g_free(section);

	return 0;
}

/* Läuft durch alle Knoten unter node (auch unter Anbindungen) und ruft func für jede
 * Anbindung auf. */
static void zond_treeview_agg_walk(ZondTreeview *ztv, GtkTreeModel *model,
		GtkTreeIter *node, GHashTable *visited, ZondTreeviewAggFunc func,
		gpointer data) {
	ZondTreeviewAggAdapter adapter = { func, data };

	zond_treeview_zweig_walk(ztv, model, node, visited, TRUE,
			zond_treeview_agg_besuchen, &adapter, NULL);
}

typedef struct {
	GHashTable *seen;
	ZondSeadriveAgg *agg;
} ZondSeadriveAggData;

/* SeaDrive: jede verschiedene Datei einmal zählen */
static void zond_treeview_seadrive_agg_count(ZondTreeview *ztv, const gchar *file_part,
		const gchar *section, gpointer data) {
	ZondSeadriveAggData *d = data;
	const gchar *sep = g_strstr_len(file_part, -1, "//");
	gchar *rel = sep ? g_strndup(file_part, sep - file_part) : g_strdup(file_part);

	if (!g_hash_table_contains(d->seen, rel)) {
		SondSeadriveBadge badge = zond_treeview_get_seadrive_badge(ztv, rel);

		d->agg->total++;
		if (badge == SOND_SEADRIVE_BADGE_PINNED || badge == SOND_SEADRIVE_BADGE_PENDING)
			d->agg->pinned++;
		else if (badge == SOND_SEADRIVE_BADGE_OFFLINE)
			d->agg->offline++;
		g_hash_table_add(d->seen, rel);
	} else
		g_free(rel);
}

/* Zusammenfassung für einen Strukturpunkt, aus dem Cache oder neu berechnet.
 * FALSE, wenn kein SeaDrive-Projekt oder keine Anbindung darunter. */
static gboolean zond_treeview_seadrive_agg_get(ZondTreeview *ztv,
		GtkTreeIter *iter, ZondSeadriveAgg *out) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(ztv));
	ZondSeadriveAgg *cached = NULL;
	gint node_id = 0;

	if (!ztv_priv->zond || !ztv_priv->zond->trees.treeview[BAUM_FS] ||
			!sond_treeviewfm_is_seadrive_path(
			SOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS])))
		return FALSE;

	gtk_tree_model_get(model, iter, 2, &node_id, -1);

	cached = g_hash_table_lookup(ztv_priv->seadrive_agg, GINT_TO_POINTER(node_id));
	if (!cached) {
		GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
				NULL);
		GHashTable *visited = g_hash_table_new(g_direct_hash, g_direct_equal);

		ZondSeadriveAggData data = { 0 };

		cached = g_new0(ZondSeadriveAgg, 1);
		data.seen = seen;
		data.agg = cached;
		g_hash_table_add(visited, iter->user_data);

		zond_treeview_agg_walk(ztv, model, iter, visited, zond_treeview_seadrive_agg_count,
				&data);
		g_hash_table_destroy(visited);
		g_hash_table_destroy(seen);
		g_hash_table_insert(ztv_priv->seadrive_agg, GINT_TO_POINTER(node_id),
				cached);
	}

	*out = *cached;

	return out->total > 0;
}

/* Wie bei einem Ordner im Dateibaum: grün, wenn alles gepinnt ist (auch wenn
 * noch nachgeladen wird), violett, wenn alles nur in der Cloud liegt, grau
 * bei Mischung; alles geladen aber nicht gepinnt: kein Badge. */
static SondSeadriveDirStatus zond_treeview_seadrive_agg_status(
		const ZondSeadriveAgg *agg) {
	if (agg->total == 0)
		return SOND_SEADRIVE_DIR_STATUS_NONE;
	if (agg->pinned == agg->total)
		return SOND_SEADRIVE_DIR_STATUS_FULL_HYDRATED_PINNED;
	if (agg->offline == agg->total)
		return SOND_SEADRIVE_DIR_STATUS_FULL_OFFLINE;
	if (agg->pinned == 0 && agg->offline == 0)
		return SOND_SEADRIVE_DIR_STATUS_NONE;

	return SOND_SEADRIVE_DIR_STATUS_MIXED;
}

typedef struct {
	guint full;    //Anbindungen vollständig indiziert
	guint partial; //Anbindungen teilweise indiziert
	guint open;    //indizierbare Anbindungen ohne Index
} ZondIndexAggCount;

/* Index: jede Anbindung für sich zählen; Dateien, die sich am Namen als nicht indizierbar
 * erkennen lassen, zählen nicht mit. */
static void zond_treeview_index_agg_count(ZondTreeview *ztv, const gchar *file_part,
		const gchar *section, gpointer data) {
	ZondIndexAggCount *count = data;

	if (sond_file_name_not_indexable(file_part))
		return;

	switch (zond_treeview_get_index_status_for_filepart(ztv, file_part, section)) {
	case SOND_INDEX_STATUS_FULL:
		count->full++;
		break;
	case SOND_INDEX_STATUS_PARTIAL:
		count->partial++;
		break;
	default:
		count->open++;
	}
}

/* Index-Status eines Strukturpunkts aus den Anbindungen darunter: nichts indiziert = kein Badge;
 * alles Indizierbare voll = voll; sonst teilweise. Das Ergebnis liegt im Zwischenspeicher, solange
 * sich weder der Baum noch die Index-DB ändern. */
static SondIndexStatus zond_treeview_index_agg_status(ZondTreeview *ztv,
		GtkTreeIter *iter) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(ztv));
	SondIndexCtx *index_ctx = NULL;
	ZondIndexAgg *cached = NULL;
	gint node_id = 0;
	gint changes = 0;

	if (!ztv_priv->zond || !ztv_priv->zond->proj.wctx)
		return SOND_INDEX_STATUS_NONE;

	index_ctx = ztv_priv->zond->proj.wctx->index_ctx;
	if (!index_ctx || !index_ctx->db)
		return SOND_INDEX_STATUS_NONE;

	gtk_tree_model_get(model, iter, 2, &node_id, -1);
	changes = sqlite3_total_changes(index_ctx->db);

	cached = g_hash_table_lookup(ztv_priv->index_agg, GINT_TO_POINTER(node_id));
	if (!cached || cached->changes != changes) {
		ZondIndexAggCount count = { 0 };
		GHashTable *visited = g_hash_table_new(g_direct_hash, g_direct_equal);

		g_hash_table_add(visited, iter->user_data);
		zond_treeview_agg_walk(ztv, model, iter, visited, zond_treeview_index_agg_count,
				&count);
		g_hash_table_destroy(visited);

		cached = g_new0(ZondIndexAgg, 1);
		cached->changes = changes;
		if (count.full + count.partial == 0)
			cached->status = SOND_INDEX_STATUS_NONE;
		else if (count.partial == 0 && count.open == 0)
			cached->status = SOND_INDEX_STATUS_FULL;
		else
			cached->status = SOND_INDEX_STATUS_PARTIAL;
		g_hash_table_insert(ztv_priv->index_agg, GINT_TO_POINTER(node_id), cached);
	}

	return cached->status;
}

void zond_treeview_seadrive_invalidate(ZondTreeview *ztv) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (ztv_priv->seadrive_agg)
		g_hash_table_remove_all(ztv_priv->seadrive_agg);
	if (ztv_priv->index_agg)
		g_hash_table_remove_all(ztv_priv->index_agg);
}

static void zond_treeview_render_icon(GtkTreeViewColumn *column,
		GtkCellRenderer *renderer, GtkTreeModel *model, GtkTreeIter *iter,
		gpointer data) {
	ZondTreeview *ztv = ZOND_TREEVIEW(data);
	gchar *icon_name = NULL;
	gchar *file_part = NULL;
	gchar *section = NULL;
	SondIndexStatus index_status = SOND_INDEX_STATUS_NONE;
	SondSeadriveBadge seadrive_badge = SOND_SEADRIVE_BADGE_NONE;
	SondSeadriveDirStatus agg_status = SOND_SEADRIVE_DIR_STATUS_NONE;
	SondIconOverlay overlays[2];
	guint n_overlays = 0;
	GdkPixbuf *index_pb = NULL;
	GdkPixbuf *seadrive_pb = NULL;
	gint overlay_px = MAX(sond_icon_util_renderer_get_size(renderer) / 2, 8);
	GError *local_error = NULL;

	gtk_tree_model_get(model, iter, 0, &icon_name, -1);

	if (zond_treeview_get_filepart_and_section(ztv, iter, &file_part, &section,
			&local_error) == -1) {
		LOG_WARN("%s: zond_treeview_get_filepart_and_section: %s", __func__,
				local_error->message);
		g_clear_error(&local_error);
	} else {
		index_status = zond_treeview_get_index_status_for_filepart(ztv,
				file_part, section);
		if (file_part)
			seadrive_badge = zond_treeview_get_seadrive_badge(ztv, file_part);
		else {
			ZondSeadriveAgg agg = { 0 };

			index_status = zond_treeview_index_agg_status(ztv, iter);
			if (zond_treeview_seadrive_agg_get(ztv, iter, &agg))
				agg_status = zond_treeview_seadrive_agg_status(&agg);
		}
	}
	g_free(file_part);
	g_free(section);

	if (index_status != SOND_INDEX_STATUS_NONE) {
		index_pb = sond_icon_util_status_badge_pixbuf(index_status, overlay_px);
		if (index_pb)
			overlays[n_overlays++] =
					(SondIconOverlay) { index_pb, SOND_ICON_CORNER_BOTTOM_LEFT };
	}

	if (seadrive_badge != SOND_SEADRIVE_BADGE_NONE)
		seadrive_pb = sond_icon_util_seadrive_badge_pixbuf(seadrive_badge,
				overlay_px);
	else if (agg_status != SOND_SEADRIVE_DIR_STATUS_NONE)
		seadrive_pb = sond_icon_util_seadrive_dir_badge_pixbuf(agg_status,
				overlay_px);
	if (seadrive_pb)
		overlays[n_overlays++] =
				(SondIconOverlay) { seadrive_pb, SOND_ICON_CORNER_BOTTOM_RIGHT };

	sond_icon_util_render_with_overlays(GTK_WIDGET(ztv), renderer, icon_name,
			overlays, n_overlays);

	if (index_pb) g_object_unref(index_pb);
	if (seadrive_pb) g_object_unref(seadrive_pb);
	g_free(icon_name);

	return;
}

/* Graut die "Auswahl"-SeaDrive-Menüpunkte im Kontextmenü von ztv ein/aus -
 * s. Doku in zond_treeview.h. */
void zond_treeview_seadrive_set_contextmenu_sensitive(ZondTreeview *ztv,
		gboolean sensitive) {
	GSimpleActionGroup *ag = sond_treeview_get_action_group(SOND_TREEVIEW(ztv));
	const gchar *names[] = { "sd-pin-sel", "sd-unspec-sel", "sd-unpin-sel" };

	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		GAction *a = g_action_map_lookup_action(G_ACTION_MAP(ag), names[i]);
		if (a)
			g_simple_action_set_enabled(G_SIMPLE_ACTION(a), sensitive);
	}
}

/* Jede Änderung am Baum macht die zwischengespeicherten Aggregate ungültig */
static void zond_treeview_agg_row_changed(GtkTreeModel *model, GtkTreePath *path,
		GtkTreeIter *iter, gpointer data) {
	zond_treeview_seadrive_invalidate(ZOND_TREEVIEW(data));
}

static void zond_treeview_agg_row_deleted(GtkTreeModel *model, GtkTreePath *path,
		gpointer data) {
	zond_treeview_seadrive_invalidate(ZOND_TREEVIEW(data));
}

static void zond_treeview_init(ZondTreeview *ztv) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	//Tree-Model erzeugen und verbinden
	ZondTreeStore *tree_store = g_object_new( ZOND_TYPE_TREE_STORE, NULL);

	ztv_priv->seadrive_agg = g_hash_table_new_full(g_direct_hash, g_direct_equal,
			NULL, g_free);
	ztv_priv->index_agg = g_hash_table_new_full(g_direct_hash, g_direct_equal,
			NULL, g_free);
	g_signal_connect(tree_store, "row-inserted",
			G_CALLBACK(zond_treeview_agg_row_changed), ztv);
	g_signal_connect(tree_store, "row-changed",
			G_CALLBACK(zond_treeview_agg_row_changed), ztv);
	g_signal_connect(tree_store, "row-deleted",
			G_CALLBACK(zond_treeview_agg_row_deleted), ztv);

	gtk_tree_view_set_model(GTK_TREE_VIEW(ztv), GTK_TREE_MODEL(tree_store));
	g_object_unref(tree_store);

	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(ztv), FALSE);

	gtk_tree_view_column_set_cell_data_func(
			gtk_tree_view_get_column(GTK_TREE_VIEW(ztv), 0),
			sond_treeview_get_cell_renderer_icon(SOND_TREEVIEW(ztv)),
			zond_treeview_render_icon, ztv, NULL);
	gtk_tree_view_column_set_attributes(
			gtk_tree_view_get_column(GTK_TREE_VIEW(ztv), 0),
			sond_treeview_get_cell_renderer_text(SOND_TREEVIEW(ztv)), "text", 1,
			NULL);

	// Tooltip
	gtk_widget_set_has_tooltip(GTK_WIDGET(ztv), TRUE);
	g_signal_connect(ztv, "query-tooltip", G_CALLBACK(on_query_tooltip), NULL);

	// Spaltenbreite nach Expand/Collapse anpassen
	g_signal_connect(ztv, "row-expanded",
			G_CALLBACK(gtk_tree_view_columns_autosize), NULL);
	g_signal_connect(ztv, "row-collapsed",
			G_CALLBACK(gtk_tree_view_columns_autosize), NULL);

	return;
}

gint zond_treeview_get_anchor(Projekt *zond, gint baum, gboolean* child,
		GtkTreeIter *iter_cursor, GtkTreeIter *iter_anchor,
		gint *anchor_id, gboolean* in_link, GError **error) {
	GtkTreeIter iter_cursor_intern = { 0 };
	GtkTreeIter iter_anchor_intern = { 0 };
	gint head_nr = 0;

	if (!sond_treeview_get_cursor(zond->trees.treeview[baum],
			&iter_cursor_intern)) {
		//Trick, weil wir keinen gültigen iter übergeben können->
		//setzten stamp auf stamp des "richtigen" tree_stores und
		//user_data auf root_node
		ZondTreeStore *store = NULL;

		store =
				ZOND_TREE_STORE(
						gtk_tree_view_get_model( GTK_TREE_VIEW(zond->trees.treeview[baum]) ));

		if (iter_cursor) {
			iter_cursor->stamp = zond_tree_store_get_stamp(store);
			iter_cursor->user_data = zond_tree_store_get_root_node(store);
		}

		if (iter_anchor) {
			iter_anchor->stamp = zond_tree_store_get_stamp(store);
			iter_anchor->user_data = zond_tree_store_get_root_node(store);
		}

		if (anchor_id)
			*anchor_id = zond_tree_store_get_root(store);

		if (child)
			*child = TRUE;

		return 0;
	}

	if (*child) {
		if (zond_tree_store_is_link(&iter_cursor_intern)) {
			zond_tree_store_get_iter_target(&iter_cursor_intern,
					&iter_anchor_intern);
			if (in_link)
				*in_link = TRUE;
		} else
			iter_anchor_intern = iter_cursor_intern;
	}
	else {
		if (zond_tree_store_is_link(&iter_cursor_intern) && // ist link
				((head_nr =
						zond_tree_store_get_link_head_nr(&iter_cursor_intern)) <= 0)) { //und kein head-link
			zond_tree_store_get_iter_target(&iter_cursor_intern,
					&iter_anchor_intern);
			if (in_link)
				*in_link = TRUE;
		}
		else //wenn iter_cursor_intern kein link oder head-link
			iter_anchor_intern = iter_cursor_intern; //weil kein child: anchor = head
	}

	if (iter_cursor)
		*iter_cursor = iter_cursor_intern;

	if (iter_anchor)
		*iter_anchor = iter_anchor_intern;

	if (anchor_id) {
		if (head_nr <= 0) {
			gint rc = 0;

			gtk_tree_model_get(
					GTK_TREE_MODEL(
							zond_tree_store_get_tree_store(
									&iter_anchor_intern)), &iter_anchor_intern,
					2, anchor_id, -1);

			rc = zond_knoten_anker_pruefen(zond->proj.dbase_zond->zond_dbase_work,
					anchor_id, *child, error);
			if (rc == -1)
				return -1;
		} else
			*anchor_id = head_nr;
	}

	return 0;
}

static gint zond_treeview_insert_node(Projekt *zond, Baum baum, gboolean child,
		GError **error) {
	gint anchor_id = 0;
	gint node_id_new = 0;
	GtkTreeIter iter_cursor = { 0 };
	GtkTreeIter iter_anchor = { 0 };
	GtkTreeIter iter_new = { 0 };
	gboolean in_link = FALSE;
	gint rc = 0;

	if (baum != BAUM_INHALT && baum != BAUM_AUSWERTUNG) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0, "%s\nUng\u00fcltiger Baum: %d",
					__func__, (gint) baum);

		return -1;
	}

	rc = zond_treeview_get_anchor(zond, baum, &child, &iter_cursor,
			&iter_anchor, &anchor_id, &in_link, error);
	if (rc)
		return -1;

	if (!anchor_id)
		return 1; //Punkt darf nicht als Unterpunkt von Datei eingefügt werden
	else if (in_link)
		return 2; //Punkt darf nicht als Unterpunkt von Link eingefügt werden

	//Knoten in Datenbank einfügen
	rc = zond_knoten_neuer_punkt(zond->proj.dbase_zond->zond_dbase_work, anchor_id,
			child, zond->app.icon[ICON_NORMAL].icon_name, "Neuer Punkt", &node_id_new,
			error);
	if (rc)
		return -1;

	//Knoten in baum_inhalt einfuegen
	zond_tree_store_insert(&iter_anchor, child, &iter_new);

	//Standardinhalt setzen
	zond_tree_store_set(&iter_new, zond->app.icon[ICON_NORMAL].icon_name,
			"Neuer Punkt", node_id_new);

	if (child && !zond_tree_store_iter_is_root(&iter_cursor))
		sond_treeview_expand_row(zond->trees.treeview[baum], &iter_cursor);
	sond_treeview_set_cursor(zond->trees.treeview[baum], &iter_new);

	return 0;
}

gint zond_treeview_walk_tree(ZondTreeview *ztv, gboolean with_younger_siblings,
		gint node_id, GtkTreeIter *iter_anchor, gboolean child,
		GtkTreeIter *iter_inserted, gint anchor_id, gint *node_id_inserted,
		gint (*walk_tree)(ZondTreeview*, gint, GtkTreeIter*, gboolean,
				GtkTreeIter*, gint, gint*, GError**), GError **error) {
	gboolean first = TRUE;
	GtkTreeIter iter_first = { 0 };
	gint node_id_first = 0;
	GtkTreeIter iter_prev = { 0 };

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	//Geschwister in einer Schleife (jedes hinter dem vorigen), nur die Kinder rekursiv
	for (;;) {
		gint rc = 0;
		gint first_child = 0;
		gint node_id_new = 0;
		GtkTreeIter iter_new = { 0 };

		rc = walk_tree(ztv, node_id, iter_anchor, child, &iter_new, anchor_id,
				&node_id_new, error);
		if (rc)
			return -1;

		rc = zond_dbase_get_first_child(
				ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id,
				&first_child, error);
		if (rc)
			return -1;
		else if (first_child > 0) {
			rc = zond_treeview_walk_tree(ztv, TRUE, first_child, &iter_new,
					TRUE, NULL, node_id_new, NULL, walk_tree, error);
			if (rc)
				return -1;
		}

		if (first) {
			iter_first = iter_new;
			node_id_first = node_id_new;
			first = FALSE;
		}

		if (!with_younger_siblings)
			break;

		rc = zond_dbase_get_younger_sibling(
				ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id,
				&node_id, error);
		if (rc)
			return -1;
		if (node_id <= 0)
			break;

		iter_prev = iter_new;
		iter_anchor = &iter_prev;
		child = FALSE;
		anchor_id = node_id_new;
	}

	if (node_id_inserted)
		*node_id_inserted = node_id_first;
	if (iter_inserted)
		*iter_inserted = iter_first;

	return 0;
}

static gint zond_treeview_insert_file_parts(ZondTreeview *ztv, gint node_id,
		GtkTreeIter *iter, gboolean child, GtkTreeIter *iter_inserted,
		gint anchor_id, gint *node_id_inserted, GError **error) {
	gint rc = 0;
	gchar *icon_name = NULL;
	gchar *node_text = NULL;
	GtkTreeIter iter_new = { 0 };
	GtkTreeIter *iter_pdf_abschnitt = NULL;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	//Wenn Zweig schon vorhanden ist, weil etwa BAUM_INHALT_PDF_ABSCHNITT bestanden hat
	iter_pdf_abschnitt = zond_tree_store_get_iter_by_node_id(
			ZOND_TREE_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(ztv))),
			node_id);
	if (iter_pdf_abschnitt) {
		zond_tree_store_move_node(iter_pdf_abschnitt,
				ZOND_TREE_STORE(
						gtk_tree_view_get_model( GTK_TREE_VIEW(ztv_priv->zond->trees.treeview[BAUM_INHALT]) )),
				iter, child, iter_inserted);

		gtk_tree_iter_free(iter_pdf_abschnitt);

		return 0;
	}

	//Ansonsten Einfügen
	rc = zond_dbase_get_node(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
			node_id, NULL, NULL, NULL, NULL, &icon_name, &node_text, NULL,
			error);
	if (rc)
		return -1;

	zond_tree_store_insert(iter, child, &iter_new);
	zond_tree_store_set(&iter_new, icon_name, node_text, node_id);

	g_free(icon_name);
	g_free(node_text);

	if (iter_inserted)
		*iter_inserted = iter_new;

	return 0;
}

gint zond_treeview_insert_file_part_in_db(Projekt *zond, gchar const *file_part,
		gchar const *basename_item, gchar const *icon_name, gint *file_root,
		GError **error) {
	return zond_knoten_datei_wurzel_anlegen(zond->proj.dbase_zond->zond_dbase_work,
			file_part, basename_item, icon_name, file_root, error);
}

typedef struct {
	ZondTreeview *ztv;
	InfoWindow *info_window;
} ChildishCtx;

//Rückfrage, ob schon angebundene Teile der Datei hinzugezogen werden sollen
static gboolean zond_treeview_childish_frage(gpointer data) {
	ChildishCtx *ctx = data;
	gint resp = 0;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ctx->ztv);

	info_window_set_message(ctx->info_window, "...Abschnitt bereits angebunden");

	resp = abfrage_frage(ztv_priv->zond->win.app_window,
			"Mindestens ein Teil des PDF ist bereits angebunden",
			"Abschnitt hinzuziehen?", NULL);

	return resp == GTK_RESPONSE_YES;
}

static gint zond_treeview_remove_childish_anbindungen(ZondTreeview *ztv,
		InfoWindow *info_window, gint ID, gint *anchor_id, gboolean *child,
		Anbindung *anbindung, GError **error) {
	ChildishCtx ctx = { ztv, info_window };

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	return zond_knoten_untergeordnete_aufloesen(
			ztv_priv->zond->proj.dbase_zond->zond_dbase_work, ID, anchor_id, child,
			zond_treeview_childish_frage, &ctx, error);
}

/** Fehler: -1
 eingefügt: node_id
 nicht eingefügt, weil schon angebunden: 0 **/
/* Wichtig für das Verständnis dieser Funktion: Beim Anbinden einer Datei
 entstehen zwei unterschiedliche Knoten:
 1. Ein "Anker"-Knoten vom Typ BAUM_INHALT_FILE (Rückgabewert new_node_id
    unten), der ohne eigenen icon_name/node_text angelegt wird. Er dient
    ausschließlich dazu, im knoten-Baum eine Position (parent_ID/
    older_sibling_ID) an der Anbindungsstelle zu belegen - er wird selbst
    NIE im Treeview angezeigt.
 2. Die dauerhafte file_part-Zeile (ID_file_part), die unabhängig von der
    Anbindungsstelle existiert (ggf. schon vorher angelegt, falls die Datei
    an anderer Stelle bereits angebunden war) und deren icon_name/node_text
    tatsächlich im Treeview dargestellt werden (siehe
    zond_treeview_walk_tree/zond_treeview_insert_file_parts unten, das mit
    ID_file_part - nicht mit new_node_id - aufgerufen wird).
 Dadurch kann dieselbe Datei an mehreren Stellen im Baum eingehängt werden,
 ohne Name/Icon/Unterstruktur zu duplizieren. Für nachfolgende Geschwister
 (siehe Aufrufer) ist trotzdem new_node_id (der Anker) die relevante ID,
 weil older_sibling_ID/parent_ID sich auf den knoten-Baum beziehen, nicht
 auf die Anzeige. */
static gint zond_treeview_leaf_anbinden(ZondTreeview *ztv,
		GtkTreeIter *anchor_iter, gint anchor_id, gboolean child,
		SondTVFMItem* stvfm_item, InfoWindow *info_window,
		gint *zaehler, GError** error) {
	gint new_node_id = 0;
	GtkTreeIter iter_new = { 0 };
	g_autofree gchar *filepart = NULL;
	gchar const* section = NULL;
	gint ID_file_part = 0;
	gint rc = 0;
	SondFilePart *sfp = NULL;
	gchar* info_text = NULL;
	gboolean angebunden = FALSE;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);
	filepart = sond_file_part_get_filepart(sfp);
	section = sond_tvfm_item_get_path_or_section(stvfm_item);

	info_text = (section) ? g_strdup_printf("Anbindung Abschnitt '%s' in '%s'",
			section, filepart) : g_strdup_printf("Anbindung Datei '%s'",
			filepart);
	info_window_set_message(info_window, info_text);
	g_free(info_text);

	/* Ohne dies bleibt das Info-Window während der gesamten (bei vielen
	 * Dateien ggf. sehr langen) Anbinden-Operation komplett eingefroren -
	 * GTK zeichnet die oben per info_window_set_message() eingefügte
	 * Zeile erst, wenn die Hauptschleife wieder erreicht wird, was bei
	 * dieser synchronen, rekursiven Funktion sonst erst nach dem
	 * allerletzten Element passiert. Pumpt außerdem anstehende Events -
	 * insbesondere das "clicked"-Signal des Abbrechen-Buttons
	 * (cb_abbrechen_clicked -> gtk_dialog_response -> cb_info_window_
	 * response setzt info_window->cancel, gtk3/sond_info_window.c), das ohne diese Pumpe
	 * nie verarbeitet wird und der Button dadurch faktisch wirkungslos
	 * bleibt. Der eigentliche Abbruch erfolgt weiterhin über die
	 * bestehende Prüfung von *(info_window->cancel) am Anfang von
	 * zond_treeview_anbinden_rekursiv() (Aufrufer) - hier wird nur dafür
	 * gesorgt, dass das Setzen des Flags überhaupt eine Chance hat,
	 * rechtzeitig zu passieren. */
	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);

	{
		/* Für die synthetischen Marker-Knoten "Message"/"Pagetree" liefert dies den echten
		 * Dateinamen (in BAUM_FS bleibt die Anzeige unverändert); für alle anderen Knoten
		 * eine Kopie von display_name. */
		gchar *anbinden_label = sond_tvfm_item_get_anbinden_label(stvfm_item);

		rc = zond_knoten_datei_anlegen(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
				filepart, section, anbinden_label,
				sond_tvfm_item_get_icon_name(stvfm_item), &ID_file_part, &angebunden,
				error);
		g_free(anbinden_label);
	}
	if (rc == -1)
		return -1;
	else if (rc == 1)
		return 0; //Abschnitt einer Datei, die es nicht gibt: kann nicht sein

	if (angebunden) {
		gchar* message = NULL;

		message = g_strdup_printf("filepart '%s' bereits angebunden", filepart);
		info_window_set_message(info_window, message);
		g_free(message);

		return 0; //Wenn angebunden: nix machen
	}

	//etwaige untergeordnete Anbindungen heranholen, falls gewünscht
	rc = zond_treeview_remove_childish_anbindungen(ztv, info_window,
			ID_file_part, &anchor_id, &child, NULL, error);
	if (rc == -1)
		return -1;
	else if (rc == 1)
		return 0; //will nicht

	//Anker-Knoten: bewusst ohne icon_name/node_text/text - siehe Erklärung
	//im Funktionskommentar oben. Belegt nur die Position im knoten-Baum.
	if (zond_knoten_anbindung_einfuegen(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
			anchor_id, child, ID_file_part, &new_node_id, error))
		return -1;

	//Angezeigt wird ID_file_part (nicht new_node_id!) - dessen icon_name/
	//node_text sowie ggf. schon vorhandene Kinder (z.B. PDF-Abschnitte)
	//werden hier eingehängt. anchor_iter zeigt ggf. auf die Wurzel des
	//tree_store - das behandelt zond_tree_store_insert selbst korrekt.
	rc = zond_treeview_walk_tree(ztv, FALSE, ID_file_part,
			anchor_iter, child, &iter_new, 0,
			NULL, zond_treeview_insert_file_parts, error);
	if (rc == -1)
		return -1;

	*anchor_iter = iter_new;
	(*zaehler)++;

	return new_node_id;
}

/* Baut aus format (muss genau zwei %s enthalten - filepart und
 error->message) die Fehlermeldung, zeigt sie im info_window an und gibt
 error frei. Gemeinsamer Helper für die Fehlerpfade in
 zond_treeview_anbinden_rekursiv, die sich nur im Format-String
 unterscheiden. */
static void zond_treeview_anbinden_error_message(InfoWindow *info_window,
		SondTVFMItem *stvfm_item, gchar const *format, GError *error) {
	gchar *errmsg = NULL;
	gchar *filepart = NULL;
	SondFilePart *sfp = NULL;

	sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);
	filepart = sond_file_part_get_filepart(sfp);
	if (sond_error_is_cloud(error))
		errmsg = g_strdup_printf("%s - Download gescheitert",
				filepart ? filepart : "(kein Dateiname)");
	else
		errmsg = g_strdup_printf(format, filepart ? filepart : "(kein Dateiname)", error->message);
	g_free(filepart);
	g_error_free(error);
	info_window_set_message(info_window, errmsg);
	g_free(errmsg);

	return;
}

/* Rückt anchor_id/child für das nächste Geschwister-Element beim Anbinden
 * (Mehrfachauswahl im Dateiverzeichnis wie auch Verzeichnis-Rekursion) auf
 * das gerade eingefügte Element vor - aber nur, wenn wirklich etwas
 * eingefügt wurde (result > 0). result == 0 bedeutet "übersprungen, kein
 * Fehler" (z.B. Datei bereits anderweitig angebunden, s.
 * zond_treeview_leaf_anbinden) - in dem Fall muss der bisherige Ankerpunkt
 * unverändert bleiben, sonst würde das nächste Element mit anchor_id == 0
 * eingefügt (führt zu einem Knoten ohne gültigen Baum-Bezug, s.
 * zond_dbase_insert_node). result == -1 (abgebrochen) wird hier nicht
 * behandelt, das prüfen die Aufrufer weiterhin selbst. */
static void zond_treeview_anbinden_advance_anchor(gint *anchor_id,
		gboolean *child, gint result) {
	if (result > 0) {
		*anchor_id = result;
		*child = FALSE;
	}
}

/* Fortschritts-Callback für sond_tvfm_item_load_children() (SondTVFMProgress)
 * beim Anbinden - s. ausführlichen Kommentar in sond_treeviewfm.h. Pumpt
 * nur die GTK-Events (macht damit u.a. den Abbrechen-Button während des
 * ggf. langen Einlesens eines großen ZIP-Verzeichnisses wirksam), zeigt
 * bei text != NULL zusätzlich eine Meldung im InfoWindow an. Das eigentliche
 * Abbrechen prüft load_zip_dir selbst über progress->cancel
 * (== info_window->cancel), hier ist nichts weiter zu tun. */
static void zond_treeview_anbinden_progress(gpointer data, gchar const *text) {
	InfoWindow *info_window = (InfoWindow*) data;

	if (text)
		info_window_set_message(info_window, text);

	while (g_main_context_pending(NULL))
		g_main_context_iteration(NULL, FALSE);
}

static gint zond_treeview_anbinden_rekursiv(ZondTreeview*, GtkTreeIter*, gint,
		gboolean, SondTVFMItem*, InfoWindow*, gint*, gboolean*);

/*  Fehler: werden im info_window angezeigt
 **  ansonsten: Id des zunächst erzeugten Knotens (auch bei einem Verzeichnis,
 **  dessen Kinder nicht geladen werden konnten: das leere Verzeichnis bleibt)  */
static gint zond_treeview_anbinden_item(ZondTreeview *ztv,
		GtkTreeIter *anchor_iter, gint anchor_id, gboolean child, SondTVFMItem *stvfm_item,
		InfoWindow *info_window, gint *zaehler, gboolean* dir_inserted) {
	gint new_node_id = 0;
	GError* error = NULL;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (*(info_window->cancel))
		return -1;

	if (sond_tvfm_item_get_item_type(stvfm_item) == SOND_TVFM_ITEM_TYPE_LEAF ||
			sond_tvfm_item_get_item_type(stvfm_item) == SOND_TVFM_ITEM_TYPE_LEAF_SECTION) {
		new_node_id = zond_treeview_leaf_anbinden(ztv, anchor_iter, anchor_id, child,
				stvfm_item, info_window, zaehler, &error);

		if (new_node_id == -1) {
			zond_treeview_anbinden_error_message(info_window, stvfm_item,
					"Fehler Anbindung filepart '%s':\n%s", error);

			return 0;
		}
	}
	else { //SOND_TVFM_ITEM_TYPE_DIR!
		gchar const* basename = NULL;
		GPtrArray* arr_children = NULL;
		gchar const* icon_name = NULL;
		gchar *text = 0;
		GtkTreeIter iter_new = { 0 };
		gint rc = 0;
		gint anchor_id_dir = 0;
		gint anchor_id_child = 0;
		gboolean child_anchor = TRUE;

		//icon_name ermitteln
		if (SOND_IS_FILE_PART_PDF(sond_tvfm_item_get_sond_file_part(stvfm_item)))
			icon_name = "pdf-folder";
		else if (SOND_IS_FILE_PART_ZIP(sond_tvfm_item_get_sond_file_part(stvfm_item)))
			if (!sond_tvfm_item_get_path_or_section(stvfm_item))
				icon_name = "package-x-generic";
			else
				icon_name = "folder";
		else if (SOND_IS_FILE_PART_GMESSAGE(sond_tvfm_item_get_sond_file_part(stvfm_item))) {
			if (!sond_tvfm_item_get_path_or_section(stvfm_item))
				icon_name = "mail-read";
			else
				icon_name = "folder";
		}
		else
			icon_name = "folder";

		basename = sond_tvfm_item_get_display_name(stvfm_item);

		rc = zond_knoten_neuer_punkt(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
				anchor_id, child, icon_name, basename, &anchor_id_dir, &error);
		if (rc) {
			zond_treeview_anbinden_error_message(info_window, stvfm_item,
					"Fehler Anbindung filepart '%s':\n%s", error);

			return 0;
		}

		//anchor_iter zeigt ggf. auf die (unsichtbare) Wurzel des tree_store
		//(nichts ausgewählt, siehe zond_treeview_get_anchor) - das behandelt
		//zond_tree_store_insert selbst korrekt.
		zond_tree_store_insert(anchor_iter, child, &iter_new);
		*anchor_iter = iter_new;
		*dir_inserted = TRUE;

		//Standardinhalt setzen
		zond_tree_store_set(&iter_new, icon_name, basename, anchor_id_dir);

		text = g_strconcat("Verzeichnis eingefügt: ", basename, NULL);
		info_window_set_message(info_window, text);
		g_free(text);

		/* s. ausführlichen Kommentar bei der analogen Stelle in
		 * zond_treeview_leaf_anbinden() weiter oben - gleicher Grund
		 * (Sichtbarkeit + Abbrechen-Button). */
		while (g_main_context_pending(NULL))
			g_main_context_iteration(NULL, FALSE);

		{
			SondTVFMProgress progress = { info_window->cancel,
					zond_treeview_anbinden_progress, info_window };

			rc = sond_tvfm_item_load_children(stvfm_item, &arr_children,
					&progress, &error);
		}
		if (rc) {
			zond_treeview_anbinden_error_message(info_window, stvfm_item,
					"Kinder von filepart '%s' konnten nicht geladen werden:\n%s",
					error);

			//das leere Verzeichnis steht schon in DB und Baum (anchor_iter): der
			//Anker muss darauf vorrücken, sonst läuft die Reihenfolge auseinander
			return anchor_id_dir;
		}

		anchor_id_child = anchor_id_dir; //wird in Schleife für Kinder verwendet
		for (guint i = 0; i < arr_children->len; i++) {
			SondTVFMItem* stvfm_item_child = NULL;

			stvfm_item_child = g_ptr_array_index(arr_children, i);

			new_node_id = zond_treeview_anbinden_rekursiv(ztv, &iter_new, anchor_id_child,
					child_anchor, stvfm_item_child, info_window, zaehler, dir_inserted);
			if (new_node_id == -1) //abgebrochen
				break;

			zond_treeview_anbinden_advance_anchor(&anchor_id_child, &child_anchor,
					new_node_id);
		}

		new_node_id = anchor_id_dir; //wird zurückgegeben

		g_ptr_array_unref(arr_children);
	}

	return new_node_id;
}

/* TRUE für ein gesperrtes Element, bei dem vor dem Anbinden das Passwort
 * gebraucht wird, weil es ein Container sein kann und beim Anbinden gelesen
 * werden muss: eine PDF mit eigenem Passwort oder ein verschlüsselter
 * ZIP-Eintrag, der nach seiner Endung PDF, ZIP oder E-Mail ist. Alle anderen
 * gesperrten Elemente (Text, Bild, Office ...) werden ohne Passwort als Blatt
 * angebunden - dafür muss ihr Inhalt nicht gelesen werden. */
static gboolean zond_treeview_anbinden_locked_container(SondFilePart *sfp) {
	gchar const *mime = NULL;

	if (!sond_file_part_needs_unlock(sfp))
		return FALSE;

	if (SOND_IS_FILE_PART_PDF(sfp))
		return TRUE;

	if (!sond_file_part_is_placeholder(sfp))
		return FALSE;

	mime = mime_from_extension(sond_file_part_get_path(sfp));

	return mime && (!g_strcmp0(mime, "application/pdf") ||
			!g_strcmp0(mime, "application/zip") ||
			!g_strcmp0(mime, "message/rfc822"));
}

#ifdef _WIN32
/* TRUE, wenn die zum Element gehörende Datei auf SeaDrive liegt und noch
 * nicht (vollständig) geladen ist. Für Elemente in Containern zählt die
 * oberste Datei. Solche Elemente werden nicht angebunden: erst laden (Doppelklick),
 * dann sieht man, was man anbindet (Anhänge, Mimeparts). */
static gboolean zond_treeview_anbinden_nicht_geladen(ZondTreeview *ztv,
		SondTVFMItem *stvfm_item) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	SondTreeviewFM *stvfm_fs = NULL;
	SondFilePart *sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);
	SondFilePart *parent = NULL;
	gchar const *root_dir = NULL;
	g_autofree gchar *full_path = NULL;

	if (!sfp || !ztv_priv->zond->trees.treeview[BAUM_FS])
		return FALSE;

	stvfm_fs = SOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS]);
	if (!sond_treeviewfm_is_seadrive_path(stvfm_fs))
		return FALSE;

	while ((parent = sond_file_part_get_parent(sfp)))
		sfp = parent;

	root_dir = sond_treeviewfm_get_root(stvfm_fs);
	if (!root_dir || !sond_file_part_get_path(sfp))
		return FALSE;

	full_path = g_strconcat(root_dir, "/", sond_file_part_get_path(sfp), NULL);

	return sond_seadrive_needs_hydration(full_path);
}
#endif

/*  Fehler: werden im info_window angezeigt
 **  ansonsten: Id des zunächst erzeugten Knotens
 **  -1: Abbruch (Abbrechen-Knopf des Info-Fensters oder des Passwortdialogs)
 **
 ** Entsperrt einen gesperrten Container zuerst (Passwortdialog). Überspringt
 ** der Nutzer, wird das Element nicht angebunden und der Anker rückt nicht
 ** vor (Rückgabe 0). */
static gint zond_treeview_anbinden_rekursiv(ZondTreeview *ztv,
		GtkTreeIter *anchor_iter, gint anchor_id, gboolean child, SondTVFMItem *stvfm_item,
		InfoWindow *info_window, gint *zaehler, gboolean* dir_inserted) {
	SondFilePart *sfp = NULL;
	SondFilePart *sfp_new = NULL;
	SondTVFMItem *stvfm_item_new = NULL;
	gint ret = 0;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (*(info_window->cancel))
		return -1;

	sfp = sond_tvfm_item_get_sond_file_part(stvfm_item);

#ifdef _WIN32
	//nicht geladene SeaDrive-Datei: nicht anbinden, Anker bleibt
	if (zond_treeview_anbinden_nicht_geladen(ztv, stvfm_item)) {
		gchar *filepart = sond_file_part_get_filepart(sfp);
		gchar *text = g_strdup_printf(
				"'%s' - nicht geladen: erst per Doppelklick laden, dann anbinden",
				filepart);

		info_window_set_message(info_window, text);
		g_free(text);
		g_free(filepart);

		return 0;
	}
#endif

	if (sfp && !sond_tvfm_item_get_path_or_section(stvfm_item) &&
			zond_treeview_anbinden_locked_container(sfp)) {
		GError *error = NULL;
		gchar *filepart = sond_file_part_get_filepart(sfp);
		gchar *text = NULL;

		sfp_new = sond_file_part_unlock(sfp, &error);
		if (!sfp_new) {
			if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
				gboolean abbrechen = (sond_password_last_result() ==
						SOND_PROMPT_CANCEL);

				text = g_strdup_printf(abbrechen ?
						"'%s': Passwort nicht eingegeben - Anbinden abgebrochen" :
						"'%s': Passwort nicht eingegeben - nicht angebunden",
						filepart);
				info_window_set_message(info_window, text);
				g_free(text);
				g_clear_error(&error);
				g_free(filepart);

				if (abbrechen) {
					*(info_window->cancel) = 1;

					return -1;
				}

				return 0; //übersprungen, Anker bleibt
			}

			g_free(filepart);
			zond_treeview_anbinden_error_message(info_window, stvfm_item,
					"Fehler Anbindung filepart '%s':\n%s", error);

			return 0;
		}
		g_free(filepart);

		//Element mit dem echten Typ (ggf. Container mit Kindern); im Dateibaum
		//dieselbe Anpassung
		stvfm_item_new = sond_tvfm_item_create(
				sond_tvfm_item_get_stvfm(stvfm_item), sfp_new, NULL);
		stvfm_item = stvfm_item_new;
		for (SondFilePart *part = sfp_new; part;
				part = sond_file_part_get_parent(part))
			sond_treeviewfm_refresh_file_part(
					SOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS]), part);
	}

	ret = zond_treeview_anbinden_item(ztv, anchor_iter, anchor_id, child,
			stvfm_item, info_window, zaehler, dir_inserted);

	if (stvfm_item_new)
		g_object_unref(stvfm_item_new);
	if (sfp_new)
		g_object_unref(sfp_new);

	return ret;
}

typedef struct {
	ZondTreeview *ztv;
	gint anchor_id;
	GtkTreeIter anchor_iter;
	gboolean child;
	gint zaehler;
	gboolean dir_inserted;
	InfoWindow *info_window;
} SSelectionAnbinden;

static gint zond_treeview_clipboard_anbinden_foreach(SondTreeview *stv,
		GtkTreeIter *iter, gpointer data, GError **error) {
	SondTVFMItem* stvfm_item = NULL;
	gint rc = 0;

	SSelectionAnbinden *s_selection = (SSelectionAnbinden*) data;

	//SondFilePart im ZondTreeviewFM holen
	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(stv)), iter, 0,
			&stvfm_item, -1);

	rc = zond_treeview_anbinden_rekursiv(s_selection->ztv,
			&s_selection->anchor_iter, s_selection->anchor_id,
			s_selection->child, stvfm_item, s_selection->info_window,
			&s_selection->zaehler, &s_selection->dir_inserted);
	g_object_unref(stvfm_item);
	if (rc == -1) //Kein Fehler, Cancel gedrückt!
		return 1; //sond_treeview_..._foreach bricht dann ab

	zond_treeview_anbinden_advance_anchor(&s_selection->anchor_id,
			&s_selection->child, rc);

	return 0;
}

/* Nach einem Rollback stimmen die Bäume nicht mehr mit der DB überein, weil sie
 * schon vor dem commit geändert wurden. Beide Projektbäume werden neu geladen,
 * BAUM_INHALT zuerst: die Links in BAUM_AUSWERTUNG zeigen in dessen Store.
 * Aufklappzustand und Cursor gehen verloren; der Dateibaum wird nicht neu geladen.
 * Meldung im info_window, sonst im Dialog. */
static void zond_treeview_nach_rollback(Projekt *zond, InfoWindow *info_window) {
	GError *error = NULL;
	gchar const *text = "Die Ansicht wurde aus der Datenbank neu geladen";

	for (gint baum = BAUM_INHALT; baum <= BAUM_AUSWERTUNG; baum++) {
		if (zond_treeview_load_baum(ZOND_TREEVIEW(zond->trees.treeview[baum]),
				&error)) {
			text = error->message;
			break;
		}
	}

	if (info_window)
		info_window_set_message(info_window, text);
	else
		display_message(zond->win.app_window, text, NULL);
	g_clear_error(&error);

	return;
}

static void zond_treeview_clipboard_anbinden(Projekt *zond, gint anchor_id,
		GtkTreeIter *anchor_iter, gboolean child, InfoWindow *info_window) {
	SSelectionAnbinden s_selection = { 0 };
	GError *error = NULL;
	gint rc = 0;
	gchar *text = NULL;

	s_selection.ztv = ZOND_TREEVIEW(zond->trees.treeview[BAUM_INHALT]);
	s_selection.anchor_id = anchor_id;
	s_selection.anchor_iter = *anchor_iter;
	s_selection.child = child;
	s_selection.zaehler = 0;
	s_selection.dir_inserted = FALSE;
	s_selection.info_window = info_window;

	/* Die ganze Anbinden-Operation in EINER Transaktion: ohne das
	 * committet jeder einzelne zond_dbase_insert_node()-Aufruf (SAVEPOINT/
	 * RELEASE) für sich - bei dem hier erzwungenen journal_mode
	 * (DELETE/TRUNCATE/PERSIST, nicht WAL) und synchronous=FULL (nötig für
	 * atomare Mehrdatei-Transaktionen per ATTACH, s.
	 * zond_dbase_check_journal_settings()) bedeutet das einen echten
	 * fsync() PRO Knoten. Bei mehreren tausend Dateien macht allein das
	 * den Löwenanteil der Laufzeit aus (gemessen: 2000 Dateien ~30s).
	 * Mit einer Transaktion: ein einziger fsync für
	 * die ganze Operation - analog zum bestehenden Muster in
	 * zond_treeview_clipboard_kopieren_foreach(). */
	rc = zond_dbase_begin(zond->proj.dbase_zond->zond_dbase_work, &error);
	if (rc) {
		text = g_strdup_printf("Transaktion konnte nicht gestartet werden:\n%s",
				error->message);
		info_window_set_message(info_window, text);
		g_free(text);
		g_error_free(error);

		return;
	}

	//Passwortabfragen dieser Aktion: Überspringen/Alle überspringen/Abbrechen
	sond_password_action_begin(TRUE);
	rc = sond_treeview_clipboard_foreach(
			zond_treeview_clipboard_anbinden_foreach, &s_selection, &error);
	sond_password_action_end();

	/* rc == 1 (Nutzer-Abbruch) ist kein Fehler - bereits eingefügte Knoten
	 * sollen wie bisher (ohne Transaktion) erhalten bleiben, daher trotzdem
	 * committen. rc == -1 (echter Fehler) kommt hier praktisch nicht vor,
	 * da zond_treeview_anbinden_rekursiv() Fehler pro Knoten selbst
	 * abfängt/meldet und weitermacht - zur Sicherheit trotzdem
	 * behandelt. */
	if (rc == -1) {
		zond_dbase_rollback(zond->proj.dbase_zond->zond_dbase_work, NULL);
		if (error) {
			text = g_strdup_printf("Fehler beim Anbinden:\n%s", error->message);
			info_window_set_message(info_window, text);
			g_free(text);
			g_error_free(error);
		}
		zond_treeview_nach_rollback(zond, info_window);

		return;
	}

	rc = zond_dbase_commit(zond->proj.dbase_zond->zond_dbase_work, &error);
	if (rc) {
		text = g_strdup_printf("Transaktion konnte nicht abgeschlossen werden:\n%s",
				error->message);
		info_window_set_message(info_window, text);
		g_free(text);
		g_error_free(error);
		zond_dbase_rollback(zond->proj.dbase_zond->zond_dbase_work, NULL);
		zond_treeview_nach_rollback(zond, info_window);

		return;
	}

	if (s_selection.zaehler || s_selection.dir_inserted) {
		sond_treeview_expand_to_row(zond->trees.treeview[BAUM_INHALT],
				&s_selection.anchor_iter);
		sond_treeview_set_cursor(zond->trees.treeview[BAUM_INHALT],
				&s_selection.anchor_iter);
	}

	text = g_strdup_printf("%i Anbindungen eingefügt",
			s_selection.zaehler);
	info_window_set_message(info_window, text);
	g_free(text);

	return;
}

typedef struct {
	Projekt *zond;
	GtkTreeIter *iter_anchor;
	gboolean child;
	gint anchor_id;
} SSelection;

static gint zond_treeview_clipboard_verschieben_foreach(SondTreeview *tree_view,
		GtkTreeIter *iter_src, gpointer data, GError **error) {
	gint node_id = 0;
	gint moved_id = 0;
	gint rc = 0;
	GtkTreeIter iter_new = { 0 };

	SSelection *s_selection = (SSelection*) data;

	//soll link verschoben werden? Nur wenn head
	if (zond_tree_store_is_link(iter_src)) {
		//nur packen, wenn head
		if ((node_id = zond_tree_store_get_link_head_nr(iter_src)) <= 0)
			return 0;
	} else
		gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(tree_view)),
				iter_src, 2, &node_id, -1);

	rc = zond_knoten_verschieben(s_selection->zond->proj.dbase_zond->zond_dbase_work,
			node_id,
			zond_tree_store_get_root(zond_tree_store_get_tree_store(iter_src)) == BAUM_INHALT,
			s_selection->anchor_id, s_selection->child, &moved_id, error);
	if (rc == -1)
		return -1;
	else if (rc == 1) //nicht angebundener FILE_PART: bleibt, wo er ist
		return 0;

	zond_tree_store_move_node(iter_src,
			zond_tree_store_get_tree_store(s_selection->iter_anchor),
			s_selection->iter_anchor, s_selection->child, &iter_new);

	s_selection->child = FALSE;
	*(s_selection->iter_anchor) = iter_new;
	s_selection->anchor_id = moved_id;

	return 0;
}

static gint zond_treeview_clipboard_verschieben(Projekt *zond, Baum baum,
		gboolean child, GtkTreeIter *iter_cursor, GtkTreeIter *iter_anchor,
		gint anchor_id, GError **error) {
	gint rc = 0;
	Clipboard *clipboard = NULL;

	SSelection s_selection = { zond, iter_anchor, child, anchor_id };

	clipboard =
			((SondTreeviewClass*) g_type_class_peek( SOND_TYPE_TREEVIEW))->clipboard;

	if (zond_tree_store_get_tree_store(
			iter_cursor) !=
			ZOND_TREE_STORE(gtk_tree_view_get_model( GTK_TREE_VIEW(clipboard->tree_view) )))
		return 0;

	rc = sond_treeview_clipboard_foreach(
			zond_treeview_clipboard_verschieben_foreach, &s_selection, error);
	if (rc == -1)
		return -1;

			//Alte Auswahl löschen
	if (clipboard->arr_ref->len > 0)
		g_ptr_array_remove_range(clipboard->arr_ref, 0,
				clipboard->arr_ref->len);

	gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[baum]));

	if (child && !zond_tree_store_iter_is_root(iter_cursor))
		sond_treeview_expand_to_row(zond->trees.treeview[baum],
				s_selection.iter_anchor);
	sond_treeview_set_cursor(zond->trees.treeview[baum],
			s_selection.iter_anchor);

	return 0;
}

gint zond_treeview_copy_node_to_baum_auswertung(ZondTreeview *ztv, gint node_id,
		GtkTreeIter *iter, gboolean child, GtkTreeIter *iter_inserted,
		gint anchor_id, gint *node_id_inserted, GError **error) {
	ZondKopie kopie = { 0 };
	gint erstes_kind = 0;
	gint node_id_new = 0;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	ZondDBase *dbase = ztv_priv->zond->proj.dbase_zond->zond_dbase_work;

	if (zond_knoten_kopie_vorbereiten(dbase, node_id, &kopie, error))
		return -1;

	if (kopie.type == ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_LINK) {
		GtkTreeIter *iter_target = NULL;

		iter_target = zond_tree_store_get_iter_by_node_id(
				ZOND_TREE_STORE(gtk_tree_view_get_model(
						GTK_TREE_VIEW(ztv_priv->zond->trees.treeview[kopie.link_root]))),
				kopie.link);
		if (!iter_target) {
			if (error)
				*error = g_error_new(ZOND_ERROR, 0,
						"%s\nKein Iter für Link-Ziel %d ermittelt", __func__,
						kopie.link);
			zond_knoten_kopie_clear(&kopie);

			return -1;
		}

		if (zond_knoten_kopie_anlegen(dbase, &kopie, anchor_id, child, &node_id_new,
				error)) {
			gtk_tree_iter_free(iter_target);
			zond_knoten_kopie_clear(&kopie);

			return -1;
		}

		if (node_id_inserted)
			*node_id_inserted = node_id_new;

		zond_tree_store_insert_link(iter_target, node_id_new,
				zond_tree_store_get_tree_store(iter),
				zond_tree_store_iter_is_root(iter) ? NULL : iter, child,
				iter_inserted);

		gtk_tree_iter_free(iter_target);
		zond_knoten_kopie_clear(&kopie);

		return 0;
	}

	if (zond_knoten_kopie_anlegen(dbase, &kopie, anchor_id, child, &node_id_new, error)) {
		zond_knoten_kopie_clear(&kopie);

		return -1;
	}

	if (node_id_inserted)
		*node_id_inserted = node_id_new;

	zond_tree_store_insert(iter, child, iter_inserted);
	zond_tree_store_set(iter_inserted, kopie.icon_name, kopie.node_text, node_id_new);

	erstes_kind = kopie.erstes_kind;
	zond_knoten_kopie_clear(&kopie);

	//Kopie einer Anbindung: die Abschnitte der Datei mitkopieren
	if (erstes_kind > 0) {
		if (zond_treeview_walk_tree(ztv, TRUE, erstes_kind, iter_inserted, TRUE, NULL,
				node_id_new, NULL, zond_treeview_copy_node_to_baum_auswertung, error))
			return -1;
	}

	return 0;
}

static gint zond_treeview_clipboard_kopieren_foreach(SondTreeview *tree_view,
		GtkTreeIter *iter, gpointer data, GError **error) {
	gint rc = 0;
	gint node_id = 0;
	gint node_id_new = 0;
	GtkTreeIter iter_new = { 0 };

	SSelection *s_selection = (SSelection*) data;

	//soll durch etwaige links "hindurchgucken"
	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(tree_view)), iter,
			2, &node_id, -1);

	rc = zond_dbase_begin(s_selection->zond->proj.dbase_zond->zond_dbase_work, error);
	if (rc)
		return -1;

	rc = zond_treeview_walk_tree(
			ZOND_TREEVIEW(s_selection->zond->trees.treeview[BAUM_AUSWERTUNG]),
			FALSE, node_id, s_selection->iter_anchor, s_selection->child,
			&iter_new, s_selection->anchor_id, &node_id_new,
			zond_treeview_copy_node_to_baum_auswertung, error);
	if (rc)
		ERROR_ROLLBACK_Z(s_selection->zond->proj.dbase_zond->zond_dbase_work)

	rc = zond_dbase_commit(s_selection->zond->proj.dbase_zond->zond_dbase_work,
			error);
	if (rc)
		ERROR_ROLLBACK_Z(s_selection->zond->proj.dbase_zond->zond_dbase_work)

	s_selection->child = FALSE;
	*(s_selection->iter_anchor) = iter_new;
	s_selection->anchor_id = node_id_new;

	return 0;
}

static gint zond_treeview_clipboard_kopieren(Projekt *zond, Baum baum,
		gboolean child, GtkTreeIter *iter_cursor, GtkTreeIter *iter_anchor,
		gint anchor_id, GError **error) {
	SSelection s_selection = { zond, iter_anchor, child, anchor_id };

	if (zond_tree_store_get_tree_store(
			iter_cursor) ==
			ZOND_TREE_STORE(gtk_tree_view_get_model( GTK_TREE_VIEW(zond->trees.treeview[BAUM_AUSWERTUNG]) ))) {
		gint rc = 0;

		rc = sond_treeview_clipboard_foreach(
				zond_treeview_clipboard_kopieren_foreach, &s_selection, error);
		if (rc == -1)
			return -1;
	} else
		return 0;

	if (child && !zond_tree_store_iter_is_root(iter_cursor))
		sond_treeview_expand_to_row(zond->trees.treeview[baum],
				s_selection.iter_anchor);
	sond_treeview_set_cursor(zond->trees.treeview[baum],
			s_selection.iter_anchor);

	return 0;
}

static gint zond_treeview_paste_clipboard_as_link_foreach(
		SondTreeview *tree_view, GtkTreeIter *iter, gpointer data,
		GError **error) {
	gint node_id_new = 0;
	gint node_id = 0;
	GtkTreeIter iter_new = { 0 };

	SSelection *s_selection = (SSelection*) data;

	//soll durch etwaige links "hindurchgucken"
	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(tree_view)), iter,
			2, &node_id, -1);

	//node ID, auf den link zeigen soll
	if (zond_knoten_neuer_link(s_selection->zond->proj.dbase_zond->zond_dbase_work,
			s_selection->anchor_id, s_selection->child, node_id, &node_id_new, error))
		return -1;

	//zond_tree_store_insert_link() löst iter selbst intern auf den echten
	//Origin auf, falls iter (z.B. weil ein Link kopiert wurde) bereits auf
	//einen Link zeigt - verhindert Link auf Link, s. Kommentar dort.
	zond_tree_store_insert_link(iter, node_id_new,
			zond_tree_store_get_tree_store(s_selection->iter_anchor),
			(s_selection->anchor_id) ? s_selection->iter_anchor : NULL,
			s_selection->child, &iter_new);

	s_selection->anchor_id = node_id_new;
	s_selection->child = FALSE;
	*(s_selection->iter_anchor) = iter_new;

	return 0;
}

//Ziel ist immer BAUM_AUSWERTUNG
static gint zond_treeview_paste_clipboard_as_link(Projekt *zond, Baum baum,
		gboolean child, GtkTreeIter *iter_cursor, GtkTreeIter *iter_anchor,
		gint anchor_id, GError **error) {
	gint rc = 0;

	SSelection s_selection = { zond, iter_anchor, child, anchor_id };

	rc = sond_treeview_clipboard_foreach(
			zond_treeview_paste_clipboard_as_link_foreach, &s_selection,
			error);
	if (rc == -1)
		return -1;

	if (child && !zond_tree_store_iter_is_root(iter_cursor))
		sond_treeview_expand_row(zond->trees.treeview[baum], iter_cursor);
	sond_treeview_set_cursor(zond->trees.treeview[baum],
			s_selection.iter_anchor);

	return 0;
}

static gint zond_treeview_paste_clipboard(Projekt *zond, Baum baum,
		gboolean child, gboolean link, GError **error) {
	Clipboard *clipboard = NULL;
	GtkTreeIter iter_cursor = { 0, };
	GtkTreeIter iter_anchor = { 0 };
	gint anchor_id = 0;
	gboolean in_link = FALSE;
	gint rc = 0;
	gint cancel = 0;

	if (baum == KEIN_BAUM || baum == BAUM_FS)
		return 0;

	clipboard =
			((SondTreeviewClass*) g_type_class_peek( SOND_TYPE_TREEVIEW))->clipboard;

	//Wenn clipboard leer - ganz am Anfang oder nach Einfügen von Ausschneiden
	if (clipboard->arr_ref->len == 0)
		return 0;

	//ist der Baum, der markiert wurde, egal ob link zu anderem Baum oder nicht
	Baum baum_selection = (Baum) sond_treeview_get_id(clipboard->tree_view);

	//verhindern, daß in Zweig unterhalb eingefügt wird
	if (baum == baum_selection) {//wenn innerhalb des gleichen Baums
		if (sond_treeview_test_cursor_descendant(
				zond->trees.treeview[baum], child)) {
			if (error) *error = g_error_new(ZOND_ERROR, 0, "%s\n"
					"Unzulässiges Ziel: Abkömmling von einzufügendem Knoten", __func__);
			return -1;
		}
	}

	rc = zond_treeview_get_anchor(zond, baum, &child, &iter_cursor, &iter_anchor,
			&anchor_id, &in_link, error);
	if (rc)
		return -1;

	if (!anchor_id)
		return 1;
	else if (in_link)
		return 2;

	if (baum_selection == BAUM_FS) {
		InfoWindow *info_window = NULL;

		info_window = info_window_open(zond->win.app_window,
				&cancel, "Dateien anbinden");

		zond_treeview_clipboard_anbinden(zond, anchor_id,
				&iter_anchor, child, info_window);

		info_window_close(info_window);

		return 0;
	}

	if (clipboard->ausschneiden && !link) {
		gint rc = 0;

		rc = zond_treeview_clipboard_verschieben(zond, baum, child, &iter_cursor,
				&iter_anchor, anchor_id, error);
		if (rc == -1)
			return -1;
	} else if (!clipboard->ausschneiden && !link) {
		gint rc = 0;

		rc = zond_treeview_clipboard_kopieren(zond, baum, child, &iter_cursor,
				&iter_anchor, anchor_id, error);
		if (rc == -1)
			return -1;
	} else if (!clipboard->ausschneiden && link) {
		gint rc = 0;

		if (baum == BAUM_INHALT)
			return 0; //nur in BAUM_AUSWERTUNG!

		rc = zond_treeview_paste_clipboard_as_link(zond, baum, child, &iter_cursor,
				&iter_anchor, anchor_id, error);
		if (rc)
			return -1;
	}
	//ausschneiden und link geht ja nicht...

	return 0;
}

/* Prüft, ob auf iter (ein Origin-Knoten in BAUM_INHALT) noch ein "echter",
 vom Nutzer angelegter Link zeigt (head_nr > 0). Reine Mirror-Links
 (head_nr == 0), die automatisch für Kinder eines bereits gelinkten
 Elternknotens entstehen, zählen NICHT - sie bilden nur einen bereits
 bestehenden Link nach und stellen keine eigenständige, vom Nutzer
 sichtbare Verknüpfung auf GENAU diesen Knoten dar.
 Deckt NICHT den Fall ab, dass iter (nur) kopiert wurde (BAUM_AUSWERTUNG_COPY) -
 eine Copy wird beim Anlegen als komplett eigenständiger Knoten mit eigenen,
 per g_strdup() kopierten Daten angelegt (kein RowData->target, keine
 Registrierung in RowData->links); die Copy-Beziehung existiert also nur in
 der Spalte "link" der DB (type = BAUM_AUSWERTUNG_COPY) und ist im Baum/
 RowData nicht sichtbar - dafür bleibt die schon vorhandene DB-Prüfung
 (zond_dbase_get_baum_auswertung_copy(), s.u.) weiterhin erforderlich. */
static gboolean zond_treeview_node_still_linked(GtkTreeIter *iter) {
	GList *list = NULL;

	list = zond_tree_store_get_linked_nodes(iter);

	for (; list; list = list->next) {
		GtkTreeIter iter_link = { 0 };

		iter_link.user_data = list->data; //stamp wird von get_link_head_nr nicht geprüft

		if (zond_tree_store_get_link_head_nr(&iter_link) > 0)
			return TRUE;
	}

	return FALSE;
}

/* Sammelt beim Löschen bzw. Entfernen von Anbindungen, was stehen bleibt: Das
 * Löschen bricht bei einem verwendeten Punkt nicht ab, alles andere wird
 * trotzdem erledigt (wie beim Löschen von Dateien); am Ende steht eine Meldung. */
typedef struct {
	Projekt *zond;
	GPtrArray *blockiert; //Texte "Name - Grund"
	GPtrArray *refs; //Zeilen, die stehen geblieben sind
	guint erledigt; //gelöschte bzw. entfernte Zeilen
} SLoeschen;

#define LOESCH_GRUND_LINK "Link darauf"
#define LOESCH_GRUND_LINK_UNTER "Link auf Unterpunkt oder Abschnitt"
#define LOESCH_GRUND_COPY "als Copy angebunden"

static SLoeschen* zond_treeview_loeschen_new(Projekt *zond) {
	SLoeschen *s = g_new0(SLoeschen, 1);

	s->zond = zond;
	s->blockiert = g_ptr_array_new_with_free_func(g_free);
	s->refs = g_ptr_array_new_with_free_func(
			(GDestroyNotify) gtk_tree_row_reference_free);

	return s;
}

static void zond_treeview_loeschen_free(SLoeschen *s) {
	if (!s)
		return;

	g_ptr_array_unref(s->blockiert);
	g_ptr_array_unref(s->refs);
	g_free(s);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(SLoeschen, zond_treeview_loeschen_free)

static void zond_treeview_loeschen_blockiert(SLoeschen *s, GtkTreeModel *model,
		GtkTreeIter *iter, gchar const *grund) {
	gchar *name = NULL;
	GtkTreePath *path = NULL;

	gtk_tree_model_get(model, iter, 1, &name, -1);
	g_ptr_array_add(s->blockiert,
			g_strdup_printf("%s - %s", name ? name : "?", grund));
	g_free(name);

	path = gtk_tree_model_get_path(model, iter);
	g_ptr_array_add(s->refs, gtk_tree_row_reference_new(model, path));
	gtk_tree_path_free(path);
}

//Zeile samt Unterzeilen; unter einem Link liegen nur gespiegelte Zeilen
static guint zond_treeview_zeilen_zaehlen(GtkTreeModel *model, GtkTreeIter *iter) {
	guint n = 1;
	GtkTreeIter child = { 0 };

	if (zond_tree_store_is_link(iter))
		return n;

	if (gtk_tree_model_iter_children(model, &child, iter))
		do
			n += zond_treeview_zeilen_zaehlen(model, &child);
		while (gtk_tree_model_iter_next(model, &child));

	return n;
}

/* Meldet, was erledigt wurde und was stehen blieb, und markiert die stehen
 * gebliebenen Zeilen im Baum, damit "Herkunft und Verwendung" direkt darauf
 * aufgerufen werden kann. Ohne stehen gebliebene Zeilen keine Meldung.
 * erledigt_text: z.B. "Gelöscht". */
static void zond_treeview_loeschen_melden(SLoeschen *s, SondTreeview *stv,
		gchar const *erledigt_text) {
	GString *text = NULL;
	GtkTreeModel *model = NULL;
	GtkTreeSelection *selection = NULL;
	gboolean erste = TRUE;

	if (s->blockiert->len == 0)
		return;

	text = g_string_new(NULL);
	if (s->erledigt > 0)
		g_string_append_printf(text, "%s: %u\n", erledigt_text, s->erledigt);
	g_string_append_printf(text,
			"Stehen geblieben, weil noch verwendet: %u\n", s->blockiert->len);

	for (guint i = 0; i < s->blockiert->len && i < 10; i++)
		g_string_append_printf(text, "- %s\n",
				(gchar*) g_ptr_array_index(s->blockiert, i));
	if (s->blockiert->len > 10)
		g_string_append_printf(text, "... und %u weitere\n",
				s->blockiert->len - 10);

	g_string_append(text,
			"\nMit \"Herkunft und Verwendung\" l\u00e4sst sich ermitteln, wo die "
			"Punkte verwendet werden.");

	display_message(s->zond->win.app_window, text->str, NULL);
	g_string_free(text, TRUE);

	//Stehen gebliebene Zeilen markieren
	model = gtk_tree_view_get_model(GTK_TREE_VIEW(stv));
	selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(stv));
	for (guint i = 0; i < s->refs->len; i++) {
		GtkTreePath *path = gtk_tree_row_reference_get_path(
				g_ptr_array_index(s->refs, i));
		GtkTreeIter iter = { 0 };

		if (!path)
			continue;

		if (gtk_tree_model_get_iter(model, &iter, path)) {
			sond_treeview_expand_to_row(stv, &iter);
			if (erste) {
				sond_treeview_set_cursor(stv, &iter);
				erste = FALSE;
			} else
				gtk_tree_selection_select_iter(selection, &iter);
		}
		gtk_tree_path_free(path);
	}
}

/* Löscht einen Punkt samt Zweig. Ist etwas darin noch verwendet (Link oder
 * Copy), bleibt es samt den Punkten darüber stehen und kommt in die Liste von
 * data (SLoeschen); alles andere wird gelöscht. Ein Punkt mit Kindern
 * (Strukturpunkt im Inhaltsbaum, jeder Punkt im Auswertungsbaum) wird erst
 * gelöscht, wenn keine Kinder mehr übrig sind und nichts auf ihn selbst
 * verweist. Ohne Verweise von außen im Auswertungsbaum fällt der Zweig in einem
 * Schritt. Rückgabe: 0 oder -1 (Fehler). */
static gint zond_treeview_selection_loeschen_foreach(SondTreeview *tree_view,
		GtkTreeIter *iter, gpointer data, GError **error) {
	gint node_id = 0;
	gint rc = 0;
	gint type = 0;
	gint baum_inhalt_file = 0;
	gboolean visible = FALSE;
	gboolean verlinkt = FALSE;
	gboolean rekursiv = FALSE;
	g_autofree gchar *file_part = NULL;
	g_autofree gchar *section = NULL;
	GtkTreeIter iter_fm = { 0 };

	SLoeschen *s = (SLoeschen*) data;
	Projekt *zond = s->zond;
	ZondDBase *dbase = zond->proj.dbase_zond->zond_dbase_work;
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(tree_view));
	gboolean inhalt = (tree_view == zond->trees.treeview[BAUM_INHALT]);

	//node_id herausfinden - wenn kein Link-Head->raus
	if (zond_tree_store_is_link(iter)) {
		gint head_nr = 0;

		head_nr = zond_tree_store_get_link_head_nr(iter);

		if (head_nr == 0)
			return 0;
		else
			node_id = head_nr;
		//Prüfung auf Link von BAUM_AUSWERTUNG_COPY nicht erforderlich
		//nur Linkziel kann Ziel von Copy sein
		//Ebenso ob Link auf PDF-Abschnitt zeigt; nur Link wird entfernt
	}
	else
		gtk_tree_model_get(model, iter, 2, &node_id, -1);

	//Ein Knoten, auf den noch ein echter Link zeigt, wird nicht gelöscht - gilt für
	//JEDEN Baum: Links zeigen zwar immer von BAUM_AUSWERTUNG aus, aber ihr Ziel kann in
	//BAUM_INHALT oder - bei Links innerhalb desselben Baums - in BAUM_AUSWERTUNG liegen.
	verlinkt = zond_treeview_node_still_linked(iter);

	if (inhalt) {
		rc = zond_dbase_get_node(dbase, node_id, &type, NULL, &file_part, &section,
				NULL, NULL, NULL, error);
		if (rc)
			return -1;

		rekursiv = (type == ZOND_DBASE_TYPE_BAUM_STRUKT);
	} else
		rekursiv = !zond_tree_store_is_link(iter)
				&& gtk_tree_model_iter_has_child(model, iter);

	if (rekursiv) {
		gboolean ganz = FALSE;

		//Auswertungsbaum ohne Verweise von außen: ganzer Zweig in einem Schritt
		if (!inhalt && !verlinkt) {
			rc = zond_knoten_extern_verlinkt(dbase, node_id, error);
			if (rc == -1)
				return -1;

			ganz = (rc == 0);
		}

		if (!ganz) {
			gint num_children = gtk_tree_model_iter_n_children(model, iter);

			for (guint i = num_children; i > 0; i--) {
				GtkTreeIter iter_child = { 0 };

				gtk_tree_model_iter_nth_child(model, &iter_child, iter, i - 1);

				if (zond_treeview_selection_loeschen_foreach(tree_view,
						&iter_child, data, error) == -1)
					return -1;
			}

			//Kinder, die stehen geblieben sind, halten den Punkt: sonst
			//risse das Löschen sie per Kaskade mit
			if (gtk_tree_model_iter_has_child(model, iter))
				return 0;

			//jetzt zählen nur noch Verweise auf den Punkt selbst
			if (verlinkt) {
				zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_LINK);

				return 0;
			}

			rc = zond_knoten_extern_verlinkt(dbase, node_id, error);
			if (rc == -1)
				return -1;
			else if (rc) {
				zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_LINK);

				return 0;
			}
		}
	}
	else {
		if (verlinkt) {
			zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_LINK);

			return 0;
		}

		if (!inhalt) {
			rc = zond_knoten_extern_verlinkt(dbase, node_id, error);
			if (rc == -1)
				return -1;
			else if (rc) {
				zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_LINK);

				return 0;
			}
		}
		else {
			rc = zond_treeviewfm_section_visible(
					ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), file_part, section,
					FALSE, &visible, &iter_fm, NULL, NULL, error);
			if (rc == -1)
				return -1;

			rc = zond_knoten_loeschpruefung(dbase, node_id, type, &baum_inhalt_file,
					error);
			if (rc == -1)
				return -1;
			else if (rc == 1) { //als Copy angebunden oder kopiert: nicht löschen
				zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_COPY);

				return 0;
			}
			else if (rc) { //rc == 2: extern verlinkt
				zond_treeview_loeschen_blockiert(s, model, iter,
						LOESCH_GRUND_LINK_UNTER);

				return 0;
			}

			//die tatsächlich gelöschte Zeile: bei angebundenem Abschnitt seine Anbindung
			if (baum_inhalt_file)
				node_id = baum_inhalt_file;

			//wenn Pdf-Abschnitt gelöscht wird - in ZondTreeviewFM umsetzen
			if (!baum_inhalt_file && visible)
				gtk_tree_store_remove(
						GTK_TREE_STORE(
								gtk_tree_view_get_model( GTK_TREE_VIEW(zond->trees.treeview[BAUM_FS]) )),
						&iter_fm);
			else if (!baum_inhalt_file) {
				GtkTreeIter iter_parent = { 0 };

				gtk_tree_model_iter_parent(model, &iter_parent, iter);

				//Einzelkind?
				if (gtk_tree_model_iter_n_children(model, &iter_parent) == 1) {
					gint rc = 0;
					gint parent_id = 0;
					gchar *file_part = NULL;
					gchar *section = NULL;
					gboolean visible = FALSE;
					GtkTreeIter iter_fm = { 0 };
					GtkTreeIter iter_child = { 0 };

					rc = zond_dbase_get_parent(dbase, node_id, &parent_id, error);
					if (rc)
						return -1;

					rc = zond_dbase_get_node(dbase, parent_id, &type, NULL, &file_part,
							&section, NULL, NULL, NULL, error);
					if (rc)
						return -1;

					rc = zond_treeviewfm_section_visible(
							ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), file_part,
							section,
							FALSE, &visible, &iter_fm, NULL, NULL, error);
					g_free(file_part);
					g_free(section);
					if (rc == -1)
						return -1;

					if (!gtk_tree_model_iter_children(
							gtk_tree_view_get_model(
									GTK_TREE_VIEW(zond->trees.treeview[BAUM_FS])),
							&iter_child, &iter_fm))
						LOG_WARN("%s\niter hat keine Kinder", __func__);
					else
						gtk_tree_store_remove(GTK_TREE_STORE(gtk_tree_view_get_model(
								GTK_TREE_VIEW(zond->trees.treeview[BAUM_FS]) )),
								&iter_child);
				}
			}
		}
	}

	rc = zond_dbase_remove_node(dbase, node_id, error);
	if (rc)
		return -1;

	s->erledigt += zond_treeview_zeilen_zaehlen(model, iter);
	zond_tree_store_remove(iter);

	return 0;
}

static gint zond_treeview_selection_entfernen_anbindung_foreach(
		SondTreeview *stv, GtkTreeIter *iter, gpointer data, GError** error) {
	gint rc = 0;
	gint node_id = 0;
	gint type = 0;
	gint baum_inhalt_file = 0;
	gint id_parent = 0;
	gchar *file_part = NULL;
	gchar *section = NULL;
	GtkTreeIter iter_fm = { 0 };
	gboolean visible = FALSE;
	gboolean children = FALSE;
	gboolean opened = FALSE;

	SLoeschen *s = (SLoeschen*) data;
	Projekt *zond = s->zond;
	ZondTreeviewFM *ztvfm = ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]);
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(stv));

	if (zond_tree_store_is_link(iter))
		return 0;

	gtk_tree_model_get(model, iter, 2, &node_id, -1);

	//Ein Knoten, auf den noch ein echter Link zeigt, bleibt stehen - s. Kommentar an
	//zond_treeview_node_still_linked(); er kommt in die Liste für die Meldung.
	if (zond_treeview_node_still_linked(iter)) {
		zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_LINK);

		return 0;
	}

	rc = zond_dbase_get_node(zond->proj.dbase_zond->zond_dbase_work, node_id, &type,
			NULL, &file_part, &section, NULL, NULL, NULL, error);
	if (rc)
		return -1;

	if (section) //wenn nicht, muß baum_inhalt_file != 0 sein, d.h. es wird im fm nix gelöscht
	{
		gint rc = 0;

		rc = zond_treeviewfm_section_visible(
				ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), file_part, section,
				FALSE, &visible, &iter_fm, &children, &opened, error);
		g_free(file_part);
		g_free(section);
		if (rc == -1)
			return -1;

		//parent brauchen wir, um zu ermitteln, ob nach der Löschung parent noch Kinder hat
		rc = zond_dbase_get_parent(zond->proj.dbase_zond->zond_dbase_work, node_id,
				&id_parent, error);
		if (rc)
			return -1;
	} else
		g_free(file_part);

	rc = zond_knoten_aufloesen(zond->proj.dbase_zond->zond_dbase_work, node_id, type,
			&baum_inhalt_file, error);
	if (rc == -1)
		return -1;
	else if (rc == 1) { //als Copy angebunden: nicht entfernen
		zond_treeview_loeschen_blockiert(s, model, iter, LOESCH_GRUND_COPY);

		return 0;
	}

	//Im Baum jedenfalls Punkt löschen und Kinder an die Stelle setzen
	s->erledigt++;
	zond_tree_store_kill_parent(iter);

	if (baum_inhalt_file)
		return 0; //dann wird in fm nix gelöscht

	if (id_parent == 0)
		return 0; //Datei-root, wird nicht gelöscht

	//In treeviewfm umsetzen
	if (visible) {
		if (!opened) //öffnen, damit Kinder sichtbar sind
			sond_treeview_expand_row(SOND_TREEVIEW(ztvfm), &iter_fm);

		zond_treeviewfm_kill_parent(ztvfm, &iter_fm);
	} else { //nicht visible - ggf. dummy löschen
		gint child = 0;
		gint rc = 0;

		rc = zond_dbase_get_first_child(zond->proj.dbase_zond->zond_dbase_work,
				id_parent, &child, error);
		if (rc)
			return -1;

		//Wenn letztes Kind von parent
		if (child == 0) {
			gint rc = 0;
			gboolean visible_parent = FALSE;
			GtkTreeIter iter_parent = { 0 };
			GtkTreeIter iter_child = { 0 };
			gint type = 0;
			gchar *file_part = NULL;
			gchar *section = NULL;

			rc = zond_dbase_get_node(zond->proj.dbase_zond->zond_dbase_work,
					id_parent, &type, NULL, &file_part, &section, NULL, NULL,
					NULL, error);
			if (rc)
				return -1;

			if (type != ZOND_DBASE_TYPE_FILE_PART) {
				if (error)
					*error = g_error_new(ZOND_ERROR, 0,
							"%s\nUngültiger Knotentyp", __func__);
				g_free(file_part);
				g_free(section);

				return -1;
			}

			//prüfen, ob parent sichtbar ist
			rc = zond_treeviewfm_section_visible(ztvfm, file_part, section,
					FALSE, &visible_parent, &iter_parent, NULL, NULL, error);
			g_free(file_part);
			g_free(section);
			if (rc == -1)
				return -1;

			if (visible_parent) {
				if (!gtk_tree_model_iter_children(
						gtk_tree_view_get_model(GTK_TREE_VIEW(ztvfm)),
						&iter_child, &iter_parent))
					LOG_WARN("%s\nKnoten hat keinen Abkömmling", __func__);
				else
					gtk_tree_store_remove(GTK_TREE_STORE(
							gtk_tree_view_get_model( GTK_TREE_VIEW(ztvfm) )),
							&iter_child);
			}
		}
	}

	return 0;
}

static void zond_treeview_jump_to_iter(Projekt *zond, GtkTreeIter *iter) {
	Baum baum_target = KEIN_BAUM;

	baum_target = zond_tree_store_get_root(
			zond_tree_store_get_tree_store(iter));

	sond_treeview_expand_to_row(zond->trees.treeview[baum_target], iter);
	sond_treeview_set_cursor(zond->trees.treeview[baum_target], iter);

	return;
}

gint zond_treeview_jump_to_node_id(Projekt *zond, gint node_id) {
	GtkTreeIter *iter = NULL;

	iter = zond_tree_store_get_iter_by_node_id(
			ZOND_TREE_STORE(gtk_tree_view_get_model(
					GTK_TREE_VIEW(zond->trees.treeview[BAUM_INHALT]))), node_id);
	if (!iter)
		return 1;

	zond_treeview_jump_to_iter(zond, iter);
	gtk_tree_iter_free(iter);

	return 0;
}

static gint zond_treeview_jump_to_origin(ZondTreeview *ztv, GtkTreeIter *iter,
		GError **error) {
	gint node_id = 0;
	gint type = 0;
	gint link = 0;
	gint rc = 0;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(ztv)), iter, 2,
			&node_id, -1);

	rc = zond_dbase_get_type_and_link(
			ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id, &type, &link,
			error);
	if (rc)
		return -1;

	if (type == ZOND_DBASE_TYPE_BAUM_STRUKT)
		return 0;
	else if (type == ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_COPY) {
		gint rc = 0;

		rc = zond_treeview_jump_to_node_id(ztv_priv->zond, link);
		if (rc == 1) {//nicht gefunden
			if (error) *error = g_error_new(ZOND_ERROR, 0,
					"%s\nlink-ID konnte in BAUM_INHALT nicht gefunden werden",
					__func__);

			return -1;
		}
	}
	else { //FILE_PART
		gint rc = 0;
		gchar *file_part = NULL;
		gchar *section = NULL;

		rc = zond_dbase_get_node(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
				node_id, NULL, NULL, &file_part, &section, NULL, NULL, NULL,
				error);
		if (rc)
			return -1;

		//wenn FS nicht angezeigt: erst einschalten, damit man was sieht
		if (!gtk_toggle_button_get_active(
				GTK_TOGGLE_BUTTON(ztv_priv->zond->win.fs_button)))
			gtk_toggle_button_set_active(
					GTK_TOGGLE_BUTTON(ztv_priv->zond->win.fs_button), TRUE);

		rc = zond_treeviewfm_set_cursor_on_section(
				ZOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS]),
				file_part, section, error);
		g_free(file_part);
		g_free(section);
		if (rc)
			return -1;
	}

	return 0;
}

static void zond_treeview_jump_to_link_target(Projekt *zond, GtkTreeIter *iter) {
	GtkTreeIter iter_target = { 0 };

	zond_tree_store_get_iter_target(iter, &iter_target);

	zond_treeview_jump_to_iter(zond, &iter_target);

	return;
}

gint zond_treeview_oeffnen_internal_viewer(Projekt *zond,
		DisplayedDocument* dd, PdfPos *pos_pdf, gboolean neue_instanz,
		PdfViewer **pv_out, GError **error) {
	PdfPos pos_von = { 0 };

	if (pv_out)
		*pv_out = NULL;

	//Neue Instanz oder bestehende?
	if (!neue_instanz) {
		//Testen, ob pv mit file_part schon geöffnet
		for (guint i = 0; i < zond->app.viewer_session->arr_pv->len; i++) {
			DisplayedDocument* dd_loop = dd;
			PdfViewer *pv = g_ptr_array_index(zond->app.viewer_session->arr_pv, i);

			DisplayedDocument* dd_int = pv->dd;

			//Ketten verschiedener Länge dürfen nicht über das Ende laufen
			while (dd_int && dd_loop
					&& dd_int->zpdfd_part == dd_loop->zpdfd_part) {
				dd_int = dd_int->next;
				dd_loop = dd_loop->next;
			}

			if (pv->dd && dd_int == NULL && dd_loop == NULL) {
				gtk_window_present(GTK_WINDOW(viewer_parent(pv)));
				if (pos_pdf)
					pos_von = *pos_pdf;
				viewer_springen_zu_pos_pdf(pv, pos_von, 0);

				//dd wird nicht an einen Viewer übergeben
				document_free_displayed_documents(dd);
				if (pv_out)
					*pv_out = pv;

				return 0;
			}
		}
	}

	if (pos_pdf)
		pos_von = *pos_pdf;

	PdfViewer *pv = viewer_init(zond->app.viewer_session);
	viewer_display_document(pv, dd, pos_von.seite, pos_von.index);
	if (pv_out)
		*pv_out = pv;

	return 0;
}

static gint get_anbindung_ges(Projekt *zond, gint node_id, gboolean only_anbindung,
		Anbindung anbindung, Anbindung* anbindung_ges,
		GError **error) {
	if (only_anbindung) {
		gchar *section_parent = NULL;

		if (anbindung_is_pdf_punkt(anbindung)) {
			//nächsthöheren Abschnitt ermitteln
			gint rc = 0;
			gint parent_id = 0;

			rc = zond_dbase_get_parent(zond->proj.dbase_zond->zond_dbase_work,
					node_id, &parent_id, error);
			if (rc)
				return -1;

			rc = zond_dbase_get_node(zond->proj.dbase_zond->zond_dbase_work,
					parent_id,
					NULL, NULL, NULL, &section_parent, NULL, NULL, NULL, error);
			if (rc)
				return -1;
		}

		//section_parent NULL: root, kein übergeordneter Abschnitt
		anbindung_ges_nur_anbindung(anbindung, section_parent, anbindung_ges);
		g_free(section_parent);
	} else {
		//ermitteln, woran pdf_abschnitt angeknüpft ist
		//um Umfang des zu öffnenden PDF festzustellen
		gint rc = 0;
		gint file_part_id = 0;
		gchar *section_ges = NULL;

		rc = zond_dbase_find_baum_inhalt_file(zond->proj.dbase_zond->zond_dbase_work,
				node_id, NULL, &file_part_id, NULL, error);
		if (rc)
			return -1;

		rc = zond_dbase_get_node(zond->proj.dbase_zond->zond_dbase_work,
				file_part_id, NULL, NULL, NULL, &section_ges, NULL, NULL, NULL,
				error);
		if (rc)
			return -1;

		if (section_ges) {
			anbindung_parse_file_section(section_ges, anbindung_ges);
			g_free(section_ges);
		}
	}

	return 0;
}

static gint get_filepart_from_iter(ZondTreeview* ztv, GtkTreeIter* iter,
		SondFilePart** sfp, Anbindung* anbindung_node, gint* node_id, GError** error) {
	gchar *file_part = NULL;
	gchar* section = NULL;
	gint ret = 0;

	ret = zond_treeview_get_filepart_and_section(ztv,
			iter, &file_part, &section, error);
	if (ret == -1)
		return -1;

	if (!file_part)
		return 0; //nichts zu öffnen

	if (section) {
		anbindung_parse_file_section(section, anbindung_node);
		g_free(section);
	}

	*sfp = sond_file_part_from_filepart(file_part, error);
	g_free(file_part);
	if (!(*sfp))
		return -1;

	//gesperrt (verschlüsselter ZIP-Eintrag, PDF mit Passwort): entsperren
	//(Dialog); danach hat das Element seinen echten Typ
	if (sond_file_part_needs_unlock(*sfp)) {
		SondFilePart* sfp_new = sond_file_part_unlock(*sfp, error);

		g_object_unref(*sfp);
		*sfp = sfp_new;
		if (!sfp_new)
			return -1;
	}

	/* Elemente im Dateibaum auf den aktuellen Stand bringen: das Ziel selbst
	 * und seine Vorfahren (eine PDF oder ein ZIP-Eintrag, die bei from_filepart()
	 * entsperrt wurden, haben jetzt ihren echten Typ bzw. Anhänge). */
	{
		ZondTreeviewPrivate* ztv_priv = zond_treeview_get_instance_private(ztv);

		for (SondFilePart* part = *sfp; part;
				part = sond_file_part_get_parent(part))
			sond_treeviewfm_refresh_file_part(
					SOND_TREEVIEWFM(ztv_priv->zond->trees.treeview[BAUM_FS]), part);
	}

	if (node_id)
		*node_id = ret;

	return 0;
}

#ifdef _WIN32
/* Der Auszug-Fall (Klick auf einen Strukturpunkt im Auswertungsverzeichnis,
 * der mehrere Kind-Anbindungen zu einer gemeinsamen Ansicht zusammenfasst -
 * s. zond_treeview_open_auszug() unten) kann mehrere verschiedene reale
 * Dateien betreffen: für alle betroffenen PDFs muss erforderlichenfalls die
 * Hydrierung angestoßen werden. Sammelt dafür die vollen Pfade aller
 * zugrundeliegenden realen PDF-Dateien unter iter_parent
 * (Dateisystem-Vorfahre mit parent==NULL je Anbindung), dedupliziert -
 * mehrere Seiten/Anbindungen derselben Datei liefern denselben Pfad nur
 * einmal.
 *
 * Arbeitet nur mit dem file_part-String aus der Datenbank, ohne SondFilePart-Objekte
 * und ohne Dateizugriff (ein Lesezugriff auf eine nicht hydrierte SeaDrive-Datei
 * würde schon synchron hydrieren und genau hier blockieren): die äußere Datei ist
 * der Teil vor dem ersten "//", ob es ein PDF ist, entscheidet die Endung des
 * letzten Segments.
 *
 * Rückgabe: neu allokiertes GPtrArray* mit g_free-baren gchar*-
 * Einträgen (auch bei 0 Treffern nie NULL), vom Aufrufer per
 * g_ptr_array_free(arr, TRUE) freizugeben. NULL nur bei echtem Fehler
 * (*error gesetzt). */
static GPtrArray* zond_treeview_auszug_collect_paths(ZondTreeview *ztv,
		GtkTreeIter *iter_parent, const gchar *root, GError **error) {
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(ztv));
	GtkTreeIter iter_tmp = { 0 };
	GHashTable *ht_seen = NULL;
	GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);

	if (!gtk_tree_model_iter_nth_child(model, &iter_tmp, iter_parent, 0))
		return paths;

	ht_seen = g_hash_table_new(g_str_hash, g_str_equal);

	do {
		gchar *file_part = NULL;
		gchar *section = NULL;
		gint ret = 0;

		ret = zond_treeview_get_filepart_and_section(ztv, &iter_tmp,
				&file_part, &section, error);
		if (ret == -1) {
			g_hash_table_destroy(ht_seen);
			g_ptr_array_free(paths, TRUE);
			return NULL;
		}
		g_free(section);

		if (!file_part)
			continue;

		if (!g_strcmp0(mime_from_extension(file_part), "application/pdf")
				&& root) {
			const gchar *sep = g_strstr_len(file_part, -1, "//");
			gchar *rel = sep ? g_strndup(file_part, (gsize) (sep - file_part))
					: g_strdup(file_part);

			if (*rel) {
				gchar *full_path = g_strconcat(root, "/", rel, NULL);

				if (g_hash_table_contains(ht_seen, full_path))
					g_free(full_path);
				else {
					g_hash_table_add(ht_seen, full_path);
					g_ptr_array_add(paths, full_path); /* Ownership -> paths;
							ht_seen dient nur der Dedup-Prüfung (kein eigener
							Destroy-Func gesetzt). */
				}
			}
			g_free(rel);
		}

		g_free(file_part);
	} while (gtk_tree_model_iter_next(model, &iter_tmp));

	g_hash_table_destroy(ht_seen);

	return paths;
}

/* Lädt alle unter iter_parent hängenden PDF-Anbindungen (s.
 * zond_treeview_auszug_collect_paths() oben) mit Fortschrittsfenster
 * (sond_seadrive_load_sync()). Rückgabe: 0 = alle lokal, Aufrufer soll
 * normal per zond_treeview_open_auszug() öffnen; 1 = abgebrochen oder
 * Downloads gescheitert (schon gemeldet), Aufrufer soll mit 0
 * zurückkehren, OHNE zu öffnen; -1 = echter Fehler (*error gesetzt),
 * Aufrufer soll mit -1 zurückkehren. */
static gint zond_treeview_auszug_ensure_hydrated(Projekt *zond,
		ZondTreeview *ztv, GtkTreeIter *iter_parent, GError **error) {
	SondTreeviewFM *stvfm_fs = NULL;
	const gchar *root = NULL;
	GPtrArray *paths = NULL;
	gboolean is_local = TRUE;

	if (!zond->trees.treeview[BAUM_FS])
		return 0;

	stvfm_fs = SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]);
	if (!sond_treeviewfm_is_seadrive_path(stvfm_fs))
		return 0;

	root = sond_treeviewfm_get_root(stvfm_fs);
	if (!root)
		return 0;

	paths = zond_treeview_auszug_collect_paths(ztv, iter_parent, root, error);
	if (!paths)
		return -1;

	if (paths->len > 0)
		is_local = sond_seadrive_load_sync(GTK_WINDOW(zond->win.app_window), paths);

	g_ptr_array_free(paths, TRUE);

	return is_local ? 0 : 1;
}
#endif

static gint zond_treeview_open_auszug(ZondTreeview* ztv, GtkTreeIter* iter_parent,
		GtkTreeIter* iter_pos, gboolean end, DisplayedDocument** dd, PdfPos* pdf_pos,
		GError** error) {
	DisplayedDocument* dd_loop = NULL;
	DisplayedDocument* dd_first = NULL;
	GtkTreeIter iter_tmp = { 0 };
	gboolean found = FALSE;

	GtkTreeModel* model =
			gtk_tree_view_get_model(GTK_TREE_VIEW(ztv));

	if (!gtk_tree_model_iter_nth_child(model, &iter_tmp, iter_parent, 0))
		return 0;

	//dann runter
	do {
		gint rc = 0;
		DisplayedDocument* dd_tmp = NULL;
		SondFilePart* sfp = NULL;
		Anbindung anbindung_node = { 0 };
		Anbindung anbindung_ges = { 0 };
		gint node_id = 0;
		PdfPos pdf_pos_loop = { 0 };
		gboolean was_opened_tmp = FALSE;

		rc = get_filepart_from_iter(ztv,
				&iter_tmp, &sfp, &anbindung_node, &node_id, error);
		if (rc) {
			//bereits geöffnete Teile wieder freigeben (*dd wird erst am Ende gesetzt)
			document_free_displayed_documents(dd_first);

			return -1;
		}

		if (!sfp)
			continue;

		if (!SOND_IS_FILE_PART_PDF(sfp)) {
			g_object_unref(sfp);

			continue;
		}

		if (anbindung_is_pdf_punkt(anbindung_node)) {
			gint rc = 0;
			ZondTreeviewPrivate* ztv_priv = NULL;

			ztv_priv = zond_treeview_get_instance_private(ztv);
			rc = get_anbindung_ges(ztv_priv->zond, node_id, TRUE,
					anbindung_node, &anbindung_ges, error);
			if (rc) {
				g_object_unref(sfp);
				document_free_displayed_documents(dd_first);

				return -1;
			}
		}
		else
			anbindung_ges = anbindung_node;

		/* Muss VOR document_new_displayed_document() (öffnet dieses PDF)
		 * festgehalten werden - danach wäre zond_pdf_document_is_open()
		 * für dieses sfp immer TRUE. Gebraucht weiter unten für
		 * get_pdf_pos() bei einem verschachtelten iter_pos-Treffer. */
		was_opened_tmp = (zond_pdf_document_is_open(SOND_FILE_PART_PDF(sfp))
				!= NULL);

		dd_tmp = document_new_displayed_document(SOND_FILE_PART_PDF(sfp),
				&anbindung_ges, &anbindung_node, TRUE, &pdf_pos_loop, error);
		if (!dd_tmp) {
			g_object_unref(sfp);
			document_free_displayed_documents(dd_first);

			return -1;
		}

		if (!dd_first) {
			dd_first = dd_tmp;
			dd_loop = dd_tmp;
		}
		else {
			dd_loop->next = dd_tmp;
			dd_loop = dd_tmp;
		}

		if (iter_pos || end) {
			if (iter_pos && !found) {
				/* iter_pos (die Klickposition) kann durchs Link-Klettern
				 * mehrere Ebenen tiefer liegen als iter_tmp (direktes Kind
				 * von iter_parent), z.B. wenn iter_tmp ein Link ist, dessen
				 * gespiegelte Unterabschnitte erst darunter liegen. Daher:
				 * iter_tmp ist Treffer, wenn es iter_pos selbst ODER dessen
				 * Vorfahre ist (per GtkTreePath).
				 *
				 * Ist iter_tmp nur Vorfahre (is_self == FALSE), wird nicht
				 * pauschal an den Anfang/das Ende von iter_tmp gesprungen,
				 * sondern die exakte Unterposition von iter_pos ermittelt:
				 * dessen eigene Anbindung (get_filepart_from_iter()) wird
				 * per get_pdf_pos() relativ zu anbindung_ges (demselben
				 * Bezugsrahmen wie pdf_pos_loop) eingeordnet. Setzt voraus,
				 * dass iter_pos in derselben Datei wie iter_tmp liegt (bei
				 * verschachtelten Links/Copies der Normalfall) - geprüft
				 * per sond_file_part_get_path()-Vergleich; bei Abweichung
				 * greift ersatzweise die grobe Anfang/Ende-Lösung. */
				GtkTreePath *path_tmp = gtk_tree_model_get_path(model,
						&iter_tmp);
				GtkTreePath *path_pos = gtk_tree_model_get_path(model,
						iter_pos);
				gboolean is_self = (gtk_tree_path_compare(path_tmp,
						path_pos) == 0);
				gboolean is_match = is_self
						|| gtk_tree_path_is_ancestor(path_tmp, path_pos);

				gtk_tree_path_free(path_tmp);
				gtk_tree_path_free(path_pos);

				if (is_match) {
					gboolean precise = FALSE;

					found = TRUE;

					if (!is_self) {
						SondFilePart *sfp_click = NULL;
						Anbindung anbindung_click = { 0 };
						gint node_id_click = 0;
						gint rc2 = 0;

						rc2 = get_filepart_from_iter(ztv, iter_pos,
								&sfp_click, &anbindung_click,
								&node_id_click, error);
						if (rc2) {
							g_object_unref(sfp);
							document_free_displayed_documents(dd_first);

							return -1;
						}

						if (sfp_click) {
							if (SOND_IS_FILE_PART_PDF(sfp_click)
									&& !g_strcmp0(
											sond_file_part_get_path(sfp_click),
											sond_file_part_get_path(sfp))) {
								/* dd_tmp->zpdfd_part->zond_pdf_document ist
								 * dasselbe, längst offene ZondPdfDocument,
								 * das zu anbindung_ges gehört - kein
								 * erneutes Peeken nötig, s. get_pdf_pos()
								 * (document.h). */
								PdfPos pos_click = get_pdf_pos(
										dd_tmp->zpdfd_part->zond_pdf_document,
										was_opened_tmp, &anbindung_ges,
										&anbindung_click, end);

								pdf_pos->seite += pos_click.seite;
								pdf_pos->index = pos_click.index;
								precise = TRUE;
							}

							g_object_unref(sfp_click);
						}
					}

					if (!precise && end) {
						pdf_pos->seite += pdf_pos_loop.seite;
						pdf_pos->index = EOP;
					}
					//!precise && !end: unverändert am (akkumulierten)
					//Anfang von iter_tmp - wie bisher
				}
				else
					pdf_pos->seite += pdf_pos_loop.seite + 1;
			}
			else if (!iter_pos && end)
				pdf_pos->seite += pdf_pos_loop.seite + 1;
		}

		g_object_unref(sfp);
	} while (gtk_tree_model_iter_next(model, &iter_tmp));

	//Wenn letzte Seite des Dokuments: nicht Anfang nächster Seite!
	if (!iter_pos && end) {
		pdf_pos->seite--;
		pdf_pos->index = EOP;
	}

	*dd = dd_first;

	return 0;
}

static gint zond_treeview_open_single_view(Projekt* zond, SondFilePart* sfp,
		Anbindung* anbindung_node, gint node_id, gboolean only_anbindung,
		gboolean end, DisplayedDocument** dd, PdfPos* pdf_pos, GError** error) {
	gint rc = 0;
	Anbindung anbindung_ges = { 0 };

	//Anbindung anpassen und Anfangsposition berechnen
	if (!anbindung_is_empty(anbindung_node)) {
		rc = get_anbindung_ges(zond, node_id,
				only_anbindung, *anbindung_node,
				&anbindung_ges, error);
		if (rc) {
			g_object_unref(sfp);

			return -1;
		}
	}

	*dd = document_new_displayed_document(SOND_FILE_PART_PDF(sfp),
			&anbindung_ges, anbindung_node, end, pdf_pos, error);
	g_object_unref(sfp);
	if (!(*dd))
		return -1;

	return 0;
}

/* Ermittelt iter_parent für einen Klick in BAUM_AUSWERTUNG: direkter
 * Strukturpunkt-Treffer, direkter Copy-Treffer, oder Hochklettern durch
 * Link-Ketten (verschachtelte Anbindungen mehrfach gespiegelter Dateien).
 *
 *   do {
 *       iter_target = get_iter_target(iter_click);  //volle GNode-target-
 *                                                    //Kette, s.u.
 *       if (iter_target -> Strukturpunkt) { iter_parent = iter_click; break; }
 *       else if (iter_target -> Copy)     { iter_parent = parent(iter_click); break; }
 *       else {
 *           iter_click = parent(iter_click);
 *           if (iter_target -> PDF/PDF-Section && !ist_file_link(iter_target))
 *               continue;
 *           else { iter_parent = iter_click; break; }
 *       }
 *   } while (TRUE);
 *
 * get_iter_target ist zond_tree_store_get_iter_target() - löst nur die
 * GNode-target-Kette (Link-Spiegelungen) auf, nicht die DB-Spalte "link"
 * einer Copy; eine Copy hat deshalb nie ein weiteres target, auch wenn sie
 * inhaltlich eine Anbindung repräsentiert - "iter_target -> Copy" trifft
 * also genau dann zu, wenn iter_click bei einer (echten oder gespiegelten)
 * Copy ankommt. Eine gespiegelte Copy zählt für ihre eigenen Kinder
 * trotzdem als weiterer Link-Schritt (deckt Ketten wie "Strukturpunkt ->
 * head-link auf anderen Strukturpunkt -> dessen gespiegelte Copy -> deren
 * gespiegelter Link auf dieselbe Anbindung" ab).
 *
 * ist_file_link prüft über zond_dbase_find_baum_inhalt_file(): kein
 * baum_inhalt_file gefunden -> iter_target liegt nicht in BAUM_INHALT;
 * id_file_part == node_id von iter_target -> bereits unmittelbar
 * angebunden (oberste Ebene erreicht).
 *
 * Rein DB-basiert, kein Dateizugriff - deshalb sowohl für die günstige
 * Hydrierungs-Vorprüfung (#ifdef _WIN32-Block in
 * zond_treeview_open_node()) als auch die eigentliche Öffnen-Entscheidung
 * dort nutzbar. */
static gint zond_treeview_determine_iter_parent(ZondTreeview *ztv,
		GtkTreeIter *iter_click_start, GtkTreeIter *iter_parent,
		GError **error) {
	GtkTreeIter iter_click = *iter_click_start;
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	for (;;) {
		GtkTreeIter iter_target = { 0 };
		gint node_id_target = 0;
		gint type_target = 0;
		gint link_dummy = 0;
		gint rc = 0;
		GtkTreeIter iter_click_up = { 0 };
		gboolean has_parent = FALSE;

		zond_tree_store_get_iter_target(&iter_click, &iter_target);
		node_id_target = zond_tree_store_get_node_id(&iter_target);

		rc = zond_dbase_get_type_and_link(
				ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id_target,
				&type_target, &link_dummy, error);
		if (rc)
			return -1;

		if (type_target == ZOND_DBASE_TYPE_BAUM_STRUKT) {
			*iter_parent = iter_click;
			return 0;
		}

		if (type_target == ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_COPY) {
			has_parent = gtk_tree_model_iter_parent(
					GTK_TREE_MODEL(zond_tree_store_get_tree_store(&iter_click)),
					iter_parent, &iter_click);
			if (!has_parent) //sollte nicht vorkommen - Notlösung
				*iter_parent = iter_click;
			return 0;
		}

		//"else"-Fall: iter_target ist weder Strukturpunkt noch Copy - eine
		//Ebene höher gehen und prüfen, ob das Ziel noch "unterwegs" ist
		//(FILE_PART, aber noch nicht unmittelbar angebunden) oder schon die
		//oberste Ebene erreicht hat (oder gar kein FILE_PART ist)
		has_parent = gtk_tree_model_iter_parent(
				GTK_TREE_MODEL(zond_tree_store_get_tree_store(&iter_click)),
				&iter_click_up, &iter_click);

		if (!has_parent) {
			*iter_parent = iter_click; //kein Elternknoten mehr - hier bleiben
			return 0;
		}

		if (type_target == ZOND_DBASE_TYPE_FILE_PART) {
			gint baum_inhalt_file = 0;
			gint id_file_part = 0;
			gchar *file_part_dummy = NULL;

			rc = zond_dbase_find_baum_inhalt_file(
					ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
					node_id_target, &baum_inhalt_file, &id_file_part,
					&file_part_dummy, error);
			if (rc)
				return -1;
			g_free(file_part_dummy);

			if (baum_inhalt_file && id_file_part != node_id_target) {
				//noch nicht oberste Ebene - eine Etage höher, gleiche Prüfung
				iter_click = iter_click_up;
				continue;
			}
		}

		//iter_target ist entweder gar kein FILE_PART, oder schon unmittelbar
		//angebunden (oberste Ebene) - hier bleiben, mit der bereits einen
		//Schritt höher gesetzten Position
		*iter_parent = iter_click_up;
		return 0;
	}
}

typedef enum {
	OEFFNEN_ANBINDUNG = 0, //ganze Anbindung
	OEFFNEN_AUSZUG,        //Auszug: alle Anbindungen unter dem Elternknoten
	OEFFNEN_SECTION        //nur Section/Anbindung des Knotens
} OeffnenUmfang;

//Umfang aus den Modifiern: Strg vor Shift, sonst ganze Anbindung
static OeffnenUmfang zond_treeview_umfang_aus_state(Projekt *zond) {
	if (zond->win.state & GDK_CONTROL_MASK)
		return OEFFNEN_SECTION;
	if (zond->win.state & GDK_SHIFT_MASK)
		return OEFFNEN_AUSZUG;

	return OEFFNEN_ANBINDUNG;
}

/* Elternknoten für den Auszug eines Klicks in BAUM_INHALT: die Anbindung des
 * angeklickten Knotens (der Klick selbst oder ein Vorfahre mit
 * id_file_part) und davon der Elternknoten. *found == FALSE: keine Anbindung
 * gefunden oder sie hat keinen Elternknoten (oberste Ebene). */
static gint zond_treeview_inhalt_auszug_parent(Projekt *zond,
		GtkTreeIter *iter, GtkTreeIter *iter_parent, gboolean *found,
		GError **error) {
	gint rc = 0;
	GtkTreeIter iter_target = { 0 };
	GtkTreeIter iter_anchor = *iter;
	GtkTreeModel *model = NULL;
	gint baum_inhalt_file = 0;
	gint id_file_part = 0;

	*found = FALSE;

	zond_tree_store_get_iter_target(iter, &iter_target);

	rc = zond_dbase_find_baum_inhalt_file(zond->proj.dbase_zond->zond_dbase_work,
			zond_tree_store_get_node_id(&iter_target), &baum_inhalt_file,
			&id_file_part, NULL, error);
	if (rc)
		return -1;

	if (!baum_inhalt_file)
		return 0;

	model = GTK_TREE_MODEL(zond_tree_store_get_tree_store(iter));

	//Section unterhalb der Anbindung: zur Anbindung hochgehen
	while (zond_tree_store_get_node_id(&iter_anchor) != id_file_part) {
		GtkTreeIter iter_up = { 0 };

		if (!gtk_tree_model_iter_parent(model, &iter_up, &iter_anchor))
			return 0;

		iter_anchor = iter_up;
	}

	*found = gtk_tree_model_iter_parent(model, iter_parent, &iter_anchor);

	return 0;
}

static gint zond_treeview_open_node(Projekt *zond, GtkTreeIter *iter,
		gboolean open_with, OeffnenUmfang umfang, gboolean neue_instanz,
		GError **error) {
	gint rc = 0;
	SondFilePart* sfp = NULL;
	gint node_id = 0;
	Anbindung anbindung_node = { 0 };
	DisplayedDocument* dd = NULL;
	PdfPos pdf_pos = { 0 };
	GtkTreeIter iter_target = { 0 };
	Baum baum = KEIN_BAUM;
	Baum baum_click = KEIN_BAUM;
	GtkTreeIter iter_parent = { 0 };
	gboolean have_iter_parent = FALSE;
	gchar *file_part_target = NULL;

	//Baum der KLICKPOSITION (unaufgelöst) - entscheidet, ob überhaupt
	//Auswertungsverzeichnis-Logik (Auszug) in Frage kommt
	baum_click = zond_tree_store_get_root(zond_tree_store_get_tree_store(iter));

	zond_tree_store_get_iter_target(iter, &iter_target);
	baum = zond_tree_store_get_root(zond_tree_store_get_tree_store(&iter_target));

	/* iter_parent wird hier EINMALIG ermittelt, sobald feststeht, dass der
	 * Klick in den Auszug-Pfad mündet: Umfang Auszug, oder Knoten ohne
	 * eigenen Inhalt (Strukturpunkt). Sowohl der SeaDrive-Hydrierungs-
	 * Vorabcheck unten (_WIN32) als auch die open_auszug()-Weiche ganz unten
	 * verwenden danach nur noch diesen Wert - zwischen beiden Stellen ändert
	 * sich der Baum nicht (SeaDrive-Hydrierung wirkt nur auf BAUM_FS),
	 * iter_parent bleibt also gültig. Die leichte, rein DB-basierte
	 * zond_treeview_get_filepart_and_section() reicht hier aus, da sie für
	 * denselben Knoten dasselbe NULL/nicht-NULL-Ergebnis liefert wie das
	 * spätere "echte" sfp aus get_filepart_from_iter(). */
	{
		gint ret = 0;

		ret = zond_treeview_get_filepart_and_section(
				ZOND_TREEVIEW(zond->trees.treeview[baum]), &iter_target,
				&file_part_target, NULL, error);
		if (ret == -1)
			return -1;

		if (!open_with && (!file_part_target || umfang == OEFFNEN_AUSZUG)) {
			if (baum_click == BAUM_AUSWERTUNG) {
				ret = zond_treeview_determine_iter_parent(
						ZOND_TREEVIEW(zond->trees.treeview[BAUM_AUSWERTUNG]), iter,
						&iter_parent, error);
				if (ret == -1) {
					g_free(file_part_target);
					return -1;
				}
				have_iter_parent = TRUE;
			}
			else if (!file_part_target) {
				iter_parent = *iter; //Strukturpunkt: Auszug seiner Kinder
				have_iter_parent = TRUE;
			}
			else {
				ret = zond_treeview_inhalt_auszug_parent(zond, iter,
						&iter_parent, &have_iter_parent, error);
				if (ret == -1) {
					g_free(file_part_target);
					return -1;
				}
			}

			/* Kein echter Elternknoten (z.B. Copy auf oberster Ebene von
			 * BAUM_AUSWERTUNG): determine_iter_parent() liefert dann den
			 * Klick-Knoten selbst, dessen Kinder-Auszug leer wäre. Trägt
			 * das Ziel eigenen Inhalt, stattdessen ganze Anbindung - auch
			 * für den Hydrierungscheck unten (Einzeldatei). */
			if (file_part_target && have_iter_parent
					&& iter_parent.user_data == iter->user_data)
				have_iter_parent = FALSE;
		}
	}

#ifdef _WIN32
	/* Doppelklick auf eine noch nicht hydrierte SeaDrive-Datei im
	 * Bestands-/Auswertungsverzeichnis darf die UI nicht blockieren - der
	 * Hydrierungscheck muss daher VOR jedem Dateizugriff laufen und darf
	 * dafür selbst keinen Dateizugriff brauchen. get_filepart_from_iter()
	 * scheidet deshalb aus (baut ein SondFilePart auf, das dafür die
	 * ersten 2048 Bytes liest, was bei einer nicht hydrierten Datei selbst
	 * schon die synchrone Hydrierung auslöst). Stattdessen rein per
	 * zond_treeview_get_filepart_and_section() (DB-/Baum-Abfrage, kein
	 * Dateizugriff): der Dateisystem-Vorfahre wird direkt aus dem
	 * file_part-String bestimmt (Teil vor einem evtl. "//"). get_filepart_
	 * from_iter() (mit echtem Inhaltssniffing) läuft erst NACH positivem
	 * Hydrierungs-Check.
	 *
	 * Die Auszug-Entscheidung (Anzeige-Elternknoten ist Strukturpunkt?)
	 * wird ebenfalls hier vorgezogen, damit je nach Ergebnis genau EINMAL
	 * der Einzel- oder der Multi-Hydrierungscheck läuft, nie beide - sonst
	 * würde bei einem Klick auf eine Anbindung mit Strukturpunkt-Eltern
	 * zunächst eine Einzeldatei-Hydrierung für nur diese eine Datei
	 * angestoßen, bevor der Auszug-Pfad mit
	 * sond_seadrive_load_sync() ohnehin alle Geschwister
	 * gebündelt behandelt. Die spätere Neuberechnung von iter_parent per
	 * get_filepart_from_iter() weiter unten bleibt bestehen und
	 * entscheidet weiterhin, ob zond_treeview_open_auszug() oder
	 * zond_treeview_open_single_view() aufgerufen wird - ist an dieser
	 * Stelle aber gefahrlos, weil die betroffenen Dateien bereits
	 * hydriert sind. */
	SondTreeviewFM *stvfm_fs = SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]);

	if (stvfm_fs && sond_treeviewfm_is_seadrive_path(stvfm_fs)) {
		const gchar *root = sond_treeviewfm_get_root(stvfm_fs);

		/* file_part_target und iter_parent/have_iter_parent wurden bereits
		 * ganz oben in dieser Funktion einmalig ermittelt (s. dortigen
		 * Kommentar) - hier nur noch verwendet. */
		if (have_iter_parent) {
			gint hyd_rc = 0;

			hyd_rc = zond_treeview_auszug_ensure_hydrated(zond,
					ZOND_TREEVIEW(zond->trees.treeview[baum_click]),
					&iter_parent, error);
			if (hyd_rc == -1) {
				g_free(file_part_target);
				return -1;
			}
			if (hyd_rc == 1) {
				g_free(file_part_target);
				return 0;
			}
		}
		else if (root && file_part_target) {
			const gchar *sep = g_strstr_len(file_part_target, -1, "//");
			gchar *rel = sep ? g_strndup(file_part_target, sep - file_part_target)
					: g_strdup(file_part_target);
			gchar *full_path = g_strconcat(root, "/", rel, NULL);
			gboolean is_local = sond_seadrive_load_file_sync(
					GTK_WINDOW(zond->win.app_window), full_path);
			g_free(rel);
			g_free(full_path);

			if (!is_local) {
				g_free(file_part_target);
				return 0;
			}
		}
	}
#endif

	g_free(file_part_target);
	file_part_target = NULL;

	rc = get_filepart_from_iter(ZOND_TREEVIEW(zond->trees.treeview[baum]),
			&iter_target, &sfp, &anbindung_node, &node_id, error);
	if (rc)
		return -1;

	if (!sfp && (open_with || !have_iter_parent))
		return 0;

	//mit externem Programm oder mit renderer öffnen
	if (open_with || (sfp && !SOND_IS_FILE_PART_PDF(sfp))) {//wenn kein pdf oder mit Programmauswahl zu öffnen:
		rc = sond_renderer_open_file_part(sfp, open_with, error);
		g_object_unref(sfp);
		if (rc)
			return -1;

		return 0;
	}

	if (!have_iter_parent) {
		//ganze Anbindung oder nur Section (Einzelansicht)
		rc = zond_treeview_open_single_view(zond, sfp, &anbindung_node, node_id,
				(umfang == OEFFNEN_SECTION), (zond->win.state & GDK_MOD1_MASK), &dd,
				&pdf_pos, error);
		if (rc)
			return -1;
	}
	else { //Auszug
		if (sfp)
			g_object_unref(sfp);

		/* Hydrierungscheck (Multi) läuft bereits vorgezogen ganz oben in
		 * dieser Funktion, hier nicht mehr nötig. iter_parent wurde dort
		 * ebenfalls schon ermittelt.
		 *
		 * iter_pos == NULL genau dann, wenn iter_parent == iter selbst ist
		 * (direkter Strukturpunkt-Treffer, s. zond_treeview_determine_
		 * iter_parent()) - dann soll ohne Positions-Treffer geöffnet werden
		 * (Anfang bzw. bei Alt Ende des letzten Kindes). */
		rc = zond_treeview_open_auszug(ZOND_TREEVIEW(zond->trees.treeview[baum_click]),
				&iter_parent,
				(iter_parent.user_data == iter->user_data) ? NULL : iter,
				(zond->win.state & GDK_MOD1_MASK), &dd, &pdf_pos, error);
		if (rc) {
			document_free_displayed_documents(dd);

			return -1;
		}
	}

	if (dd) {
		gint rc = 0;

		rc = zond_treeview_oeffnen_internal_viewer(zond, dd,
				&pdf_pos, neue_instanz, NULL, error);
		if (rc) {
			document_free_displayed_documents(dd);

			return -1;
		}
	}

	return 0;
}

static void zond_treeview_row_activated(GtkTreeView *tree_view,
		GtkTreePath *path, GtkTreeViewColumn *column, gpointer user_data) {
	GActionGroup *ag = G_ACTION_GROUP(
			sond_treeview_get_action_group(SOND_TREEVIEW(tree_view)));
	if (ag && g_action_group_has_action(ag, "oeffnen"))
		g_action_group_activate_action(ag, "oeffnen", g_variant_new_boolean(FALSE));
}

typedef struct _SSelectionChangeIcon {
	Projekt *zond;
	const gchar *icon_name;
} SSelectionChangeIcon;

static gint zond_treeview_selection_change_icon_foreach(SondTreeview *tree_view,
		GtkTreeIter *iter, gpointer data, GError **error) {
	gint rc = 0;
	gint node_id = 0;
	SSelectionChangeIcon *s_selection = NULL;

	s_selection = data;

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(tree_view)), iter,
			2, &node_id, -1);

	rc = zond_dbase_update_icon_name(
			s_selection->zond->proj.dbase_zond->zond_dbase_work, node_id,
			s_selection->icon_name, error);
	if (rc)
		return -1;

	//neuen icon_name im tree speichern
	zond_tree_store_set(iter, s_selection->icon_name, NULL, 0);

	return 0;
}

/* --------------------------------------------------------------------------
 * GSimpleAction-Wrapper fuer ZondTreeview-Kontextmenu
 * -------------------------------------------------------------------------- */
//Die stv.-Actions bekommen den Baum als user_data: gemeint ist der Baum der Action, nicht der mit Fokus
static Projekt* ztv_zond(gpointer d) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ZOND_TREEVIEW(d));

	return ztv_priv->zond;
}
static Baum ztv_baum(gpointer d) {
	return (Baum) sond_treeview_get_id(SOND_TREEVIEW(d));
}

static void zond_treeview_action_einf_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);
	gint rc = 0; GError *error = NULL;
	rc = zond_treeview_insert_node(zond, ztv_baum(d), FALSE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Punkt einf\u00fcgen fehlgeschlagen\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Punkt darf nicht als Unterpunkt von Datei eingef\u00fcgt werden", NULL);
	else if (rc == 2) display_message(zond->win.app_window, "Punkt darf nicht als Unterpunkt von Link eingef\u00fcgt werden", NULL);
}
static void zond_treeview_action_einf_up(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);
	gint rc = 0; GError *error = NULL;
	rc = zond_treeview_insert_node(zond, ztv_baum(d), TRUE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Punkt einf\u00fcgen fehlgeschlagen\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Punkt darf nicht als Unterpunkt von Datei eingef\u00fcgt werden", NULL);
	else if (rc == 2) display_message(zond->win.app_window, "Punkt darf nicht als Unterpunkt von Link eingef\u00fcgt werden", NULL);
}
static void zond_treeview_action_paste_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	rc = zond_treeview_paste_clipboard(zond, ztv_baum(d), FALSE, FALSE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Fehler Einf\u00fcgen Clipboard\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Einf\u00fcgen als Unterpunkt einer Datei nicht zul\u00e4ssig", NULL);
}
static void zond_treeview_action_paste_up(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	rc = zond_treeview_paste_clipboard(zond, ztv_baum(d), TRUE, FALSE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Fehler Einf\u00fcgen Clipboard\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Einf\u00fcgen als Unterpunkt einer Datei nicht zul\u00e4ssig", NULL);
}
static void zond_treeview_action_paste_link_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	rc = zond_treeview_paste_clipboard(zond, ztv_baum(d), FALSE, TRUE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Fehler Einf\u00fcgen Clipboard\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Einf\u00fcgen als Unterpunkt einer Datei nicht zul\u00e4ssig", NULL);
}
static void zond_treeview_action_paste_link_up(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	rc = zond_treeview_paste_clipboard(zond, ztv_baum(d), TRUE, TRUE, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Fehler Einf\u00fcgen Clipboard\n\n", error->message, NULL); g_error_free(error); }
	else if (rc == 1) display_message(zond->win.app_window, "Einf\u00fcgen als Unterpunkt einer Datei nicht zul\u00e4ssig", NULL);
}
static void zond_treeview_action_loeschen(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; gint rc_commit = 0; GError *error = NULL;
	g_autoptr(SLoeschen) s = zond_treeview_loeschen_new(zond);

	/* Das Löschen mehrerer hundert Unterknoten würde >20 Sek. dauern:
	 * jeder einzelne zond_dbase_remove_node()-Aufruf committet für sich
	 * (SAVEPOINT/RELEASE) - bei erzwungenem synchronous=FULL ein echter
	 * fsync() PRO gelöschtem Knoten (wie beim Anbinden). Deshalb ist die
	 * ganze Lösch-Operation in eine Transaktion eingepackt - ein einziger
	 * fsync für alles. Anders als beim Anbinden (das bei Abbruch/Fehler
	 * bewusst trotzdem committet) gibt es bei rc == -1 (echter DB-Fehler,
	 * kommt praktisch nie vor) ein echtes ROLLBACK - kein halb gelöschter
	 * Baum bei einem echten DB-Fehler. */
	rc = zond_dbase_begin(zond->proj.dbase_zond->zond_dbase_work, &error);
	if (rc) {
		display_message(zond->win.app_window, "Transaktion konnte nicht gestartet werden\n\n", error->message, NULL);
		g_error_free(error);
		return;
	}

	rc = sond_treeview_selection_foreach(SOND_TREEVIEW(d), zond_treeview_selection_loeschen_foreach, s, &error);

	if (rc == -1) {
		zond_dbase_rollback(zond->proj.dbase_zond->zond_dbase_work, NULL);
		display_message(zond->win.app_window, "L\u00f6schen fehlgeschlagen\n\n", error->message, NULL);
		g_error_free(error);
		zond_treeview_nach_rollback(zond, NULL);
		return;
	}

	rc_commit = zond_dbase_commit(zond->proj.dbase_zond->zond_dbase_work, &error);
	if (rc_commit) {
		display_message(zond->win.app_window, "Transaktion konnte nicht abgeschlossen werden\n\n", error->message, NULL);
		g_error_free(error);
		zond_dbase_rollback(zond->proj.dbase_zond->zond_dbase_work, NULL);
		zond_treeview_nach_rollback(zond, NULL);
		return;
	}

	zond_treeview_loeschen_melden(s, SOND_TREEVIEW(d), "Gel\u00f6scht");
}
static void zond_treeview_action_anb_entf(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	g_autoptr(SLoeschen) s = zond_treeview_loeschen_new(zond);
	if (ztv_baum(d) != BAUM_INHALT) return;
	rc = sond_treeview_selection_foreach(zond->trees.treeview[BAUM_INHALT], zond_treeview_selection_entfernen_anbindung_foreach, s, &error);
	if (rc == -1) { display_message(zond->win.app_window, "L\u00f6schen von Anbindungen fehlgeschlagen\n\n", error->message, NULL); g_error_free(error); }
	zond_treeview_loeschen_melden(s, SOND_TREEVIEW(d), "Entfernt");
}
static void zond_treeview_action_jump(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);
	GtkTreeIter iter = { 0 };
	if (!sond_treeview_get_cursor(SOND_TREEVIEW(d), &iter)) return;
	if (zond_tree_store_is_link(&iter)) zond_treeview_jump_to_link_target(zond, &iter);
	else {
		gint rc = 0; GError *error = NULL;
		rc = zond_treeview_jump_to_origin(ZOND_TREEVIEW(d), &iter, &error);
		if (rc) { display_message(zond->win.app_window, "Fehler Sprung zu Herkunft\n\n", error->message, NULL); g_error_free(error); }
	}
}
//Herkunft und Verwendung des Knotens unter dem Cursor (#186)
static void zond_treeview_action_verwendung(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);
	GtkTreeIter iter = { 0 };
	GError *error = NULL;
	gint node_id = 0;

	if (!zond_project_is_open(zond))
		return;
	if (!sond_treeview_get_cursor(SOND_TREEVIEW(d), &iter))
		return;

	//Kopfzeile eines Links: Link selbst (Ursprung = Ziel, Link markiert);
	//sonst liefert Spalte 2 auch bei gespiegelten Zeilen die Ziel-ID
	node_id = zond_tree_store_get_link_head_nr(&iter);
	if (!node_id)
		gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(d)), &iter, 2,
				&node_id, -1);

	if (verwendung_anzeigen(zond, node_id, NULL, NULL, &error)) {
		display_message(zond->win.app_window,
				"Herkunft und Verwendung nicht verf\u00fcgbar\n\n", error->message,
				NULL);
		g_error_free(error);
	}
}

static void zond_treeview_oeffnen_ausfuehren(ZondTreeview *ztv,
		gboolean open_with, OeffnenUmfang umfang, gboolean neue_instanz) {
	Projekt *zond = ztv_zond(ztv);
	GtkTreeIter iter = { 0 };
	GError *error = NULL;
	gint rc = 0;

	if (!sond_treeview_get_cursor(SOND_TREEVIEW(ztv), &iter))
		return;

	rc = zond_treeview_open_node(zond, &iter, open_with, umfang, neue_instanz,
			&error);
	if (rc) {
		//Abbruch des Passwortdialogs ist kein Fehler
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			display_message(zond->win.app_window, "Fehler beim \u00d6ffnen Knoten:\n\n",
					error->message, NULL);
		g_error_free(error);
	}

	return;
}

static void zond_treeview_action_oeffnen(GSimpleAction *a,
		GVariant *p, gpointer d) {
	zond_treeview_oeffnen_ausfuehren(ZOND_TREEVIEW(d), g_variant_get_boolean(p),
			zond_treeview_umfang_aus_state(ztv_zond(d)), FALSE);
}

//Parameter: "anbindung", "auszug" oder "section"
static void zond_treeview_action_oeffnen_neu(GSimpleAction *a,
		GVariant *p, gpointer d) {
	const gchar *umfang_str = g_variant_get_string(p, NULL);
	OeffnenUmfang umfang = OEFFNEN_ANBINDUNG;

	if (!g_strcmp0(umfang_str, "auszug"))
		umfang = OEFFNEN_AUSZUG;
	else if (!g_strcmp0(umfang_str, "section"))
		umfang = OEFFNEN_SECTION;

	zond_treeview_oeffnen_ausfuehren(ZOND_TREEVIEW(d), FALSE, umfang, TRUE);
}

static void zond_treeview_action_icon(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d); gint rc = 0; GError *error = NULL;
	gint icon_id = g_variant_get_int32(p);
	SSelectionChangeIcon s_selection = { zond, zond->app.icon[icon_id].icon_name };
	rc = sond_treeview_selection_foreach(SOND_TREEVIEW(d), zond_treeview_selection_change_icon_foreach, (gpointer) &s_selection, &error);
	if (rc == -1) { display_message(zond->win.app_window, "Icon \u00e4ndern fehlgeschlagen\n\n", error->message, NULL); g_error_free(error); }
}

static void zond_treeview_action_indexsuche_auswahl(GSimpleAction *a,
		GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);

	//der Baum dieser Action ist gemeint
	zond_indexsuche_activate_fuer_baum(zond, ztv_baum(d));
}

static void zond_treeview_action_index_erstellen_auswahl(GSimpleAction *a,
		GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);

	/* Analogon zu zond_treeview_action_indexsuche_auswahl() oberhalb,
	 * s. dortigen Kommentar. */
	zond_index_erstellen_activate_fuer_baum(zond, ztv_baum(d));
}

static void zond_treeview_action_index_loeschen_auswahl(GSimpleAction *a,
		GVariant *p, gpointer d) {
	Projekt *zond = ztv_zond(d);

	/* Analogon zu zond_treeview_action_indexsuche_auswahl() oberhalb,
	 * s. dortigen Kommentar. */
	zond_index_loeschen_activate_fuer_baum(zond, ztv_baum(d));
}

/* Wendet pin_state auf alle real referenzierten Dateien der aktuellen
 * Auswahl in ztv an. Nutzt dieselbe Aggregation wie die Indexsuche
 * (zond_treeview_get_selected_fileparts()) - Seitenbereiche werden dabei
 * ignoriert (Pinnen ist dateiweise; Pin entfernen und Cache leeren wirken
 * nur auf ganze Dateien, Teile werden übersprungen), mehrere Anbindungen auf dieselbe
 * Datei ergeben in der Auswahl ohnehin nur einen Eintrag. Verschachtelte Fileparts
 * (Seite in PDF, ZIP-Eintrag, Mail-Anhang) werden auf die äußere Datei (Teil vor
 * dem ersten "//") zurückgeführt - analog zu
 * zond_treeview_get_seadrive_badge() weiter oben. */
void zond_treeview_seadrive_apply_to_selection(ZondTreeview *ztv,
		guint pin_state) {
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	Projekt *zond = ztv_priv->zond;
	SondTreeviewFM *stvfm_fs = NULL;
	const gchar *root = NULL;
	GHashTable *ht_fileparts = NULL;
	GPtrArray *items = NULL;
	GHashTableIter iter;
	gpointer key = NULL;
	gpointer value = NULL;
	GError *error = NULL;

	if (!zond->trees.treeview[BAUM_FS])
		return;

	stvfm_fs = SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]);
	if (!sond_treeviewfm_is_seadrive_path(stvfm_fs))
		return; /* kein SeaDrive-Projekt - Menüpunkte sind dann ohne Wirkung */

	root = sond_treeviewfm_get_root(stvfm_fs);
	if (!root)
		return;

	ht_fileparts = zond_treeview_get_selected_fileparts(ztv, FALSE, &error);
	if (!ht_fileparts) {
		display_message(zond->win.app_window,
				"Fehler beim Ermitteln der Auswahl:\n",
				error ? error->message : "?", NULL);
		g_clear_error(&error);
		return;
	}
	if (g_hash_table_size(ht_fileparts) == 0) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		g_hash_table_destroy(ht_fileparts);
		return;
	}

	//Auf reale Dateisystempfade zurückführen; die Regeln stehen in sond_seadrive_pin_apply()
	items = sond_seadrive_pin_items_new();

	g_hash_table_iter_init(&iter, ht_fileparts);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gchar const *file_part = key;
		SondPageRange *range = value;
		//Teil einer Datei: Container-Eintrag oder Seitenbereich (auch der Message-Header);
		//die angebundene PDF (Seitenbaum) und die angebundene Mail stehen für die Datei selbst
		gboolean part = strstr(file_part, "//") ||
				(range && !range->pdf_pagetree_only && !range->gmessage_message);
		gchar const *sep = strstr(file_part, "//");
		gchar *rel = sep ? g_strndup(file_part, (gsize) (sep - file_part)) :
				g_strdup(file_part);
		gchar *full_path = NULL;

		if (!*rel) {
			g_free(rel);
			continue;
		}

		full_path = g_strconcat(root, "/", rel, NULL);
		sond_seadrive_pin_items_add(items, full_path, FALSE, part);
		g_free(full_path);
		g_free(rel);
	}
	g_hash_table_destroy(ht_fileparts);

	{
		GPtrArray *failed = g_ptr_array_new_with_free_func(g_free);
		guint skipped = sond_seadrive_pin_apply(items, pin_state, root,
				sond_file_part_release_handles, failed);

		if (skipped > 0)
			display_message(zond->win.app_window,
					"Teile von Dateien wurden übersprungen.\n\n"
					"Pin entfernen und Cache leeren wirken nur auf ganze Dateien.",
					NULL);

		//gescheiterte Dateien gesammelt melden
		sond_seadrive_pin_report_failures(GTK_WIDGET(zond->win.app_window), failed);
		g_ptr_array_unref(failed);
	}
	g_ptr_array_unref(items);

	/* Entpinnen ändert das Attribut sofort: alle drei Bäume neu zeichnen */
	if (pin_state != STVFM_PIN_STATE_PINNED) {
		gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[BAUM_FS]));
		for (gint b = BAUM_INHALT; b <= BAUM_AUSWERTUNG; b++) {
			if (!zond->trees.treeview[b])
				continue;
			zond_treeview_seadrive_invalidate(ZOND_TREEVIEW(zond->trees.treeview[b]));
			gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[b]));
		}
	}
}

static void zond_treeview_action_sd_pin_sel(GSimpleAction *a, GVariant *p,
		gpointer d) {
	zond_treeview_seadrive_apply_to_selection(
			ZOND_TREEVIEW(d),
			STVFM_PIN_STATE_PINNED);
}
static void zond_treeview_action_sd_unspec_sel(GSimpleAction *a, GVariant *p,
		gpointer d) {
	zond_treeview_seadrive_apply_to_selection(
			ZOND_TREEVIEW(d),
			STVFM_PIN_STATE_UNSPECIFIED);
}
static void zond_treeview_action_sd_unpin_sel(GSimpleAction *a, GVariant *p,
		gpointer d) {
	zond_treeview_seadrive_apply_to_selection(
			ZOND_TREEVIEW(d),
			STVFM_PIN_STATE_UNPINNED);
}

static void zond_treeview_init_contextmenu(ZondTreeview *ztv) {
	/* Instanzspezifische Aktionen registrieren.
	 * GMenu-Sections wurden bereits in class_init aufgebaut. */
	GSimpleActionGroup *ag = sond_treeview_get_action_group(SOND_TREEVIEW(ztv));
	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);
	Projekt *zond = ztv_priv->zond;

	struct { const gchar *name; GCallback cb; const GVariantType* type; } acts[] = {
		{ "einf-ge",       G_CALLBACK(zond_treeview_action_einf_ge),		NULL},
		{ "einf-up",       G_CALLBACK(zond_treeview_action_einf_up),		NULL},
		{ "paste-ge",      G_CALLBACK(zond_treeview_action_paste_ge),		NULL},
		{ "paste-up",      G_CALLBACK(zond_treeview_action_paste_up),		NULL},
		{ "paste-link-ge", G_CALLBACK(zond_treeview_action_paste_link_ge), 	NULL},
		{ "paste-link-up", G_CALLBACK(zond_treeview_action_paste_link_up),	NULL},
		{ "loeschen",      G_CALLBACK(zond_treeview_action_loeschen),		NULL},
		{ "anb-entf",      G_CALLBACK(zond_treeview_action_anb_entf),		NULL},
		{ "jump",          G_CALLBACK(zond_treeview_action_jump),			NULL},
		{ "verwendung",    G_CALLBACK(zond_treeview_action_verwendung),	NULL},
		{ "oeffnen",       G_CALLBACK(zond_treeview_action_oeffnen),
				G_VARIANT_TYPE_BOOLEAN},
		{ "oeffnen-neu",   G_CALLBACK(zond_treeview_action_oeffnen_neu),
				G_VARIANT_TYPE_STRING},
		{ "icon",          G_CALLBACK(zond_treeview_action_icon),
				G_VARIANT_TYPE_INT32},
		{ "indexsuche-sel", G_CALLBACK(zond_treeview_action_indexsuche_auswahl), NULL},
		{ "index-erstellen-sel", G_CALLBACK(zond_treeview_action_index_erstellen_auswahl), NULL},
		{ "index-loeschen-sel", G_CALLBACK(zond_treeview_action_index_loeschen_auswahl), NULL},
		{ "sd-pin-sel",     G_CALLBACK(zond_treeview_action_sd_pin_sel),     NULL},
		{ "sd-unspec-sel",  G_CALLBACK(zond_treeview_action_sd_unspec_sel),  NULL},
		{ "sd-unpin-sel",   G_CALLBACK(zond_treeview_action_sd_unpin_sel),   NULL}
	};

	for (guint i = 0; i < G_N_ELEMENTS(acts); i++) {
		GSimpleAction *act = g_simple_action_new(acts[i].name, acts[i].type);
		g_signal_connect(act, "activate", acts[i].cb, ztv);
		g_action_map_add_action(G_ACTION_MAP(ag), G_ACTION(act));
		g_object_unref(act);
	}

	/* Icon-Submenu befuellen (nur erste Instanz befuellt das Submenu) */
	GMenu *gmenu_icons = ZOND_TREEVIEW_GET_CLASS(ztv)->gmenu_icons;
	if (g_menu_model_get_n_items(G_MENU_MODEL(gmenu_icons)) == 0) {
		for (gint i = 0; i < NUMBER_OF_ICONS; i++) {
			GMenuItem *item = g_menu_item_new(zond->app.icon[i].display_name, NULL);
			GIcon *icon = g_themed_icon_new(zond->app.icon[i].icon_name);

			g_menu_item_set_action_and_target_value(item, "stv.icon",
					g_variant_new_int32(i));
			g_menu_item_set_icon(item, icon);
			g_object_unref(icon);
			g_menu_append_item(gmenu_icons, item);
			g_object_unref(item);
		}
	}

	return;
}

ZondTreeview*
zond_treeview_new(Projekt *zond, gint root_node_id) {
	ZondTreeview *ztv = NULL;
	ZondTreeviewPrivate *ztv_priv = NULL;

	ztv = g_object_new(ZOND_TYPE_TREEVIEW, NULL);

	ztv_priv = zond_treeview_get_instance_private(ztv);
	ztv_priv->zond = zond;
	sond_treeview_set_id(SOND_TREEVIEW(ztv), root_node_id);
	zond_tree_store_set_root(
			ZOND_TREE_STORE(gtk_tree_view_get_model( GTK_TREE_VIEW(ztv) )),
			root_node_id);

	zond_treeview_init_contextmenu(ztv);

	/* Doppelklick = angebundene Datei öffnen */
	g_signal_connect(ztv, "row-activated",
			G_CALLBACK(zond_treeview_row_activated), zond);

	/* Rekursives Aufklappen: Link-Kreise nach einer Ebene stoppen */
	g_signal_connect(ztv, "expand-collapse-cursor-row",
			G_CALLBACK(zond_treeview_expand_collapse_cursor_row), NULL);
	g_signal_connect_after(ztv, "expand-collapse-cursor-row",
			G_CALLBACK(zond_treeview_expand_collapse_cursor_row_after), NULL);
	g_signal_connect(ztv, "test-expand-row",
			G_CALLBACK(zond_treeview_test_expand_row), NULL);

	/* Zeile expandiert: Link nachladen + Spaltenbreite anpassen */
	g_signal_connect(ztv, "row-expanded",
			G_CALLBACK(zond_treeview_row_expanded), zond);

	return ztv;
}

/* Löst die Link-Platzhalter (negative node_id) der Geschwister ab iter (NULL: oberste
 * Ebene) und ihrer Nachkommen auf. Die Geschwister laufen in einer Schleife, nur die
 * Kinder rekursiv: die Tiefe bleibt die Baumtiefe, auch bei sehr breiten Ebenen. */
static gint zond_treeview_insert_links_foreach(ZondTreeview *ztv,
		GtkTreeIter *iter_start, GError **error) {
	GtkTreeModel *model = gtk_tree_view_get_model(GTK_TREE_VIEW(ztv));
	GtkTreeIter iter = { 0 };

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (iter_start)
		iter = *iter_start;
	else if (!gtk_tree_model_iter_children(model, &iter, NULL))
		return 0;

	for (;;) {
		gchar *icon_name = NULL;
		gint node_id = 0;
		gint head_nr = 0;
		gboolean has_next = FALSE;
		GtkTreeIter iter_next = { 0 };

		gtk_tree_model_get(model, &iter, 0, &icon_name, 2, &node_id, -1);

		//nur ein Link-Platzhalter (node_id < 0) trägt die Nummer im Icon-Feld
		if (node_id < 0 && icon_name)
			head_nr = atoi(icon_name);
		g_free(icon_name);

		if (node_id >= 0) {
			GtkTreeIter iter_child = { 0 };

			if (gtk_tree_model_iter_children(model, &iter_child, &iter)) {
				if (zond_treeview_insert_links_foreach(ztv, &iter_child, error))
					return -1;
			}

			iter_next = iter;
			has_next = gtk_tree_model_iter_next(model, &iter_next);
		} else {
			GtkTreeIter iter_anchor = { 0 };
			gboolean child = FALSE;
			GtkTreeIter *iter_target = NULL;
			gint root = 0;
			gint rc = 0;
			GError *error_root = NULL;

			iter_next = iter;
			has_next = gtk_tree_model_iter_next(model, &iter_next);

			node_id *= -1;

			rc = zond_treeview_get_root(ztv, node_id, &root, &error_root);

			/* root muss BAUM_INHALT oder BAUM_AUSWERTUNG sein, um gültig als
			 * Index in zond->trees.treeview[] zu dienen - alles andere (insbesondere
			 * 0, was bei einer beschädigten Projektdatei mit fehlerhaft
			 * verketteten Baum-Wurzeln vorkommen kann) würde auf treeview[BAUM_FS]
			 * (falscher GObject-Typ) oder außerhalb des Arrays zeigen und
			 * abstürzen. Ein solcher Link wird nicht angezeigt, das Projekt aber
			 * trotzdem geladen, damit die Prüfung (Extras, Datenbank prüfen) den
			 * Fehler zeigen und beheben kann. */
			if (rc || (root != BAUM_INHALT && root != BAUM_AUSWERTUNG)) {
				LOG_WARN("%s: Link auf Knoten %d wird nicht angezeigt (Ziel ohne "
						"gültige Baum-Wurzel, root=%d): %s", __func__, node_id, root,
						error_root ? error_root->message : "");
				g_clear_error(&error_root);
				zond_tree_store_remove(&iter);
			} else {
				//iter_anchor basteln
				iter_anchor = iter;
				if (((GNode*) (iter.user_data))->prev == NULL) {
					iter_anchor.user_data = ((GNode*) (iter.user_data))->parent;
					child = TRUE;
				} else {
					iter_anchor.user_data = ((GNode*) (iter.user_data))->prev;
					child = FALSE;
				}
				zond_tree_store_remove(&iter);

				//iter_target ermitteln
				iter_target = zond_tree_store_get_iter_by_node_id(
						ZOND_TREE_STORE(gtk_tree_view_get_model(
								GTK_TREE_VIEW(ztv_priv->zond->trees.treeview[root]))),
						node_id);
				if (!iter_target) {
					//der Link ist schon entfernt; defekte Ziele s.o.
					LOG_WARN("%s: Link auf Knoten %d wird nicht angezeigt (Ziel im "
							"Baum nicht gefunden)", __func__, node_id);
				} else {
					zond_tree_store_insert_link(iter_target, head_nr,
							zond_tree_store_get_tree_store(&iter_anchor),
							zond_tree_store_iter_is_root(&iter_anchor) ?
									NULL : &iter_anchor, child, &iter); //iter existiert, ist aber bis hierhin nutzlos

					gtk_tree_iter_free(iter_target);

					//weiter hinter dem neu eingefügten Link
					iter_next = iter;
					has_next = gtk_tree_model_iter_next(model, &iter_next);
				}
			}
		}

		if (!has_next)
			break;

		iter = iter_next;
	}

	return 0;
}

/* Lädt die Kinder von parent_id (Anzeige-ID) ebenenweise unter iter_parent in den Baum. Links
 * werden mit negativem Ziel und der Link-Nummer im Icon-Feld eingetragen und danach von
 * zond_treeview_insert_links_foreach() aufgelöst. */
static gint zond_treeview_load_children(ZondTreeview *ztv, gint parent_id,
		GtkTreeIter *iter_parent, GError **error) {
	GPtrArray *nodes = NULL;
	GtkTreeIter iter_prev = { 0 };
	gboolean have_prev = FALSE;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	if (zond_knoten_get_children(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
			parent_id, &nodes, error))
		return -1;

	for (guint i = 0; i < nodes->len; i++) {
		ZondKnoten *node = g_ptr_array_index(nodes, i);
		GtkTreeIter iter_new = { 0 };

		if (have_prev)
			zond_tree_store_insert(&iter_prev, FALSE, &iter_new);
		else
			zond_tree_store_insert(iter_parent, TRUE, &iter_new);

		if (node->type == ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_LINK) {
			gchar *head_nr = g_strdup_printf("%d", node->head_nr);

			zond_tree_store_set(&iter_new, head_nr, NULL, node->id * -1);
			g_free(head_nr);
		} else {
			zond_tree_store_set(&iter_new, node->icon_name, node->node_text, node->id);

			if (node->has_children && zond_treeview_load_children(ztv, node->id,
					&iter_new, error)) {
				if (node->type != ZOND_DBASE_TYPE_BAUM_INHALT_FILE) {
					g_ptr_array_unref(nodes);

					return -1;
				}

				/* Defekte Anbindung (Fehler in der Datei darunter): nicht anzeigen, das
				 * Projekt aber trotzdem laden, damit die Prüfung (Extras, Datenbank prüfen)
				 * den Fehler zeigen und beheben kann. */
				LOG_WARN("%s: Anbindung %d wird nicht angezeigt: %s", __func__,
						node->db_id, (error && *error) ? (*error)->message : "?");
				if (error)
					g_clear_error(error);
				zond_tree_store_remove(&iter_new);

				continue;
			}
		}

		iter_prev = iter_new;
		have_prev = TRUE;
	}

	g_ptr_array_unref(nodes);

	return 0;
}

gint zond_treeview_load_baum(ZondTreeview *ztv, GError **error) {
	gint rc = 0;
	gint root = 0;
	GtkTreeIter iter_root = { 0 };
	ZondTreeStore *tree_store = NULL;

	tree_store = ZOND_TREE_STORE(gtk_tree_view_get_model( GTK_TREE_VIEW(ztv) ));

	zond_tree_store_clear(tree_store);

	root = zond_tree_store_get_root(tree_store);

	//Baum ist noch leer - kein echter Anker-Iter vorhanden, also einen auf
	//die Wurzel des tree_store konstruieren (siehe zond_tree_store_insert).
	zond_tree_store_iter_init_root(tree_store, &iter_root);

	rc = zond_treeview_load_children(ztv, root, &iter_root, error);
	if (rc)
		return -1;

	rc = zond_treeview_insert_links_foreach(ztv, NULL, error);
	if (rc)
		return -1;

	return 0;
}

//Wie get_filepart_and_section(), aber für eine Knoten-ID (auch aus einem anderen Store)
static gint zond_treeview_get_filepart_for_node(ZondTreeview *ztv, gint node_id,
		gchar **file_part, gchar** section, GError **error) {
	gint type = 0;
	gint link = 0;
	gchar* file_part_local = NULL;
	gchar* section_local = NULL;
	gint rc = 0;

	ZondTreeviewPrivate *ztv_priv = zond_treeview_get_instance_private(ztv);

	rc = zond_dbase_get_node(ztv_priv->zond->proj.dbase_zond->zond_dbase_work, node_id,
			&type, &link, &file_part_local, &section_local, NULL, NULL, NULL, error);
	if (rc)
		return -1;

	if (type == ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_COPY) {
		gint rc = 0;

		node_id = link;
		rc = zond_dbase_get_node(ztv_priv->zond->proj.dbase_zond->zond_dbase_work,
				node_id, NULL, NULL, &file_part_local, &section_local, NULL, NULL, NULL,
				error);
		if (rc)
			return -1;
	}

	if (file_part)
		*file_part = file_part_local;
	else
		g_free(file_part_local);

	if (section)
		*section = section_local;
	else
		g_free(section_local);

	return node_id;
}

static gint zond_treeview_get_filepart_and_section(ZondTreeview *ztv,
		GtkTreeIter *iter, gchar **file_part, gchar** section, GError **error) {
	gint node_id = 0;

	gtk_tree_model_get(gtk_tree_view_get_model(GTK_TREE_VIEW(ztv)), iter, 2,
			&node_id, -1);

	return zond_treeview_get_filepart_for_node(ztv, node_id, file_part, section,
			error);
}

/* Parameter für zond_treeview_get_selected_fileparts_foreach() und
 * zond_treeview_fileparts_besuchen() in EINEM gpointer - die Funktion wird über
 * sond_treeview_selection_foreach() mit generischer gpointer-data-Signatur
 * aufgerufen, kann also nicht einfach einen zweiten Parameter bekommen. */
typedef struct {
	GHashTable *ht_fileparts;
	gboolean reject_unterseitig;
} ZondTreeviewGetFilepartsData;

/* Trägt die Anbindung des Knotens node_id in die Auswahl ein. *had_file_part:
 * der Knoten hat eine Anbindung. Rückgabe 0 oder -1 (Fehler). */
static gint zond_treeview_fileparts_sammeln(ZondTreeview *ztv, gint node_id,
		ZondTreeviewGetFilepartsData *gfd, gboolean *had_file_part, GError **error) {
	gchar *file_part = NULL;
	gchar *section = NULL;
	SondPageRange *range = NULL;
	Anbindung anbindung = { 0 };

	*had_file_part = FALSE;

	if (zond_treeview_get_filepart_for_node(ztv, node_id, &file_part, &section,
			error) == -1)
		return -1;

	/* Knoten ohne file_part (z.B. rein strukturierende Ordner-/Kategorie-
	 * Knoten im Auswertungsbaum ohne eigene Dateianbindung) tragen selbst
	 * nichts zur Auswahl bei. Gesammelt wird nur der file_part-String aus der
	 * Datenbank, ohne Dateizugriff und ohne Objekte (kein Lesen, keine
	 * SeaDrive-Hydrierung); die Objekte entstehen erst beim Verarbeiten,
	 * s. sond_auswahl_aufloesen(). Die Dateiart ergibt sich nur aus der Endung. */
	if (!file_part) {
		g_free(section);

		return 0;
	}

	*had_file_part = TRUE;

	{
		gchar const *mime = mime_from_extension(file_part);

		/* Anbindung auswerten: kein section (oder komplett leer) -> ganze
		 * Datei (range == NULL). Sonst wird nur der referenzierte
		 * Seitenbereich (nur ganze Seiten, Zeichen-Index wird bewusst
		 * ignoriert) (neu) indiziert. Ein reiner Text-Punkt
		 * (anbindung_is_pdf_punkt) hat kein "bis" - dann gilt bis == von
		 * (eine einzelne Seite). */
		anbindung_parse_file_section(section, &anbindung);
		g_free(section);

		if (!anbindung_is_empty(&anbindung)) {
			gint von = 0;
			gint bis = 0;

			/* Index erstellen/löschen (Auswahl): unterseitige Anbindungen
			 * (beginnen/enden nicht an Seitengrenzen, oder sind ein reiner
			 * Punkt) sind dafür nicht zulässig - Indizierung/Löschen
			 * arbeitet nur seitenweise, s. anbindung_ist_unterseitig()
			 * (anbindung.c). */
			if (gfd->reject_unterseitig && anbindung_ist_unterseitig(anbindung)) {
				g_free(file_part);
				g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
						"Die Auswahl enthält eine unterseitige Anbindung "
						"(beginnt/endet nicht an einer Seitengrenze) - das "
						"ist für Indizierung/Index löschen nicht zulässig.");

				return -1;
			}

			von = anbindung.von.seite;
			bis = anbindung_is_pdf_punkt(anbindung) ? von : anbindung.bis.seite;

			range = sond_page_range_new(von, bis);
		}
		/* Eine angebundene PDF steht hier für ihre Seiten (PageTree) -
		 * eingebettete Dateien sind eigene Fileparts "x.pdf//anhang.pdf"
		 * und werden eigens angebunden. Sonst range == NULL
		 * -> ganze Datei. */
		else if (!g_strcmp0(mime, "application/pdf"))
			range = sond_page_range_new_pdf_pagetree();
		/* Eine angebundene E-Mail steht für Header + Inline-Teile, Anhänge
		 * sind eigene Fileparts */
		else if (!g_strcmp0(mime, "message/rfc822"))
			range = sond_page_range_new_gmessage_message();
	}

	/* Mehrere ausgewählte Punkte können dieselbe Datei referenzieren -
	 * dann Vereinigung bilden: ganze Datei (range == NULL) vor "nur
	 * Seiten" vor Seitenbereichen (disjunkte Bereiche bleiben getrennt).
	 * Die Tabelle übernimmt file_part. */
	sond_auswahl_merge(gfd->ht_fileparts, file_part, range);

	return 0;
}

/* Besuchen für zond_treeview_zweig_walk(): Absteigen nur, wo es neue Information bringen kann.
 * - Knoten ohne eigene Anbindung (strukturierender Knoten): immer, in beiden Bäumen
 *   (Ordner-/Kategorie-Knoten tragen selbst nichts bei, die Dateianbindungen stecken erst in
 *   den Kindern).
 * - Knoten MIT eigener Anbindung: im Auswertungsbaum kann ein Punkt Unterpunkte mit eigener,
 *   unabhängiger Anbindung haben (frei vom Nutzer strukturiert) - dort absteigen. Im
 *   Inhaltsbaum dagegen werden Anker-Knoten strikt nach Seiten-Enthaltensein einsortiert
 *   (s. ziele_abfragen_anker_rek/anbindung_1_eltern_von_2 in ziele.c) - Kinder sind dort
 *   immer nur Teilbereiche derselben Anbindung, ihr Seitenbereich ist also bereits durch den
 *   Elternbereich abgedeckt. Absteigen würde nur Arbeit kosten, ohne das Ergebnis zu ändern. */
static gint zond_treeview_fileparts_besuchen(ZondTreeview *ztv,
		GtkTreeModel *model, GtkTreeIter *iter, gint node_id, gpointer data,
		GError **error) {
	gboolean had_file_part = FALSE;

	if (zond_treeview_fileparts_sammeln(ztv, node_id,
			(ZondTreeviewGetFilepartsData*) data, &had_file_part, error))
		return -1;

	if (had_file_part
			&& zond_tree_store_get_root(ZOND_TREE_STORE(model)) != BAUM_AUSWERTUNG)
		return 1;

	return 0;
}

static gint zond_treeview_get_selected_fileparts_foreach(SondTreeview *stv,
		GtkTreeIter *iter, gpointer data, GError **error) {
	ZondTreeview *ztv = ZOND_TREEVIEW(stv);
	gint rc = 0;
	GHashTable *visited = g_hash_table_new(g_direct_hash, g_direct_equal);

	rc = zond_treeview_zweig_walk(ztv,
			gtk_tree_view_get_model(GTK_TREE_VIEW(ztv)), iter, visited, FALSE,
			zond_treeview_fileparts_besuchen, data, error);
	g_hash_table_destroy(visited);

	return rc;
}

GHashTable* zond_treeview_get_selected_fileparts(ZondTreeview *ztv,
		gboolean reject_unterseitig, GError **error) {
	GHashTable *ht_fileparts = NULL;
	gint rc = 0;
	ZondTreeviewGetFilepartsData gfd = { 0 };

	ht_fileparts = sond_auswahl_new();

	gfd.ht_fileparts = ht_fileparts;
	gfd.reject_unterseitig = reject_unterseitig;

	rc = sond_treeview_selection_foreach(SOND_TREEVIEW(ztv),
			zond_treeview_get_selected_fileparts_foreach, &gfd, error);

	if (rc) {
		g_hash_table_destroy(ht_fileparts);
		return NULL;
	}

	return ht_fileparts;
}
