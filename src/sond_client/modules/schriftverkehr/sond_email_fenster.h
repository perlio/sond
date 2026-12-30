/*
 sond (sond_email_fenster.h) - Akten, Beweisstücke, Unterlagen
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

/* Eigene E-Mail der Akte verfassen: Dokument mit eml, "An" und "Anlage". Als Entwurf liegt sie
 * unter "Entwürfe" und lässt sich ändern, gesendet unter "Ausgang". */

#ifndef SOND_EMAIL_FENSTER_H
#define SOND_EMAIL_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* TRUE: @d ist eine noch nicht gesendete eigene E-Mail */
gboolean sond_email_ist_entwurf(const SondDokument *d);

/* neue E-Mail (@entwurf NULL) oder den Entwurf bearbeiten, den das Fenster übernimmt.
 * @fertig nach Speichern, Senden oder Verwerfen, @frei immer. */
void sond_email_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		SondDokument *entwurf, void (*fertig)(gpointer), gpointer user_data,
		GDestroyNotify frei);

/* neue E-Mail; das Dokument wird als Ergebnis der Aufgabe @aufgabe_id vermerkt */
void sond_email_fenster_zur_aufgabe(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei);

/* Durchschrift von @original_id an den Beteiligten @an_id: Empfänger, Betreff, Text und Anlage
 * sind ausgefüllt. @fertig nach Speichern oder Senden, @frei immer. */
void sond_email_fenster_durchschrift(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, void (*fertig)(gpointer), gpointer user_data,
		GDestroyNotify frei);

G_END_DECLS

#endif
