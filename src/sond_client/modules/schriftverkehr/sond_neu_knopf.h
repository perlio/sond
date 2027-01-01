/*
 sond (sond_neu_knopf.h) - Akten, Beweisstücke, Unterlagen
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

/* Der Knopf "Neu": überall dieselbe Wahl */

#ifndef SOND_NEU_KNOPF_H
#define SOND_NEU_KNOPF_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

typedef enum {
	SOND_NEU_SCHREIBEN,
	SOND_NEU_EMAIL,
	SOND_NEU_VERMERK
} SondNeuArt;

typedef void (*SondNeuWahl)(SondNeuArt art, gpointer user_data);

GtkWidget* sond_neu_knopf(SondNeuWahl waehlen, gpointer user_data);

G_END_DECLS

#endif
