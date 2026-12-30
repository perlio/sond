/*
 sond (sond_drucken.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_DRUCKEN_H
#define SOND_DRUCKEN_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

/* die PDF-Dateien (NULL-terminiert, absolute Pfade) nacheinander in einem Druckauftrag, mit dem
 * Druckdialog des Systems. FALSE ohne @error: abgebrochen */
gboolean sond_drucken(GtkWindow *parent, const gchar *const *dateien, GError **error);

/* Direktdruck je Arbeitsplatz: Drucker und Behälter, nur unter Windows */
gboolean sond_drucken_eingerichtet(void);

/* wie sond_drucken, ohne Dialog, einseitig. Mit @briefbogen kommt die erste Seite der ersten
 * Datei aus dem Briefbogen-Behälter. */
gboolean sond_drucken_direkt(const gchar *const *dateien, gboolean briefbogen, GError **error);

/* Fenster "Drucker einrichten" mit Probedruck */
void sond_drucken_einstellungen(GtkWindow *parent);

G_END_DECLS

#endif
