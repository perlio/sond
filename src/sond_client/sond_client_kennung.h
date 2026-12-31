/*
 sond (sond_dokumente.c) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_CLIENT_KENNUNG_H
#define SOND_CLIENT_KENNUNG_H

#include <glib.h>

G_BEGIN_DECLS

/* Die Kennung dieses Benutzers an diesem Rechner, gespeichert in @verzeichnis (dort beim ersten
 * Mal angelegt). Nur EIN Prozess bekommt sie, solange er läuft; jeder weitere erhält NULL und
 * darf keine Sperren freigeben, die dem ersten gehören */
gchar* sond_client_kennung(const gchar *verzeichnis);

G_END_DECLS

#endif
