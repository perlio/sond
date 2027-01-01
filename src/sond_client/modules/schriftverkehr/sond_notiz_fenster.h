/*
 sond (sond_notiz_fenster.h) - Akten, Beweisstücke, Unterlagen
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

/* Aktenvermerk schreiben, ansehen und als erledigt abhaken */

#ifndef SOND_NOTIZ_FENSTER_H
#define SOND_NOTIZ_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* @d geht an das Fenster; @akte (nullable) steht im Titel. @fertig wird nach "Erledigt" gerufen,
 * @frei gibt @data beim Schließen frei. */
void sond_notiz_fenster(GtkWindow *parent, SondClient *client, SondDokument *d,
		const gchar *akte, void (*fertig)(gpointer), gpointer data, GDestroyNotify frei);
/* Neuer Vermerk zur Akte; nur mit Haken liegt er im Eingangskorb (vorbelegt, außer der
 * Verfasser ist Sachbearbeiter der Akte). @fertig wird nach dem Speichern gerufen. */
void sond_notiz_fenster_neu(GtkWindow *parent, SondClient *client, gint64 akte_id,
		void (*fertig)(gpointer), gpointer data, GDestroyNotify frei);
/* für @data, das bestehen bleibt */
void sond_notiz_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		const gchar *akte, void (*fertig)(gpointer), gpointer data);

G_END_DECLS

#endif
