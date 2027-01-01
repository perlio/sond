/*
 sond (sond_akte_beteiligte_fenster.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_AKTE_BETEILIGTE_FENSTER_H
#define SOND_AKTE_BETEILIGTE_FENSTER_H

#include <gtk/gtk.h>
#include "../../sond_client.h"
#include "../../../sond_graph/sond_graph_edge.h"

G_BEGIN_DECLS

typedef void (*BeteiligterFertig)(gpointer user_data);

/* Kante Akte -> Kontakt bearbeiten; @edge NULL legt sie an, dann gelten @rolle und @betreff als Vorgabe.
 * @kontakt_id 0: noch keiner, er wird im Fenster gesucht oder angelegt.
 * @fertig wird nach dem Speichern gerufen, @frei immer beim Schließen. */
void sond_akte_beteiligte_bearbeiten(GtkWindow *parent, SondClient *client, gint64 akte_id, gint64 kontakt_id,
        SondGraphEdge *edge, const gchar *rolle, const gchar *betreff, BeteiligterFertig fertig,
        gpointer user_data, GDestroyNotify frei);

/* Anschriftfeld und Briefanrede eines Beteiligten nach den Angaben an seiner Kante (g_free) */
gboolean sond_akte_beteiligte_anschreiben(SondClient *client, gint64 kontakt_id, SondGraphEdge *edge,
        gchar **name, gchar **block, gchar **anrede, GError **error);

G_END_DECLS

#endif
