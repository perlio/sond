/*
 sond (sond_akten_db.h) - Akten, Beweisstücke, Unterlagen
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

/* Lokale Kopie der Aktenliste (SQLite), damit die Suche auch ohne Server geht. Maßgeblich ist
 * immer der Server; die Kopie wird bei jeder Verbindung ersetzt. Frei von GTK. */

#ifndef SOND_AKTEN_DB_H
#define SOND_AKTEN_DB_H

#include "sond_akten.h"

G_BEGIN_DECLS

/* Standardpfad je Arbeitsplatz (g_free()) */
gchar* sond_akten_db_pfad(void);

/* Die ganze Liste ersetzen. @akten: (element-type SondAkteEintrag) */
gboolean sond_akten_db_ersetzen(const gchar *pfad, GPtrArray *akten, GError **error);

/* Eine Akte eintragen oder ihren Stand ersetzen (nach der ID) */
gboolean sond_akten_db_setzen(const gchar *pfad, const SondAkteEintrag *akte, GError **error);

gboolean sond_akten_db_loeschen(const gchar *pfad, gint64 id, GError **error);

/* Alle Akten, neueste zuerst; leer, wenn es noch keine Kopie gibt. NULL bei Fehler.
 * (transfer full) (element-type SondAkteEintrag) */
GPtrArray* sond_akten_db_lesen(const gchar *pfad, GError **error);

G_END_DECLS

#endif
