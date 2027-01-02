/*
 sond (sond_akten_db.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

#include "sond_akten_db.h"

#include <gio/gio.h>
#include <sqlite3.h>

#define SCHEMA 1

gchar* sond_akten_db_pfad(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "kopie.db", NULL);
}

static gboolean fehler(sqlite3 *db, GError **error) {
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Lokale Aktenliste: %s",
			db ? sqlite3_errmsg(db) : "nicht zu öffnen");

	return FALSE;
}

/* Eine Tabelle eines anderen Standes wird verworfen; sie füllt sich bei der nächsten
 * Verbindung neu */
static void veraltete_verwerfen(sqlite3 *db) {
	sqlite3_stmt *stmt = NULL;
	gint version = 0;

	if (sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &stmt, NULL) == SQLITE_OK
			&& sqlite3_step(stmt) == SQLITE_ROW)
		version = sqlite3_column_int(stmt, 0);
	sqlite3_finalize(stmt);
	if (version != SCHEMA)
		sqlite3_exec(db, "DROP TABLE IF EXISTS akte; PRAGMA user_version = " G_STRINGIFY(SCHEMA),
				NULL, NULL, NULL);
}

static sqlite3* oeffnen(const gchar *pfad, GError **error) {
	g_autofree gchar *dir = g_path_get_dirname(pfad);
	sqlite3 *db = NULL;

	g_mkdir_with_parents(dir, 0700);
	if (sqlite3_open(pfad, &db) != SQLITE_OK
			|| sqlite3_busy_timeout(db, 2000) != SQLITE_OK
			|| (veraltete_verwerfen(db), FALSE)
			|| sqlite3_exec(db, "CREATE TABLE IF NOT EXISTS akte(id INTEGER PRIMARY KEY, "
					"jahr INTEGER, lfd INTEGER, kurzb TEXT, ggstd TEXT, zustand INTEGER, "
					"archiv TEXT, sb TEXT, ablnr TEXT)", NULL, NULL, NULL) != SQLITE_OK) {
		fehler(db, error);
		sqlite3_close(db);

		return NULL;
	}

	return db;
}

static gboolean eintragen(sqlite3 *db, const SondAkteEintrag *a) {
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (sqlite3_prepare_v2(db, "INSERT OR REPLACE INTO akte(id, jahr, lfd, kurzb, ggstd, "
			"zustand, archiv, sb, ablnr) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)", -1, &stmt, NULL) != SQLITE_OK)
		return FALSE;
	sqlite3_bind_int64(stmt, 1, a->id);
	sqlite3_bind_int(stmt, 2, (int) a->year);
	sqlite3_bind_int(stmt, 3, (int) a->lfd_nr);
	sqlite3_bind_text(stmt, 4, a->bezeichnung, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 5, a->gegenstand, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 6, a->zustand);
	sqlite3_bind_text(stmt, 7, a->archiv, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 8, a->sb, -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 9, a->ablnr, -1, SQLITE_TRANSIENT);
	ok = sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);

	return ok;
}

gboolean sond_akten_db_ersetzen(const gchar *pfad, GPtrArray *akten, GError **error) {
	sqlite3 *db = oeffnen(pfad, error);
	gboolean ok = FALSE;

	if (!db)
		return FALSE;
	/* in einer Transaktion: ein Abbruch lässt den alten Stand stehen */
	ok = sqlite3_exec(db, "BEGIN; DELETE FROM akte", NULL, NULL, NULL) == SQLITE_OK;
	for (guint i = 0; ok && i < akten->len; i++)
		ok = eintragen(db, g_ptr_array_index(akten, i));
	ok = ok && sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK;
	if (!ok) {
		fehler(db, error);
		sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
	}
	sqlite3_close(db);

	return ok;
}

gboolean sond_akten_db_setzen(const gchar *pfad, const SondAkteEintrag *akte, GError **error) {
	sqlite3 *db = oeffnen(pfad, error);
	gboolean ok = FALSE;

	if (!db)
		return FALSE;
	ok = eintragen(db, akte) || fehler(db, error);
	sqlite3_close(db);

	return ok;
}

gboolean sond_akten_db_loeschen(const gchar *pfad, gint64 id, GError **error) {
	sqlite3 *db = oeffnen(pfad, error);
	sqlite3_stmt *stmt = NULL;
	gboolean ok = FALSE;

	if (!db)
		return FALSE;
	if (sqlite3_prepare_v2(db, "DELETE FROM akte WHERE id = ?", -1, &stmt, NULL) == SQLITE_OK) {
		sqlite3_bind_int64(stmt, 1, id);
		ok = sqlite3_step(stmt) == SQLITE_DONE;
		sqlite3_finalize(stmt);
	}
	if (!ok)
		fehler(db, error);
	sqlite3_close(db);

	return ok;
}

GPtrArray* sond_akten_db_lesen(const gchar *pfad, GError **error) {
	sqlite3 *db = oeffnen(pfad, error);
	sqlite3_stmt *stmt = NULL;
	GPtrArray *akten = NULL;
	gint rc = 0;

	if (!db)
		return NULL;
	if (sqlite3_prepare_v2(db, "SELECT id, jahr, lfd, kurzb, ggstd, zustand, archiv, sb, ablnr FROM akte "
			"ORDER BY jahr DESC, lfd DESC", -1, &stmt, NULL) != SQLITE_OK) {
		fehler(db, error);
		sqlite3_close(db);

		return NULL;
	}
	akten = g_ptr_array_new_with_free_func((GDestroyNotify) sond_akte_eintrag_free);
	while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		SondAkteEintrag *a = g_new0(SondAkteEintrag, 1);

		a->id = sqlite3_column_int64(stmt, 0);
		a->year = (guint) sqlite3_column_int(stmt, 1);
		a->lfd_nr = (guint) sqlite3_column_int(stmt, 2);
		a->library_name = sond_akten_library_name(a->lfd_nr, a->year);
		a->bezeichnung = g_strdup((const gchar*) sqlite3_column_text(stmt, 3));
		a->gegenstand = g_strdup((const gchar*) sqlite3_column_text(stmt, 4));
		a->zustand = (SondAkteZustand) sqlite3_column_int(stmt, 5);
		a->archiv = g_strdup((const gchar*) sqlite3_column_text(stmt, 6));
		a->sb = g_strdup((const gchar*) sqlite3_column_text(stmt, 7));
		a->ablnr = g_strdup((const gchar*) sqlite3_column_text(stmt, 8));
		g_ptr_array_add(akten, a);
	}
	if (rc != SQLITE_DONE) {
		fehler(db, error);
		g_clear_pointer(&akten, g_ptr_array_unref);
	}
	sqlite3_finalize(stmt);
	sqlite3_close(db);

	return akten;
}
