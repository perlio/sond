/*
 sond (sond_rvg_kostenblatt.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_KOSTENBLATT_H
#define SOND_RVG_KOSTENBLATT_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_rvg.h"

G_BEGIN_DECLS

/* Offene Posten des Kostenblatts anhaken und in @abr übernehmen. @abr muss leben, solange das
 * Fenster offen ist (es ist modal zu @parent und schließt mit ihm). @fertig nach Übernahme. */
void sond_rvg_kostenblatt_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		SondRvgAbrechnung *abr, void (*fertig)(gpointer), gpointer data);

G_END_DECLS

#endif
