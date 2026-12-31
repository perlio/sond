/*
 sond (sond_rvg_nummer.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_NUMMER_H
#define SOND_RVG_NUMMER_H

#include "../../sond_client.h"

G_BEGIN_DECLS

#define SOND_RVG_FORMAT_STANDARD "JJJJ-NNNN"

/* Kanzleiweit: ein Knoten "Rechnungszaehler" hält Format und je Jahr die letzte
 * Nummer. Geschrieben wird nur unter seiner Sperre. */
typedef struct {
	gchar *format;              /* s. sond_rvg_nummer_text() */
	guint letzte;               /* letzte vergebene Nummer des Jahres */
} SondRvgEinstellungen;

void sond_rvg_einstellungen_leeren(SondRvgEinstellungen *e);

/* ohne Knoten die Vorgaben; angelegt wird er erst beim Schreiben */
gboolean sond_rvg_einstellungen_laden(SondClient *client, guint jahr, SondRvgEinstellungen *e,
		GError **error);
gboolean sond_rvg_einstellungen_speichern(SondClient *client, guint jahr,
		const SondRvgEinstellungen *e, GError **error);

/* nächste Nummer des Jahres vergeben; NULL bei Fehler */
gchar* sond_rvg_nummer_vergeben(SondClient *client, guint jahr, GError **error);

/* den Zähler zurücksetzen, wenn @nummer noch die letzte des Jahres ist; sonst FALSE */
gboolean sond_rvg_nummer_zurueckgeben(SondClient *client, guint jahr, const gchar *nummer);

G_END_DECLS

#endif
