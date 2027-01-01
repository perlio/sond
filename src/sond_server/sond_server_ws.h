/*
 sond (sond_server_ws.h) - Akten, Beweisstücke, Unterlagen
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

/* WebSocket "/ws": meldet den angemeldeten Clients, welcher Knoten oder welche Kante gespeichert
 * oder gelöscht wurde. Inhalte gehen nicht darüber; Label und IDs reicht der Server nur durch. */

#ifndef SOND_SERVER_WS_H
#define SOND_SERVER_WS_H

#include <libsoup/soup.h>

#include "sond_server_auth.h"

G_BEGIN_DECLS

typedef struct _SondServerWs SondServerWs;

SondServerWs* sond_server_ws_new(SoupServer *soup_server, SessionManager *sessions);
void sond_server_ws_free(SondServerWs *ws);

/* @art "node"/"edge", @aktion "save"/"delete"; @label NULL und IDs 0, wo unbekannt */
void sond_server_ws_melden(SondServerWs *ws, const gchar *art, const gchar *aktion, gint64 id,
		const gchar *label, gint64 quelle, gint64 ziel);

G_END_DECLS

#endif
