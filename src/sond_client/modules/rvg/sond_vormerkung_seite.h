/*
 sond (sond_vormerkung_seite.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_VORMERKUNG_SEITE_H
#define SOND_VORMERKUNG_SEITE_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Seite "Kostenblatt" der Akte: Zeiten und Auslagentatbestände. @satz: Feld mit dem Stundensatz der
 * Akte; @sb_box: ihre Haken für die Sachbearbeiter */
GtkWidget* sond_vormerkung_seite_new(SondClient *client, GtkWidget *satz, GtkWidget *sb_box);

/* @akte_id 0 = keine Akte; geladen wird, sobald die Seite zu sehen ist */
void sond_vormerkung_seite_laden(GtkWidget *seite, gint64 akte_id);

void sond_vormerkung_seite_set_aenderbar(GtkWidget *seite, gboolean aenderbar);

G_END_DECLS

#endif
