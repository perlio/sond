/*
 sond (sond_uhr.h) - Akten, Beweisstücke, Unterlagen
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

/*
 sond (sond_uhr.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_UHR_H
#define SOND_UHR_H

#include <gtk/gtk.h>

#include "sond_vormerkung_seite.h"

G_BEGIN_DECLS

/* die Stoppuhr für die Titelleiste: nur zu sehen, solange die eigene Uhr läuft; Klick stoppt */
GtkWidget* sond_uhr_knopf_new(SondClient *client);

/* eine Uhr an der Akte starten. Läuft schon eine woanders, wird sie erst gestoppt. @fertig, wenn
 * sich etwas geändert hat; @data_free in jedem Fall */
void sond_uhr_starten(SondClient *client, GtkWindow *parent, gint64 akte_id, const gchar *satz,
		SondVormerkungFertig fertig, gpointer data, GDestroyNotify data_free);

G_END_DECLS

#endif
