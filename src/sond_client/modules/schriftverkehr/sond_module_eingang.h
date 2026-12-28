/*
 sond (sond_module_eingang.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_MODULE_EINGANG_H
#define SOND_MODULE_EINGANG_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Bereich "Eingang": was neu und zu verfügen ist; lädt beim Anzeigen */
GtkWidget* sond_module_eingang_new(SondClient *client);

/* nach einem Import: die Liste neu laden; @seite ist das Widget von oben */
void sond_module_eingang_importiert(gpointer seite);

G_END_DECLS

#endif
