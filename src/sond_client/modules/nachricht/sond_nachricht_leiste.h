/*
 sond (sond_nachricht_leiste.h) - Akten, Beweisstücke, Unterlagen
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

/* Leiste "Nachrichten" am rechten Rand des Hauptfensters: Gespräche, Verlauf, Eingabe */

#ifndef SOND_NACHRICHT_LEISTE_H
#define SOND_NACHRICHT_LEISTE_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* @ungelesen wird nach jedem Laden gerufen, auch bei ausgeblendeter Leiste */
GtkWidget* sond_nachricht_leiste_new(SondClient *client,
		void (*ungelesen)(guint anzahl, gpointer user_data), gpointer user_data);

G_END_DECLS

#endif
