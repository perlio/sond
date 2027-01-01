/*
 sond (sond_nachricht_server.h) - Akten, Beweisstücke, Unterlagen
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

/* Nachrichten auf dem Server. Zum Vermerken von "gelesen" wird nur der eigene Sachbearbeiter
 * gesperrt. */

#ifndef SOND_NACHRICHT_SERVER_H
#define SOND_NACHRICHT_SERVER_H

#include "sond_nachricht.h"
#include "../../sond_client.h"

G_BEGIN_DECLS

typedef struct {
	SondNachrichtSb sb;     /* zuerst, damit sond_nachricht_empfaenger() die Liste versteht */
	gint64 id;
} SondNachrichtPerson;

/* die aktiven Sachbearbeiter (SondNachrichtPerson), nach Kürzel sortiert; @ich (nullable) bekommt
 * den Eintrag des angemeldeten Kontos darin. NULL mit @error */
GPtrArray* sond_nachricht_server_personen(SondClient *client, const SondNachrichtPerson **ich,
		GError **error);

/* was @sb_id bekommen und geschrieben hat, älteste zuerst; NULL mit @error */
GPtrArray* sond_nachricht_server_laden(SondClient *client, gint64 sb_id, GError **error);

/* @n (ohne ID) anlegen und an @empfaenger (Kürzel) zustellen */
gboolean sond_nachricht_server_senden(SondClient *client, const SondNachricht *n, gint64 sb_id,
		const GPtrArray *personen, const GPtrArray *empfaenger, GError **error);

/* die eigenen Kanten @kanten (gint64) als gelesen kennzeichnen */
gboolean sond_nachricht_server_gelesen(SondClient *client, gint64 sb_id, const GArray *kanten,
		const gchar *zeit, GError **error);

G_END_DECLS

#endif
