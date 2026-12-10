/*
 zond (sond_index_nodes.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_index_nodes.h"

#include <gio/gio.h>
#include <string.h>

#include "sond_process_file.h"

#define NODES_MAX_DEPTH 64

/* parent ist der Pfad ohne letzte Komponente und ohne die Trenner davor (wie node_parent());
 * bei Pfaden ohne "/" leer. Die Spalte ist generiert, damit sich der Elternpfad beim
 * Umbenennen von selbst mitführt. */
static const gchar *SQL_CREATE_NODE_STATUS =
		"CREATE TABLE IF NOT EXISTS node_status ("
		"  path     TEXT    PRIMARY KEY,"
		"  state    INTEGER NOT NULL,"
		"  ocr_mode INTEGER NOT NULL DEFAULT 0,"
		"  role     INTEGER NOT NULL DEFAULT 0,"
		"  parent   TEXT GENERATED ALWAYS AS "
		"    (rtrim(rtrim(path, replace(path, '/', '')), '/')) VIRTUAL"
		");"
		"CREATE INDEX IF NOT EXISTS idx_node_status_parent ON node_status(parent);";

void sond_node_child_free(gpointer data) {
	SondNodeChild *child = data;

	if (!child)
		return;

	g_free(child->path);
	g_free(child);
}

static gboolean db_error(GError **error, SondIndexCtx *ctx, gchar const *what) {
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s: %s", what,
			ctx && ctx->db ? sqlite3_errmsg(ctx->db) : "kein Index");

	return FALSE;
}

gboolean sond_index_nodes_init(sqlite3 *db, GError **error) {
	gchar *errmsg = NULL;

	if (sqlite3_exec(db, SQL_CREATE_NODE_STATUS, NULL, NULL, &errmsg) != SQLITE_OK) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"sond_index_nodes_init: %s", errmsg ? errmsg : "?");
		sqlite3_free(errmsg);

		return FALSE;
	}

	return TRUE;
}

//Pfad des Elternknotens, NULL auf oberster Ebene
static gchar* node_parent(gchar const *path) {
	gchar const *slash = NULL;
	gsize end = 0;

	if (!path)
		return NULL;

	slash = strrchr(path, '/');
	if (!slash)
		return NULL;

	end = (gsize) (slash - path);
	while (end > 0 && path[end - 1] == '/')
		end--;
	if (end == 0)
		return NULL;

	return g_strndup(path, end);
}

gboolean sond_index_nodes_get(SondIndexCtx *ctx, gchar const *path, SondNodeState *state,
		gint *mode, gint *role) {
	sqlite3_stmt *stmt = NULL;
	gboolean found = FALSE;

	if (!ctx || !path)
		return FALSE;

	if (sqlite3_prepare_v2(ctx->db,
			"SELECT state, ocr_mode, role FROM node_status WHERE path = ?1", -1, &stmt,
			NULL) != SQLITE_OK)
		return FALSE;

	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		found = TRUE;
		if (state)
			*state = sqlite3_column_int(stmt, 0);
		if (mode)
			*mode = sqlite3_column_int(stmt, 1);
		if (role)
			*role = sqlite3_column_int(stmt, 2);
	}
	sqlite3_finalize(stmt);

	return found;
}

gboolean sond_index_nodes_set(SondIndexCtx *ctx, gchar const *path, SondNodeState state,
		gint mode, gint role, GError **error) {
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;

	g_return_val_if_fail(ctx && path, FALSE);

	if (sqlite3_prepare_v2(ctx->db,
			"INSERT INTO node_status(path, state, ocr_mode, role) "
			"VALUES(?1, ?2, ?3, MAX(?4, 0)) "
			"ON CONFLICT(path) DO UPDATE SET state = excluded.state, "
			"ocr_mode = excluded.ocr_mode, "
			"role = CASE WHEN ?4 < 0 THEN node_status.role ELSE ?4 END",
			-1, &stmt, NULL) != SQLITE_OK)
		return db_error(error, ctx, __func__);

	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 2, state);
	sqlite3_bind_int(stmt, 3, mode);
	sqlite3_bind_int(stmt, 4, role);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return rc == SQLITE_DONE ? TRUE : db_error(error, ctx, __func__);
}

gboolean sond_index_nodes_ensure(SondIndexCtx *ctx, gchar const *path, SondNodeState state,
		gint mode, gint role, GError **error) {
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;

	g_return_val_if_fail(ctx && path, FALSE);

	if (sqlite3_prepare_v2(ctx->db,
			"INSERT INTO node_status(path, state, ocr_mode, role) VALUES(?1, ?2, ?3, ?4) "
			"ON CONFLICT(path) DO NOTHING", -1, &stmt, NULL) != SQLITE_OK)
		return db_error(error, ctx, __func__);

	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 2, state);
	sqlite3_bind_int(stmt, 3, mode);
	sqlite3_bind_int(stmt, 4, role);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return rc == SQLITE_DONE ? TRUE : db_error(error, ctx, __func__);
}

gboolean sond_index_nodes_remove(SondIndexCtx *ctx, gchar const *path, GError **error) {
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;

	g_return_val_if_fail(ctx && path, FALSE);

	if (sqlite3_prepare_v2(ctx->db,
			"DELETE FROM node_status WHERE path = ?1 "
			"OR (path >= ?1 || '/' AND path < ?1 || '0')", -1, &stmt, NULL) != SQLITE_OK)
		return db_error(error, ctx, __func__);

	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return rc == SQLITE_DONE ? TRUE : db_error(error, ctx, __func__);
}

/* Zeilen der direkten Kinder, nach Zustand gezählt */
typedef struct {
	gint n[SOND_NODE_STATE_IRRELEVANT + 1];
	gint min_full;
} NodeSummary;

static gboolean node_summary(SondIndexCtx *ctx, gchar const *parent, NodeSummary *summary,
		GError **error) {
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;

	memset(summary, 0, sizeof(NodeSummary));
	summary->min_full = G_MAXINT;

	if (sqlite3_prepare_v2(ctx->db,
			"SELECT state, COUNT(*), MIN(ocr_mode) FROM node_status WHERE parent = ?1 "
			"GROUP BY state", -1, &stmt, NULL) != SQLITE_OK)
		return db_error(error, ctx, __func__);

	sqlite3_bind_text(stmt, 1, parent, -1, SQLITE_TRANSIENT);
	while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		gint state = sqlite3_column_int(stmt, 0);

		if (state < SOND_NODE_STATE_OFFEN || state > SOND_NODE_STATE_IRRELEVANT)
			continue;

		summary->n[state] = sqlite3_column_int(stmt, 1);
		if (state == SOND_NODE_STATE_FULL)
			summary->min_full = sqlite3_column_int(stmt, 2);
	}
	sqlite3_finalize(stmt);

	return rc == SQLITE_DONE ? TRUE : db_error(error, ctx, __func__);
}

static void node_derive(NodeSummary const *summary, SondNodeState *state, gint *mode) {
	*mode = 0;

	if (summary->n[SOND_NODE_STATE_PARTIAL] > 0)
		*state = SOND_NODE_STATE_PARTIAL;
	else if (summary->n[SOND_NODE_STATE_FULL] > 0) {
		if (summary->n[SOND_NODE_STATE_OFFEN] > 0)
			*state = SOND_NODE_STATE_PARTIAL;
		else {
			*state = SOND_NODE_STATE_FULL;
			*mode = summary->min_full;
		}
	} else if (summary->n[SOND_NODE_STATE_OFFEN] > 0)
		*state = SOND_NODE_STATE_OFFEN;
	else
		*state = SOND_NODE_STATE_IRRELEVANT;
}

//Zustand von parent aus den Zeilen seiner Kinder ableiten und speichern
static gboolean node_recompute(SondIndexCtx *ctx, gchar const *parent, gboolean *changed,
		GError **error) {
	NodeSummary summary = { 0 };
	SondNodeState state_new = SOND_NODE_STATE_OFFEN;
	SondNodeState state_old = SOND_NODE_STATE_OFFEN;
	gint mode_new = 0;
	gint mode_old = 0;

	if (!node_summary(ctx, parent, &summary, error))
		return FALSE;

	node_derive(&summary, &state_new, &mode_new);

	if (sond_index_nodes_get(ctx, parent, &state_old, &mode_old, NULL) &&
			state_old == state_new && mode_old == mode_new) {
		*changed = FALSE;

		return TRUE;
	}

	*changed = TRUE;

	return sond_index_nodes_set(ctx, parent, state_new, mode_new, -1, error);
}

//Hat das Verzeichnis (oder der ZIP-Ordner) irgendwo darunter etwas Indizierbares?
static gboolean node_dir_has_indexable(SondNodeSource const *src, gchar const *path,
		guint depth) {
	g_autoptr(GPtrArray) kids = NULL;
	gboolean has = FALSE;

	if (!src || !src->list || depth > NODES_MAX_DEPTH)
		return TRUE; //nicht prüfbar: vorsichtig als indizierbar behandeln

	kids = g_ptr_array_new_with_free_func(sond_node_child_free);
	if (!src->list(src->data, path, kids, NULL))
		return TRUE;

	for (guint i = 0; !has && i < kids->len; i++) {
		SondNodeChild *kid = g_ptr_array_index(kids, i);

		if (kid->kind == SOND_NODE_KIND_CONTAINER ||
				(kid->kind == SOND_NODE_KIND_FILE && kid->indexable))
			has = TRUE;
		else if (kid->kind == SOND_NODE_KIND_DIR)
			has = node_dir_has_indexable(src, kid->path, depth + 1);
	}

	return has;
}

//Erfasst ein Kind ohne Zeile: OFFEN oder IRRELEVANT; nicht indizierbare Dateien bekommen keine
static gboolean node_classify(SondIndexCtx *ctx, SondNodeSource const *src,
		SondNodeChild const *kid, GError **error) {
	SondNodeState state = SOND_NODE_STATE_OFFEN;

	switch (kid->kind) {
	case SOND_NODE_KIND_FILE:
		if (!kid->indexable)
			return TRUE;
		break;
	case SOND_NODE_KIND_DIR:
		if (!node_dir_has_indexable(src, kid->path, 0))
			state = SOND_NODE_STATE_IRRELEVANT;
		break;
	case SOND_NODE_KIND_CONTAINER:
		break;
	}

	return sond_index_nodes_set(ctx, kid->path, state, 0, kid->role, error);
}

//known (optional): FALSE, wenn die Quelle parent nicht auflisten kann (FALSE ohne Fehler)
static gboolean node_record_siblings(SondIndexCtx *ctx, SondNodeSource const *src,
		gchar const *parent, gboolean *known, GError **error) {
	g_autoptr(GPtrArray) kids = NULL;
	GError *list_error = NULL;

	if (known)
		*known = TRUE;
	if (!src || !src->list)
		return TRUE;

	kids = g_ptr_array_new_with_free_func(sond_node_child_free);
	if (!src->list(src->data, parent, kids, &list_error)) {
		if (!list_error) {
			if (known)
				*known = FALSE;

			return TRUE;
		}
		g_propagate_error(error, list_error);

		return FALSE;
	}

	for (guint i = 0; i < kids->len; i++) {
		SondNodeChild *kid = g_ptr_array_index(kids, i);

		if (sond_index_nodes_get(ctx, kid->path, NULL, NULL, NULL))
			continue;

		if (!node_classify(ctx, src, kid, error))
			return FALSE;
	}

	return TRUE;
}

static gboolean node_settle_impl(SondIndexCtx *ctx, gchar const *path,
		SondNodeSource const *src, GError **error) {
	g_autofree gchar *cur = g_strdup(path);

	for (;;) {
		g_autofree gchar *parent = node_parent(cur);
		SondNodeState state_cur = SOND_NODE_STATE_OFFEN;
		gboolean have_cur = FALSE;
		gboolean parent_known = FALSE;
		gboolean changed = FALSE;

		if (!parent)
			break;

		have_cur = sond_index_nodes_get(ctx, cur, &state_cur, NULL, NULL);
		parent_known = sond_index_nodes_get(ctx, parent, NULL, NULL, NULL);

		//über einer Ebene ohne Zeile ist nichts bekannt, und ohne Quelle nichts zu erfassen
		if (!parent_known && !src)
			break;

		if (src && (!parent_known || (have_cur && (state_cur == SOND_NODE_STATE_FULL ||
				state_cur == SOND_NODE_STATE_IRRELEVANT)))) {
			gboolean listed = TRUE;

			if (!node_record_siblings(ctx, src, parent, &listed, error))
				return FALSE;
			//Ein Elternknoten, dessen Kinder unbekannt sind, bekommt keine Zeile
			if (!listed && !parent_known)
				break;
		}

		if (!node_recompute(ctx, parent, &changed, error))
			return FALSE;

		if (!changed && parent_known)
			break;

		g_free(cur);
		cur = g_steal_pointer(&parent);
	}

	return TRUE;
}

gboolean sond_index_nodes_settle(SondIndexCtx *ctx, gchar const *path,
		SondNodeSource const *src, GError **error) {
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = node_settle_impl(ctx, path, src, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

//Alles unter path ist mit path abgedeckt (irrelevante Knoten bleiben irrelevant)
static gboolean node_cover_below(SondIndexCtx *ctx, gchar const *path, gint mode,
		GError **error) {
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;

	if (sqlite3_prepare_v2(ctx->db,
			"UPDATE node_status SET state = ?2, ocr_mode = ?3 "
			"WHERE path >= ?1 || '/' AND path < ?1 || '0' AND state != ?4", -1, &stmt,
			NULL) != SQLITE_OK)
		return db_error(error, ctx, __func__);

	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 2, SOND_NODE_STATE_FULL);
	sqlite3_bind_int(stmt, 3, mode);
	sqlite3_bind_int(stmt, 4, SOND_NODE_STATE_IRRELEVANT);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	return rc == SQLITE_DONE ? TRUE : db_error(error, ctx, __func__);
}

gboolean sond_index_nodes_done(SondIndexCtx *ctx, gchar const *path, gint mode,
		SondNodeSource const *src, GError **error) {
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = sond_index_nodes_set(ctx, path, SOND_NODE_STATE_FULL, mode, -1, error) &&
			node_cover_below(ctx, path, mode, error) &&
			node_settle_impl(ctx, path, src, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gboolean sond_index_nodes_mark(SondIndexCtx *ctx, gchar const *path, gint mode, GError **error) {
	SondNodeSource src = { 0 };

	g_return_val_if_fail(ctx && path, FALSE);

	src.list = ctx->node_list;
	src.data = ctx->node_list_data;

	return sond_index_nodes_done(ctx, path, mode, src.list ? &src : NULL, error);
}

gboolean sond_index_nodes_refresh(SondIndexCtx *ctx, gchar const *path, GError **error) {
	SondNodeSource src = { 0 };
	gboolean batch = FALSE;
	gboolean ok = FALSE;
	gboolean changed = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	src.list = ctx->node_list;
	src.data = ctx->node_list_data;
	if (!src.list)
		return TRUE;

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = node_record_siblings(ctx, &src, path, NULL, error) &&
			node_recompute(ctx, path, &changed, error) &&
			node_settle_impl(ctx, path, &src, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gboolean sond_index_nodes_added(SondIndexCtx *ctx, gchar const *path, SondNodeKind kind,
		gboolean indexable, SondNodeSource const *src, GError **error) {
	SondNodeChild kid = { (gchar*) path, kind, indexable, SOND_NODE_ROLE_NONE };
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	if (kind == SOND_NODE_KIND_FILE && !indexable)
		return TRUE;

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	//ein neuer Knoten ersetzt, was unter dem Pfad stand
	ok = sond_index_nodes_remove(ctx, path, error) && node_classify(ctx, src, &kid, error) &&
			node_settle_impl(ctx, path, NULL, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gboolean sond_index_nodes_delete_path(SondIndexCtx *ctx, gchar const *path, GError **error) {
	g_return_val_if_fail(ctx && path, FALSE);

	return sond_index_ctx_clear_file(ctx, path, error) &&
			sond_index_nodes_removed(ctx, path, error);
}

gboolean sond_index_nodes_move_path(SondIndexCtx *ctx, gchar const *old_path,
		gchar const *new_path, gboolean replace_target, GError **error) {
	g_return_val_if_fail(ctx && old_path && new_path, FALSE);

	return (!replace_target || sond_index_nodes_remove(ctx, new_path, error)) &&
			sond_index_ctx_rename_file(ctx, old_path, new_path, error) &&
			sond_index_nodes_moved(ctx, old_path, new_path, error);
}

gboolean sond_index_nodes_insert_path(SondIndexCtx *ctx, gchar const *new_path,
		gchar const *project_dir, GError **error) {
	SondNodeKind kind = SOND_NODE_KIND_FILE;
	gboolean indexable = TRUE;

	g_return_val_if_fail(ctx && new_path, FALSE);

	if (!strstr(new_path, "//")) {
		g_autofree gchar *abs = project_dir ? g_build_filename(project_dir, new_path, NULL) : NULL;

		if (abs && g_file_test(abs, G_FILE_TEST_IS_DIR))
			kind = SOND_NODE_KIND_DIR;
		else
			indexable = !sond_file_name_not_indexable(new_path);
	}

	return sond_index_nodes_added(ctx, new_path, kind, indexable, NULL, error);
}

gboolean sond_index_nodes_invalidated(SondIndexCtx *ctx, gchar const *path, GError **error) {
	SondNodeState state = SOND_NODE_STATE_OFFEN;
	sqlite3_stmt *stmt = NULL;
	gboolean batch = FALSE;
	gboolean ok = FALSE;
	gint rc = 0;

	g_return_val_if_fail(ctx && path, FALSE);

	//ohne Zeile ist nichts bekannt; mit Zeile gilt der Knoten wieder als offen
	if (!sond_index_nodes_get(ctx, path, &state, NULL, NULL))
		return TRUE;

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	//die Struktur darunter bleibt, nur ihr Zustand geht verloren
	if (sqlite3_prepare_v2(ctx->db,
			"UPDATE node_status SET state = ?2, ocr_mode = 0 "
			"WHERE path >= ?1 || '/' AND path < ?1 || '0' AND state != ?3", -1, &stmt,
			NULL) != SQLITE_OK) {
		sond_index_ctx_batch_end(ctx, FALSE);

		return db_error(error, ctx, __func__);
	}
	sqlite3_bind_text(stmt, 1, path, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 2, SOND_NODE_STATE_OFFEN);
	sqlite3_bind_int(stmt, 3, SOND_NODE_STATE_IRRELEVANT);
	rc = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	ok = rc == SQLITE_DONE && sond_index_nodes_set(ctx, path,
			state == SOND_NODE_STATE_IRRELEVANT ? SOND_NODE_STATE_IRRELEVANT :
					SOND_NODE_STATE_OFFEN, 0, -1, error) &&
			node_settle_impl(ctx, path, NULL, error);
	if (rc != SQLITE_DONE)
		db_error(error, ctx, __func__);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

//Seiten von path wurden geändert (gelöscht, eingefügt, neu OCR-bearbeitet): teilweise oder offen
gboolean sond_index_nodes_pages_changed(SondIndexCtx *ctx, gchar const *path, GError **error) {
	g_autofree gchar *pages_path = NULL;
	GArray *pages = NULL;
	gboolean any = FALSE;
	gboolean has_pages_row = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	pages_path = g_strconcat(path, "//", NULL);
	has_pages_row = sond_index_nodes_get(ctx, pages_path, NULL, NULL, NULL);

	pages = sond_index_ctx_get_pages_for_file(ctx, path);
	any = pages && pages->len > 0;
	if (pages)
		g_array_unref(pages);

	//PDF mit Seiten-Eintrag (Anhänge): nur die Seiten ändern sich, die PDF leitet sich aus den
	//Kindern neu ab (Anhänge bleiben, wie sie sind)
	if (has_pages_row)
		return any ? sond_index_nodes_partial(ctx, pages_path, error) :
				sond_index_nodes_invalidated(ctx, pages_path, error);

	return any ? sond_index_nodes_partial(ctx, path, error) :
			sond_index_nodes_invalidated(ctx, path, error);
}

//path ist nur zum Teil indiziert (einzelne Seiten, ein Seitenbereich)
gboolean sond_index_nodes_partial(SondIndexCtx *ctx, gchar const *path, GError **error) {
	SondNodeState state = SOND_NODE_STATE_OFFEN;
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	if (sond_index_nodes_get(ctx, path, &state, NULL, NULL) &&
			state == SOND_NODE_STATE_PARTIAL)
		return TRUE;

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = sond_index_nodes_set(ctx, path, SOND_NODE_STATE_PARTIAL, 0, -1, error) &&
			node_settle_impl(ctx, path, NULL, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gboolean sond_index_nodes_moved(SondIndexCtx *ctx, gchar const *old_path, gchar const *new_path,
		GError **error) {
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && old_path && new_path, FALSE);

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = node_settle_impl(ctx, old_path, NULL, error) &&
			node_settle_impl(ctx, new_path, NULL, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gboolean sond_index_nodes_removed(SondIndexCtx *ctx, gchar const *path, GError **error) {
	gboolean batch = FALSE;
	gboolean ok = FALSE;

	g_return_val_if_fail(ctx && path, FALSE);

	batch = sond_index_ctx_batch_begin(ctx, error);
	if (!batch)
		return FALSE;

	ok = sond_index_nodes_remove(ctx, path, error) && node_settle_impl(ctx, path, NULL, error);
	sond_index_ctx_batch_end(ctx, ok);

	return ok;
}

gint sond_index_nodes_covered_mode(SondIndexCtx *ctx, gchar const *path) {
	SondNodeState state = SOND_NODE_STATE_OFFEN;
	gint mode = 0;
	gsize len = 0;

	if (!ctx || !path)
		return -1;

	if (sond_index_nodes_get(ctx, path, &state, &mode, NULL))
		return state == SOND_NODE_STATE_FULL ? mode : -1;

	//Seiten-Eintrag "x.pdf//" ohne eigene Zeile: gilt, was für die Datei gilt
	len = strlen(path);
	if (len > 2 && !strcmp(path + len - 2, "//")) {
		g_autofree gchar *file = g_strndup(path, len - 2);

		return sond_index_nodes_covered_mode(ctx, file);
	}

	return -1;
}

/* Header und Inline-Teile (Blätter mit Rolle INLINE, nicht tiefer als in der Mail selbst) */
GPtrArray* sond_index_nodes_message_parts(SondIndexCtx *ctx, gchar const *mail, gboolean *known) {
	GPtrArray *parts = g_ptr_array_new_with_free_func(g_free);
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *header = NULL;
	sqlite3_stmt *stmt = NULL;
	gboolean any = FALSE;

	if (known)
		*known = FALSE;
	if (!ctx || !mail)
		return parts;

	prefix = g_strconcat(mail, "//", NULL);
	header = g_strconcat(prefix, "header", NULL);
	g_ptr_array_add(parts, g_strdup(header));

	if (sqlite3_prepare_v2(ctx->db,
			"SELECT path FROM node_status WHERE role = ?3 AND path >= ?1 AND path < ?2 "
			"ORDER BY path", -1, &stmt, NULL) != SQLITE_OK)
		return parts;

	{
		g_autofree gchar *upper = g_strconcat(mail, "/0", NULL); //hinter allem mit "mail/"

		sqlite3_bind_text(stmt, 1, prefix, -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 2, upper, -1, SQLITE_TRANSIENT);
		sqlite3_bind_int(stmt, 3, SOND_NODE_ROLE_INLINE);
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			gchar const *path = (gchar const*) sqlite3_column_text(stmt, 0);

			if (!path || !g_strcmp0(path, header) || strstr(path + strlen(prefix), "//"))
				continue;
			g_ptr_array_add(parts, g_strdup(path));
			any = TRUE;
		}
	}
	sqlite3_finalize(stmt);

	if (known)
		*known = any;

	return parts;
}

SondIndexStatus sond_index_nodes_message_status(SondIndexCtx *ctx, gchar const *mail) {
	g_autoptr(GPtrArray) parts = sond_index_nodes_message_parts(ctx, mail, NULL);
	guint full = 0;
	gboolean any = FALSE;

	for (guint i = 0; i < parts->len; i++) {
		SondNodeState state = SOND_NODE_STATE_OFFEN;

		if (!sond_index_nodes_get(ctx, g_ptr_array_index(parts, i), &state, NULL, NULL))
			continue;
		if (state == SOND_NODE_STATE_FULL)
			full++;
		if (state == SOND_NODE_STATE_FULL || state == SOND_NODE_STATE_PARTIAL)
			any = TRUE;
	}

	if (full == parts->len)
		return SOND_INDEX_STATUS_FULL;

	return any ? SOND_INDEX_STATUS_PARTIAL : SOND_INDEX_STATUS_NONE;
}

SondIndexStatus sond_index_nodes_status(SondIndexCtx *ctx, gchar const *path, gint von_seite,
		gint bis_seite) {
	SondNodeState state = SOND_NODE_STATE_OFFEN;
	g_autofree gchar *pages_path = NULL;
	GArray *indexed = NULL;
	SondIndexStatus result = SOND_INDEX_STATUS_NONE;

	if (!ctx || !path)
		return SOND_INDEX_STATUS_NONE;

	if (sond_index_nodes_get(ctx, path, &state, NULL, NULL)) {
		if (state == SOND_NODE_STATE_FULL)
			return SOND_INDEX_STATUS_FULL;
		//bei einem Seitenbereich entscheiden die Seiten, nicht der Zustand der ganzen Datei
		if (state == SOND_NODE_STATE_PARTIAL && von_seite < 0)
			return SOND_INDEX_STATUS_PARTIAL;
	}

	pages_path = g_strconcat(path, "//", NULL);
	if (sond_index_nodes_get(ctx, pages_path, &state, NULL, NULL) &&
			state == SOND_NODE_STATE_FULL)
		return SOND_INDEX_STATUS_FULL;

	indexed = sond_index_ctx_get_pages_for_file(ctx, path);
	if (!indexed)
		return SOND_INDEX_STATUS_NONE;

	if (von_seite < 0)
		result = indexed->len > 0 ? SOND_INDEX_STATUS_PARTIAL : SOND_INDEX_STATUS_NONE;
	else {
		gint found = 0;
		gint total = bis_seite - von_seite + 1;
		g_autoptr(GHashTable) set = g_hash_table_new(NULL, NULL);

		for (guint i = 0; i < indexed->len; i++)
			g_hash_table_add(set, GINT_TO_POINTER(g_array_index(indexed, gint, i)));

		for (gint p = von_seite; p <= bis_seite; p++)
			if (g_hash_table_contains(set, GINT_TO_POINTER(p)))
				found++;

		if (found <= 0)
			result = SOND_INDEX_STATUS_NONE;
		else if (total > 0 && found >= total)
			result = SOND_INDEX_STATUS_FULL;
		else
			result = SOND_INDEX_STATUS_PARTIAL;
	}

	g_array_unref(indexed);

	return result;
}
