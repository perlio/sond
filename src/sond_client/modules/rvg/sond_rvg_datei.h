/*
 sond (sond_rvg_datei.h) - Akten, Beweisstücke, Unterlagen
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

/**
 * @file sond_rvg_datei.h
 * @brief Eingaben einer Abrechnung als JSON speichern und wieder laden (ohne GTK)
 */

#ifndef SOND_RVG_DATEI_H
#define SOND_RVG_DATEI_H

#include "sond_rvg.h"
#include "sond_rvg_odt.h"

G_BEGIN_DECLS

/* Inhalt einer Eingabedatei */
typedef struct {
	SondRvgAbrechnung *abr;
	GHashTable *abgewaehlt;     /* Positionen, deren Anrechnungsvorschlag entfernt wurde */
	gchar *nummer, *datum, *empfaenger, *akte, *zeitraum;
} SondRvgDatei;

/* pfad darf noch nicht vorhanden sein; r und abgewaehlt dürfen NULL sein */
gboolean sond_rvg_datei_schreiben(const gchar *pfad, const SondRvgAbrechnung *abr,
		GHashTable *abgewaehlt, const SondRvgRechnung *r, GError **error);

/* Returns: (transfer full): NULL bei Fehler */
SondRvgDatei* sond_rvg_datei_lesen(const gchar *pfad, GError **error);
void sond_rvg_datei_free(SondRvgDatei *datei);

G_END_DECLS

#endif
