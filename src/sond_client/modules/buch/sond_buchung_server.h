/*
 sond (sond_buchung_server.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_BUCHUNG_SERVER_H
#define SOND_BUCHUNG_SERVER_H

#include "sond_buchung.h"
#include "../../sond_client.h"

G_BEGIN_DECLS

/* die gültigen Buchungen (mit Auszug) ab Datum @ab (NULL = alle) und die Auszüge dazu; mit
 * @stornos sind storniert und storno_zu gesetzt */
gboolean sond_buchung_laden(SondClient *client, const gchar *ab, gboolean stornos,
		GPtrArray **buchungen, GPtrArray **auszuege, GError **error);

/* ob auf das Konto je gebucht wurde */
gboolean sond_buchung_konto_bebucht(SondClient *client, const gchar *nummer, gboolean *bebucht,
		GError **error);

/* die Abschlüsse (SondAbschluss*), NULL bei Fehler */
GPtrArray* sond_abschluss_liste(SondClient *client, GPtrArray *konten, GError **error);

/* das Jahr und alle offenen davor abschließen: Salden vom Stand am Server */
gboolean sond_abschluss_speichern(SondClient *client, guint jahr, GError **error);

/* die Abschlüsse von @jahr und allen späteren aufheben */
gboolean sond_abschluss_aufheben(SondClient *client, guint jahr, GError **error);

/* die gültigen Buchungen, die an der Akte hängen; NULL bei Fehler */
GPtrArray* sond_buchung_der_akte(SondClient *client, gint64 akte_id, GError **error);

/* Akte und gewählte Rechnung aus den Kanten an die Buchungen */
gboolean sond_buchung_zuordnen(SondClient *client, GPtrArray *buchungen, GError **error);

/* @originale (sond_buchung_gruppe, zugeordnet) berichtigen: Gegenbuchungen und die Zeilen @neu,
 * ohne @neu (NULL) ersatzlos storniert. In ein abgeschlossenes Jahr geht beides nicht. Ist eine
 * Rechnung betroffen, entsteht je Akte ein Aktenvermerk. Was zu beachten ist, steht in @hinweis
 * (darf leer sein).
 * Returns: die erste neue Buchungsnummer, 0 mit @error */
guint sond_buchung_stornieren(SondClient *client, const SondKonto *konto, GPtrArray *originale,
		GPtrArray *neu, gchar **hinweis, GError **error);

/* @rechnungen: die Nummern, mit denen Auslagen aus @originale schon abgerechnet sind, sonst NULL */
gboolean sond_buchung_abgerechnet(SondClient *client, GPtrArray *originale, gchar **rechnungen,
		GError **error);

/* den Auszug buchen: sperrt das Konto, prüft gegen den Stand am Server, vergibt die Nummern und
 * merkt Auslagen im Kostenblatt vor.
 * Schlägt etwas fehl, werden die schon angelegten Knoten wieder gelöscht.
 * Returns: die erste Buchungsnummer, 0 mit @error */
guint sond_buchung_buchen(SondClient *client, const SondKonto *konto, SondAuszug *auszug,
		GPtrArray *zeilen, GError **error);

G_END_DECLS

#endif
