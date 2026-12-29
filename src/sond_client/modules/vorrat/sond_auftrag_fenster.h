/*
 sond (sond_auftrag_fenster.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_AUFTRAG_FENSTER_H
#define SOND_AUFTRAG_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Aufträge zu einem Dokument der E-Akte erteilen; eine Durchschrift nur mit @pdf.
 * @fertig nach dem Anlegen, @frei immer */
void sond_auftrag_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		guint lfd_nr, guint year, gint64 dokument_id, const gchar *titel, gboolean pdf,
		void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei);

G_END_DECLS

#endif
