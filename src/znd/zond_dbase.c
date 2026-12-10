/*
 zond (zond_dbase.c) - Akten, Beweisstücke, Unterlagen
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

#include "zond_dbase.h"

void section_free(gpointer data) {
	g_free(((Section*) data)->section);
}

#include <glib.h>
#include <glib/gstdio.h>
#include <sqlite3.h>

#include "../zond_version.h"
#include "anbindung.h"

#include "../sond_zond_schema.h"

#include "../sond_log_and_error.h"


#ifndef nelem
#define nelem(x) (sizeof(x) / sizeof((x)[0]))
#endif

//Hängt add an old an und gibt beide frei (wie add_string() in misc_stdlib.c; hier lokal, damit zond_dbase.c keine weitere Datei braucht)
static gchar* message_append(gchar *old, gchar *add) {
	gchar *result = old ? g_strconcat(old, add, NULL) : g_strdup(add);

	g_free(old);
	g_free(add);

	return result;
}

//Handler für abweichende Projektversionen (s. zond_dbase.h)
static ZondDBaseVersionHandler version_handler = { NULL, NULL, NULL };

void zond_dbase_set_version_handler(ZondDBaseVersionHandler const *handler) {
	if (handler)
		version_handler = *handler;
	else
		memset(&version_handler, 0, sizeof(version_handler));
}

/* Fehlercode und -text werden vor dem Rollback gesichert: die erfolgreichen
 * Rollback-Statements überschreiben sonst die Meldung der eigentlichen
 * Fehlerursache. */
#define ROLLBACK_TO_STATEMENT { \
        gint res = 0; \
        GError* error_tmp = NULL; \
        gint errcode_orig = sqlite3_errcode( zond_dbase_get_dbase( zond_dbase ) ); \
        gchar* errmsg_orig = g_strdup( sqlite3_errmsg( zond_dbase_get_dbase( zond_dbase ) ) ); \
        \
        res = zond_dbase_rollback_to_statement( zond_dbase, &error_tmp ); \
        \
        if ( error ) \
        { \
            *error = g_error_new( g_quark_from_static_string( "SQLITE3" ), \
                    errcode_orig, "%s\n%s", __func__, errmsg_orig ); \
            \
            if ( res ) \
            { \
                (*error)->message = message_append( (*error)->message, \
                        g_strdup_printf( "\n\nRollback fehlgeschlagen\n%s", error_tmp->message ) ); \
                g_error_free( error_tmp ); \
            } \
            else (*error)->message = message_append( (*error)->message, \
                    g_strdup_printf( "\n\nRollback durchgeführt" ) ); \
        } \
        else \
        { \
            if ( res ) g_error_free( error_tmp ); \
        }\
        g_free( errmsg_orig ); \
        \
        return -1; \
    }

typedef enum {
	PROP_PATH = 1, PROP_DBASE, N_PROPERTIES
} ZondDBaseProperty;

typedef struct {
	gchar *path;
	sqlite3 *dbase;
	GPtrArray *stmt_keys; //Schlüssel des Statement-Caches (s. zond_dbase_prepare)
	ZondDBaseRestartFunc restart_func;
	gpointer restart_data;
	ZondDBaseReadyFunc ready_func;
	gpointer ready_data;
} ZondDBasePrivate;

G_DEFINE_TYPE_WITH_PRIVATE(ZondDBase, zond_dbase, G_TYPE_OBJECT)

static void zond_dbase_set_property(GObject *object, guint property_id,
		const GValue *value, GParamSpec *pspec) {
	ZondDBase *self = ZOND_DBASE(object);
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(self);

	switch ((ZondDBaseProperty) property_id) {
	case PROP_PATH:
		g_free(priv->path);
		priv->path = g_value_dup_string(value);
		break;

	case PROP_DBASE:
		priv->dbase = g_value_get_pointer(value);
		break;

	default:
		/* We don't have any other property... */
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
		break;
	}
}

static void zond_dbase_get_property(GObject *object, guint property_id,
		GValue *value, GParamSpec *pspec) {
	ZondDBase *self = ZOND_DBASE(object);
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(self);

	switch ((ZondDBaseProperty) property_id) {
	case PROP_PATH:
		g_value_set_string(value, priv->path);
		break;

	case PROP_DBASE:
		g_value_set_pointer(value, priv->dbase);
		break;

	default:
		/* We don't have any other property... */
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, property_id, pspec);
		break;
	}
}

void zond_dbase_finalize_stmts(sqlite3 *db) {
	sqlite3_stmt *stmt = NULL;

	while ((stmt = sqlite3_next_stmt(db, NULL)))
		sqlite3_finalize(stmt);

	return;
}

static void zond_dbase_finalize(GObject *self) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(ZOND_DBASE(self));

#ifdef CONFIG_Debug
	/* Diagnose zu TODO #253 (SIGSEGV in sqlite3_close): Zustand der Verbindung vor dem Schließen
	 * - angehängte Datenbanken, noch offene Statements, laufende Transaktion. Nur in Debug-Builds. */
	if (priv->dbase) {
		sqlite3_stmt *st = NULL;
		sqlite3_stmt *dl = NULL;

		g_printerr("[DIAG] close '%s' db=%p\n", priv->path, (void*) priv->dbase);
		if (sqlite3_prepare_v2(priv->dbase, "PRAGMA database_list;", -1, &dl, NULL) == SQLITE_OK) {
			while (sqlite3_step(dl) == SQLITE_ROW)
				g_printerr("[DIAG]   schema '%s' file '%s'\n", sqlite3_column_text(dl, 1),
						sqlite3_column_text(dl, 2));
			sqlite3_finalize(dl);
		}
		while ((st = sqlite3_next_stmt(priv->dbase, st)))
			g_printerr("[DIAG]   stmt %p busy=%d sql=%.80s\n", (void*) st, sqlite3_stmt_busy(st),
					sqlite3_sql(st) ? sqlite3_sql(st) : "?");
		g_printerr("[DIAG]   autocommit=%d\n", sqlite3_get_autocommit(priv->dbase));
	}
#endif

	if (priv->dbase)
		zond_dbase_finalize_stmts(priv->dbase);
#ifdef CONFIG_Debug
	g_printerr("[DIAG]   stmts finalisiert, schliesse\n");
#endif
	sqlite3_close(priv->dbase);
#ifdef CONFIG_Debug
	g_printerr("[DIAG]   geschlossen\n");
#endif

	if (priv->stmt_keys)
		g_ptr_array_unref(priv->stmt_keys);
	g_free(priv->path);

	G_OBJECT_CLASS(zond_dbase_parent_class)->finalize(self);

	return;
}

static void zond_dbase_class_init(ZondDBaseClass *klass) {
	GParamSpec *obj_properties[N_PROPERTIES] = { NULL, };

	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->finalize = zond_dbase_finalize;

	object_class->set_property = zond_dbase_set_property;
	object_class->get_property = zond_dbase_get_property;

	obj_properties[PROP_PATH] = g_param_spec_string("path", "gchar*",
			"Pfad zur Datei.",
			NULL, G_PARAM_CONSTRUCT_ONLY | G_PARAM_READWRITE);

	obj_properties[PROP_DBASE] = g_param_spec_pointer("dbase", "sqlite3*",
			"Datenbankverbindung.", G_PARAM_READWRITE);

	g_object_class_install_properties(object_class, N_PROPERTIES,
			obj_properties);

	return;
}

static void zond_dbase_init(ZondDBase *self) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(self);

	priv->stmt_keys = g_ptr_array_new_with_free_func(g_free);

	return;
}

gint zond_dbase_create_db_maj_1(sqlite3 *db, GError **error) {
	return sond_zond_schema_create(db, error);
}

static gchar*
zond_dbase_get_version(sqlite3 *db, GError **error) {
	gint rc = 0;
	sqlite3_stmt *stmt = NULL;
	gchar *v_string = NULL;

	rc = sqlite3_prepare_v2(db, "SELECT node_text FROM knoten WHERE ID = 0;",
			-1, &stmt, NULL);
	if (rc != SQLITE_OK) //vielleicht weil maj=0
	{
		rc = sqlite3_prepare_v2(db,
				"SELECT node_text FROM baum_inhalt WHERE node_id = 0;", -1,
				&stmt, NULL);
		if (rc != SQLITE_OK) {
			if (error)
				*error = g_error_new(g_quark_from_static_string("SQLITE3"),
						rc, "%s", sqlite3_errstr(rc));

			return NULL;
		}
	}

	rc = sqlite3_step(stmt);
	if (rc != SQLITE_ROW) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"),
					sqlite3_errcode(db), "%s", sqlite3_errmsg(db));
		sqlite3_finalize(stmt);

		return NULL;
	}

	if (!sqlite3_column_text(stmt, 0)
			|| !g_strcmp0((const gchar*) sqlite3_column_text(stmt, 0), "")) {
		sqlite3_finalize(stmt);
		g_set_error(error, SOND_ERROR, 0,
				"ZND-Datei enthält keine Versionsbezeichnung");
		return NULL;
	}

	v_string = g_strdup((const gchar* ) sqlite3_column_text(stmt, 0));

	sqlite3_finalize(stmt);

	return v_string;
}

/* Indizes nachrüsten (CREATE INDEX IF NOT EXISTS - gefahrlos für neue wie
 * bestehende Projektdateien). Jeder Baum-Traversierungsschritt
 * (zond_dbase_get_first_child()/_get_younger_sibling(), s.
 * zond_treeview_walk_tree()) filtert auf parent_ID/older_sibling_ID; ohne
 * Index erzwänge das pro Knoten einen kompletten Tabellen-Scan über alle
 * Zeilen von "knoten" - bei größeren Projekten (zehntausende Knoten)
 * minutenlange Ladezeiten beim Öffnen.
 *
 * idx_knoten_parent_older ist zusammengesetzt (parent_ID, older_sibling_ID)
 * statt zwei getrennter Indizes auf beiden Spalten: get_first_child()
 * filtert auf BEIDE Spalten zugleich ("WHERE parent_ID=?1 AND
 * older_sibling_ID=0"). Mit nur einem Index je Spalte wählte SQLite den
 * auf older_sibling_ID - der aber denkbar unselektiv ist (jeder "erste
 * Knoten" jeder Geschwistergruppe im gesamten Baum hat
 * older_sibling_ID=0), und filterte parent_ID danach nur noch linear
 * durch die Treffer (per EXPLAIN QUERY PLAN verifiziert) - kaum schneller
 * als ein Volltabellen-Scan. Der zusammengesetzte Index deckt genau dieses
 * WHERE ab (Gleichheit auf beiden Spalten). get_younger_sibling() ("WHERE
 * older_sibling_ID=?1", nur eine Spalte) braucht weiterhin den separaten
 * Index auf older_sibling_ID allein.
 *
 * Wird bei jedem Öffnen (neu, bestehend, konvertiert) einmal ausgeführt -
 * für bereits vorhandene Indizes ist das ein no-op.
 *
 * Zwei weitere Indizes (file_part, (type, link)) bedienen die Abfragen, die
 * zond_treeview_leaf_anbinden() (zond_treeview.c) für JEDE einzuhängende
 * Datei ausführt: zond_dbase_get_section() ("WHERE file_part=?1"),
 * zond_dbase_find_baum_inhalt_file() (rekursives CTE, dessen abschließender
 * JOIN auf "knoten.type=2 AND knoten.link=cte_knoten.ID" filtert) sowie
 * darüber zond_treeview_remove_childish_anbindungen() ->
 * zond_dbase_get_first_baum_inhalt_file_child() (gleiches Muster). Ohne
 * diese Indizes erzwänge jede dieser Abfragen einen kompletten
 * Tabellen-Scan über "knoten", und zwar EINMAL PRO ANZUBINDENDER DATEI.
 * Die Tabelle wächst während desselben Anbinden-Vorgangs mit jeder
 * eingefügten Datei um weitere Zeilen - das macht den gesamten Vorgang
 * quadratisch (O(n²)) statt linear: 2.000 Dateien wären noch gerade
 * akzeptabel (~30 Sek.), bei ~30.000 Dateien (15x mehr, aber durch die
 * quadratische Wirkung eher 200x mehr Zeilen-Scans) stünde die Anwendung
 * praktisch still, ohne Fortschrittsanzeige. Die Kosten sind unabhängig
 * vom Dateiinhalt/MIME-Typ; auch das Transaktions-Batching (ein fsync
 * statt einem je Insert) bringt in diesem Fall keine messbare Verbesserung,
 * da die dominante Last die Volltabellen-Scans sind, nicht die fsyncs. */
static gint zond_dbase_ensure_indexes(sqlite3 *db, GError **error) {
	gchar *errmsg = NULL;
	gint rc = 0;

	rc = sqlite3_exec(db,
			"CREATE INDEX IF NOT EXISTS idx_knoten_parent_older "
					"ON knoten(parent_ID, older_sibling_ID); "
					"CREATE INDEX IF NOT EXISTS idx_knoten_older_sibling_id "
					"ON knoten(older_sibling_ID); "
					"CREATE INDEX IF NOT EXISTS idx_knoten_type_link "
					"ON knoten(type, link); "
					"CREATE INDEX IF NOT EXISTS idx_knoten_file_part "
					"ON knoten(file_part); ",
			NULL, NULL, &errmsg);
	if (rc != SQLITE_OK) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"), rc,
					"%s: %s", __func__, errmsg);
		sqlite3_free(errmsg);

		return -1;
	}

	return 0;
}

static gint zond_dbase_open(ZondDBase *zond_dbase, gboolean create_file,
		gboolean create, gboolean readonly, GError **error) {
	gint rc = 0;

	ZondDBasePrivate *zond_dbase_priv = zond_dbase_get_instance_private(
			zond_dbase);

	rc = sqlite3_open_v2(zond_dbase_priv->path, &(zond_dbase_priv->dbase),
			readonly ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE
					| ((create_file || create) ? SQLITE_OPEN_CREATE : 0), NULL);
	if (rc != SQLITE_OK) //Datei nicht vorhanden und weder create_file noch create
	{
		if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"), rc,
					"%s", sqlite3_errstr(rc));

		return -1;
	} else if (!(create_file || create)) //Alt-Datei war vorhanden - Versions-Check
	{
		gchar *v_string = NULL;

		v_string = zond_dbase_get_version(zond_dbase_priv->dbase, error);
		if (!v_string)
			return -1;

		if (g_strcmp0(v_string, G_STRINGIFY(ZOND_VERSION_MAJOR))) {
			gint rc = 0;

			//lesend wird nie umgestellt
			if (readonly || !version_handler.confirm || !version_handler.convert ||
					!version_handler.confirm(v_string, version_handler.data)) {
				g_set_error(error, SOND_ERROR, 0,
						"Falsche Projektversion (%s)", v_string);
				g_free(v_string);

				return -1;
			}

			sqlite3_close(zond_dbase_priv->dbase);

			rc = version_handler.convert(zond_dbase, v_string, version_handler.data, error);
			g_free(v_string);
			if (rc)
				return -1;

			rc = sqlite3_open_v2(zond_dbase_priv->path,
					&(zond_dbase_priv->dbase), SQLITE_OPEN_READWRITE, NULL);
			if (rc != SQLITE_OK) //Datei nicht vorhanden und weder create_file noch create
			{
				if (error)
					*error = g_error_new(g_quark_from_static_string("SQLITE3"),
							rc, "%s", sqlite3_errstr(rc));

				return -1;
			}
		} else
			g_free(v_string);
	} else if (create) //Datenbank soll neu angelegt werden
	{
		gint rc = 0;

		//Abfrage, ob überschrieben werden soll, überflüssig - schon im filechooser
		rc = zond_dbase_create_db_maj_1(zond_dbase_priv->dbase, error);
		if (rc)
			return -1;
	}

	{
		gchar *errmsg_sqlite = NULL;

		rc = sqlite3_exec(zond_dbase_priv->dbase,
				"PRAGMA foreign_keys = ON; PRAGMA recursive_triggers = 1; ",
				NULL, NULL, &errmsg_sqlite);
		if (rc != SQLITE_OK) {
			if (error)
				*error = g_error_new(g_quark_from_static_string("SQLITE3"),
						rc, "%s", errmsg_sqlite);
			sqlite3_free(errmsg_sqlite);

			return -1;
		}
	}

	//lesend nichts korrigieren und keine Indizes anlegen (beides schreibt in die Datei)
	if (readonly)
		return 0;

	rc = zond_dbase_check_journal_settings(zond_dbase, error);
	if (rc)
		return -1;

	/* create_file && !create: leere Schattendatei, wird erst NACH diesem
	 * Aufruf per zond_dbase_backup() aus store befüllt (work-Datenbank,
	 * s. project_create_dbase_zond()) - "knoten" existiert hier noch
	 * nicht, CREATE INDEX würde fehlschlagen ("no such table"). Für
	 * "work" reicht das nicht (mehr) aus, um die Indizes sicherzustellen
	 * - project_create_dbase_zond() ruft dafür jetzt zusätzlich explizit
	 * zond_dbase_ensure_performance_indexes() auf "work" NACH dem Backup
	 * auf (s. dort), unabhängig vom Zustand von "store".
	 *
	 * Ein Fehlschlagen hier (auf "store") ist NICHT fatal.
	 * "store" ist die eigentliche Projektdatei und kann
	 * auf einem Cloud-Sync-Laufwerk (SeaDrive/Seafile/...) liegen - s.
	 * project_get_local_tmp_path()/project_create_dbase_zond(), die
	 * "work" genau deswegen bewusst auf einen lokalen Pfad legen. Ein
	 * CREATE INDEX ist ein echter Schreibzugriff auf die Store-Datei;
	 * schlägt der (z.B. weil der Cloud-Dienst gerade nicht erreichbar
	 * ist - bekanntes CRT-EINVAL-Muster bei SeaDrive-Zugriffsproblemen)
	 * fehl, würde das komplette Laden
	 * des Projekts daran scheitern, obwohl die Indizes auf "store" rein
	 * kosmetisch sind (nur Performance-Feature für die dortigen, kaum
	 * genutzten Abfragen) - die eigentlich relevante Kopie auf "work"
	 * bekommt ihre Indizes unabhängig davon direkt gesetzt.
	 * "store" bekommt die Indizes spätestens beim nächsten erfolgreichen
	 * project_save() automatisch mit (zond_dbase_backup() kopiert das
	 * komplette Schema samt Indizes von "work" nach "store"). */
	if (!(create_file && !create)) {
		GError *error_indexes = NULL;

		rc = zond_dbase_ensure_indexes(zond_dbase_priv->dbase, &error_indexes);
		if (rc) {
			LOG_WARN("%s: Indizes auf 'store' konnten nicht angelegt/"
					"aktualisiert werden (unkritisch, reine "
					"Performance-Optimierung - wird beim nächsten "
					"Speichern automatisch nachgeholt):\n%s", __func__,
					error_indexes->message);
			g_error_free(error_indexes);
		}
	}

	return 0;
}

/* Öffentlicher Wrapper um das dateilokale zond_dbase_ensure_indexes() -
 * s. Doc-Kommentar dort sowie bei zond_dbase_open() und project.c/
 * project_create_dbase_zond() für den Hintergrund. Von
 * project_create_dbase_zond() genutzt, um
 * die Indizes verlässlich (unabhängig vom Erreichbarkeits-/Schreibzustand
 * von "store") direkt auf "work" zu setzen - dort laufen alle
 * performance-kritischen Abfragen. */
gint zond_dbase_ensure_performance_indexes(ZondDBase *zond_dbase, GError **error) {
	return zond_dbase_ensure_indexes(zond_dbase_get_dbase(zond_dbase), error);
}

/* journal_mode/synchronous prüfen und ggf. korrigieren: Voraussetzung für
 * atomare Mehrdatei-Transaktionen per ATTACH ist journal_mode in
 * {DELETE, TRUNCATE, PERSIST} (nicht WAL/MEMORY/OFF) UND synchronous
 * != OFF (s. sqlite.org/atomiccommit.html, sqlite.org/wal.html). Beides sind
 * Dateieigenschaften, nicht an eine Verbindung gebunden - können also
 * jederzeit von außen (auch bei offener eigener Verbindung) unbemerkt
 * umgestellt worden sein, daher hier bei jedem Öffnen geprüft
 * (zond_dbase_open()) UND zusätzlich vor jeder Dual-Write-Transaktion
 * (dbase_zond_begin(), project.c). */
gint zond_dbase_check_journal_settings(ZondDBase *zond_dbase, GError **error) {
	sqlite3 *db = zond_dbase_get_dbase(zond_dbase);
	sqlite3_stmt *stmt = NULL;
	gint rc = 0;
	gchar *journal_mode = NULL;

	rc = sqlite3_prepare_v2(db, "PRAGMA journal_mode;", -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"), rc,
					"%s: PRAGMA journal_mode: %s", __func__,
					sqlite3_errmsg(db));
		return -1;
	}
	if (sqlite3_step(stmt) == SQLITE_ROW)
		journal_mode = g_strdup((const gchar*) sqlite3_column_text(stmt, 0));
	sqlite3_finalize(stmt);

	if (journal_mode && g_ascii_strcasecmp(journal_mode, "delete")
			&& g_ascii_strcasecmp(journal_mode, "truncate")
			&& g_ascii_strcasecmp(journal_mode, "persist")) {
		//falscher Modus (WAL/MEMORY/OFF) - Rückwechsel versuchen
		g_free(journal_mode);
		journal_mode = NULL;

		stmt = NULL;
		rc = sqlite3_prepare_v2(db, "PRAGMA journal_mode=DELETE;", -1, &stmt,
				NULL);
		if (rc == SQLITE_OK) {
			if (sqlite3_step(stmt) == SQLITE_ROW)
				journal_mode = g_strdup(
						(const gchar*) sqlite3_column_text(stmt, 0));
			sqlite3_finalize(stmt);
		}
	}

	if (!journal_mode || (g_ascii_strcasecmp(journal_mode, "delete")
			&& g_ascii_strcasecmp(journal_mode, "truncate")
			&& g_ascii_strcasecmp(journal_mode, "persist"))) {
		g_free(journal_mode);
		g_set_error(error, SOND_ERROR, 0,
				"Datenbank wird von einem anderen Programm verwendet "
				"(journal_mode)");
		return -1;
	}
	g_free(journal_mode);

	{
		gint sync_val = -1;

		stmt = NULL;
		rc = sqlite3_prepare_v2(db, "PRAGMA synchronous;", -1, &stmt, NULL);
		if (rc != SQLITE_OK) {
			if (error)
				*error = g_error_new(g_quark_from_static_string("SQLITE3"),
						rc, "%s: PRAGMA synchronous: %s", __func__,
						sqlite3_errmsg(db));
			return -1;
		}
		if (sqlite3_step(stmt) == SQLITE_ROW)
			sync_val = sqlite3_column_int(stmt, 0);
		sqlite3_finalize(stmt);

		if (sync_val == 0) {
			//synchronous=OFF - Rückwechsel versuchen
			sqlite3_exec(db, "PRAGMA synchronous=FULL;", NULL, NULL, NULL);

			stmt = NULL;
			sync_val = -1;
			if (sqlite3_prepare_v2(db, "PRAGMA synchronous;", -1, &stmt,
					NULL) == SQLITE_OK) {
				if (sqlite3_step(stmt) == SQLITE_ROW)
					sync_val = sqlite3_column_int(stmt, 0);
				sqlite3_finalize(stmt);
			}

			if (sync_val == 0) {
				g_set_error(error, SOND_ERROR, 0,
						"Datenbank wird von einem anderen Programm verwendet "
						"(synchronous=OFF)");
				return -1;
			}
		}
	}

	return 0;
}

ZondDBase*
zond_dbase_new(const gchar *path, gboolean create_file, gboolean create,
		GError **error) {
	gint rc = 0;
	ZondDBase *zond_dbase = NULL;

	g_return_val_if_fail(path, NULL);

	zond_dbase = g_object_new( ZOND_TYPE_DBASE, "path", path, NULL);

	rc = zond_dbase_open(zond_dbase, create_file, create, FALSE, error);
	if (rc == -1) {
		g_object_unref(zond_dbase);

		return NULL;
	}

	return zond_dbase;
}

ZondDBase*
zond_dbase_new_readonly(const gchar *path, GError **error) {
	ZondDBase *zond_dbase = NULL;

	g_return_val_if_fail(path, NULL);

	zond_dbase = g_object_new( ZOND_TYPE_DBASE, "path", path, NULL);

	if (zond_dbase_open(zond_dbase, FALSE, FALSE, TRUE, error) == -1) {
		g_object_unref(zond_dbase);

		return NULL;
	}

	return zond_dbase;
}

void zond_dbase_close(ZondDBase *zond_dbase) {
	g_object_unref(zond_dbase);

	return;
}

sqlite3*
zond_dbase_get_dbase(ZondDBase *zond_dbase) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

	return priv->dbase;
}

const gchar*
zond_dbase_get_path(ZondDBase *zond_dbase) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

	return priv->path;
}

void zond_dbase_set_restart_func(ZondDBase *zond_dbase,
		ZondDBaseRestartFunc func, gpointer data) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

	priv->restart_func = func;
	priv->restart_data = data;

	return;
}

void zond_dbase_set_ready_func(ZondDBase *zond_dbase, ZondDBaseReadyFunc func,
		gpointer data) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

	priv->ready_func = func;
	priv->ready_data = data;

	return;
}

gboolean zond_dbase_ensure_ready(ZondDBase *zond_dbase, GError **error) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

	if (!priv->ready_func)
		return TRUE;

	return priv->ready_func(zond_dbase, priv->ready_data, error);
}

gint zond_dbase_backup(ZondDBase *src, ZondDBase *dst, GError **error) {
	gint rc = 0;
	sqlite3 *db_src = NULL;
	sqlite3 *db_dst = NULL;
	sqlite3_backup *backup = NULL;

	if (!zond_dbase_ensure_ready(src, error) || !zond_dbase_ensure_ready(dst, error))
		return -1;

	db_src = zond_dbase_get_dbase(src);
	db_dst = zond_dbase_get_dbase(dst);

	//Datenbank öffnen
	backup = sqlite3_backup_init(db_dst, "main", db_src, "main");
	if (!backup) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"),
					sqlite3_errcode(db_dst), "%s", sqlite3_errmsg(db_dst));

		return -1;
	}
	rc = sqlite3_backup_step(backup, -1);
	sqlite3_backup_finish(backup);
	if (rc != SQLITE_DONE) {
		if (rc == SQLITE_NOTADB) {
			if (error)
				*error = g_error_new(g_quark_from_static_string("SQLITE3"),
						rc, "Datei ist keine SQLITE-Datenbank");
		} else if (error)
			*error = g_error_new(g_quark_from_static_string("SQLITE3"), rc,
					"%s", sqlite3_errmsg(db_dst));

		return -1;
	}

	return 0;
}

static gint zond_dbase_prepare_stmts(ZondDBase *zond_dbase, gint num,
		const gchar **sql, sqlite3_stmt **stmt, GError **error) {
	for (gint i = 0; i < num; i++) {
		gint rc = 0;

		ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

		rc = sqlite3_prepare_v2(priv->dbase, sql[i], -1, &stmt[i], NULL);
		if (rc != SQLITE_OK) {
			//aufräumen
			for (gint u = 0; u < i; u++)
				sqlite3_finalize(stmt[u]);

			ERROR_Z_DBASE
		}
	}

	return 0;
}

void sond_stmt_reset_guard_clear(SondStmtResetGuard *guard) {
	for (gint i = 0; i < guard->num_stmts; i++)
		sqlite3_reset(guard->stmt[i]);

	return;
}

gint zond_dbase_prepare(ZondDBase *zond_dbase, const gchar *func,
		const gchar **sql, gint num_stmts, sqlite3_stmt ***stmt, GError **error) {
	if (!(*stmt = g_object_get_data(G_OBJECT(zond_dbase), func))) {
		gint rc = 0;

		ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);

		*stmt = g_malloc0(sizeof(sqlite3_stmt*) * num_stmts);

		rc = zond_dbase_prepare_stmts(zond_dbase, num_stmts, sql, *stmt, error);
		if (rc) {
			g_free(*stmt);

			return -1;
		}

		g_object_set_data_full(G_OBJECT(zond_dbase), func, *stmt, g_free);
		g_ptr_array_add(priv->stmt_keys, g_strdup(func)); //für restart_con()
	}
	/* Reset erfolgt nicht mehr hier: jede aufrufende Funktion muß per
	 g_auto(SondStmtResetGuard) selbst dafür sorgen, daß ihre Statements
	 beim Verlassen des Scopes resettet werden. */

	return 0;
}

gint zond_dbase_begin(ZondDBase *zond_dbase, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "BEGIN; " };

	if (!zond_dbase_ensure_ready(zond_dbase, error))
		return -1;

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

gint zond_dbase_commit(ZondDBase *zond_dbase, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "COMMIT; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

static gint do_zond_dbase_rollback(ZondDBase *zond_dbase, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "ROLLBACK; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

/* Verbindung neu aufbauen: Statement-Cache verwerfen, alte Verbindung schließen
 * (SQLite rollt dabei eine offene Transaktion zurück, ein liegengebliebenes
 * Journal wird beim ersten Zugriff der neuen Verbindung zurückgespielt),
 * Datei neu öffnen, Pragmas setzen. Danach stellt restart_func Zustand wieder
 * her, der an der Verbindung hängt (ATTACH, Hooks).
 * Statements, die ein Aufrufer über diesen Aufruf hinweg hält, werden
 * ungültig - die Funktionen dieses Moduls halten keine über Aufrufe hinweg. */
static gint restart_con(ZondDBase* zond_dbase, GError** error) {
	ZondDBasePrivate *priv = zond_dbase_get_instance_private(zond_dbase);
	sqlite3 *db_new = NULL;
	gchar *errmsg = NULL;
	gint rc = 0;

	if (!zond_dbase_ensure_ready(zond_dbase, error))
		return -1;

	for (guint i = 0; i < priv->stmt_keys->len; i++)
		g_object_set_data(G_OBJECT(zond_dbase),
				g_ptr_array_index(priv->stmt_keys, i), NULL); //gibt das Array frei
	g_ptr_array_set_size(priv->stmt_keys, 0);

	if (priv->dbase) {
		zond_dbase_finalize_stmts(priv->dbase);
		sqlite3_close_v2(priv->dbase);
		priv->dbase = NULL;
	}

	rc = sqlite3_open_v2(priv->path, &db_new, SQLITE_OPEN_READWRITE, NULL);
	if (rc != SQLITE_OK) {
		g_set_error(error, SOND_ERROR, 0, "%s: sqlite3_open_v2 ('%s'): %s",
				__func__, priv->path, db_new ? sqlite3_errmsg(db_new) :
				sqlite3_errstr(rc));
		sqlite3_close(db_new);

		return -1;
	}
	priv->dbase = db_new;

	rc = sqlite3_exec(priv->dbase,
			"PRAGMA foreign_keys = ON; PRAGMA recursive_triggers = 1; ",
			NULL, NULL, &errmsg);
	if (rc != SQLITE_OK) {
		g_set_error(error, SOND_ERROR, 0, "%s: PRAGMA: %s", __func__, errmsg);
		sqlite3_free(errmsg);

		return -1;
	}

	rc = zond_dbase_check_journal_settings(zond_dbase, error);
	if (rc)
		return -1;

	if (priv->restart_func) {
		rc = priv->restart_func(zond_dbase, priv->restart_data, error);
		if (rc)
			return -1;
	}

	return 0;
}

/* Scheitert das ROLLBACK, gibt es zwei Fälle: Es ist gar keine Transaktion
 * mehr offen (SQLite hat sie bei dem Fehler selbst zurückgerollt, oder es
 * gab nie eine) - dann ist das Ziel erreicht. Sonst wird die Verbindung
 * neu aufgebaut; scheitert auch das, ist der Zustand der Datenbank nicht
 * mehr beherrschbar (fataler Fehler). *error bleibt unberührt: er enthält
 * i.d.R. die Ursache, derentwegen zurückgerollt wird. */
void zond_dbase_rollback(ZondDBase* zond_dbase, GError** error) {
	gint rc = 0;
	GError* error_rollback = NULL;
	GError* error_restart = NULL;

	rc = do_zond_dbase_rollback(zond_dbase, &error_rollback);
	if (!rc)
		return;

	if (sqlite3_get_autocommit(zond_dbase_get_dbase(zond_dbase))) {
		g_clear_error(&error_rollback);

		return;
	}

	rc = restart_con(zond_dbase, &error_restart);
	if (rc)
		g_error("Fehler - Rollback gescheitert: %s - Neustart DB-Con gescheitert: %s",
				error_rollback->message,
				error_restart ? error_restart->message : "?");

	g_clear_error(&error_rollback);

	return;
}

static gint zond_dbase_rollback_to_statement(ZondDBase *zond_dbase,
		GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	//ROLLBACK TO beendet den Savepoint nicht - ohne RELEASE bliebe er offen
	//(außerhalb einer äußeren Transaktion damit die ganze Transaktion)
	const gchar *sql[] = { "ROLLBACK TO statement; ", "RELEASE statement; " };

	//Prüfen, ob schon Rollback vAw
	if (sqlite3_get_autocommit(zond_dbase_get_dbase(zond_dbase)))
		return 0;

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[1]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

/* Escaped für LIKE: \\, %, _ werden mit \\ maskiert, damit sie in einem
 * LIKE-Pattern (ESCAPE '\\') als Literal behandelt werden - notwendig, weil
 * echte Datei-/Verzeichnisnamen (v.a. unter Windows) durchaus "%" oder "_"
 * enthalten können, die sonst als SQL-Wildcards mißverstanden würden. */
static gchar* like_escape(const gchar *s) {
	GString *out = g_string_new(NULL);

	for (const gchar *p = s; *p; p++) {
		if (*p == '\\' || *p == '%' || *p == '_')
			g_string_append_c(out, '\\');
		g_string_append_c(out, *p);
	}

	return g_string_free(out, FALSE);
}

/* Existenzprüfung: gibt es im Bestandsverzeichnis (BAUM_INHALT) eine
 * Anbindung (type=2), deren file_part mit path_prefix beginnt? Für den
 * DIR-Fall in zond_treeviewfm_before_delete - path_prefix ist dort bereits
 * path + Trenner ("/" bzw. "//"), damit z.B. "sub1/sub2" nicht fälschlich
 * "sub1/sub2xyz" erfaßt. */
gint zond_dbase_test_path(ZondDBase *zond_dbase, const gchar *path_prefix,
		GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;
	g_autofree gchar *escaped = NULL;
	g_autofree gchar *pattern = NULL;

	const gchar *sql[] = { "SELECT k1.ID FROM knoten k1 INNER JOIN "
			"knoten k2 ON k1.link=k2.ID "
			"WHERE k1.type=2 AND k2.file_part LIKE ?1 ESCAPE '\\' COLLATE BINARY; "
	};

	if (!zond_dbase_ensure_ready(zond_dbase, error))
		return -1;

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	escaped = like_escape(path_prefix);
	pattern = g_strconcat(escaped, "%", NULL);

	rc = sqlite3_bind_text(stmt[0], 1, pattern, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if ((rc != SQLITE_ROW) && (rc != SQLITE_DONE))
		ERROR_Z_DBASE

	if (rc == SQLITE_ROW)
		return 1;

	return 0;
}

gint zond_dbase_test_path_section(ZondDBase *zond_dbase, const gchar *filepart,
		gchar const* section, gboolean smaller, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;
	Anbindung anbindung = { 0 };

	const gchar *sql[] = { "SELECT k2.section FROM knoten k1 INNER JOIN "
			"knoten k2 ON k1.link=k2.ID "
			"WHERE k1.type=2 AND k2.file_part = ?1 COLLATE BINARY; "
	};

	if (!zond_dbase_ensure_ready(zond_dbase, error))
		return -1;

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_text(stmt[0], 1, filepart, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	anbindung_parse_file_section(section, &anbindung);

	do {
		rc = sqlite3_step(stmt[0]);
		if ((rc != SQLITE_ROW) && (rc != SQLITE_DONE))
			ERROR_Z_DBASE

		if (rc == SQLITE_ROW) {
			guchar const* section_db = NULL;
			Anbindung anbindung_int = { 0 };

			section_db = sqlite3_column_text(stmt[0], 0);

			/* section_db==NULL heisst: die gefundene Anbindung zeigt auf die
			 * GANZE Datei (kein spezieller Abschnitt) - das umfasst dann jede
			 * section (auch eine schmalere, um die es hier gerade geht), und
			 * zwar unabhaengig von smaller. War hier vorher fehlerhaft an
			 * smaller gekoppelt (pruefte bei smaller==FALSE stattdessen den
			 * eigenen section-Parameter statt section_db) - dadurch wurde eine
			 * auf die ganze Datei bezogene Anbindung beim Loeschen eines
			 * einzelnen Abschnitts uebersehen. */
			if (!section_db)
				return 1;
			anbindung_parse_file_section((gchar const*) section_db, &anbindung_int);

			if ((smaller ? anbindung_1_eltern_von_2(anbindung_int, anbindung) :
					anbindung_1_eltern_von_2(anbindung, anbindung_int)) ||
					anbindung_1_gleich_2(anbindung_int, anbindung))
				return 1;

		}
	} while (rc == SQLITE_ROW);

	return 0;
}

gint zond_dbase_insert_node(ZondDBase *zond_dbase, gint anchor_ID,
		gboolean child, gint type, gint link, const gchar *file_part,
		gchar const *section, const gchar *icon_name, const gchar *node_text,
		const gchar *text, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	/* anchor_ID muss ein echter, existierender Knoten sein (>0). anchor_ID==0
	 * darf hier nie ankommen: für child==TRUE würde parent_ID=0 geschrieben,
	 * für child==FALSE older_sibling_ID=0 - beides zusammen mit dem
	 * jeweils anderen Feld exakt die "Adresse" (parent_ID=0, older_sibling_ID=0),
	 * die sich sowohl die beiden Baum-Wurzeln (ID 1, 2) als auch sämtliche
	 * über zond_dbase_create_file_root() angelegten Datei-Registrierungsknoten
	 * (type=FILE_PART) teilen. Das nachfolgende UPDATE zur Pflege der
	 * Geschwisterkette matcht dann ALLE diese Knoten gleichzeitig statt nur
	 * des einen gemeinten und verbiegt u.a. die Baum-Wurzeln selbst - das
	 * führt beim nächsten Laden zu einer korrupten Baumstruktur (siehe
	 * Absturz beim Öffnen wegen falsch ermittelter Baum-Wurzel). Aufrufer
	 * müssen anchor_ID daher selbst validieren (s. zond_treeview_get_anchor/
	 * zond_treeview_check_anchor_id); dies hier ist die letzte Sicherung
	 * direkt vor dem Schreiben in die Datenbank. */
	if (anchor_ID <= 0) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\nUngültige anchor_ID (%d) - Knoten würde ohne "
					"gültigen Baum-Bezug angelegt", __func__, anchor_ID);

		return -1;
	}

	const gchar *sql[] =
			{ "SAVEPOINT statement; ",

					"INSERT INTO knoten "
							"(parent_id, older_sibling_id, type, link, file_part, section, icon_name, node_text, text ) "
							"VALUES ("
							"CASE ?1 " //child
							"WHEN 0 THEN (SELECT parent_ID FROM knoten WHERE ID=?2) "
							"WHEN 1 THEN ?2 "//anchor_id
							"END, "
							"CASE ?1 "//child
							"WHEN 0 THEN ?2 "
							"WHEN 1 THEN 0 "
							"END, "
							"?3, "//type
							"?4, "//link
							"?5, "//file_part
							"?6, "//section
							"?7, "//icon_name
							"?8, "//node_text
							"?9 "//text

							"); ",

					"UPDATE knoten SET older_sibling_ID=last_insert_rowid() "
							"WHERE "
							"parent_ID=(SELECT parent_ID FROM knoten WHERE ID=last_insert_rowid()) "
							"AND "
							"older_sibling_ID=(SELECT older_sibling_ID FROM knoten WHERE ID=last_insert_rowid()) "
							"AND "
							"ID!=last_insert_rowid() "
							"AND "
							"ID!=0; ",

					"VALUES (last_insert_rowid()); ",

					"RELEASE statement; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	//Damit alles auf NULL gestellt wird
	sqlite3_clear_bindings(stmt[1]);

	rc = sqlite3_bind_int(stmt[1], 1, child);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[1], 2, anchor_ID);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[1], 3, type);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	if (link) {
		rc = sqlite3_bind_int(stmt[1], 4, link);
		if (rc != SQLITE_OK)
			ERROR_Z_DBASE
	}

	rc = sqlite3_bind_text(stmt[1], 5, file_part, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 6, section, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 7, icon_name, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 8, node_text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 9, text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[1]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[2]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[3]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\nKnoten konnte nicht eingefügt werden", __func__);

		ROLLBACK_TO_STATEMENT;
	}
	else if (rc != SQLITE_ROW)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[4]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	return sqlite3_column_int(stmt[3], 0);
}

gint zond_dbase_create_file_root(ZondDBase *zond_dbase, const gchar *file_part,
		gchar const *icon_name, gchar const *node_text, gchar const *text,
		gint *file_part_root, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"SAVEPOINT statement; ",

					"INSERT INTO knoten "
							"(parent_id, older_sibling_id, type, file_part, icon_name, node_text, text) "
							"VALUES (0, 0, 5, ?1, ?2, ?3, ?4); ",

					"VALUES (last_insert_rowid()); ",

					"RELEASE statement; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_text(stmt[1], 1, file_part, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 2, icon_name, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 3, node_text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[1], 4, text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[1]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[2]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\nKnoten konnte nicht eingefügt werden", __func__);

		ROLLBACK_TO_STATEMENT;
	} else if (rc != SQLITE_ROW)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[3]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	if (file_part_root)
		*file_part_root = sqlite3_column_int(stmt[2], 0);

	return 0;
}

gint zond_dbase_update_icon_name(ZondDBase *zond_dbase, gint node_id,
		const gchar *icon_name, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "UPDATE knoten "
			"SET icon_name=?2 WHERE ID=?1; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[0], 2, icon_name, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

gint zond_dbase_update_node_text(ZondDBase *zond_dbase, gint node_id,
		const gchar *node_text, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "UPDATE knoten "
			"SET node_text=?2 WHERE ID=?1; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[0], 2, node_text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

gint zond_dbase_update_text(ZondDBase *zond_dbase, gint node_id,
		const gchar *text, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "UPDATE knoten "
			"SET text=?2 WHERE ID=?1; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_text(stmt[0], 2, text, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	return 0;
}

gint zond_dbase_verschieben_knoten(ZondDBase *zond_dbase, gint node_id,
		gint anchor_id, gboolean child, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SAVEPOINT statement; ",

	"UPDATE knoten SET older_sibling_id="
			"(SELECT older_sibling_ID FROM knoten WHERE ID=?1)" //node_id
			"WHERE older_sibling_ID=?1; ",

	//zunächst Knoten, vor den eingefügt wird, ändern; bei child ist das das
	//bisherige erste Kind des Ankers (older_sibling_ID=0)
			"UPDATE knoten SET "
					"older_sibling_ID=?1 WHERE "
					"parent_ID= "
					"CASE ?3 "
					"WHEN 0 THEN (SELECT parent_ID FROM knoten WHERE ID=?2) "//anchor
					"WHEN 1 THEN ?2 "
					"END "
					"AND "
					"older_sibling_ID= "
					"CASE ?3 "
					"WHEN 0 THEN ?2 "
					"WHEN 1 THEN 0 "
					"END; ",

			//zu verschiebenden Knoten einfügen
			"UPDATE knoten SET "
					"parent_ID= "
					"CASE ?3 "//child
					"WHEN 0 THEN (SELECT parent_ID FROM knoten WHERE ID=?2) "//anchor_id
					"WHEN 1 THEN ?2 "
					"END, "
					"older_sibling_ID="
					"CASE ?3 "
					"WHEN 0 THEN ?2 "
					"WHEN 1 THEN 0 "
					"END "
					"WHERE ID=?1; ",

			"RELEASE statement; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		ERROR_Z_DBASE

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[1], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[2], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[2], 2, anchor_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[2], 3, child);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[3], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[3], 2, anchor_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[3], 3, child);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[1]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[2]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[3]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[4]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	return 0;
}

gint zond_dbase_remove_node(ZondDBase *zond_dbase, gint node_id, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SAVEPOINT statement; ",

	"UPDATE knoten SET older_sibling_ID=(SELECT older_sibling_ID FROM knoten "
			"WHERE ID=?1) WHERE "
			"older_sibling_ID=?1; ",

	"DELETE FROM knoten WHERE ID=?1; ",

	"RELEASE statement;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[1], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[2], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_DONE)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[1]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[2]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	rc = sqlite3_step(stmt[3]);
	if (rc != SQLITE_DONE)
		ROLLBACK_TO_STATEMENT

	return 0;
}

gint zond_dbase_get_node(ZondDBase *zond_dbase, gint node_id, gint *type,
		gint *link, gchar **file_part, gchar **section, gchar **icon_name,
		gchar **node_text, gchar **text, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = {
			"SELECT type, link, file_part, section, icon_name, node_text, text "
					"FROM knoten WHERE ID=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\n%s", __func__, "node_id nicht gefunden");

		return -1;
	} else if (rc != SQLITE_ROW)
		ERROR_Z_DBASE
			//richtiger Fähler

	if (type)
		*type = sqlite3_column_int(stmt[0], 0);
	if (link)
		*link = sqlite3_column_int(stmt[0], 1);
	if (file_part)
		*file_part = g_strdup((const gchar* ) sqlite3_column_text(stmt[0], 2));
	if (section)
		*section = g_strdup((const gchar* ) sqlite3_column_text(stmt[0], 3));
	if (icon_name)
		*icon_name = g_strdup((const gchar* ) sqlite3_column_text(stmt[0], 4));
	if (node_text)
		*node_text = g_strdup((const gchar* ) sqlite3_column_text(stmt[0], 5));
	if (text)
		*text = g_strdup((const gchar* ) sqlite3_column_text(stmt[0], 6));

	return 0;
}

gint zond_dbase_get_type_and_link(ZondDBase *zond_dbase, gint node_id,
		gint *type, gint *link, GError **error) {
	gint rc = 0;

	rc = zond_dbase_get_node(zond_dbase, node_id, type, link, NULL, NULL,
	NULL, NULL, NULL, error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);
		return -1;
	}

	return 0;
}

gint zond_dbase_get_text(ZondDBase *zond_dbase, gint node_id, gchar **text,
		GError **error) {
	gint rc = 0;

	rc = zond_dbase_get_node(zond_dbase, node_id, NULL, NULL, NULL, NULL, NULL,
			NULL, text, error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);
		return -1;
	}

	return 0;
}

gint zond_dbase_get_tree_root(ZondDBase *zond_dbase, gint node_id, gint *root,
		GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"WITH RECURSIVE cte_knoten (ID, parent_ID, older_sibling_ID) AS ( "
							"VALUES (?1,(SELECT parent_ID FROM knoten WHERE ID=?1),(SELECT older_sibling_ID FROM knoten WHERE ID=?1)) "
							"UNION ALL "
							"SELECT knoten.ID, knoten.parent_id, knoten.older_sibling_ID FROM knoten JOIN cte_knoten "
							"WHERE knoten.ID = cte_knoten.parent_ID "
							") SELECT ID AS ID_CTE FROM cte_knoten "
							"WHERE cte_knoten.parent_ID=0 AND cte_knoten.older_sibling_ID=0; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\n%s", __func__, "node_id nicht gefunden");

		return -1;
	} else if (rc != SQLITE_ROW)
		ERROR_Z_DBASE
			//richtiger Fähler

	if (root)
		*root = sqlite3_column_int(stmt[0], 0);

	return 0;
}

gint zond_dbase_get_parent(ZondDBase *zond_dbase, gint node_id, gint *parent_id,
		GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT (parent_ID) "
			"FROM knoten WHERE ID=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\n%s", __func__, "node_id nicht gefunden");

		return -1;
	} else if (rc != SQLITE_ROW) { //richtiger Fähler
		ERROR_Z_DBASE
	}

	if (parent_id)
		*parent_id = sqlite3_column_int(stmt[0], 0);

	return 0;
}

gint zond_dbase_get_first_child(ZondDBase *zond_dbase, gint node_id,
		gint *first_child, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = {
	//...
			"SELECT ID FROM knoten WHERE parent_ID=?1 AND older_sibling_ID=0;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE)
		ERROR_Z_DBASE

	//Bei rc == SQLITE_DONE (kein Kind gefunden) liefert sqlite3_column_int
	//auf einem fertig durchlaufenen Statement 0 zurück - das nutzen wir hier
	//bewusst aus, statt *first_child explizit auf 0 zu setzen. Aufrufer
	//verlassen sich also implizit darauf, dass first_child == 0 "kein Kind
	//vorhanden" bedeutet.
	if (first_child)
		*first_child = sqlite3_column_int(stmt[0], 0);

	return 0;
}

gint zond_dbase_get_older_sibling(ZondDBase *zond_dbase, gint node_id,
		gint *older_sibling_id, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT (older_sibling_ID) "
			"FROM knoten WHERE ID=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc == SQLITE_DONE) {
		if (error)
			*error = g_error_new(g_quark_from_static_string("ZOND_DBASE"), 0,
					"%s\n%s", __func__, "node_id nicht gefunden");

		return -1;
	} else if (rc != SQLITE_ROW) { //richtiger Fähler
		ERROR_Z_DBASE
	}

	if (older_sibling_id)
		*older_sibling_id = sqlite3_column_int(stmt[0], 0);

	return 0;
}

gint zond_dbase_get_younger_sibling(ZondDBase *zond_dbase, gint node_id,
		gint *younger_sibling_id, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT ID FROM knoten WHERE older_sibling_ID=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE)
		ERROR_Z_DBASE

	if (younger_sibling_id) {
		if (rc == SQLITE_ROW)
			*younger_sibling_id = sqlite3_column_int(stmt[0], 0);
		else
			*younger_sibling_id = 0;
	}

	return 0;
}

/** ergibt Anknüpfung im Baum, wenn angeknüpft **/
gint zond_dbase_get_baum_inhalt_file_from_file_part(ZondDBase *zond_dbase,
		gint file_part, gint *baum_inhalt_file, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT ID FROM knoten WHERE type=2 AND link=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, file_part);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE) //richtiger Fähler
		ERROR_Z_DBASE

	if (rc == SQLITE_ROW && baum_inhalt_file)
		*baum_inhalt_file = sqlite3_column_int(stmt[0], 0);

	return 0;
}

gint zond_dbase_get_baum_auswertung_copy(ZondDBase *zond_dbase, gint node_id,
		gint *baum_auswertung_copy, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT ID FROM knoten WHERE type=3 AND link=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE) //richtiger Fähler
		ERROR_Z_DBASE

	if (rc == SQLITE_ROW && baum_auswertung_copy)
		*baum_auswertung_copy = sqlite3_column_int(stmt[0], 0);

	return 0;
}

/* Wie zond_dbase_get_baum_auswertung_copy(), aber liefert ALLE Copies zu
 * einer Anbindung statt nur der ersten Zeile - node_id kann von mehreren
 * BAUM_AUSWERTUNG_COPY-Knoten referenziert werden. *arr_copy_ids ist ein
 * GArray aus gint - Aufrufer muss es per g_array_unref() freigeben. */
gint zond_dbase_get_baum_auswertung_copies(ZondDBase *zond_dbase, gint node_id,
		GArray **arr_copy_ids, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT ID FROM knoten WHERE type=3 AND link=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	*arr_copy_ids = g_array_new(FALSE, FALSE, sizeof(gint));

	do {
		gint copy_id = 0;

		rc = sqlite3_step(stmt[0]);
		if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
			g_array_unref(*arr_copy_ids);
			ERROR_Z_DBASE
		} else if (rc == SQLITE_DONE)
			break;

		copy_id = sqlite3_column_int(stmt[0], 0);
		g_array_append_val(*arr_copy_ids, copy_id);
	} while (rc == SQLITE_ROW);

	return 0;
}

//Alle Knoten vom Typ type, deren link auf node_id zeigt (nutzt idx_knoten_type_link)
gint zond_dbase_get_referrers(ZondDBase *zond_dbase, gint node_id, gint type,
		GArray **arr_ids, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] = { "SELECT ID FROM knoten WHERE type=?1 AND link=?2 "
			"ORDER BY ID;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, type);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_bind_int(stmt[0], 2, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	*arr_ids = g_array_new(FALSE, FALSE, sizeof(gint));

	do {
		gint id = 0;

		rc = sqlite3_step(stmt[0]);
		if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
			g_array_unref(*arr_ids);
			*arr_ids = NULL;
			ERROR_Z_DBASE
		} else if (rc == SQLITE_DONE)
			break;

		id = sqlite3_column_int(stmt[0], 0);
		g_array_append_val(*arr_ids, id);
	} while (rc == SQLITE_ROW);

	return 0;
}

/*	Diese Funktion prüft, ob der Knoten ID oder einer seiner Kinder
 * 	im BAUM_INHALT als BAUM_INHALT_FILE angeknüpft ist.
 * 	Falls ja, wird die ID des BAUM_INHALT_FILE-Knotens und des FILE_PART-Knoten,
 * 	auf den dieser zeigt zurüpckgegeben.
 */
gint zond_dbase_get_first_baum_inhalt_file_child(ZondDBase *zond_dbase, gint ID,
		gint *baum_inhalt_file, gint *file_part, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"WITH RECURSIVE cte_knoten (ID) AS ( "
							"VALUES (?1) "
							"UNION ALL "
							"SELECT knoten.ID "
							"FROM knoten JOIN cte_knoten WHERE knoten.parent_ID=cte_knoten.ID "
							") SELECT knoten.ID, knoten.link "
							"FROM knoten JOIN cte_knoten WHERE knoten.type=2 AND knoten.link=cte_knoten.ID; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, ID);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	do {
		gint res = 0;

		res = sqlite3_step(stmt[0]);
		if (res != SQLITE_ROW && res != SQLITE_DONE)
			ERROR_Z_DBASE
				//richtiger Fähler

		if (res == SQLITE_DONE)
			break;

		if (baum_inhalt_file)
			*baum_inhalt_file = sqlite3_column_int(stmt[0], 0);
		if (file_part)
			*file_part = sqlite3_column_int(stmt[0], 1);

		break;
	} while (1);

	return 0;
}

gint zond_dbase_get_section(ZondDBase *zond_dbase, gchar const* filepart,
		gchar const* section, gint* ID, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	/* Bei mehreren Zeilen zum selben Pfad die mit Anbindung zuerst */
	const gchar *sql[] = { "SELECT ID FROM knoten WHERE file_part=?1 AND "
			"(section=?2 OR (section IS NULL AND ?2 IS NULL)) "
			"ORDER BY EXISTS (SELECT 1 FROM knoten a WHERE a.type=2 AND "
			"a.link=knoten.ID) DESC, ID LIMIT 1;"
	};

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_text(stmt[0], 1, filepart, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	if (section)
		rc = sqlite3_bind_text(stmt[0], 2, section, -1, NULL);
	else
		rc = sqlite3_bind_null(stmt[0], 2);

	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE)
		ERROR_Z_DBASE

	if (rc == SQLITE_ROW && ID)
		*ID = sqlite3_column_int(stmt[0], 0);

	/* Reset erfolgt jetzt einheitlich durch reset_guard beim Verlassen des
	 * Scopes - s. Kommentar bei SondStmtResetGuard (zond_dbase.h). */

	return 0;
}

/** Top-Funktion!!!
 Prüft, ob node_id (muß FILE_PART sein) oder dessen Eltern angebunden sind
 Gibt Anbindung (baum_inhalt_file) und angebundenen file_part (id_file_part) zurück
 **/
gint zond_dbase_find_baum_inhalt_file(ZondDBase *zond_dbase, gint node_id,
		gint *baum_inhalt_file, gint *id_file_part, gchar **file_part,
		GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"WITH RECURSIVE cte_knoten (ID) AS ( "
							"VALUES (?1) "
							"UNION ALL "
							"SELECT knoten.parent_ID FROM knoten JOIN cte_knoten "
							"WHERE knoten.ID=cte_knoten.ID AND knoten.parent_ID!=0 "
							") SELECT knoten.ID, cte_knoten.ID, knoten2.file_part "
							"FROM knoten JOIN cte_knoten JOIN knoten AS knoten2 WHERE knoten.type=2 AND knoten.link=cte_knoten.ID "
							"AND knoten2.ID=cte_knoten.ID; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE)
		ERROR_Z_DBASE
			//richtiger Fähler

	if (rc == SQLITE_ROW) {
		if (baum_inhalt_file)
			*baum_inhalt_file = sqlite3_column_int(stmt[0], 0);
		if (id_file_part)
			*id_file_part = sqlite3_column_int(stmt[0], 1);
		if (file_part)
			*file_part = g_strdup(
					(gchar const* ) sqlite3_column_text(stmt[0], 2));
	}

	return 0;
}

gint zond_dbase_is_file_part_copied(ZondDBase *zond_dbase, gint search_root,
		gboolean *copied, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"WITH RECURSIVE cte_knoten (ID) AS ( "
							"VALUES (?1) "
							"UNION ALL "
							"SELECT knoten.ID "
							"FROM knoten JOIN cte_knoten WHERE knoten.parent_ID=cte_knoten.ID "
							") SELECT knoten.ID "
							"FROM knoten JOIN cte_knoten WHERE knoten.type=3 AND knoten.link=cte_knoten.ID; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, search_root);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE) //richtiger Fähler
		ERROR_Z_DBASE

	if (rc == SQLITE_ROW) {
		if (copied)
			*copied = TRUE;
	} else if (copied)
		*copied = FALSE;

	return 0;
}

/* Zeigt von außerhalb des Teilbaums ab node_id (parent_ID-Nachkommen, node_id
 * eingeschlossen) ein Link (type=4) auf einen Knoten im Teilbaum? Beim Löschen
 * von node_id kaskadiert ON DELETE CASCADE dann über link auf den Link und von
 * dort über older_sibling_ID auf dessen jüngere Geschwister. Links innerhalb des
 * Teilbaums zählen nicht: sie fallen samt ihren Geschwistern mit dem Teilbaum. */
gint zond_dbase_has_external_links(ZondDBase *zond_dbase, gint node_id,
		gboolean *found, GError **error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;

	const gchar *sql[] =
			{
					"WITH RECURSIVE cte_knoten (ID) AS ( "
							"VALUES (?1) "
							"UNION ALL "
							"SELECT knoten.ID "
							"FROM knoten JOIN cte_knoten WHERE knoten.parent_ID=cte_knoten.ID "
							") SELECT knoten.ID "
							"FROM knoten JOIN cte_knoten ON knoten.link=cte_knoten.ID "
							"WHERE knoten.type=4 "
							"AND knoten.ID NOT IN (SELECT ID FROM cte_knoten) LIMIT 1; " };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc) {
		g_prefix_error(error, "%s\n", __func__);

		return -1;
	}

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_int(stmt[0], 1, node_id);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	rc = sqlite3_step(stmt[0]);
	if (rc != SQLITE_ROW && rc != SQLITE_DONE)
		ERROR_Z_DBASE

	if (found)
		*found = (rc == SQLITE_ROW);

	return 0;
}

gint zond_dbase_get_arr_sections(ZondDBase* zond_dbase, gchar const* file_part,
		GArray** arr_sections, GError** error) {
	gint rc = 0;
	sqlite3_stmt **stmt = NULL;
	const gchar *sql[] = {

			"SELECT ID, section FROM knoten WHERE file_part=?1;" };

	rc = zond_dbase_prepare(zond_dbase, __func__, sql, nelem(sql), &stmt,
			error);
	if (rc)
		return -1;

	g_auto(SondStmtResetGuard) reset_guard = { stmt, nelem(sql) };

	rc = sqlite3_bind_text(stmt[0], 1, file_part, -1, NULL);
	if (rc != SQLITE_OK)
		ERROR_Z_DBASE

	*arr_sections = g_array_new(FALSE, FALSE, sizeof(Section));
	g_array_set_clear_func(*arr_sections, (GDestroyNotify) section_free);

	do {
		Section section = { 0, };

		rc = sqlite3_step(stmt[0]);
		if (rc != SQLITE_ROW && rc != SQLITE_DONE) {
			g_array_unref(*arr_sections);
			ERROR_Z_DBASE
		} else if (rc == SQLITE_DONE)
			break;

		section.ID = sqlite3_column_int(stmt[0], 0);
		section.section = g_strdup((gchar const*) sqlite3_column_text(stmt[0], 1));

		//wenn section == NULL, dann brauch es nicht gespeichert zu werden,
		//ist ja die ganze PDF-Datei - keine Anpassung nötig
		if (section.section) g_array_append_val(*arr_sections, section);
	} while (rc == SQLITE_ROW);

	return 0;
}


