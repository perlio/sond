/*
 * Eine Datei oder einen Ordner einer Aktenbibliothek in eine andere umziehen: erst kopieren,
 * nach dem Umhängen des Eintrags löschen (ohne GTK).
 */
#ifndef SOND_UMZUG_H_INCLUDED
#define SOND_UMZUG_H_INCLUDED

#include <glib.h>

G_BEGIN_DECLS

/* @rel ('/' als Trenner) von @von nach @nach kopieren, an dieselbe Stelle, bei belegtem Namen mit
 * Zähler. @neu (g_free): der Pfad im Ziel. Bei Fehler bleibt im Ziel nichts zurück. */
gboolean sond_umzug_kopieren(const gchar *von, const gchar *nach, const gchar *rel, gchar **neu,
		GError **error);

/* Datei bzw. Ordner löschen */
gboolean sond_umzug_loeschen(const gchar *library_dir, const gchar *rel, GError **error);

G_END_DECLS

#endif
