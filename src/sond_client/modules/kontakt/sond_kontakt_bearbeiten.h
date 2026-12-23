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

G_BEGIN_DECLS

/* Kontakt sperren und bearbeiten; @fertig nach erfolgreichem Speichern */
void sond_kontakt_bearbeiten(GtkWindow *parent, SondClient *client, gint64 kontakt_id,
        void (*fertig)(gpointer user_data), gpointer user_data);

G_END_DECLS

#endif
