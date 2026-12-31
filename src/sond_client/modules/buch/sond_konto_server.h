/*
 sond (sond_konto_server.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTO_SERVER_H
#define SOND_KONTO_SERVER_H

#include "sond_konto.h"
#include "../../sond_client.h"

G_BEGIN_DECLS

/* alle Konten nach Nummer; NULL mit @error */
GPtrArray* sond_konto_liste(SondClient *client, GError **error);
/* legt an (id 0) oder ändert */
gboolean sond_konto_speichern(SondClient *client, SondKonto *k, GError **error);
gboolean sond_konto_loeschen(SondClient *client, gint64 id, GError **error);

G_END_DECLS

#endif
