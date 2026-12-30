/*
 sond (sond_verfuegen_fenster.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_VERFUEGEN_FENSTER_H
#define SOND_VERFUEGEN_FENSTER_H

#include <gtk/gtk.h>

#include "sond_schriftverkehr_server.h"

G_BEGIN_DECLS

typedef void (*SondVerfuegenFertig)(gpointer user_data);

/* "Eingang bearbeiten": verfügt den neuen Eingang @d; übernimmt @d. @akte_id 0 = ohne Akte.
 * @fertig (nullable) nach dem Verfügen. */
GtkWindow* sond_verfuegen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, guint lfd_nr, guint year, SondVerfuegenFertig fertig, gpointer user_data);

/* aufgerufen, wenn nach dem Verfügen aus @fenster eine Durchschrift angelegt ist */
void sond_verfuegen_fenster_danach(GtkWindow *fenster, void (*danach)(gpointer), gpointer data,
		GDestroyNotify frei);

G_END_DECLS

#endif
