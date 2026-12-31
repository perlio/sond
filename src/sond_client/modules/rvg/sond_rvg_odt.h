/*
 sond (sond_rvg_odt.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_ODT_H
#define SOND_RVG_ODT_H

#include "sond_rvg.h"

G_BEGIN_DECLS

/* Angaben für die Platzhalter {{nummer}} usw. der Vorlage */
typedef struct {
	const gchar *nummer;        /* {{rechnungsnummer}} */
	const gchar *datum;         /* {{datum}} */
	const gchar *empfaenger;    /* {{empfaenger}}, mehrzeilig */
	const gchar *akte;          /* {{akte}} */
	const gchar *zeitraum;      /* {{leistungszeitraum}} */
	const gchar *anrede, *betreffzeilen, *unser_zeichen;
	const gchar *regnr, *kurzbez;
	gboolean storno;
} SondRvgRechnung;

/* ziel aus der Briefvorlage erzeugen: hinter den Absatz mit {{anrede}} kommen nach einer
 * Leerzeile Gebührentabelle und Zahlungssatz; Nummer und Leistungszeitraum werden weitere
 * Zeilen in {{betreffzeilen}}. Ohne Nummer bzw. Datum bleiben die Platzhalter bis zum
 * Ausfertigen stehen. ziel darf noch nicht vorhanden sein. */
gboolean sond_rvg_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondRvgRechnung *r,
		const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg, GError **error);

G_END_DECLS

#endif
