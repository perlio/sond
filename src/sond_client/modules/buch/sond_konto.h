/*
 sond (sond_konto.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTO_H
#define SOND_KONTO_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

/* Kontenplan der Buchhaltung: je Konto ein Knoten. Sind Buchungen darauf, bleiben Nummer, Art und
 * Spalte im Aktenkonto, und es wird nicht gelöscht; das setzt der Client durch. */
#define SOND_KONTO_LABEL "Konto"

#define SOND_KONTO_BANK      "Bank"
#define SOND_KONTO_KASSE     "Kasse"
#define SOND_KONTO_UMBUCHUNG "Umbuchung"
#define SOND_KONTO_SACH      "Sachkonto"

/* Spalte im Aktenkonto */
#define SOND_KONTO_HONORAR   "Honorar"
#define SOND_KONTO_AUSLAGEN  "Auslagen"
#define SOND_KONTO_FREMDGELD "Fremdgeld"

/* NULL-terminiert, in der Reihenfolge der Auswahl */
extern const gchar *const sond_konto_arten[];
extern const gchar *const sond_konto_spalten[];   /* der erste Eintrag "" = keine */

/* Bestandskonto: Vermögen oder Schuld, sonst NULL */
#define SOND_KONTO_VERMOEGEN "Vermögen"
#define SOND_KONTO_SCHULD    "Schuld"

typedef struct {
	gint64 id;
	gchar *nummer;              /* vier Ziffern, eindeutig */
	gchar *name;
	gchar *art;
	gchar *spalte;              /* NULL = erscheint nicht im Aktenkonto; nur Sachkonten */
	gint ust;                   /* Vorschlag in Prozent: 0, 7 oder 19 */
	gchar *bestand;             /* Vermögen, Schuld oder NULL; nur Sachkonten */
	gint64 anfang;              /* Anfangsbestand in Cent, so wie angezeigt; Bank, Kasse, Bestand */
	gchar *anfang_datum;        /* "JJJJ-MM-TT" oder NULL */
	gboolean ausgeblendet;
	gboolean vortrag;           /* der Saldo geht ins neue Jahr */
} SondKonto;

SondKonto* sond_konto_new(const gchar *nummer, const gchar *name, const gchar *art);
void sond_konto_free(SondKonto *k);

/* Vorschlag für "bestand" nach SKR03 (Anlagen, Finanzkonten, Verbindlichkeiten) */
const gchar* sond_konto_bestand_vorgabe(const gchar *nummer, const gchar *art);

/* auf Finanz- und Privatkonten (Klasse 1) und Schulden gibt es keine Umsatzsteuer */
gboolean sond_konto_ohne_ust(const SondKonto *k);

/* der Saldo zählt den Geldfluss; bei Vermögen dreht die Anzeige das Vorzeichen */
gint64 sond_konto_anzeige(const SondKonto *k, gint64 saldo);

/* Vorschlag für "vortrag" nach SKR03: Bank, Kasse und Bestandskonten */
gboolean sond_konto_vortrag_vorgabe(const gchar *nummer, const gchar *art);

/* Bank oder Kasse: mit Anfangsbestand und Saldo */
gboolean sond_konto_ist_geld(const SondKonto *k);

void sond_konto_in_knoten(const SondKonto *k, SondGraphNode *node);
SondKonto* sond_konto_aus_knoten(SondGraphNode *node);

/* FALSE mit Meldung, wenn eine Angabe fehlt oder die Nummer in @alle schon einem anderen
 * Konto gehört */
gboolean sond_konto_pruefen(const SondKonto *k, GPtrArray *alle, GError **error);

/* der Vorschlag nach SKR03, element-type SondKonto */
GPtrArray* sond_konto_vorschlag(void);

G_END_DECLS

#endif
