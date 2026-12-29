/*
 sond (sond_schreiben_fenster.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_SCHREIBEN_FENSTER_H
#define SOND_SCHREIBEN_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

typedef void (*SondSchreibenFertig)(gpointer user_data);

/* Fenster "Neues Schreiben" zur Akte @akte_id; @fertig nach dem Anlegen, @frei immer.
 * Vorgewählt wird der Beteiligte mit der Kontakt-ID @an_id, sonst der erste, dessen Rolle mit
 * @rolle beginnt (0 bzw. NULL: keine Vorgabe). */
void sond_schreiben_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, const gchar *rolle,
		SondSchreibenFertig fertig, gpointer user_data, GDestroyNotify frei);

/* die Betreff-Felder am Beteiligten (Kante @edge), je eine Zeile (g_free) */
gchar* sond_schreiben_betreffzeilen(SondGraphEdge *edge);

/* Anschreiben zur Durchschrift von @original an den Beteiligten @an_id als Entwurf anlegen
 * (Vorlage "Durchschrift.ott", bei einem Eingang "Durchschrift Eingang.ott"), ohne Fenster. @neu_id
 * (optional): das angelegte Dokument. Rückgabe: Pfad der Datei (g_free) */
gchar* sond_schreiben_durchschrift(SondClient *client, gint64 akte_id, gint64 an_id,
		const SondDokument *original, gint64 *neu_id, GError **error);

/* wie oben; das Schreiben wird als Ergebnis der Aufgabe @aufgabe_id vermerkt (0: keine) */
void sond_schreiben_fenster_zur_aufgabe(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, const gchar *rolle, gint64 aufgabe_id, SondSchreibenFertig fertig,
		gpointer user_data, GDestroyNotify frei);

/* "Neues Schreiben" als Durchschrift von @original_id an den Beteiligten @an_id: Empfänger,
 * Vorlage und Anlage sind vorgegeben */
void sond_schreiben_fenster_durchschrift(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, gint64 aufgabe_id, SondSchreibenFertig fertig,
		gpointer user_data, GDestroyNotify frei);

G_END_DECLS

#endif
