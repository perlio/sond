/*
 sond (sond_module_vorrat.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_MODULE_VORRAT_H
#define SOND_MODULE_VORRAT_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_bearbeiten_fenster.h"

G_BEGIN_DECLS

/* Bereich "Schreibtisch": "Stapel" und "Aufträge"; lädt beim Anzeigen */
GtkWidget* sond_module_vorrat_new(SondClient *client);

/* die Seite "Aufträge" zum Widget von oben; beide gehören zusammen */
GtkWidget* sond_module_vorrat_auftraege(GtkWidget *seite);

/* Seite "Aufträge" in der Akte: alle Aufträge zu ihr; @akte_id 0 = keine Akte */
GtkWidget* sond_aufgaben_akte_new(SondClient *client);
void sond_aufgaben_akte_laden(GtkWidget *seite, gint64 akte_id);
void sond_aufgaben_akte_set_aenderbar(GtkWidget *seite, gboolean aenderbar);

/* für das Fenster "Akte bearbeiten": liegt die Akte im Stapel, kommen "Warum liegt sie auf dem Stapel?"
 * und das Vom-Stapel-Nehmen dazu. @haken (nullable): die der Stapel-Seite */
void sond_vorrat_anlass(SondBearbeiten *b, SondClient *client, gint64 akte_id, GtkWidget *haken);

/* das Erledigungsfenster zum Auftrag @id über @eltern; @nachher nach jeder Änderung daran */
void sond_vorrat_auftrag_zeigen(GtkWindow *eltern, SondClient *client, gint64 akte_id,
		guint lfd_nr, guint year, gint64 id, void (*nachher)(gpointer), gpointer data);

G_END_DECLS

#endif
