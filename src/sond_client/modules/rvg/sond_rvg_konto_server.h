/*
 sond (sond_rvg_konto_server.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_KONTO_SERVER_H
#define SOND_RVG_KONTO_SERVER_H

#include "../../sond_client.h"
#include "sond_rvg_konto.h"

G_BEGIN_DECLS

/* die Rechnungen der Akte, neueste zuerst; NULL bei Fehler */
GPtrArray* sond_rvg_konto_liste(SondClient *client, gint64 akte_id, GError **error);

gboolean sond_rvg_konto_buchen(SondClient *client, gint64 akte_id, SondRechnung *r,
		GError **error);

/* an der gesperrten Rechnung @id vermerken, womit sie storniert ist */
gboolean sond_rvg_konto_storniert(SondClient *client, gint64 id, const gchar *nummer,
		GError **error);

G_END_DECLS

#endif
