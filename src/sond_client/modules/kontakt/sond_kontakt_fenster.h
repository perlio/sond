/*
 sond (sond_kontakt_fenster.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTAKT_FENSTER_H
#define SOND_KONTAKT_FENSTER_H

#include <gtk/gtk.h>
#include "../../sond_client.h"

G_BEGIN_DECLS

/* Fenster mit allem zu einem Kontakt, zum Ansehen (Bearbeiten über den Knopf); verbundene Kontakte öffnen ein eigenes */
void sond_kontakt_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 kontakt_id);

/* Dieselbe Ansicht als Baustein einer Seite. @oeffnen: ein verbundener Kontakt wurde angeklickt
 * (NULL = eigenes Fenster); @geaendert: gespeichert oder gelöscht. */
typedef void (*KontaktOeffnen)(gint64 kontakt_id, gpointer user_data);
GtkWidget* sond_kontakt_ansicht_new(SondClient *client, KontaktOeffnen oeffnen,
        GDestroyNotify geaendert, gpointer user_data);

/* Kontakt neu laden und zeigen, 0 = leer. FALSE mit Meldung, wenn er sich nicht laden lässt. */
gboolean sond_kontakt_ansicht_zeigen(GtkWidget *ansicht, gint64 kontakt_id);

/* die zuletzt gezeigten Kontakte dieses Arbeitsplatzes, der neueste zuerst; element-type gint64 */
GArray* sond_kontakt_zuletzt(void);

G_END_DECLS

#endif
