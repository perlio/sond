/*
 sond (sond_client_auffrischen.h) - Akten, Beweisstücke, Unterlagen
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

/* Eine Seite lädt sich neu, wenn sich auf dem Server etwas geändert hat und sie gerade zu sehen
 * ist; ist davor ein Fenster offen, erst danach. Auswahl und Rollstand der Listen bleiben; dazu
 * steht an jedem Zeileninhalt unter SOND_AUFFRISCHEN_SCHLUESSEL die ID (GSIZE_TO_POINTER). */

#ifndef SOND_CLIENT_AUFFRISCHEN_H
#define SOND_CLIENT_AUFFRISCHEN_H

#include <gtk/gtk.h>

#include "sond_client.h"

G_BEGIN_DECLS

#define SOND_AUFFRISCHEN_SCHLUESSEL "schluessel"

typedef struct _SondAuffrischen SondAuffrischen;

/* @laden(@data) lädt neu; @seite2, @liste2 dürfen NULL sein. Statt einer Liste geht auch eine
 * Rollbar, dann bleibt nur der Rollstand. */
SondAuffrischen* sond_auffrischen_new(SondClient *client, GtkWidget *seite, GtkWidget *seite2,
		GtkWidget *liste, GtkWidget *liste2, void (*laden)(gpointer), gpointer data);
void sond_auffrischen_free(SondAuffrischen *a);

G_END_DECLS

#endif
