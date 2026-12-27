/*
 sond (sond_sb_haken.h) - Akten, Beweisstücke, Unterlagen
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

/* Auswahl der Sachbearbeiter: "Alle" und ein Haken je Anwalt */

#ifndef SOND_SB_HAKEN_H
#define SOND_SB_HAKEN_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

typedef void (*SondSbHakenGeaendert)(gpointer user_data);

/* @geaendert, wenn der Benutzer die Auswahl ändert */
GtkWidget* sond_sb_haken_new(SondSbHakenGeaendert geaendert, gpointer user_data);

/* beim ersten Mal nach der Anmeldung: angehakt ist der eigene Anwalt, sonst alle */
void sond_sb_haken_fuellen(GtkWidget *haken, SondClient *client);

/* ist @kuerzel ausgewählt? Bei "Alle" jedes */
gboolean sond_sb_haken_hat(GtkWidget *haken, const gchar *kuerzel);

/* ist einer der Sachbearbeiter @sb (element-type utf8) ausgewählt? Ohne Sachbearbeiter: ja */
gboolean sond_sb_haken_passt(GtkWidget *haken, const GPtrArray *sb);

G_END_DECLS

#endif
