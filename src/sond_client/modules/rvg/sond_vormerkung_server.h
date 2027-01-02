/*
 sond (sond_vormerkung_server.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_VORMERKUNG_SERVER_H
#define SOND_VORMERKUNG_SERVER_H

#include "../../sond_client.h"
#include "sond_vormerkung.h"

G_BEGIN_DECLS

/* die Vormerkungen der Akte, neueste zuerst; NULL bei Fehler */
GPtrArray* sond_vormerkung_liste(SondClient *client, gint64 akte_id, GError **error);

/* @v ohne id wird an der Akte angelegt, sonst geändert */
gboolean sond_vormerkung_speichern(SondClient *client, gint64 akte_id, SondVormerkung *v,
		GError **error);

gboolean sond_vormerkung_loeschen(SondClient *client, gint64 id, GError **error);

/* die laufende Stoppuhr des Sachbearbeiters @kuerzel samt ihrer Akte; NULL ohne Uhr oder mit
 * @error */
SondVormerkung* sond_vormerkung_laufend(SondClient *client, const gchar *kuerzel,
		gint64 *akte_id, SondGraphNode **akte, GError **error);

/* die noch offenen unter den Posten @ids (element-type gint64) an die Rechnung @rechnung_id
 * hängen. Ein Storno braucht nichts: die stornierte Rechnung zählt nicht mehr */
gboolean sond_vormerkung_abrechnen(SondClient *client, gint64 akte_id, GArray *ids,
		gint64 rechnung_id, GError **error);

G_END_DECLS

#endif
