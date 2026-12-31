/*
 sond (sond_rvg_rechnung.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_RECHNUNG_H
#define SOND_RVG_RECHNUNG_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_rvg.h"

G_BEGIN_DECLS

/* Modaler Dialog "Rechnung entwerfen" über dem Erfassungsfenster parent; akte: "23/26 Kurzbez.".
 * abr muss so lange bestehen wie parent. */
void sond_rvg_rechnung_dialog(GtkWindow *parent, SondClient *client, const SondRvgAbrechnung *abr,
		GHashTable *abgewaehlt, gint64 akte_id, const gchar *akte, const gchar *empfaenger,
		const gchar *leistungszeitraum);

/* TRUE, wenn aus diesem Fenster schon ein Entwurf angelegt wurde */
gboolean sond_rvg_rechnung_erstellt(GtkWindow *parent);

/* Seite "Rechnungen" der Verwaltung: Nummernkreis */
GtkWidget* sond_rvg_einstellungen_seite_new(SondClient *client);

G_END_DECLS

#endif
