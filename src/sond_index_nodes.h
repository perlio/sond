/*
 zond (sond_index_nodes.h) - Akten, Beweisstücke, Unterlagen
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

/*
 * Index-Abdeckung pro Knoten (TODO.md #287): Die Tabelle node_status führt für jeden
 * berührten Knoten (Datei, Verzeichnis, Container, Container-Eintrag, ZIP-Ordner) einen
 * eigenen Zustand. Ein Vorfahre deckt Kinder nicht mehr mit ab.
 *
 * Pfade: "/" trennt Verzeichnisse, "//" einen Container von seinem Inhalt, "x.pdf//" steht
 * für die Seiten einer PDF, "x.eml//header" und "x.eml//0" für Teile einer Mail.
 *
 * Invariante: Hat ein Knoten eine Zeile, haben auch alle seine indizierbaren Geschwister
 * eine (sie werden beim ersten Kontakt über die SondNodeSource erfasst). Nur dann genügt es,
 * den Zustand eines Elternknotens aus den Zeilen seiner Kinder abzuleiten. Dateien, die sich
 * am Namen als nicht indizierbar erkennen lassen, bekommen keine Zeile.
 */

#ifndef SOND_INDEX_NODES_H_
#define SOND_INDEX_NODES_H_

#include <glib.h>
#include <sqlite3.h>

#include "sond_index.h"

typedef enum {
	SOND_NODE_STATE_OFFEN = 1, //bekannt, indizierbar, nichts indiziert
	SOND_NODE_STATE_PARTIAL,   //mindestens ein Kind FULL oder PARTIAL, aber nicht alle
	SOND_NODE_STATE_FULL,      //vollständig indiziert (ocr_mode = Mindestmodus)
	SOND_NODE_STATE_IRRELEVANT //keine Kinder oder nur irrelevante Kinder
} SondNodeState;

typedef enum {
	SOND_NODE_ROLE_NONE = 0,
	SOND_NODE_ROLE_INLINE,     //Mimepart, der zur angebundenen Mail gehört
	SOND_NODE_ROLE_ATTACHMENT  //Mimepart als Anhang
} SondNodeRole;

typedef enum {
	SOND_NODE_KIND_FILE,
	SOND_NODE_KIND_DIR,        //Verzeichnis, auch virtueller ZIP-Ordner
	SOND_NODE_KIND_CONTAINER   //ZIP, Mail, PDF mit Anhängen: zählt als indizierbar, ohne ihn zu öffnen
} SondNodeKind;

typedef struct {
	gchar *path;               //vollständiger Pfad des Kindes
	SondNodeKind kind;
	gboolean indexable;        //nur für Dateien: am Namen als indizierbar erkannt
	gint role;                 //SondNodeRole
} SondNodeChild;

void sond_node_child_free(gpointer child);

/* Trägt die direkten Kinder von path als SondNodeChild in children ein (Verzeichnis-Listing
 * oder Eintragsliste eines geöffneten Containers; kein Dateiinhalt). */
typedef gboolean (*SondNodeListFunc)(gpointer data, gchar const *path, GPtrArray *children,
		GError **error);

typedef struct {
	SondNodeListFunc list;
	gpointer data;
} SondNodeSource;

gboolean sond_index_nodes_init(sqlite3 *db, GError **error);

/* FALSE, wenn path keine Zeile hat. state, mode und role dürfen NULL sein. */
gboolean sond_index_nodes_get(SondIndexCtx *ctx, gchar const *path, SondNodeState *state,
		gint *mode, gint *role);

/* role < 0: bisherige Rolle behalten. */
gboolean sond_index_nodes_set(SondIndexCtx *ctx, gchar const *path, SondNodeState state,
		gint mode, gint role, GError **error);

/* Legt die Zeile nur an, wenn es noch keine gibt (Struktur von Mail und PDF festhalten). */
gboolean sond_index_nodes_ensure(SondIndexCtx *ctx, gchar const *path, SondNodeState state,
		gint mode, gint role, GError **error);

/* Entfernt path und alles darunter. */
gboolean sond_index_nodes_remove(SondIndexCtx *ctx, gchar const *path, GError **error);

/* Leitet den Zustand der Vorfahren von path aus den Zeilen ab (path hat seinen Zustand
 * schon). Ist ein Kind FULL oder IRRELEVANT, oder kennt der Elternknoten noch keine Zeile,
 * werden vorher über src die Geschwister erfasst. src darf NULL sein, dann ändert sich nichts
 * an Ebenen ohne Zeile. */
gboolean sond_index_nodes_settle(SondIndexCtx *ctx, gchar const *path,
		SondNodeSource const *src, GError **error);

/* path ist vollständig mit mode indiziert; das schließt alles darunter ein (Zeilen unter path
 * werden FULL, irrelevante bleiben es). */
gboolean sond_index_nodes_done(SondIndexCtx *ctx, gchar const *path, gint mode,
		SondNodeSource const *src, GError **error);

/* Wie sond_index_nodes_done() mit der Auflistung des Kontexts (sond_index_ctx_set_node_source). */
gboolean sond_index_nodes_mark(SondIndexCtx *ctx, gchar const *path, gint mode, GError **error);

/* Erfasst die Kinder von path über die Auflistung des Kontexts (OFFEN oder IRRELEVANT), leitet
 * path daraus ab und bewertet die Vorfahren neu. Für einen Container, dessen Inhalt gerade
 * durchgesehen wurde, auch wenn nichts davon indiziert wurde (Container ohne Indizierbares:
 * IRRELEVANT). Ohne Auflistung nichts zu tun. */
gboolean sond_index_nodes_refresh(SondIndexCtx *ctx, gchar const *path, GError **error);

/* path ist neu (in zond angelegt, eingefügt, verschoben): OFFEN, Vorfahren neu bewerten. */
gboolean sond_index_nodes_added(SondIndexCtx *ctx, gchar const *path, SondNodeKind kind,
		gboolean indexable, SondNodeSource const *src, GError **error);

/* Der Index von path (samt allem darunter) gilt nicht mehr: path und alles darunter wird OFFEN
 * (die Zeilen bleiben, irrelevante bleiben irrelevant), Vorfahren neu. Ohne Zeile nichts zu tun. */
gboolean sond_index_nodes_invalidated(SondIndexCtx *ctx, gchar const *path, GError **error);

/* Die Seiten von path (PDF) haben sich geändert. Mit Seiten-Eintrag "path//" (PDF mit Anhängen)
 * ändert sich nur dieser (PARTIAL, solange irgendeine Seite im Index steht, sonst offen), path
 * leitet sich aus den Kindern neu ab. Ohne ihn wird path selbst PARTIAL bzw. offen. */
gboolean sond_index_nodes_pages_changed(SondIndexCtx *ctx, gchar const *path, GError **error);

/* path ist nur zum Teil indiziert (einzelne Seiten, Seitenbereich): PARTIAL, Vorfahren neu. */
gboolean sond_index_nodes_partial(SondIndexCtx *ctx, gchar const *path, GError **error);

/* Die Zeilen von old_path stehen (nach sond_index_ctx_rename_file) unter new_path: die Vorfahren
 * beider Stellen werden aus den Zeilen neu bewertet. Was vorher unter new_path stand, ist vorher
 * mit sond_index_nodes_remove() zu entfernen. */
gboolean sond_index_nodes_moved(SondIndexCtx *ctx, gchar const *old_path, gchar const *new_path,
		GError **error);

/* path wurde gelöscht: Zeilen entfernen, Vorfahren neu bewerten. */
gboolean sond_index_nodes_removed(SondIndexCtx *ctx, gchar const *path, GError **error);

/* Gemeinsame Index-Schritte von Pflege (in der Transaktion) und Dateibaum ohne Projektdatei.
 * delete_path: path ist gelöscht, Index-Daten und Zeilen entfernen, Vorfahren neu bewerten.
 * move_path: Index-Daten und Zeilen von old_path nach new_path umhängen; replace_target entfernt
 * vorher, was unter new_path stand (nicht beim Umbenennen an Ort und Stelle).
 * insert_path: unter new_path entsteht neuer Inhalt (kopiert oder verschoben): Knoten OFFEN,
 * Vorfahren neu bewerten. project_dir (absolut, darf NULL sein) dient nur der Unterscheidung
 * Datei oder Verzeichnis. Alle ohne eigene Transaktion, der Aufrufer klammert (Batch, Savepoint). */
gboolean sond_index_nodes_delete_path(SondIndexCtx *ctx, gchar const *path, GError **error);
gboolean sond_index_nodes_move_path(SondIndexCtx *ctx, gchar const *old_path,
		gchar const *new_path, gboolean replace_target, GError **error);
gboolean sond_index_nodes_insert_path(SondIndexCtx *ctx, gchar const *new_path,
		gchar const *project_dir, GError **error);

/* Modus, mit dem path selbst FULL ist, sonst -1. Kein Blick auf Vorfahren; nur der
 * Seiten-Eintrag "x.pdf//" ohne eigene Zeile folgt der Datei "x.pdf". */
gint sond_index_nodes_covered_mode(SondIndexCtx *ctx, gchar const *path);

/* Bestandteile einer angebundenen Mail (Header und Inline-Teile) als Pfade. known: ob die
 * Inline-Teile schon bekannt sind (Mail wurde einmal verarbeitet), sonst nur der Header. */
GPtrArray* sond_index_nodes_message_parts(SondIndexCtx *ctx, gchar const *mail, gboolean *known);

/* FULL, wenn alle Bestandteile FULL sind, PARTIAL, wenn einige, sonst NONE. */
SondIndexStatus sond_index_nodes_message_status(SondIndexCtx *ctx, gchar const *mail);

/* Badge-Status: Zeile von path, bei Dateien ersatzweise der Seitenstand (pages) und der
 * Seiten-Eintrag "path//". von_seite < 0: ganze Datei. */
SondIndexStatus sond_index_nodes_status(SondIndexCtx *ctx, gchar const *path, gint von_seite,
		gint bis_seite);

#endif /* SOND_INDEX_NODES_H_ */
