/*
 sond (sond_durchschrift.h) - Akten, Beweisstücke, Unterlagen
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

/* Auftrag "Durchschrift" ausführen: per E-Mail oder per Post */

#ifndef SOND_DURCHSCHRIFT_H
#define SOND_DURCHSCHRIFT_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Durchschrift des Dokuments @original_id an den Beteiligten @an_id zum Auftrag @aufgabe_id.
 * Ist sie versandt, wird der Auftrag erledigt; @fertig danach, @frei immer. */
void sond_durchschrift_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, gint64 aufgabe_id, void (*fertig)(gpointer),
		gpointer user_data, GDestroyNotify frei);

/* Der Auftrag @aufgabe_id wird anders erledigt: liegt ein unversandtes Anschreiben, wird
 * gefragt, ob es verworfen wird. Danach @weiter, außer bei "Abbrechen" (nur mit @abbrechbar);
 * @frei immer. */
void sond_durchschrift_aufraeumen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, gboolean abbrechbar, void (*weiter)(gpointer), gpointer user_data,
		GDestroyNotify frei);

G_END_DECLS

#endif
