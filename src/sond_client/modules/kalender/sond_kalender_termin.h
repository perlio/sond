/*
 sond (sond_kalender_termin.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KALENDER_TERMIN_H
#define SOND_KALENDER_TERMIN_H

#include <gtk/gtk.h>
#include "../../sond_client.h"

G_BEGIN_DECLS

/* Wird nach einer Änderung (Speichern, Löschen) aufgerufen, nicht beim Abbrechen */
typedef void (*KalenderTerminFertig)(gpointer user_data);

/**
 * kalender_termin_dialog:
 * @parent: Fenster, über dem der Dialog erscheint
 * @client: SondClient
 * @termin_id: vorhandener Termin (wird gesperrt und frisch geladen) oder 0 für einen neuen
 * @beginn_vorgabe: (nullable): für einen neuen Termin "JJJJ-MM-TT" oder "JJJJ-MM-TTTHH:MM"
 * @sb_alle: (element-type utf8): Kürzel der wählbaren Sachbearbeiter
 * @fertig: (nullable): Rückruf nach einer Änderung
 * @user_data: für @fertig
 *
 * Maske zum Anlegen und Ändern eines Termins samt Kategorie, Akte und Status. Bei einem neuen Termin wird
 * zuerst die Kategorie abgefragt und steht dann fest; beim Gerichtstermin sind die Felder erst mit der Akte
 * freigegeben. Bei einem neuen Termin ist
 * nur der angemeldete Sachbearbeiter vorgewählt. Die Sperre des Termins hält der Dialog, bis er geschlossen wird.
 */
void kalender_termin_dialog(GtkWindow *parent, SondClient *client, gint64 termin_id,
        const gchar *beginn_vorgabe, GPtrArray *sb_alle,
        KalenderTerminFertig fertig, gpointer user_data);

G_END_DECLS

#endif /* SOND_KALENDER_TERMIN_H */
