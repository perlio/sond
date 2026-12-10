#ifndef ZOND_DBASE_H_INCLUDED
#define ZOND_DBASE_H_INCLUDED

#include <glib-object.h>

typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;

/* Guard fuer g_auto(): resettet beim Verlassen des Scopes die Statements,
 die per zond_dbase_prepare() geholt wurden. Muß von JEDER Funktion, die
 zond_dbase_prepare() aufruft, unmittelbar nach dem Erfolgs-Check angelegt
 werden - zond_dbase_prepare() selbst resettet (Cache-Hit) nicht mehr. */
typedef struct {
	sqlite3_stmt **stmt;
	gint num_stmts;
} SondStmtResetGuard;

void sond_stmt_reset_guard_clear(SondStmtResetGuard*);

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC(SondStmtResetGuard, sond_stmt_reset_guard_clear)

typedef enum {
	ZOND_DBASE_TYPE_BAUM_ROOT,
	ZOND_DBASE_TYPE_BAUM_STRUKT, //1
	ZOND_DBASE_TYPE_BAUM_INHALT_FILE,
	ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_COPY, //3
	ZOND_DBASE_TYPE_BAUM_AUSWERTUNG_LINK,
	ZOND_DBASE_TYPE_FILE_PART, //5
	ZOND_DBASE_TYPE_VIRT_PDF,
	NUM_ZOND_DBASE_TYPES
} NodeType;

#define ERROR_Z_DBASE { if ( error ) *error = g_error_new( g_quark_from_static_string( "SQLITE3" ), \
                    sqlite3_errcode( zond_dbase_get_dbase( zond_dbase ) ), \
                    "%s\n%s", __func__, sqlite3_errmsg( zond_dbase_get_dbase( zond_dbase ) ) ); \
                    return -1; }

#define ERROR_ROLLBACK_Z(zond_dbase) \
          { zond_dbase_rollback( zond_dbase, error); \
            return -1; }

typedef struct _Section {
	gint ID;
	gchar* section;
} Section;

void section_free(gpointer data);

G_BEGIN_DECLS

#define ZOND_TYPE_DBASE zond_dbase_get_type( )
G_DECLARE_DERIVABLE_TYPE(ZondDBase, zond_dbase, ZOND, DBASE, GObject)

struct _ZondDBaseClass {
	GObjectClass parent_class;
};

void zond_dbase_finalize_stmts(sqlite3*);

gint zond_dbase_create_db_maj_1(sqlite3*, GError**);

ZondDBase* zond_dbase_new(const gchar*, gboolean, gboolean, GError**);

/* Öffnet die Datenbank nur lesend: keine Journal-Korrektur, keine Indexanlage, keine
 * Versionsumstellung (falsche Version ist ein Fehler). Die Datei bleibt unverändert. */
ZondDBase* zond_dbase_new_readonly(const gchar*, GError**);

void zond_dbase_close(ZondDBase*);

sqlite3* zond_dbase_get_dbase(ZondDBase*);

const gchar* zond_dbase_get_path(ZondDBase*);

/* Wird nach einem Neuaufbau der Verbindung (nach gescheitertem Rollback, s.
 * zond_dbase_rollback()) aufgerufen, nachdem Pragmas gesetzt sind: hier
 * Zustand wiederherstellen, der an der Verbindung hängt (ATTACH, Hooks). */
typedef gint (*ZondDBaseRestartFunc)(ZondDBase*, gpointer, GError**);

void zond_dbase_set_restart_func(ZondDBase*, ZondDBaseRestartFunc, gpointer);

/* Optional: stellt vor einem Zugriff auf die Datei sicher, dass sie lokal vorliegt (SeaDrive
 * räumt seinen Cache auch auf, während die Verbindung offen ist). Wird von begin, backup, dem
 * Neuaufbau der Verbindung und den Prüffunktionen aufgerufen; FALSE (mit error) bricht ab. */
typedef gboolean (*ZondDBaseReadyFunc)(ZondDBase*, gpointer, GError**);

void zond_dbase_set_ready_func(ZondDBase*, ZondDBaseReadyFunc, gpointer);

gboolean zond_dbase_ensure_ready(ZondDBase*, GError**);

/* Weicht die Version einer vorhandenen Projektdatei von der aktuellen ab, entscheidet die
 * Oberfläche: confirm fragt, ob konvertiert werden soll (FALSE: Öffnen scheitert mit Fehler),
 * convert konvertiert die Datei (die Verbindung ist dafür geschlossen, danach wird sie neu
 * geöffnet). Ohne Handler scheitert das Öffnen sofort mit "Falsche Projektversion". Das Modul
 * ist GTK-frei, zond registriert seinen Handler beim Start (zond_convert_register_handler()). */
typedef struct {
	gboolean (*confirm)(gchar const *version, gpointer data);
	gint (*convert)(ZondDBase*, gchar const *version, gpointer data, GError**);
	gpointer data;
} ZondDBaseVersionHandler;

void zond_dbase_set_version_handler(ZondDBaseVersionHandler const *handler);

gint zond_dbase_backup(ZondDBase*, ZondDBase*, GError**);

gint zond_dbase_prepare(ZondDBase*, const gchar*, const gchar**, gint,
		sqlite3_stmt***, GError**);

gint zond_dbase_check_journal_settings(ZondDBase*, GError**);

/* Legt die Performance-Indizes (parent_ID/older_sibling_ID, type/link,
 * file_part auf "knoten") verlässlich auf der übergebenen Datenbank an -
 * s. Doc-Kommentar bei zond_dbase_ensure_indexes() (zond_dbase.c) und
 * project_create_dbase_zond() (project.c) für den Hintergrund. */
gint zond_dbase_ensure_performance_indexes(ZondDBase*, GError**);

gint zond_dbase_begin(ZondDBase*, GError**);

gint zond_dbase_commit(ZondDBase*, GError**);

void zond_dbase_rollback(ZondDBase*, GError**);

gint zond_dbase_test_path(ZondDBase*, const gchar*, GError**);

gint zond_dbase_test_path_section(ZondDBase*, const gchar*, gchar const*,
		gboolean smaller, GError**);

gint zond_dbase_insert_node(ZondDBase*, gint, gboolean, gint, gint,
		const gchar*, gchar const*, const gchar*, const gchar*, const gchar*,
		GError**);

gint zond_dbase_create_file_root(ZondDBase*, gchar const*, gchar const*,
		gchar const*, gchar const*, gint*, GError**);

gint zond_dbase_update_icon_name(ZondDBase*, gint, const gchar*, GError**);

gint zond_dbase_update_node_text(ZondDBase*, gint, const gchar*, GError**);

gint zond_dbase_update_text(ZondDBase*, gint, const gchar*, GError**);

gint zond_dbase_verschieben_knoten(ZondDBase*, gint, gint, gboolean, GError**);

gint zond_dbase_remove_node(ZondDBase*, gint, GError**);

gint zond_dbase_get_node(ZondDBase*, gint, gint*, gint*, gchar**, gchar**,
		gchar**, gchar**, gchar**, GError**);

gint zond_dbase_get_type_and_link(ZondDBase*, gint, gint*, gint*, GError**);

gint zond_dbase_get_text(ZondDBase*, gint, gchar**, GError**);

gint zond_dbase_get_tree_root(ZondDBase*, gint, gint*, GError**);

gint zond_dbase_get_parent(ZondDBase*, gint, gint*, GError**);

gint zond_dbase_get_first_child(ZondDBase*, gint, gint*, GError**);

gint zond_dbase_get_older_sibling(ZondDBase*, gint, gint*, GError**);

gint zond_dbase_get_younger_sibling(ZondDBase*, gint, gint*, GError**);

gint zond_dbase_get_baum_inhalt_file_from_file_part(ZondDBase*, gint, gint*,
		GError**);

gint zond_dbase_get_baum_auswertung_copy(ZondDBase*, gint, gint*, GError**);

/* Wie zond_dbase_get_baum_auswertung_copy(), aber liefert ALLE Copies zu
 * einer Anbindung (node_id kann von mehreren BAUM_AUSWERTUNG_COPY-Knoten
 * referenziert werden), nicht nur die erste Zeile. *arr_copy_ids ist ein
 * GArray aus gint - Aufrufer muss es per g_array_unref() freigeben. */
gint zond_dbase_get_baum_auswertung_copies(ZondDBase*, gint, GArray**,
		GError**);

/* Alle Knoten vom Typ type, deren link auf node_id zeigt (Anker, Copies,
 * Links). *arr_ids ist ein GArray aus gint - Aufrufer gibt es mit
 * g_array_unref() frei. */
gint zond_dbase_get_referrers(ZondDBase*, gint, gint, GArray**, GError**);

gint zond_dbase_get_first_baum_inhalt_file_child(ZondDBase*, gint, gint*, gint*,
		GError**);

gint zond_dbase_get_section(ZondDBase*, gchar const*, gchar const*, gint*, GError**);

gint zond_dbase_find_baum_inhalt_file(ZondDBase*, gint, gint*, gint*, gchar**,
		GError**);

gint zond_dbase_is_file_part_copied(ZondDBase*, gint, gboolean*, GError**);

/* Zeigt von außerhalb des Teilbaums ab node_id ein Link (type=4) auf einen
 * Knoten im Teilbaum? Dann würde das Löschen von node_id per Kaskade auch
 * die jüngeren Geschwister dieses Links löschen. */
gint zond_dbase_has_external_links(ZondDBase*, gint, gboolean*, GError**);

gint zond_dbase_get_arr_sections(ZondDBase*, gchar const*, GArray**, GError** );

G_END_DECLS

#endif // ZOND_DBASE_H_INCLUDED

