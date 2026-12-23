/*
 sond (sond_kontakt_nummer.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#ifndef SOND_KONTAKT_NUMMER_H
#define SOND_KONTAKT_NUMMER_H

#include <glib.h>

G_BEGIN_DECLS

/* Eingetippte Rufnummer in Stamm ("+49228702") und Durchwahl ("" = keine) zerlegen, wie beim Import:
 * Der Bindestrich trennt die Durchwahl nur, wenn davor mehr als eine Vorwahl steht (oder dahinter nur die 0 der Zentrale). FALSE, wenn die
 * Eingabe keine Nummer mit Vorwahl ist. */
gboolean kontakt_nummer_zerlegen(const gchar *text, gchar **stamm, gchar **durchwahl);

G_END_DECLS

#endif
