/*
 sond (sond_akte_name.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akte_name.h"

#include <string.h>

gboolean sond_akte_name_gruppenkategorie(const gchar *kategorie) {
	/* die Namen richten sich nach der Sprache von SeaDrive */
	return g_strcmp0(kategorie, "Für meine Gruppen") == 0 ||
			g_strcmp0(kategorie, "Shared with groups") == 0;
}
