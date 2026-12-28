/*
 sond (sond_kalender_frist.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KALENDER_FRIST_H
#define SOND_KALENDER_FRIST_H

#include <gtk/gtk.h>
#include "../../sond_client.h"
#include "sond_kalender_termin.h"

G_BEGIN_DECLS

/**
 * kalender_wvfrist_dialog:
 * @parent: Fenster, über dem der Dialog erscheint
 * @client: SondClient
 * @termin_id: vorhandene Wiedervorlage oder Frist (wird gesperrt und frisch geladen) oder 0 für eine neue
 * @frist: bei einer neuen: TRUE = Frist, FALSE = Wiedervorlage (bei einer vorhandenen entscheidet ihr typ)
 * @akte_id: bei einer neuen die Akte, zu der sie gehört (sonst ignoriert, die Akte steht an der Kante)
 * @fertig: (nullable): Rückruf nach einer Änderung
 * @user_data: für @fertig
 *
 * Eigenes Fenster für Wiedervorlagen und Fristen. Beide gehören zu genau einer Akte, die nicht wechselt,
 * und haben keinen Status. Die Sperre des Eintrags hält das Fenster, bis es geschlossen wird.
 */
void kalender_wvfrist_dialog(GtkWindow *parent, SondClient *client, gint64 termin_id, gboolean frist,
        gint64 akte_id, KalenderTerminFertig fertig, gpointer user_data);

/* neuer Termin: @dokument_id > 0 ist der Eingang, der ihn ausgelöst hat; in @neue (gint64,
 * nullable) kommt seine Knoten-ID */
void kalender_wvfrist_dialog_anlass(GtkWindow *parent, SondClient *client, gboolean frist,
        gint64 akte_id, gint64 dokument_id, GArray *neue, KalenderTerminFertig fertig,
        gpointer user_data);

/* bekommt den eingegebenen, noch nicht gespeicherten Termin (samt Referenz) */
typedef void (*KalenderTerminUebergabe)(SondGraphNode *node, gpointer user_data);

/* wie oben für eine neue, aber ohne zu speichern; @vorlage (nullable): schon übergebener Termin,
 * der geändert wird */
void kalender_wvfrist_dialog_neu(GtkWindow *parent, SondClient *client, gboolean frist,
        gint64 akte_id, SondGraphNode *vorlage, KalenderTerminUebergabe uebergabe,
        gpointer user_data);

/* speichert einen übergebenen Termin; bei Erfolg ist er noch gesperrt */
gboolean kalender_wvfrist_anlegen(SondClient *client, SondGraphNode *node, gint64 akte_id,
        gint64 anlass_id, GError **error);

G_END_DECLS

#endif /* SOND_KALENDER_FRIST_H */
