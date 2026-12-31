/*
 sond (sond_rvg_posten.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_POSTEN_H
#define SOND_RVG_POSTEN_H

#include "sond_rvg.h"
#include "sond_vormerkung.h"

G_BEGIN_DECLS

/* Posten aus dem Kostenblatt als Positionen einer Abrechnung (ohne GTK) */

/* auf volle @takt Minuten aufgerundet; @takt > 0 */
gint sond_rvg_takt_minuten(gint minuten, guint takt);
/* Cent, kaufmännisch gerundet */
gint64 sond_rvg_zeitbetrag(gint minuten, gint64 satz);

/* steht der Posten @id schon in der Abrechnung? */
gboolean sond_rvg_posten_enthalten(const SondRvgAbrechnung *abr, gint64 id);

/* die ids aller übernommenen Posten (element-type gint64) */
GArray* sond_rvg_posten_ids(const SondRvgAbrechnung *abr);

/* @posten (element-type SondVormerkung) übernehmen. In die Angelegenheit: Zeiten je eine
 * Position, Kopien zusammengezählt in einer (die Staffel der Nr. 7000 gilt für die
 * Angelegenheit). Kilometer und Abwesenheiten je eine Position in der Anlage. FALSE ohne Änderung, wenn Zeiten dabei sind und @takt 0 ist */
gboolean sond_rvg_posten_uebernehmen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang,
		GPtrArray *posten, guint takt, GError **error);

G_END_DECLS

#endif
