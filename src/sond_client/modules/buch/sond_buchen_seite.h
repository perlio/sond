/*
 sond (sond_buchen_seite.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_BUCHEN_SEITE_H
#define SOND_BUCHEN_SEITE_H

#include "../../sond_client.h"

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* Erfassen je Kontoauszug: Zeilen sammeln, mit dem Endsaldo abstimmen, zusammen buchen */
GtkWidget* sond_buchen_seite_new(SondClient *client);

/* die Zeilen von @originale (zugeordnete SondBuchung) zum Berichtigen in die Erfassung holen;
 * FALSE mit @grund, wenn das gerade nicht geht */
gboolean sond_buchen_seite_berichtigen(GtkWidget *seite, GPtrArray *originale,
		const gchar **grund);

G_END_DECLS

#endif
