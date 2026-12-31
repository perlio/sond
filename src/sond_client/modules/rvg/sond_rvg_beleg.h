/*
 sond (sond_rvg_beleg.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_BELEG_H
#define SOND_RVG_BELEG_H

#include "../../sond_client.h"
#include "../schriftverkehr/sond_dokument.h"
#include "sond_rvg_konto.h"
#include "sond_rvg_odt.h"

G_BEGIN_DECLS

/* Eine Rechnung als Dokument der E-Akte: erst Entwurf, beim Ausfertigen Nummer und Buchung */

/* die Briefvorlage (SOND_BRIEFVORLAGE) im Ordner "Vorlagen"; fehlt sie, wird sie angelegt
 * und @neu gesetzt. @akte_dir: die Aktenbibliothek (g_free) */
gchar* sond_rvg_beleg_vorlage(SondClient *client, gint64 akte_id, gchar **akte_dir,
		gboolean *neu, GError **error);

/* Entwurf aus @vorlage in die E-Akte. @r: Beträge, Empfänger (empfaenger, an_id), bezug,
 * abgezogen; @stand: s. sond_rechnung_stand(); @kopf: akte, zeitraum, empfaenger, storno.
 * Anrede, Betreffzeilen und Zeichen kommen wie beim Schreiben aus Akte und Beteiligtem.
 * @eingaben (nullable): werden am Dokument gespeichert.
 * @datei (nullable): der Pfad der angelegten ODT (g_free) */
gboolean sond_rvg_beleg_entwurf(SondClient *client, gint64 akte_id, const gchar *vorlage,
		const gchar *akte_dir, const SondRechnung *r, const gchar *stand,
		const SondRvgRechnung *kopf, const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg,
		const gchar *eingaben, gchar **datei, GError **error);

/* Stornorechnung zu @alt als Entwurf in die E-Akte */
gboolean sond_rvg_beleg_storno(SondClient *client, gint64 akte_id, const gchar *akte,
		const SondRechnung *alt, gchar **meldung, GError **error);

/* vor dem Ausfertigen: prüfen, ob der Entwurf noch stimmt, und die Nummer des Jahres @jahr
 * vergeben (g_free) */
gchar* sond_rvg_beleg_nummer(SondClient *client, gint64 akte_id, SondDokument *d, guint jahr,
		GError **error);

/* nach gescheitertem Ausfertigen: die Nummer an den Zähler zurück, wenn inzwischen keine
 * weitere vergeben ist. Sonst bleibt sie am Entwurf, ein zweiter Versuch bekommt dieselbe. */
void sond_rvg_beleg_nummer_zurueck(SondClient *client, gint64 akte_id, SondDokument *d,
		guint jahr);

/* ins Aktenkonto, mit der PDF @datei (relativ zur Aktenbibliothek); ein Storno wird auch an
 * der alten Rechnung vermerkt. Mehrfach aufrufbar. */
gboolean sond_rvg_beleg_buchen(SondClient *client, gint64 akte_id, const SondDokument *d,
		const gchar *datum, const gchar *datei, GError **error);

G_END_DECLS

#endif
