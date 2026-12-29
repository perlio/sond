/*
 sond (sond_akte_beteiligte.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_AKTE_BETEILIGTE_H
#define SOND_AKTE_BETEILIGTE_H

#include <gtk/gtk.h>
#include "../../sond_client.h"

G_BEGIN_DECLS

/* Liste der Beteiligten einer Akte (GtkListBox) */
GtkWidget* sond_akte_beteiligte_new(void);

/* Beteiligte der Akte laden und anzeigen; @akte_id <= 0 leert die Liste */
void sond_akte_beteiligte_laden(GtkWidget *liste, SondClient *client, gint64 akte_id);

/* "Hinzufügen", gehört über die Liste; vor der Leiste unten aufrufen */
GtkWidget* sond_akte_beteiligte_oben(GtkWidget *liste);

/* "Bearbeiten" und "Entfernen" zur markierten Zeile, gehört unter die Liste */
GtkWidget* sond_akte_beteiligte_leiste(GtkWidget *liste);

/* FALSE sperrt Hinzufügen, Bearbeiten und Entfernen (abgelegte Akte) */
void sond_akte_beteiligte_set_aenderbar(GtkWidget *liste, gboolean aenderbar);

G_END_DECLS

#endif
