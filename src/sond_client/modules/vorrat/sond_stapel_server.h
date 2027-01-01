/*
 sond (sond_stapel_server.h) - Akten, Beweisstücke, Unterlagen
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

/* Die Kanten "Stapel" auf dem Server. Gesperrt wird dazu nur der Sachbearbeiter, nie die Akte. */

#ifndef SOND_STAPEL_SERVER_H
#define SOND_STAPEL_SERVER_H

#include "sond_stapel.h"
#include "../../sond_client.h"

G_BEGIN_DECLS

/* Kürzel -> Knoten-ID (gint64*) aller Sachbearbeiter; NULL mit @error */
GHashTable* sond_stapel_server_sachbearbeiter(SondClient *client, GError **error);

/* die Kanten des Sachbearbeiters (SondClientEdgeNode mit der Akte); NULL mit @error */
GPtrArray* sond_stapel_server_kanten(SondClient *client, gint64 sb_id, GError **error);

/* die Kante zur Akte darin, sonst NULL */
const SondClientEdgeNode* sond_stapel_server_kante(const GPtrArray *kanten, gint64 akte_id);

/* was an der Kante steht (g_free), NULL = nicht weggelegt */
gchar* sond_stapel_server_weggelegt(const SondClientEdgeNode *en);

typedef struct {
    gint64 akte_id;
    SondStapelTun tun;
} SondStapelAenderung;

/* die Änderungen ausführen; was inzwischen schon so ist, bleibt */
gboolean sond_stapel_server_abgleichen(SondClient *client, gint64 sb_id, const GArray *aenderungen,
        GError **error);

/* Akte in den Stapel legen */
gboolean sond_stapel_server_ziehen(SondClient *client, gint64 sb_id, gint64 akte_id, GError **error);

/* @merkmal von sond_stapel_merkmal(): NULL löscht die Kante, sonst wird sie als weggelegt
 * gekennzeichnet */
gboolean sond_stapel_server_weglegen(SondClient *client, gint64 sb_id, gint64 akte_id,
        const gchar *merkmal, GError **error);

G_END_DECLS

#endif
