#include "sond_umzug.h"

#include <gio/gio.h>

#include "../../../sond_file_helper.h"

gboolean sond_umzug_loeschen(const gchar *library_dir, const gchar *rel, GError **error) {
	g_autofree gchar *pfad = g_build_filename(library_dir, rel, NULL);

	return g_file_test(pfad, G_FILE_TEST_IS_DIR) ?
			sond_rmdir_r(pfad, error) : sond_remove(pfad, error);
}

gboolean sond_umzug_kopieren(const gchar *von, const gchar *nach, const gchar *rel, gchar **neu,
		GError **error) {
	g_autofree gchar *quelle = g_build_filename(von, rel, NULL);
	g_autofree gchar *ordner = g_path_get_dirname(rel);
	g_autofree gchar *name = g_path_get_basename(rel);
	g_autofree gchar *ziel_ordner = NULL, *ziel = NULL, *kandidat = g_strdup(name);
	gboolean verzeichnis = g_file_test(quelle, G_FILE_TEST_IS_DIR);
	gboolean wurzel = g_strcmp0(ordner, ".") == 0;
	gboolean ok = FALSE;

	if (!sond_exists(quelle)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "\"%s\" ist nicht vorhanden", rel);

		return FALSE;
	}
	ziel_ordner = wurzel ? g_strdup(nach) : g_build_filename(nach, ordner, NULL);
	if (!sond_mkdir_with_parents(ziel_ordner, error))
		return FALSE;
	ziel = g_build_filename(ziel_ordner, kandidat, NULL);
	for (guint i = 2; sond_exists(ziel); i++) {
		g_free(kandidat);
		kandidat = sond_filename_add_counter(name, i, !verzeichnis);
		g_free(ziel);
		ziel = g_build_filename(ziel_ordner, kandidat, NULL);
	}
	ok = verzeichnis ? sond_copy_r(quelle, ziel, FALSE, error) :
			sond_copy(quelle, ziel, FALSE, error);
	if (!ok) {
		if (verzeichnis)
			sond_rmdir_r(ziel, NULL);
		else
			sond_remove(ziel, NULL);

		return FALSE;
	}
	*neu = wurzel ? g_strdup(kandidat) : g_strconcat(ordner, "/", kandidat, NULL);

	return TRUE;
}
