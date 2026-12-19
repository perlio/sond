/*
 zond (headerbar.c) - Akten, Beweisstücke, Unterlagen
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
#include <mupdf/pdf.h>
#include <sqlite3.h>
#include <glib/gstdio.h>
#include <tesseract/capi.h>

#include "../../znd/sond_projekt_index.h"
#include "../../gtk3/sond_dialoge.h"
#include "../../gtk3/sond_info_window.h"
#include "../../gtk3/sond_wait_cursor.h"
#include "../../misc_stdlib.h"
#include "../../sond_ocr.h"
#include "../../sond_fileparts.h"
#include "../../gtk3/sond_treeview.h"
#include "../../gtk3/sond_treeviewfm.h"
#include "../../sond_log_and_error.h"
#include "../../sond_file_helper.h"
#include "../../sond_process_file.h"
#include "../../sond_index.h"
#include "../../gtk3/sond_seadrive_load_dialog.h"
#include "../../gtk3/sond_treeviewfm_seadrive.h"

#include "../../viewer/zond_pdf_document.h"
#include "../zond_tree_store.h"
#include "../zond_treeview.h"
#include "../../znd/zond_dbase.h"
#include "../zond_indexsuche.h"
/* zond_chat.h bewußt nicht mehr eingebunden - Chat-Funktion fürs Release
 * abgeklemmt (siehe Makefile-Kommentar, Ziel "zond"), noch nicht ausgereift. */
#include "../zond_treeviewfm.h"
#include "../zond_init.h"
#include "../../zond_version.h"

#include "../20allgemein/ziele.h"
#include "../20allgemein/suchen.h"
#include "../20allgemein/verwendung.h"
#include "../20allgemein/project.h"
#include "../20allgemein/export.h"
#include "../20allgemein/xjustiz_import.h"
#include "../20allgemein/db_check_fenster.h"
#include "../20allgemein/zond_update.h"
#include "../../viewer/viewer.h"
#include "../../viewer/document.h"
#include "../99conv/test.h"

#include "headerbar.h"
#include "app_window.h"


/* ============================================================================
 * HILFSFUNKTIONEN
 * ========================================================================== */
//parameter: nur für Aktionen mit Parametertyp (floating, wird von GLib übernommen), sonst NULL
static void activate_baum_action_param(Projekt *zond, const gchar *action_name,
		GVariant *parameter) {
	if (zond_baum_aktuell(zond) == KEIN_BAUM) {
		if (parameter)
			g_variant_unref(g_variant_ref_sink(parameter));
		return;
	}
	GActionGroup *ag = G_ACTION_GROUP(sond_treeview_get_action_group(
			zond->trees.treeview[zond_baum_aktuell(zond)]));
	if (ag && g_action_group_has_action(ag, action_name))
		g_action_group_activate_action(ag, action_name, parameter);
	else if (parameter)
		g_variant_unref(g_variant_ref_sink(parameter));
}

static void activate_baum_action(Projekt *zond, const gchar *action_name) {
	activate_baum_action_param(zond, action_name, NULL);
}

/* ============================================================================
 * CALLBACKS - PROJEKT
 * ========================================================================== */

//Akten-Modus: kein Wechsel des Projekts; true, wenn abgelehnt (mit Hinweis)
static gboolean akten_modus_abgelehnt(Projekt *zond) {
	if (!zond->app.akte_projekt)
		return FALSE;

	display_message(zond->win.app_window, "Nicht möglich\n\n",
			"zond wurde für eine Akte gestartet und kann nur deren Projekt bearbeiten. Zum "
			"Schließen das Fenster schließen.", NULL);

	return TRUE;
}

static void cb_app_projekt_neu(GSimpleAction *a, GVariant *p, gpointer d) {
	GError *error = NULL;
	Projekt *zond = (Projekt*) d;
	if (akten_modus_abgelehnt(zond))
		return;
	if (project_new(zond, &error)) {
		display_message(zond->win.app_window, "Fehler beim Anlegen des Projekts\n", error->message, NULL);
		g_error_free(error);
	}
}

static void cb_app_projekt_oeffnen(GSimpleAction *a, GVariant *p, gpointer d) {
	GError *error = NULL;
	Projekt *zond = (Projekt*) d;
	if (akten_modus_abgelehnt(zond))
		return;
	if (project_load(zond, &error)) {
		display_message(zond->win.app_window, "Fehler beim Laden des Projekts\n\n", error->message, NULL);
		g_error_free(error);
	}
}

static void cb_app_projekt_schliessen(GSimpleAction *a, GVariant *p, gpointer d) {
	GError *error = NULL;
	Projekt *zond = (Projekt*) d;
	if (akten_modus_abgelehnt(zond))
		return;
	if (project_close(zond, &error) == -1) {
		display_message(zond->win.app_window, "Fehler beim Schließen des Projekts\n", error->message, NULL);
		g_error_free(error);
	}
}

static void cb_app_projekt_speichern(GSimpleAction *a, GVariant *p, gpointer d) {
	GError *error = NULL;
	Projekt *zond = (Projekt*) d;
	if (project_save(zond, &error)) {
		display_message(zond->win.app_window, "Fehler beim Speichern des Projekts\n", error->message, NULL);
		g_error_free(error);
	}
}

static void cb_app_beenden(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	//löst cb_delete_event aus (Projekt schließen, beenden)
	gtk_window_close(GTK_WINDOW(zond->win.app_window));
}

static void cb_win_export(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	GError* error = NULL;
	if (export_activate(zond, &error)) {
		//Abbruch des Passwortdialogs: es wurde nichts geschrieben
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			display_message(zond->win.app_window, "Export fehlgeschlagen\n", error->message, NULL);
		g_error_free(error);
	}
}

/* ============================================================================
 * INDEX
 * ========================================================================== */

struct _ThreadDataIndex {
	SondTreeviewFM *treeviewfm;
	SondProcessFileCtx *wctx;
	GHashTable *ht_index;
	gint done;
};

static gpointer do_index_thread(gpointer data) {
	struct _ThreadDataIndex *td = (struct _ThreadDataIndex*) data;
	sond_process_fileparts(td->wctx, td->ht_index);
	g_atomic_int_set(&td->done, 1);
	return NULL;
}

/*
 * ask_ocr_mode:
 *
 * Kleiner Dialog, mit dem der Nutzer vor dem (Neu-)Indizieren wählt, wie
 * mit ggf. bereits vorhandenem "verstecktem" Text in PDF-Filepart umgegangen
 * werden soll. Rückgabe: SOND_OCR_MODE_* oder -1, wenn der Nutzer
 * abgebrochen hat.
 */
static gint ask_ocr_mode(GtkWindow *parent) {
	GtkWidget *dialog = NULL;
	GtkWidget *content_area = NULL;
	GtkWidget *box = NULL;
	GtkWidget *radio_none = NULL;
	GtkWidget *radio_check = NULL;
	GtkWidget *radio_force = NULL;
	gint response = 0;
	gint mode = SOND_OCR_MODE_CHECK;

	dialog = gtk_dialog_new_with_buttons("OCR-Modus",
			parent, GTK_DIALOG_MODAL,
			"_Abbrechen", GTK_RESPONSE_CANCEL,
			"_OK", GTK_RESPONSE_OK,
			NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);

	content_area = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_set_border_width(GTK_CONTAINER(box), 12);
	gtk_container_add(GTK_CONTAINER(content_area), box);

	gtk_box_pack_start(GTK_BOX(box), gtk_label_new(
			"Umgang mit bereits vorhandenem verstecktem Text in PDFs:"),
			FALSE, FALSE, 0);

	radio_none = gtk_radio_button_new_with_label(NULL, "Kein OCR");
	radio_check = gtk_radio_button_new_with_label_from_widget(
			GTK_RADIO_BUTTON(radio_none),
			"Auf vorhandenen versteckten Text prüfen (überspringen, falls vorhanden)");
	radio_force = gtk_radio_button_new_with_label_from_widget(
			GTK_RADIO_BUTTON(radio_none),
			"Vorhandenen versteckten Text löschen und Seite neu OCRen");

	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(radio_check), TRUE);

	gtk_box_pack_start(GTK_BOX(box), radio_none, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), radio_check, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), radio_force, FALSE, FALSE, 0);

	gtk_widget_show_all(dialog);
	response = gtk_dialog_run(GTK_DIALOG(dialog));

	if (response != GTK_RESPONSE_OK)
		mode = -1;
	else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(radio_none)))
		mode = SOND_OCR_MODE_NONE;
	else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(radio_force)))
		mode = SOND_OCR_MODE_FORCE;
	else
		mode = SOND_OCR_MODE_CHECK;

	gtk_widget_destroy(dialog);

	return mode;
}

/* Gemeinsamer Kern von zond_index_erstellen_ht() (fragt den OCR-Modus
 * selbst ab, für alle Aufrufer außer "Index erstellen (Gesamtes Projekt)")
 * - dort (do_index_erstellen_gesamt()) muss der Modus schon VOR der
 * Fileparts-Sammlung feststehen (Verzeichnis-Kurzschluss, s.
 * dortigen Kommentar), wird also vorher abgefragt und hier direkt
 * durchgereicht statt erneut nachgefragt zu werden. */
static gboolean zond_index_lauf(Projekt *zond, GHashTable *ht_index,
		gint ocr_mode) {
	InfoWindow *info_window = NULL;
	GHashTable *ht_obj = NULL;

	zond->proj.wctx->ocr_mode = ocr_mode;

	{
		GError *error_halte = NULL;

		if (!project_halte_pruefen_alle(zond, &error_halte)) {
			display_message(zond->win.app_window, "Index erstellen nicht möglich\n\n",
					error_halte->message, NULL);
			g_error_free(error_halte);
			g_hash_table_destroy(ht_index);

			return FALSE;
		}
	}

	/* Noch nicht geladene SeaDrive-Dateien, die der Lauf liest (nicht die schon
	 * indizierten), vorab laden; Abbruch oder Fehlschlag: nicht indizieren. */
	{
		GPtrArray *roots = sond_auswahl_roots_to_read(zond->proj.wctx,
				ht_index);
		gchar const *root_dir = sond_treeviewfm_get_root(
				SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]));
		GPtrArray *pfade = g_ptr_array_new_with_free_func(g_free);
		gboolean loaded = TRUE;

		for (guint i = 0; root_dir && i < roots->len; i++)
			g_ptr_array_add(pfade, g_strconcat(root_dir, "/",
					(gchar const*) g_ptr_array_index(roots, i), NULL));
		if (pfade->len > 0)
			loaded = sond_seadrive_load_sync(GTK_WINDOW(zond->win.app_window), pfade);
		g_ptr_array_unref(pfade);
		g_ptr_array_unref(roots);

		if (!loaded) {
			g_hash_table_destroy(ht_index);

			return FALSE;
		}
	}

	info_window = info_window_open(zond->win.app_window, &zond->proj.wctx->cancel,
			"Index erstellen");
	zond->proj.wctx->log_func_data = (gpointer) info_window;
	zond->proj.wctx->cancel = 0;

	/* Die Objekte entstehen erst jetzt, nach dem Laden der SeaDrive-Dateien: das Auflösen
	 * liest Container-Einträge. Der Thread bekommt die Objekte, ht_index (die Auswahl)
	 * bleibt hier. */
	ht_obj = sond_auswahl_aufloesen(zond->proj.wctx, ht_index);

	struct _ThreadDataIndex *td = g_new0(struct _ThreadDataIndex, 1);
	td->treeviewfm = SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]);
	td->ht_index = ht_obj;
	td->wctx = zond->proj.wctx;
	info_window_set_message(info_window, "Indizierung wird gestartet");
	GThread *thread = g_thread_new("ocr-doc", do_index_thread, td);
	if (!thread) {
		info_window_set_message(info_window, "Thread konnte nicht erzeugt werden");
		g_free(td);
		info_window_close(info_window);
		g_hash_table_destroy(ht_obj);
		g_hash_table_destroy(ht_index);
		return FALSE;
	}
	/* NICHT als reine Busy-Loop (gtk_main_iteration_do(FALSE) im Dauerlauf
	 * ohne jede Pause) - das beansprucht einen ganzen CPU-Kern ausschließlich
	 * fürs Nichtstun-Pollen und konkurriert damit direkt mit den
	 * Rechen-Threads der Embedding-Berechnung (die inzwischen bewußt alle
	 * verfügbaren Kerne nutzen, siehe sond_index.c/n_threads) - auf einem
	 * Laptop mit wenigen Kernen kann das die eigentliche Rechenzeit um ein
	 * Vielfaches verlängern (Kernkonkurrenz/Scheduler-Thrashing). Deshalb:
	 * anstehende Events abarbeiten, danach kurz schlafen statt sofort
	 * erneut zu pollen. */
	while (!g_atomic_int_get(&td->done)) {
		while (gtk_events_pending())
			gtk_main_iteration_do(FALSE);
		g_usleep(20000);
	}
	g_thread_join(thread);
	//ht_obj hält eine eigene Ref pro SondFilePart, sonst Leck
	g_hash_table_destroy(ht_obj);
	g_hash_table_destroy(ht_index);
	g_free(td);
	info_window_close(info_window);
	/* zeigt sonst auf das freigegebene Info-Fenster */
	zond->proj.wctx->log_func_data = NULL;
	return TRUE;
}

/* Passwortgeschützte Teile des letzten Laufs (Sperrliste, s. sond_process_file.h)
 * ohne die in diesem Zyklus schon ignorierten. Die Zeiger gehören der Sperrliste
 * und gelten nur bis zum nächsten Lauf. */
static GPtrArray* index_locked_items(SondProcessFileCtx *wctx,
		GHashTable *ignored) {
	GPtrArray *arr = g_ptr_array_new();

	for (guint i = 0; wctx->locked && i < wctx->locked->len; i++) {
		SondLockedItem *item = g_ptr_array_index(wctx->locked, i);

		if (!g_hash_table_contains(ignored, item->filepart))
			g_ptr_array_add(arr, item);
	}

	return arr;
}

static gchar* index_locked_text(GPtrArray *items) {
	GString *text = g_string_new(NULL);

	g_string_append_printf(text, "%u Datei(en) wurden nicht indiziert, weil sie "
			"passwortgeschützt sind:\n", items->len);
	for (guint i = 0; i < MIN(items->len, 10); i++)
		g_string_append_printf(text, "\n%s",
				((SondLockedItem*) g_ptr_array_index(items, i))->filepart);
	if (items->len > 10)
		g_string_append_printf(text, "\n... und %u weitere", items->len - 10);
	g_string_append(text, "\n\nPasswortschutz jetzt dauerhaft entfernen und dann "
			"indizieren?\nDie Dateien werden dabei verändert, eine Sicherung "
			"gibt es nicht.");

	return g_string_free(text, FALSE);
}

//Äußerster Container (PDF, ZIP, Mail) im Dateiteil-String fp, nach der Endung; NULL, wenn die
//Datei in keinem liegt
static gchar* aeusserster_container(gchar const *fp) {
	gchar const *sep = strstr(fp, "//");

	while (sep) {
		g_autofree gchar *vorn = g_strndup(fp, sep - fp);
		gchar const *mime = mime_from_extension(vorn);

		if (!g_strcmp0(mime, "application/pdf") || !g_strcmp0(mime, "application/zip") ||
				!g_strcmp0(mime, "message/rfc822"))
			return g_steal_pointer(&vorn);
		sep = strstr(sep + 2, "//");
	}

	return NULL;
}

//Index-Auftrag für die gerade entsperrten Dateien (mit dem ursprünglichen Bereich)
static GHashTable* index_ht_from_decrypted(GPtrArray *items,
		GPtrArray *decrypted) {
	GHashTable *ht = sond_auswahl_new();

	for (guint i = 0; i < items->len; i++) {
		SondLockedItem *item = g_ptr_array_index(items, i);
		gboolean found = FALSE;
		gchar *outer = NULL;

		for (guint k = 0; k < decrypted->len && !found; k++)
			found = !g_strcmp0(g_ptr_array_index(decrypted, k), item->filepart);
		if (!found)
			continue;

		//Liegt die Datei in einer PDF, einem ZIP oder einer Mail, gilt der äußerste solche
		//Container als Ganzes neu zu indizieren: nur dann wird er vollständig
		//abgedeckt
		outer = aeusserster_container(item->filepart);
		if (outer)
			sond_auswahl_merge(ht, outer, NULL); //ganzer Container, mehrfach: vereinigt
		else
			sond_auswahl_merge(ht, g_strdup(item->filepart),
					item->range ? sond_page_range_copy(item->range) : NULL);
	}

	return ht;
}

/* Der Lauf schreibt die Datei zurueck (OCR-Text), ein Viewer, der sie anzeigt, arbeitet aber auf
 * seiner eigenen Arbeitskopie und bekaeme davon nichts mit. Vor dem Start werden deshalb alle
 * Eintraege genannt, die ein Viewer betreffen (zond_treeviewfm_file_part_busy) - der Nutzer
 * entscheidet, ob ohne sie indiziert wird (sie werden aus ht_index entfernt) oder ob der Lauf
 * entfaellt. Rueckgabe FALSE: Lauf nicht starten (Nutzer verneint oder nichts mehr zu
 * indizieren), ht_index gehoert dann weiter dem Aufrufer. */
static gboolean zond_index_viewer_offen_pruefen(Projekt *zond, GHashTable *ht_index) {
	GPtrArray *betroffen = g_ptr_array_new_with_free_func(g_free); //Dateiteil-Strings
	GPtrArray *keys = g_ptr_array_new(); //zugehoerige Schluessel, nur zum Entfernen
	GHashTableIter iter = { 0 };
	gpointer key = NULL;
	gboolean weiter = TRUE;

	g_hash_table_iter_init(&iter, ht_index);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		if (zond_treeviewfm_filepart_busy((gchar const*) key)) {
			g_ptr_array_add(betroffen, g_strdup((gchar const*) key));
			g_ptr_array_add(keys, key);
		}

	if (betroffen->len > 0) {
		GString *text = g_string_new(NULL);
		gint rc = 0;

		g_string_append_printf(text, "%u Datei(en) sind in einem Viewer geöffnet oder enthalten Geöffnetes:\n",
				betroffen->len);
		for (guint i = 0; i < MIN(betroffen->len, 10); i++)
			g_string_append_printf(text, "\n%s", (gchar const*) g_ptr_array_index(betroffen, i));
		if (betroffen->len > 10)
			g_string_append_printf(text, "\n... und %u weitere", betroffen->len - 10);
		g_string_append(text, "\n\nDer Viewer bekommt von neuem OCR-Text nichts mit. Ohne diese "
				"Dateien fortfahren? (Nein: nicht indizieren)");

		rc = abfrage_frage(zond->win.app_window, "Dateien im Viewer", text->str, NULL);
		g_string_free(text, TRUE);

		if (rc != GTK_RESPONSE_YES)
			weiter = FALSE;
		else {
			for (guint i = 0; i < keys->len; i++)
				g_hash_table_remove(ht_index, g_ptr_array_index(keys, i));

			if (g_hash_table_size(ht_index) == 0) {
				display_message(zond->win.app_window, "Index erstellen\n\n",
						"Nichts zu indizieren.", NULL);
				weiter = FALSE;
			}
		}
	}

	g_ptr_array_unref(keys);
	g_ptr_array_unref(betroffen);

	return weiter;
}

/* Indexlauf, danach die Schleife für passwortgeschützte Teile: die
 * übersprungenen Teile anzeigen, auf Wunsch (eine Bestätigung je Runde) ihren
 * Passwortschutz dauerhaft entfernen und nur sie nachindizieren. Das wiederholt
 * sich, solange der Nachlauf neue gesperrte Teile (innere Schichten) findet.
 * Übersprungene Teile werden im selben Zyklus nicht erneut gemeldet. */
static gboolean zond_index_erstellen_ht_mit_modus(Projekt *zond,
		GHashTable *ht_index, gint ocr_mode) {
	GHashTable *ignored = NULL;
	gboolean ok = FALSE;
	gboolean declined = FALSE;

	/* vor dem (langen) Lauf: was ein Viewer anzeigt, wuerde der Viewer nicht mitbekommen.
	 * Ohne OCR schreibt der Lauf nichts zurueck, dann kann nichts kollidieren. */
	if (ocr_mode != SOND_OCR_MODE_NONE && !zond_index_viewer_offen_pruefen(zond, ht_index)) {
		g_hash_table_destroy(ht_index);

		return FALSE;
	}

	ignored = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	ok = zond_index_lauf(zond, ht_index, ocr_mode);

	//Abbruch beim Laden nicht geladener Dateien (oder Thread nicht erzeugt)
	if (!ok) {
		g_hash_table_destroy(ignored);

		return FALSE;
	}

	while (ok) {
		GPtrArray *items = index_locked_items(zond->proj.wctx, ignored);
		GPtrArray *decrypted = NULL;
		GPtrArray *skipped = NULL;
		gboolean aborted = FALSE;
		g_autofree gchar *text = NULL;

		if (items->len == 0) {
			g_ptr_array_unref(items);

			break;
		}

		text = index_locked_text(items);
		if (abfrage_frage(zond->win.app_window, "Passwortgeschützte Dateien", text,
				NULL) != GTK_RESPONSE_YES) {
			declined = TRUE;
			g_ptr_array_unref(items);

			break;
		}

		sond_treeviewfm_decrypt_fileparts(
				SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), items, &decrypted,
				&skipped, &aborted);

		//alles, was nicht entsperrt wurde, in diesem Zyklus nicht erneut melden
		for (guint i = 0; i < items->len; i++) {
			SondLockedItem *item = g_ptr_array_index(items, i);
			gboolean found = FALSE;

			for (guint k = 0; k < decrypted->len && !found; k++)
				found = !g_strcmp0(g_ptr_array_index(decrypted, k),
						item->filepart);
			if (!found && !g_hash_table_contains(ignored, item->filepart))
				g_hash_table_add(ignored, g_strdup(item->filepart));
		}

		if (!aborted && decrypted->len > 0) {
			GHashTable *ht_nachlauf = index_ht_from_decrypted(items, decrypted);

			g_ptr_array_unref(items); //Zeiger in die Sperrliste, nicht mehr nötig
			items = NULL;
			if (g_hash_table_size(ht_nachlauf) > 0)
				ok = zond_index_lauf(zond, ht_nachlauf, ocr_mode);
			else
				g_hash_table_destroy(ht_nachlauf);
		}
		else
			ok = FALSE; //Abbruch oder nichts entsperrt: Zyklus beenden

		if (items)
			g_ptr_array_unref(items);
		g_ptr_array_unref(decrypted);
		g_ptr_array_unref(skipped);
	}

	//Was am Ende gesperrt bleibt, dem Nutzer nennen - außer er hat die Frage
	//selbst verneint
	if (!declined) {
		GHashTable *remaining = g_hash_table_new_full(g_str_hash, g_str_equal,
				g_free, NULL);
		GHashTableIter it;
		gpointer key = NULL;

		g_hash_table_iter_init(&it, ignored);
		while (g_hash_table_iter_next(&it, &key, NULL))
			g_hash_table_add(remaining, g_strdup((gchar const*) key));
		for (guint i = 0; zond->proj.wctx->locked && i < zond->proj.wctx->locked->len; i++)
			g_hash_table_add(remaining, g_strdup(((SondLockedItem*)
					g_ptr_array_index(zond->proj.wctx->locked, i))->filepart));

		if (g_hash_table_size(remaining) > 0) {
			g_autofree gchar *msg = g_strdup_printf("%u Datei(en) sind weiterhin "
					"passwortgeschützt und nicht indiziert.",
					g_hash_table_size(remaining));

			display_message(zond->win.app_window, "Index erstellen\n\n", msg, NULL);
		}
		g_hash_table_destroy(remaining);
	}

	g_hash_table_destroy(ignored);

	return TRUE;
}


gboolean zond_index_erstellen_ht(Projekt *zond, GHashTable *ht_index) {
	gint ocr_mode = ask_ocr_mode(GTK_WINDOW(zond->win.app_window));

	if (ocr_mode == -1) {
		g_hash_table_destroy(ht_index);
		return FALSE;
	}

	return zond_index_erstellen_ht_mit_modus(zond, ht_index, ocr_mode);
}

/* Verzeichnis-Kurzschluss analog
 * "Index durchsuchen" (scan_coverage_gaps_fs(), zond_indexsuche.c) auch
 * hier für "Gesamtes Projekt" - ein bereits vollständig indizierter
 * Verzeichnis-Ast wird gar nicht erst per readdir aufgeschlüsselt (s.
 * zond_treeviewfm_item_get_fileparts_readdir()). Dafür muss der OCR-Modus
 * schon VOR der Sammlung feststehen (anders als bei allen anderen
 * Aufrufern von zond_index_erstellen_ht(), die ihn erst NACH der Sammlung
 * abfragen): bei "erzwingen" darf kein Ast übersprungen werden, ein
 * bereits abgedeckter Ast muss dann trotzdem erneut durchlaufen werden. */
static void do_index_erstellen_gesamt(Projekt *zond) {
	GError *error = NULL;
	GHashTable *ht_index = NULL;
	gint ocr_mode = 0;

	ocr_mode = ask_ocr_mode(GTK_WINDOW(zond->win.app_window));
	if (ocr_mode == -1)
		return;

	wait_cursor_set(zond->win.app_window);
	ht_index = zond_treeviewfm_get_fileparts(
			ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), FALSE, FALSE,
			ocr_mode != SOND_OCR_MODE_FORCE, &error);
	wait_cursor_reset(zond->win.app_window);
	if (!ht_index) {
		display_message(zond->win.app_window, "Fehler beim Erstellen des Index:\n",
				error->message, NULL);
		g_error_free(error);
		return;
	}

	zond_index_erstellen_ht_mit_modus(zond, ht_index, ocr_mode);
}

/* Gemeinsame Logik fuer "Index erstellen (Auswahl)", aufgerufen aus den
 * Kontextmenues aller drei Baeume (dort ist "baum" instanzgebunden bekannt,
 * ueber zond_baum_aktuell(zond)) sowie aus dem globalen Fenstermenue (dort wird
 * "baum" vorher per zond_baum_aktuell() ermittelt) - Analogon zu
 * zond_indexsuche_activate_fuer_baum() in zond_indexsuche.c. */
void zond_index_erstellen_activate_fuer_baum(Projekt *zond, Baum baum) {
	GError *error = NULL;
	GHashTable *ht_index = NULL;

	if (baum == KEIN_BAUM) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		return;
	}

	wait_cursor_set(zond->win.app_window);
	if (baum == BAUM_FS)
		ht_index = zond_treeviewfm_get_fileparts(
				ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), TRUE, TRUE, FALSE,
				&error);
	else
		ht_index = zond_treeview_get_selected_fileparts(
				ZOND_TREEVIEW(zond->trees.treeview[baum]), TRUE, &error);
	wait_cursor_reset(zond->win.app_window);
	if (!ht_index) {
		display_message(zond->win.app_window, "Fehler beim Ermitteln der Auswahl:\n",
				error ? error->message : "?", NULL);
		g_clear_error(&error);
		return;
	}
	if (g_hash_table_size(ht_index) == 0) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		g_hash_table_destroy(ht_index);
		return;
	}

	zond_index_erstellen_ht(zond, ht_index);
}

static void cb_app_index_erstellen(GSimpleAction *a, GVariant *p, gpointer d) {
	do_index_erstellen_gesamt((Projekt*) d);
}

/* "Index löschen": entfernt Index-Daten (chunks/pages/coverage in
 * .sond_index.db), OHNE etwas am Dateisystem oder an Anbindungen
 * (dbase_zond) zu ändern - eine Anbindung, deren Datei/Seitenbereich
 * danach nicht mehr indiziert ist, wird dadurch weder ungültig noch
 * verschwindet sie: sie zeigt lediglich (wie jede sonst nicht
 * indizierte Datei/Seite) keinen grünen/gemischten Badge mehr an, und
 * Volltextsuche/Indexsuche liefern für diesen Bereich keine Treffer
 * mehr, bis neu indiziert wird. */

static void zond_index_loeschen_redraw(Projekt *zond) {
	for (Baum baum = BAUM_FS; baum < NUM_BAUM; baum++)
		gtk_widget_queue_draw(GTK_WIDGET(zond->trees.treeview[baum]));
}

static void do_index_loeschen_gesamt(Projekt *zond) {
	GError *error = NULL;
	gint rc = 0;

	if (!zond_project_index_ctx(zond)) {
		display_message(zond->win.app_window, "Kein Index vorhanden", NULL);
		return;
	}

	rc = abfrage_frage(zond->win.app_window, "Index löschen",
			"Gesamten Index (alle Dateien) unwiderruflich löschen?", NULL);
	if (rc != GTK_RESPONSE_YES)
		return;

	wait_cursor_set(zond->win.app_window);
	rc = sond_index_ctx_delete_all(zond->proj.wctx->index_ctx, &error);
	wait_cursor_reset(zond->win.app_window);
	if (!rc) {
		display_message(zond->win.app_window, "Fehler beim Löschen des Index:\n",
				error->message, NULL);
		g_error_free(error);
		return;
	}

	zond_index_loeschen_redraw(zond);
}

/* Gemeinsame Logik fuer "Index löschen (Auswahl)" - Analogon zu
 * zond_index_erstellen_ht(), aber synchron (reines Datenbank-Löschen,
 * kein Datei-/OCR-Zugriff nötig) und mit vorheriger Rückfrage, da
 * destruktiv (bereits geleistete OCR-/Embedding-Arbeit geht verloren,
 * bis neu indiziert wird). */
static void zond_index_loeschen_ht(Projekt *zond, GHashTable *ht_index) {
	gint rc = 0;

	rc = abfrage_frage(zond->win.app_window, "Index löschen",
			"Index für die ausgewählten Punkte unwiderruflich löschen?",
			NULL);
	if (rc != GTK_RESPONSE_YES) {
		g_hash_table_destroy(ht_index);
		return;
	}

	wait_cursor_set(zond->win.app_window);
	sond_projekt_index_loeschen(zond->proj.wctx->index_ctx, ht_index);
	wait_cursor_reset(zond->win.app_window);

	g_hash_table_destroy(ht_index);
	zond_index_loeschen_redraw(zond);
}

/* Analogon zu zond_index_erstellen_activate_fuer_baum() - s. dortigen
 * Kommentar, dieselbe Ermittlung der Auswahl aus BAUM_FS bzw.
 * BAUM_INHALT/BAUM_AUSWERTUNG. */
void zond_index_loeschen_activate_fuer_baum(Projekt *zond, Baum baum) {
	GError *error = NULL;
	GHashTable *ht_index = NULL;

	if (baum == KEIN_BAUM) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		return;
	}

	if (!zond_project_index_ctx(zond)) {
		display_message(zond->win.app_window, "Kein Index vorhanden", NULL);
		return;
	}

	wait_cursor_set(zond->win.app_window);
	if (baum == BAUM_FS)
		ht_index = zond_treeviewfm_get_fileparts(
				ZOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), TRUE, TRUE, FALSE,
				&error);
	else
		ht_index = zond_treeview_get_selected_fileparts(
				ZOND_TREEVIEW(zond->trees.treeview[baum]), TRUE, &error);
	wait_cursor_reset(zond->win.app_window);
	if (!ht_index) {
		display_message(zond->win.app_window, "Fehler beim Ermitteln der Auswahl:\n",
				error ? error->message : "?", NULL);
		g_clear_error(&error);
		return;
	}
	if (g_hash_table_size(ht_index) == 0) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		g_hash_table_destroy(ht_index);
		return;
	}

	zond_index_loeschen_ht(zond, ht_index);
}

static void cb_app_index_loeschen(GSimpleAction *a, GVariant *p, gpointer d) {
	do_index_loeschen_gesamt((Projekt*) d);
}

static void cb_win_index_loeschen_sel(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	zond_index_loeschen_activate_fuer_baum(zond, zond_baum_aktuell(zond));
}

static void cb_app_indexsuche(GSimpleAction *a, GVariant *p, gpointer d) {
	zond_indexsuche_activate(NULL, d);
}

static void cb_win_dateisuche(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	sond_treeviewfm_search_activate(SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]));
}

static void cb_win_index_erstellen_sel(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	zond_index_erstellen_activate_fuer_baum(zond, zond_baum_aktuell(zond));
}

static void cb_win_indexsuche_auswahl(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	//Auswahl im aktuellen Baum (s. zond_baum_aktuell(), app_window.c)
	zond_indexsuche_activate_fuer_baum(zond, zond_baum_aktuell(zond));
}

/* ============================================================================
 * CALLBACKS - SEADRIVE (Hauptmenü: "Gesamtes Projekt" UND "Auswahl", analog
 * zur Indexsuche direkt oberhalb - "Gesamtes Projekt" betrifft immer die
 * Projekt-Wurzel unabhängig von einer Auswahl, "Auswahl" braucht dagegen
 * wie bei cb_win_indexsuche_auswahl() zond_baum_aktuell(), weil das
 * globale Menü - anders als die Kontextmenüs der einzelnen Bäume - keinen
 * festen Baum-Kontext hat. Die Kontextmenüs selbst bieten nur
 * noch "Auswahl" an, s. sond_treeviewfm.c/zond_treeview.c.
 * sond_treeviewfm_seadrive_pin_root()/_pin_selection() sind auf Nicht-
 * Windows/Nicht-SeaDrive-Projekten ein No-Op.
 * ========================================================================== */

static void cb_win_seadrive_pin_all(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	sond_treeviewfm_seadrive_pin_root(SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]),
			STVFM_PIN_STATE_PINNED);
}

static void cb_win_seadrive_unspec_all(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	sond_treeviewfm_seadrive_pin_root(SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]),
			STVFM_PIN_STATE_UNSPECIFIED);
}

static void cb_win_seadrive_unpin_all(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	sond_treeviewfm_seadrive_pin_root(SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]),
			STVFM_PIN_STATE_UNPINNED);
}

/* Gemeinsame Dispatch-Logik für "Auswahl" aus dem globalen Menü: ermittelt
 * den Baum mit einer aktuellen Selektion (zond_baum_aktuell()) und
 * ruft je nach Baumtyp die passende, schon für die Kontextmenüs gebaute
 * Funktion auf (BAUM_FS: SondTVFMItem-basiert; BAUM_INHALT/BAUM_AUSWERTUNG:
 * DB-Anbindungen-basiert, s. zond_treeview_seadrive_apply_to_selection()). */
static void seadrive_pin_auswahl(Projekt *zond, guint pin_state) {
	Baum baum = zond_baum_aktuell(zond);

	if (baum == KEIN_BAUM) {
		display_message(zond->win.app_window, "Keine Punkte ausgewählt", NULL);
		return;
	}
	if (baum == BAUM_FS)
		sond_treeviewfm_seadrive_pin_selection(
				SOND_TREEVIEWFM(zond->trees.treeview[BAUM_FS]), pin_state);
	else
		zond_treeview_seadrive_apply_to_selection(
				ZOND_TREEVIEW(zond->trees.treeview[baum]), pin_state);
}

static void cb_win_seadrive_pin_sel(GSimpleAction *a, GVariant *p, gpointer d) {
	seadrive_pin_auswahl((Projekt*) d, STVFM_PIN_STATE_PINNED);
}

static void cb_win_seadrive_unspec_sel(GSimpleAction *a, GVariant *p, gpointer d) {
	seadrive_pin_auswahl((Projekt*) d, STVFM_PIN_STATE_UNSPECIFIED);
}

static void cb_win_seadrive_unpin_sel(GSimpleAction *a, GVariant *p, gpointer d) {
	seadrive_pin_auswahl((Projekt*) d, STVFM_PIN_STATE_UNPINNED);
}

/* ============================================================================
 * CALLBACKS - BEARBEITEN (Weiterleitungs-Actions)
 * ========================================================================== */

//Strg+C/X/V/Entf gelten in einem Textfeld dem Feld: GTK3 wertet Tastenkürzel vor dem
//fokussierten Widget aus. Rückgabe TRUE, wenn ein Textfeld den Fokus hat und die Aktion bekam.
static gboolean textfeld_aktion(Projekt *zond, const gchar *signal_name) {
	GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(zond->win.app_window));

	if (!focus || !(GTK_IS_EDITABLE(focus) || GTK_IS_TEXT_VIEW(focus)))
		return FALSE;

	if (!g_strcmp0(signal_name, "delete-word"))
		g_signal_emit_by_name(focus, "delete-from-cursor", GTK_DELETE_WORD_ENDS, 1);
	else
		g_signal_emit_by_name(focus, signal_name);

	return TRUE;
}

static void cb_win_einf_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "einf-ge"); }
static void cb_win_einf_up(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "einf-up"); }
static void cb_win_kopieren(GSimpleAction *a, GVariant *p, gpointer d) {
	if (textfeld_aktion((Projekt*) d, "copy-clipboard"))
		return;
	activate_baum_action((Projekt*) d, "kopieren"); }
static void cb_win_ausschneiden(GSimpleAction *a, GVariant *p, gpointer d) {
	if (textfeld_aktion((Projekt*) d, "cut-clipboard"))
		return;
	activate_baum_action((Projekt*) d, "ausschneiden"); }
static void cb_win_paste_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	if (textfeld_aktion((Projekt*) d, "paste-clipboard"))
		return;
	activate_baum_action((Projekt*) d, "paste-ge"); }
static void cb_win_paste_up(GSimpleAction *a, GVariant *p, gpointer d) {
	if (textfeld_aktion((Projekt*) d, "paste-clipboard"))
		return;
	activate_baum_action((Projekt*) d, "paste-up"); }
static void cb_win_paste_link_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "paste-link-ge"); }
static void cb_win_paste_link_up(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "paste-link-up"); }
static void cb_win_loeschen(GSimpleAction *a, GVariant *p, gpointer d) {
	if (textfeld_aktion((Projekt*) d, "delete-word"))
		return;
	activate_baum_action((Projekt*) d, "loeschen"); }
static void cb_win_anb_entf(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "anb-entf"); }
static void cb_win_jump(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "jump"); }
static void cb_win_verwendung(GSimpleAction *a, GVariant *p, gpointer d) {
	activate_baum_action((Projekt*) d, "verwendung"); }
//stv.oeffnen hat in den Projektbäumen einen Boolean-Parameter, im Dateibaum keinen
static void cb_win_oeffnen(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	activate_baum_action_param(zond, "oeffnen",
			zond_baum_aktuell(zond) == BAUM_FS ? NULL : g_variant_new_boolean(FALSE)); }
//Projektbäume: stv.oeffnen(true), Dateibaum: stv.oeffnen-mit ohne Parameter
static void cb_win_oeffnen_mit(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	if (zond_baum_aktuell(zond) == BAUM_FS)
		activate_baum_action(zond, "oeffnen-mit");
	else
		activate_baum_action_param(zond, "oeffnen", g_variant_new_boolean(TRUE)); }

static void cb_win_suchen(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	gtk_popover_popup(GTK_POPOVER(zond->win.popover));
}

static void cb_win_icon(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;

	if (zond_baum_aktuell(zond) == KEIN_BAUM || zond_baum_aktuell(zond) == BAUM_FS)
		return;
	activate_baum_action_param(zond, "icon",
			g_variant_new_int32(g_variant_get_int32(p)));
}

/* ============================================================================
 * CALLBACKS - ANSICHT
 * ========================================================================== */

static void cb_win_alle_erweitern(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	if (zond_baum_aktuell(zond) == KEIN_BAUM) return;
	zond_treeview_expand_all(GTK_TREE_VIEW(zond->trees.treeview[zond_baum_aktuell(zond)]));
}

static void cb_win_zweig_erweitern(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	GtkTreePath *path = NULL;
	if (zond_baum_aktuell(zond) == KEIN_BAUM) return;
	gtk_tree_view_get_cursor(GTK_TREE_VIEW(zond->trees.treeview[zond_baum_aktuell(zond)]),
			&path, NULL);
	if (path) {
		zond_treeview_expand_row_rekursiv(
				GTK_TREE_VIEW(zond->trees.treeview[zond_baum_aktuell(zond)]), path);
		gtk_tree_path_free(path);
	}
}

static void cb_win_reduzieren(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	if (zond_baum_aktuell(zond) == KEIN_BAUM) return;
	gtk_tree_view_collapse_all(GTK_TREE_VIEW(zond->trees.treeview[zond_baum_aktuell(zond)]));
}

static void cb_win_refresh(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	GError *error = NULL;
	if (project_load_trees(zond, &error) == -1) {
		display_message(zond->win.app_window, "Fehler refresh\n\n",
				error->message, NULL);
		g_error_free(error);
	}
}

/* ============================================================================
 * CALLBACKS - EXTRAS
 * ========================================================================== */

static void cb_win_test(GSimpleAction *a, GVariant *p, gpointer d) {
	GError *error = NULL;
	Projekt *zond = (Projekt*) d;
	if (test(zond, &error)) {
		display_message(zond->win.app_window, "Test:\n\n",
				error ? error->message : NULL, NULL);
		g_clear_error(&error);
	}
}

static void cb_win_db_pruefen(GSimpleAction *a, GVariant *p, gpointer d) {
	db_check_fenster_oeffnen((Projekt*) d);
}

/* Extras -> "XJustiz-Import": öffnet einen Dialog zur Auswahl der
 * xjustiz_nachricht.xml (aus dem beA-Akteneinsichtsportal, s.
 * filepart_oeffnen() in project.c) und bindet die referenzierten
 * PDF-Dokumente an der aktuellen Cursor-Position im Bestandsverzeichnis
 * an - s. ausfuehrlichen Kommentar in xjustiz_import.h/.c. Wie bei "Punkt einfügen"/
 * "Einfügen" zwei Varianten (Gleiche Ebene/Unterebene, s. Untermenü in
 * build_menu() weiter unten). */
static void cb_win_xjustiz_import_common(Projekt *zond, gboolean child) {
	GError *error = NULL;
	gint n_angebunden = 0;
	gint n_vorhanden = 0;
	GPtrArray *arr_nicht_gefunden = NULL;
	gint rc = 0;

	rc = xjustiz_import(zond, child, &n_angebunden, &n_vorhanden,
			&arr_nicht_gefunden, &error);
	if (rc == 1)
		return; //Auswahldialog abgebrochen - keine Meldung
	if (rc == -1) {
		//Abbruch des Passwortdialogs ist kein Fehler
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			display_message(zond->win.app_window, "XJustiz-Import fehlgeschlagen\n\n",
					error ? error->message : NULL, NULL);
		g_clear_error(&error);
		return;
	}

	{
		GString *text = g_string_new(NULL);

		g_string_append_printf(text, "%d Dokument(e) angebunden", n_angebunden);
		if (n_vorhanden > 0)
			g_string_append_printf(text, "\n%d bereits vorhanden (uebersprungen)",
					n_vorhanden);
		if (arr_nicht_gefunden && arr_nicht_gefunden->len > 0) {
			g_string_append_printf(text,
					"\n%u Datei(en) laut XML nicht gefunden:",
					arr_nicht_gefunden->len);
			for (guint i = 0; i < arr_nicht_gefunden->len; i++)
				g_string_append_printf(text, "\n- %s",
						(gchar const*) g_ptr_array_index(arr_nicht_gefunden, i));
		}

		display_message(zond->win.app_window, text->str, NULL);
		g_string_free(text, TRUE);
	}

	if (arr_nicht_gefunden)
		g_ptr_array_unref(arr_nicht_gefunden);
}

static void cb_win_xjustiz_import_ge(GSimpleAction *a, GVariant *p, gpointer d) {
	cb_win_xjustiz_import_common((Projekt*) d, FALSE);
}
static void cb_win_xjustiz_import_up(GSimpleAction *a, GVariant *p, gpointer d) {
	cb_win_xjustiz_import_common((Projekt*) d, TRUE);
}

/* ============================================================================
 * CALLBACKS - EINSTELLUNGEN
 * ========================================================================== */

static void cb_app_zoom(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	gchar *text = g_strdup_printf("%.0f",
			g_settings_get_double(zond->app.settings, "zoom"));
	abfrage_frage(zond->win.app_window, "Zoom:", "Faktor eingeben", &text);
	if (!g_strcmp0(text, "")) { g_free(text); return; }
	guint zoom = 0;
	if (string_to_guint(text, &zoom) == 0
			&& zoom >= ZOOM_MIN && zoom <= ZOOM_MAX)
		g_settings_set_double(zond->app.settings, "zoom", (gdouble) zoom);
	else
		display_message(zond->win.app_window, "Eingabe nicht gültig", NULL);
	g_free(text);
}

static void cb_app_autosave(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	GVariant *state = g_action_get_state(G_ACTION(a));
	gboolean active = !g_variant_get_boolean(state);
	g_variant_unref(state);
	g_simple_action_set_state(a, g_variant_new_boolean(active));
	g_settings_set_boolean(zond->app.settings, "autosave", active);
	if (!zond_project_is_open(zond)) return;
	if (active)
		g_timeout_add_seconds(AUTOSAVE_INTERVAL_SECONDS, project_timeout_autosave, zond);
	else if (!g_source_remove_by_user_data(zond))
		display_message(zond->win.app_window,
				"autosave-Timeout konnte nicht entfernt werden", NULL);
}

/* ============================================================================
 * CALLBACKS - HILFE
 * ========================================================================== */

static void cb_app_ueber(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	display_message(zond->win.app_window,
			"Version: " ZOND_VERSION_STR
#ifdef ZOND_BUILD_ID
			" (Build " G_STRINGIFY(ZOND_BUILD_ID) ")"
#endif
			, NULL);
}

static void cb_app_update(GSimpleAction *a, GVariant *p, gpointer d) {
	Projekt *zond = (Projekt*) d;
	GError *error = NULL;
	gint cancel = 0;
	InfoWindow *info_window = info_window_open(zond->win.app_window, &cancel,
			"Zond Updater");
	gint rc = zond_update(zond, info_window, &error);
	info_window_kill(info_window);
	if (rc == -1) {
		display_message(zond->win.app_window, "Update fehlgeschlagen\n\n",
				error->message, NULL);
		g_error_free(error);
	} else if (rc == 1)
		display_message(zond->win.app_window, "Aktuelle Version installiert", NULL);
}

/* ============================================================================
 * HEADERBAR TOGGLE-BUTTON
 * ========================================================================== */

static void cb_button_mode_toggled(GtkToggleButton *button, gpointer data) {
	Projekt *zond = (Projekt*) data;
	GtkWidget *swindow_fs   = g_object_get_data(G_OBJECT(zond->win.hpaned), "swindow-fs");
	GtkWidget *swindow_ausw = g_object_get_data(G_OBJECT(zond->win.hpaned), "swindow-auswertung");

	if (gtk_toggle_button_get_active(button)) {
		/* FS-Modus: FS-Tree zeigen, Auswertungs-Tree verstecken */
		gtk_widget_show(swindow_fs);
		gtk_widget_hide(swindow_ausw);
	} else {
		/* Normal-Modus: FS-Tree verstecken, Auswertungs-Tree zeigen */
		gtk_widget_hide(swindow_fs);
		gtk_widget_show(swindow_ausw);
	}
}

/* ============================================================================
 * WINDOW-ACTIONS AUFBAUEN (an Fenster registriert, Präfix "win.")
 * ========================================================================== */

/* Eine Tabelle für alle win.-Actions: Name, Callback, Parametertyp, Tastenkürzel
 * und ob ein geöffnetes Projekt nötig ist (headerbar_set_projekt_sensitive).
 * Die Menüpunkte in build_menu() werden gegen diese Tabelle geprüft. */
typedef struct {
	const gchar *name;
	GCallback cb;
	const GVariantType *type;
	const gchar *accel;
	gboolean braucht_projekt;
} WinAction;

static const WinAction win_actions[] = {
	{ "projekt-neu",          G_CALLBACK(cb_app_projekt_neu),       NULL, NULL, FALSE },
	{ "projekt-oeffnen",      G_CALLBACK(cb_app_projekt_oeffnen),   NULL, NULL, FALSE },
	{ "projekt-speichern",    G_CALLBACK(cb_app_projekt_speichern), NULL, NULL, FALSE },
	{ "projekt-schliessen",   G_CALLBACK(cb_app_projekt_schliessen), NULL, NULL, FALSE },
	{ "export-odt",           G_CALLBACK(cb_win_export),            NULL, NULL, FALSE },
	{ "beenden",              G_CALLBACK(cb_app_beenden),           NULL, "<Control>q", FALSE },

	{ "index-erstellen",      G_CALLBACK(cb_app_index_erstellen),   NULL, NULL, FALSE },
	{ "index-loeschen",       G_CALLBACK(cb_app_index_loeschen),    NULL, NULL, FALSE },
	{ "indexsuche",           G_CALLBACK(cb_app_indexsuche),        NULL, NULL, FALSE },
	{ "index-erstellen-sel",  G_CALLBACK(cb_win_index_erstellen_sel), NULL, NULL, FALSE },
	{ "index-loeschen-sel",   G_CALLBACK(cb_win_index_loeschen_sel), NULL, NULL, FALSE },
	{ "indexsuche-auswahl",   G_CALLBACK(cb_win_indexsuche_auswahl), NULL, NULL, FALSE },
	{ "dateisuche",           G_CALLBACK(cb_win_dateisuche),        NULL, NULL, FALSE },

	//SeaDrive: Sperre über headerbar_set_seadrive_sensitive()
	{ "sd-pin-all",           G_CALLBACK(cb_win_seadrive_pin_all),  NULL, NULL, FALSE },
	{ "sd-unspec-all",        G_CALLBACK(cb_win_seadrive_unspec_all), NULL, NULL, FALSE },
	{ "sd-unpin-all",         G_CALLBACK(cb_win_seadrive_unpin_all), NULL, NULL, FALSE },
	{ "sd-pin-sel",           G_CALLBACK(cb_win_seadrive_pin_sel),  NULL, NULL, FALSE },
	{ "sd-unspec-sel",        G_CALLBACK(cb_win_seadrive_unspec_sel), NULL, NULL, FALSE },
	{ "sd-unpin-sel",         G_CALLBACK(cb_win_seadrive_unpin_sel), NULL, NULL, FALSE },

	{ "einf-ge",              G_CALLBACK(cb_win_einf_ge),           NULL, "<Control>p", TRUE },
	{ "einf-up",              G_CALLBACK(cb_win_einf_up),           NULL, "<Control><Shift>p", TRUE },
	{ "kopieren",             G_CALLBACK(cb_win_kopieren),          NULL, "<Control>c", TRUE },
	{ "ausschneiden",         G_CALLBACK(cb_win_ausschneiden),      NULL, "<Control>x", TRUE },
	{ "paste-ge",             G_CALLBACK(cb_win_paste_ge),          NULL, "<Control>v", TRUE },
	{ "paste-up",             G_CALLBACK(cb_win_paste_up),          NULL, "<Control><Shift>v", TRUE },
	{ "paste-link-ge",        G_CALLBACK(cb_win_paste_link_ge),     NULL, "<Control>l", TRUE },
	{ "paste-link-up",        G_CALLBACK(cb_win_paste_link_up),     NULL, "<Control><Shift>l", TRUE },
	{ "loeschen",             G_CALLBACK(cb_win_loeschen),          NULL, "<Control>Delete", TRUE },
	{ "anb-entf",             G_CALLBACK(cb_win_anb_entf),          NULL, NULL, TRUE },
	{ "jump",                 G_CALLBACK(cb_win_jump),              NULL, "<Control>j", TRUE },
	{ "verwendung",           G_CALLBACK(cb_win_verwendung),        NULL, "<Control><Shift>j", TRUE },
	{ "suchen",               G_CALLBACK(cb_win_suchen),            NULL, NULL, TRUE },
	{ "oeffnen",              G_CALLBACK(cb_win_oeffnen),           NULL, "<Control>o", TRUE },
	{ "oeffnen-mit",          G_CALLBACK(cb_win_oeffnen_mit),       NULL, NULL, TRUE },
	{ "icon",                 G_CALLBACK(cb_win_icon),              G_VARIANT_TYPE_INT32, NULL, TRUE },

	{ "alle-erweitern",       G_CALLBACK(cb_win_alle_erweitern),    NULL, NULL, TRUE },
	{ "zweig-erweitern",      G_CALLBACK(cb_win_zweig_erweitern),   NULL, NULL, TRUE },
	{ "reduzieren",           G_CALLBACK(cb_win_reduzieren),        NULL, NULL, TRUE },
	{ "refresh",              G_CALLBACK(cb_win_refresh),           NULL, NULL, TRUE },

	{ "test",                 G_CALLBACK(cb_win_test),              NULL, NULL, TRUE },
	{ "db-pruefen",           G_CALLBACK(cb_win_db_pruefen),        NULL, NULL, FALSE },
	{ "xjustiz-import-ge",    G_CALLBACK(cb_win_xjustiz_import_ge), NULL, NULL, TRUE },
	{ "xjustiz-import-up",    G_CALLBACK(cb_win_xjustiz_import_up), NULL, NULL, TRUE },

	{ "zoom",                 G_CALLBACK(cb_app_zoom),              NULL, NULL, FALSE },
	{ "ueber",                G_CALLBACK(cb_app_ueber),             NULL, NULL, FALSE },
	{ "update",               G_CALLBACK(cb_app_update),            NULL, NULL, FALSE },
};

static GSimpleAction* win_action_lookup(GActionMap *ag, const gchar *name) {
	return G_SIMPLE_ACTION(g_action_map_lookup_action(ag, name));
}

static void init_win_actions(Projekt *zond) {
	GtkApplication *app = zond->app.app;
	GSimpleActionGroup *ag = g_simple_action_group_new();

	for (guint i = 0; i < G_N_ELEMENTS(win_actions); i++) {
		GSimpleAction *a = g_simple_action_new(win_actions[i].name,
				win_actions[i].type);

		g_signal_connect(a, "activate", win_actions[i].cb, zond);
		g_action_map_add_action(G_ACTION_MAP(ag), G_ACTION(a));
		g_object_unref(a);

		if (win_actions[i].accel) {
			g_autofree gchar *full = g_strconcat("win.", win_actions[i].name, NULL);
			const gchar *av[] = { win_actions[i].accel, NULL };

			gtk_application_set_accels_for_action(app, full, av);
		}
	}

	{ gboolean init = g_settings_get_boolean(zond->app.settings, "autosave");
	  GSimpleAction *a = g_simple_action_new_stateful("autosave", NULL,
			g_variant_new_boolean(init));
	  g_signal_connect(a, "activate", G_CALLBACK(cb_app_autosave), zond);
	  g_action_map_add_action(G_ACTION_MAP(ag), G_ACTION(a));
	  g_object_unref(a); }

	//Actions, die je nach Projektzustand gesperrt werden
	zond->win.menu.speichern  = win_action_lookup(G_ACTION_MAP(ag), "projekt-speichern");
	zond->win.menu.schliessen = win_action_lookup(G_ACTION_MAP(ag), "projekt-schliessen");
	zond->win.menu.export_odt = win_action_lookup(G_ACTION_MAP(ag), "export-odt");
	zond->win.menu.db_pruefen = win_action_lookup(G_ACTION_MAP(ag), "db-pruefen");

	gtk_widget_insert_action_group(zond->win.app_window, "win",
			G_ACTION_GROUP(ag));
	zond->win.menu.aktionen = G_ACTION_GROUP(ag); //gehört dem Fenster
	g_object_unref(ag);
}

//Warnt bei Menüpunkten, zu denen es keine win.-Action gibt
static void pruefe_menue_actions(GMenuModel *model, GActionGroup *ag) {
	for (gint i = 0; i < g_menu_model_get_n_items(model); i++) {
		g_autofree gchar *action = NULL;
		GMenuModel *link = NULL;

		if (g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_ACTION,
				"s", &action) && g_str_has_prefix(action, "win.")
				&& !g_action_group_has_action(ag, action + 4))
			g_warning("Menüpunkt ohne Action: %s", action);

		link = g_menu_model_get_item_link(model, i, G_MENU_LINK_SECTION);
		if (!link)
			link = g_menu_model_get_item_link(model, i, G_MENU_LINK_SUBMENU);
		if (link) {
			pruefe_menue_actions(link, ag);
			g_object_unref(link);
		}
	}
}

/* ============================================================================
 * GMENU AUFBAUEN
 * ========================================================================== */

static GMenuModel* build_menu(Projekt *zond) {
	GMenu *menubar = g_menu_new();

	/* ---- Projekt ---- */
	GMenu *m_proj = g_menu_new();
	//Akten-Modus: kein Wechsel des Projekts, Schließen des Fensters beendet zond
	if (!zond->app.akte_projekt) {
		g_menu_append(m_proj, "Neu",        "win.projekt-neu");
		g_menu_append(m_proj, "Öffnen",     "win.projekt-oeffnen");
	}
	g_menu_append(m_proj, "Speichern",  "win.projekt-speichern");
	if (!zond->app.akte_projekt)
		g_menu_append(m_proj, "Schliessen", "win.projekt-schliessen");

	GMenu *sec_export = g_menu_new();
	g_menu_append(sec_export, "Export als Dokument...", "win.export-odt");
	g_menu_append_section(m_proj, NULL, G_MENU_MODEL(sec_export));
	g_object_unref(sec_export);

	/* "Index": eigenes Untermenü (statt zweier lose in "Projekt" hängender
	 * Einträge), damit auf den ersten Blick klar ist, dass "Erstellen" und
	 * "Durchsuchen" zusammengehören - dieselbe Struktur wie beim
	 * "SeaDrive"-Untermenü unten. Je Aktion "Gesamtes Projekt"/"Auswahl".
	 * Die Kontextmenüs von BAUM_FS/BAUM_INHALT/BAUM_AUSWERTUNG
	 * (sond_treeviewfm.c/zond_treeview.c) bieten dagegen nur "Auswahl"
	 * an - "Gesamtes Projekt" betrifft immer das ganze
	 * Projektverzeichnis, unabhängig vom Rechtsklick-Ziel, und gehört
	 * deshalb nicht in ein Kontextmenü. */
	GMenu *sec_dateisuche = g_menu_new();
	g_menu_append(sec_dateisuche, "Dateisuche …", "win.dateisuche");
	g_menu_append_section(m_proj, NULL, G_MENU_MODEL(sec_dateisuche));
	g_object_unref(sec_dateisuche);

	GMenu *sec_index = g_menu_new();
	GMenu *sub_idx = g_menu_new();
	GMenu *sub_idx_erst = g_menu_new();
	g_menu_append(sub_idx_erst, "Gesamtes Projekt", "win.index-erstellen");
	g_menu_append(sub_idx_erst, "Auswahl",          "win.index-erstellen-sel");
	g_menu_append_submenu(sub_idx, "Erstellen", G_MENU_MODEL(sub_idx_erst));
	g_object_unref(sub_idx_erst);
	GMenu *sub_idx_such = g_menu_new();
	g_menu_append(sub_idx_such, "Gesamtes Projekt", "win.indexsuche");
	g_menu_append(sub_idx_such, "Auswahl",          "win.indexsuche-auswahl");
	g_menu_append_submenu(sub_idx, "Durchsuchen", G_MENU_MODEL(sub_idx_such));
	g_object_unref(sub_idx_such);
	GMenu *sub_idx_loesch = g_menu_new();
	g_menu_append(sub_idx_loesch, "Gesamtes Projekt", "win.index-loeschen");
	g_menu_append(sub_idx_loesch, "Auswahl",          "win.index-loeschen-sel");
	g_menu_append_submenu(sub_idx, "Löschen", G_MENU_MODEL(sub_idx_loesch));
	g_object_unref(sub_idx_loesch);
	g_menu_append_submenu(sec_index, "Index", G_MENU_MODEL(sub_idx));
	g_object_unref(sub_idx);
	/* "Chat mit dem Index" bewußt entfernt - fürs Release abgeklemmt
	 * (siehe Makefile-Kommentar, Ziel "zond"), noch nicht ausgereift. */
	g_menu_append_section(m_proj, NULL, G_MENU_MODEL(sec_index));
	g_object_unref(sec_index);

	/* SeaDrive: dieselbe Struktur wie "Index" oberhalb, s. dortigen
	 * Kommentar. */
	GMenu *sec_sd = g_menu_new();
	GMenu *sub_sd = g_menu_new();
	GMenu *sub_sd_pin = g_menu_new();
	g_menu_append(sub_sd_pin, "Gesamtes Projekt", "win.sd-pin-all");
	g_menu_append(sub_sd_pin, "Auswahl",          "win.sd-pin-sel");
	g_menu_append_submenu(sub_sd, "Immer offline verfügbar",
			G_MENU_MODEL(sub_sd_pin));
	g_object_unref(sub_sd_pin);
	GMenu *sub_sd_unspec = g_menu_new();
	g_menu_append(sub_sd_unspec, "Gesamtes Projekt", "win.sd-unspec-all");
	g_menu_append(sub_sd_unspec, "Auswahl",          "win.sd-unspec-sel");
	g_menu_append_submenu(sub_sd, "Offline verfügbar aufheben",
			G_MENU_MODEL(sub_sd_unspec));
	g_object_unref(sub_sd_unspec);
	GMenu *sub_sd_unpin = g_menu_new();
	g_menu_append(sub_sd_unpin, "Gesamtes Projekt", "win.sd-unpin-all");
	g_menu_append(sub_sd_unpin, "Auswahl",          "win.sd-unpin-sel");
	g_menu_append_submenu(sub_sd, "Cache leeren", G_MENU_MODEL(sub_sd_unpin));
	g_object_unref(sub_sd_unpin);
	g_menu_append_submenu(sec_sd, "SeaDrive", G_MENU_MODEL(sub_sd));
	g_object_unref(sub_sd);
	g_menu_append_section(m_proj, NULL, G_MENU_MODEL(sec_sd));
	g_object_unref(sec_sd);

	GMenu *sec_beenden = g_menu_new();
	g_menu_append(sec_beenden, "Beenden", "win.beenden");
	g_menu_append_section(m_proj, NULL, G_MENU_MODEL(sec_beenden));
	g_object_unref(sec_beenden);

	g_menu_append_submenu(menubar, "Projekt", G_MENU_MODEL(m_proj));
	g_object_unref(m_proj);

	/* ---- Bearbeiten ---- */
	GMenu *m_bear = g_menu_new();

	GMenu *sec_einf = g_menu_new();
	GMenu *sub_einf = g_menu_new();
	g_menu_append(sub_einf, "Gleiche Ebene", "win.einf-ge");
	g_menu_append(sub_einf, "Unterebene",    "win.einf-up");
	g_menu_append_submenu(sec_einf, "Punkt einfügen",
			G_MENU_MODEL(sub_einf));
	g_object_unref(sub_einf);
	g_menu_append_section(m_bear, NULL, G_MENU_MODEL(sec_einf));
	g_object_unref(sec_einf);

	GMenu *sec_clip = g_menu_new();
	g_menu_append(sec_clip, "Kopieren",     "win.kopieren");
	g_menu_append(sec_clip, "Ausschneiden", "win.ausschneiden");
	GMenu *sub_paste = g_menu_new();
	g_menu_append(sub_paste, "Gleiche Ebene", "win.paste-ge");
	g_menu_append(sub_paste, "Unterebene",    "win.paste-up");
	g_menu_append_submenu(sec_clip, "Einfügen", G_MENU_MODEL(sub_paste));
	g_object_unref(sub_paste);
	GMenu *sub_paste_link = g_menu_new();
	g_menu_append(sub_paste_link, "Gleiche Ebene", "win.paste-link-ge");
	g_menu_append(sub_paste_link, "Unterebene",    "win.paste-link-up");
	g_menu_append_submenu(sec_clip, "Als Link einfügen",
			G_MENU_MODEL(sub_paste_link));
	g_object_unref(sub_paste_link);
	g_menu_append_section(m_bear, NULL, G_MENU_MODEL(sec_clip));
	g_object_unref(sec_clip);

	GMenu *sec_edit = g_menu_new();
	g_menu_append(sec_edit, "Löschen",              "win.loeschen");
	g_menu_append(sec_edit, "Anbindung entfernen",  "win.anb-entf");
	g_menu_append(sec_edit, "Zu Ursprung springen", "win.jump");
	g_menu_append(sec_edit, "Herkunft und Verwendung", "win.verwendung");
	g_menu_append_section(m_bear, NULL, G_MENU_MODEL(sec_edit));
	g_object_unref(sec_edit);

	GMenu *sec_suche = g_menu_new();
	g_menu_append(sec_suche, "Suchen",     "win.suchen");
	g_menu_append(sec_suche, "Öffnen",     "win.oeffnen");
	g_menu_append(sec_suche, "Öffnen mit", "win.oeffnen-mit");
	g_menu_append_section(m_bear, NULL, G_MENU_MODEL(sec_suche));
	g_object_unref(sec_suche);

	GMenu *sec_icon = g_menu_new();
	GMenu *sub_icon = g_menu_new();
	for (gint i = 0; i < NUMBER_OF_ICONS; i++) {
		GMenuItem *item = g_menu_item_new(zond->app.icon[i].display_name, NULL);
		g_menu_item_set_action_and_target_value(item, "win.icon", g_variant_new_int32(i));
		GIcon *icon = g_themed_icon_new(zond->app.icon[i].icon_name);
		g_menu_item_set_icon(item, icon);
		g_object_unref(icon);
		g_menu_append_item(sub_icon, item);
		g_object_unref(item);
	}
	g_menu_append_submenu(sec_icon, "Icon ändern", G_MENU_MODEL(sub_icon));
	g_object_unref(sub_icon);
	g_menu_append_section(m_bear, NULL, G_MENU_MODEL(sec_icon));
	g_object_unref(sec_icon);

	g_menu_append_submenu(menubar, "Bearbeiten", G_MENU_MODEL(m_bear));
	g_object_unref(m_bear);

	/* ---- Ansicht ---- */
	GMenu *m_ans = g_menu_new();
	GMenu *sub_erw = g_menu_new();
	g_menu_append(sub_erw, "Ganze Struktur",  "win.alle-erweitern");
	g_menu_append(sub_erw, "Aktueller Zweig", "win.zweig-erweitern");
	g_menu_append_submenu(m_ans, "Erweitern", G_MENU_MODEL(sub_erw));
	g_object_unref(sub_erw);
	g_menu_append(m_ans, "Alle reduzieren", "win.reduzieren");
	GMenu *sec_ref = g_menu_new();
	g_menu_append(sec_ref, "Refresh",     "win.refresh");
	g_menu_append_section(m_ans, NULL, G_MENU_MODEL(sec_ref));
	g_object_unref(sec_ref);
	g_menu_append_submenu(menubar, "Ansicht", G_MENU_MODEL(m_ans));
	g_object_unref(m_ans);

	/* ---- Extras ---- */
	GMenu *m_ext = g_menu_new();
	g_menu_append(m_ext, "Test", "win.test");
	g_menu_append(m_ext, "Datenbank prüfen...", "win.db-pruefen");
	GMenu *sub_xjustiz = g_menu_new();
	g_menu_append(sub_xjustiz, "Gleiche Ebene", "win.xjustiz-import-ge");
	g_menu_append(sub_xjustiz, "Unterebene",    "win.xjustiz-import-up");
	g_menu_append_submenu(m_ext, "XJustiz-Import (beA-Akteneinsicht)...",
			G_MENU_MODEL(sub_xjustiz));
	g_object_unref(sub_xjustiz);
	g_menu_append_submenu(menubar, "Extras", G_MENU_MODEL(m_ext));
	g_object_unref(m_ext);

	/* ---- Einstellungen ---- */
	GMenu *m_eins = g_menu_new();
	g_menu_append(m_eins, "Zoom Interner Viewer",    "win.zoom");
	g_menu_append(m_eins, "Automatisches Speichern", "win.autosave");
	g_menu_append_submenu(menubar, "Einstellungen", G_MENU_MODEL(m_eins));
	g_object_unref(m_eins);

	/* ---- Hilfe ---- */
	GMenu *m_hilfe = g_menu_new();
	g_menu_append(m_hilfe, "Über",   "win.ueber");
	g_menu_append(m_hilfe, "Update", "win.update");
	g_menu_append_submenu(menubar, "Hilfe", G_MENU_MODEL(m_hilfe));
	g_object_unref(m_hilfe);

	return G_MENU_MODEL(menubar);
}

/* ============================================================================
 * ÖFFENTLICHE FUNKTIONEN
 * ========================================================================== */

void init_headerbar(Projekt *zond) {
	GtkWidget *headerbar = gtk_header_bar_new();
#if GTK_MAJOR_VERSION >= 4
	gtk_header_bar_set_decoration_layout(GTK_HEADER_BAR(headerbar),
			":minimize,maximize,close");
	gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(headerbar), TRUE);
#else
	gtk_header_bar_set_has_subtitle(GTK_HEADER_BAR(headerbar), FALSE);
	gtk_header_bar_set_decoration_layout(GTK_HEADER_BAR(headerbar),
			":minimize,maximize,close");
	gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(headerbar), TRUE);
#endif

	gtk_window_set_titlebar(GTK_WINDOW(zond->win.app_window), headerbar);

	zond->win.fs_button = gtk_toggle_button_new_with_label("FS");
	g_signal_connect(zond->win.fs_button, "toggled",
			G_CALLBACK(cb_button_mode_toggled), zond);
	gtk_header_bar_pack_start(GTK_HEADER_BAR(headerbar), zond->win.fs_button);

	init_win_actions(zond);

	GMenuModel *model = build_menu(zond);
#if GTK_MAJOR_VERSION >= 4
	GtkWidget *menubar = gtk_popover_menu_bar_new_from_model(model);
#else
	GtkWidget *menubar = gtk_menu_bar_new_from_model(model);
#endif
	pruefe_menue_actions(model, zond->win.menu.aktionen);
	g_object_unref(model);
	gtk_header_bar_pack_start(GTK_HEADER_BAR(headerbar), menubar);

	g_simple_action_set_enabled(zond->win.menu.speichern,      FALSE);
	g_simple_action_set_enabled(zond->win.menu.schliessen,     FALSE);
	g_simple_action_set_enabled(zond->win.menu.export_odt,     FALSE);
	g_simple_action_set_enabled(zond->win.menu.db_pruefen,     FALSE);
	headerbar_set_seadrive_sensitive(zond, FALSE);
	headerbar_set_projekt_sensitive(zond, FALSE);

#ifdef _WIN32
	GtkWidget *label_seadrive = gtk_label_new("");
	gtk_widget_show(label_seadrive);
	gtk_header_bar_pack_end(GTK_HEADER_BAR(headerbar), label_seadrive);
	g_object_set_data(G_OBJECT(zond->win.app_window), "seadrive-label",
			label_seadrive);
#endif
}

//Setzt die Sperre für alle Actions, die ein geöffnetes Projekt voraussetzen
void headerbar_set_projekt_sensitive(Projekt *zond, gboolean sensitive) {
	GActionGroup *ag = zond->win.menu.aktionen;

	if (!ag)
		return;

	for (guint i = 0; i < G_N_ELEMENTS(win_actions); i++) {
		GAction *a = NULL;

		if (!win_actions[i].braucht_projekt)
			continue;
		a = g_action_map_lookup_action(G_ACTION_MAP(ag), win_actions[i].name);
		if (a)
			g_simple_action_set_enabled(G_SIMPLE_ACTION(a), sensitive);
	}
}

void headerbar_set_seadrive_sensitive(Projekt *zond, gboolean sensitive) {
	GActionGroup *ag = zond->win.menu.aktionen;
	const gchar *names[] = { "sd-pin-all", "sd-unspec-all", "sd-unpin-all",
			"sd-pin-sel", "sd-unspec-sel", "sd-unpin-sel" };

	if (!ag)
		return;

	for (guint i = 0; i < G_N_ELEMENTS(names); i++) {
		GAction *a = g_action_map_lookup_action(G_ACTION_MAP(ag), names[i]);
		if (a)
			g_simple_action_set_enabled(G_SIMPLE_ACTION(a), sensitive);
	}
}
