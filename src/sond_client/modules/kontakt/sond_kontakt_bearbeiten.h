/*
 sond (sond_kontakt_bearbeiten.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTAKT_BEARBEITEN_H
#define SOND_KONTAKT_BEARBEITEN_H

#include <gtk/gtk.h>
#include "../../sond_client.h"
#include "sond_kontakt_suche.h"

G_BEGIN_DECLS

/* Kontakt sperren und bearbeiten; @fertig nach erfolgreichem Speichern */
void sond_kontakt_bearbeiten(GtkWindow *parent, SondClient *client, gint64 kontakt_id,
        void (*fertig)(gpointer user_data), gpointer user_data);

/* Neuen Kontakt erfassen, mit Art ("P", "O" oder ""), Titel, Vorname und Name vorbelegt; @art_fest:
 * die Art ist nicht wählbar. Angelegt wird erst mit "Speichern", dann folgt @angelegt. */
void sond_kontakt_anlegen(GtkWindow *parent, SondClient *client, const gchar *art, gboolean art_fest,
        const gchar *titel, const gchar *vorname, const gchar *name, KontaktGewaehlt angelegt,
        gpointer user_data);

G_END_DECLS

#endif
