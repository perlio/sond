/*
 sond (sond_rvg_konto_seite.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_KONTO_SEITE_H
#define SOND_RVG_KONTO_SEITE_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Seite "Aktenkonto" der Akte: ihre Rechnungen. @abrechnung: Knopf, der oben steht */
GtkWidget* sond_rvg_konto_seite_new(SondClient *client, GtkWidget *abrechnung);

/* @akte_id 0 = keine Akte; @akte: "23/26 Kurzbez."; geladen wird, sobald die Seite zu sehen ist */
void sond_rvg_konto_seite_laden(GtkWidget *seite, gint64 akte_id, const gchar *akte);

G_END_DECLS

#endif
