/*
 sond (sond_aufgabe_server.h) - Akten, Beweisstücke, Unterlagen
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

/* Aufgaben im Graph. Ohne GTK. */

#ifndef SOND_AUFGABE_SERVER_H
#define SOND_AUFGABE_SERVER_H

#include "../../sond_client.h"
#include "sond_aufgabe.h"

G_BEGIN_DECLS

/* Knoten mit den Kanten von Akte und ggf. Dokument anlegen; alles oder nichts. Akte, Art und
 * Empfänger sind Pflicht. @a bekommt id und angelegt_am/von. */
gboolean sond_aufgabe_anlegen(SondClient *client, SondAufgabe *a, GError **error);

/* als erledigt vermerken, sie bleibt erhalten; scheitert, wenn schon erledigt. @a wird
 * nachgeführt. */
gboolean sond_aufgabe_server_erledigen(SondClient *client, SondAufgabe *a, GError **error);

/* Wiedervorlage löschen; gibt es sie nicht mehr, ist das kein Fehler */
gboolean sond_aufgabe_server_wv_loeschen(SondClient *client, gint64 id, GError **error);

/* Frist als erledigt vermerken; gibt es den Knoten nicht
 * mehr oder ist er schon erledigt, ist das kein Fehler */
gboolean sond_aufgabe_server_grund_erledigen(SondClient *client, gint64 id, GError **error);

/* Frist vom Stapel nehmen, sie bleibt offen; gilt, solange ihr Ende dasselbe ist */
gboolean sond_aufgabe_server_frist_weglegen(SondClient *client, gint64 id, GError **error);

/* die offenen Aufträge, die die Frist wahren sollen, je Zeile einer (g_free); NULL: keiner oder
 * Fehler (dann @error) */
gchar* sond_aufgabe_server_wahrende(SondClient *client, gint64 frist_id, GError **error);

/* erst die Stapelgründe (Fristen) als erledigt vermerken, dann die Aufgabe selbst;
 * scheitert etwas, bleibt sie offen. Verschwundene und schon erledigte Gründe zählen nicht. */
gboolean sond_aufgabe_server_ausfuehren(SondClient *client, SondAufgabe *a, GError **error);

/* Empfänger und Text (nullable) eines offenen Auftrags ändern */
gboolean sond_aufgabe_server_aendern(SondClient *client, gint64 id, const gchar *fuer,
		const gchar *text, GError **error);

/* Aufgabe samt Kanten löschen */
gboolean sond_aufgabe_server_loeschen(SondClient *client, gint64 id, GError **error);

/* alle offenen mit Akte und Anlass, dringendste zuerst (element-type SondAufgabe) */
GPtrArray* sond_aufgabe_offene(SondClient *client, GError **error);

/* die seit @seit ("JJJJ-MM-TT") abgeschlossenen, mit Akte und Anlass, ungeordnet */
GPtrArray* sond_aufgabe_abgeschlossene(SondClient *client, const gchar *seit, GError **error);

/* alle einer Akte, auch erledigte, dringendste zuerst */
GPtrArray* sond_aufgabe_der_akte(SondClient *client, gint64 akte_id, GError **error);

/* die Aufgabe @id samt Akte, Anlass, Fristen und Ergebnis, NULL bei Fehler */
SondAufgabe* sond_aufgabe_server_laden(SondClient *client, gint64 id, GError **error);

/* schließt die Aufgabe @id mit @stand ab und legt, wenn @folge nicht NULL ist, diese als
 * Nachfolgerin an */
gboolean sond_aufgabe_server_weitergeben(SondClient *client, gint64 id, const gchar *stand,
		SondAufgabe *folge, GError **error);

/* das Schreiben @dokument_id als Ergebnis der Aufgabe @id vermerken */
/* Wiedervorlage heute an @kuerzel, mit @dokument_id (0 = keines) als Anlass */
gboolean sond_aufgabe_server_vorlegen(SondClient *client, gint64 akte_id, const gchar *kuerzel,
		const gchar *grund, gint64 dokument_id, GError **error);

gboolean sond_aufgabe_server_ergebnis(SondClient *client, gint64 id, gint64 dokument_id,
		GError **error);

G_END_DECLS

#endif
