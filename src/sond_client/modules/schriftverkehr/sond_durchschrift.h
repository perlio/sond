/*
 sond (sond_durchschrift.h) - Akten, Beweisstücke, Unterlagen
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

/* Durchschrift eines Dokuments: das Fenster, das sie anlegt, und der Text der E-Mail dazu */

#ifndef SOND_DURCHSCHRIFT_H
#define SOND_DURCHSCHRIFT_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* Text der E-Mail zur Durchschrift von @original aus der Vorlage in @vorlagen_dir, die bei Bedarf
 * angelegt wird (g_free). @anrede NULL: allgemeine Anrede. */
gchar* sond_durchschrift_mailtext(const gchar *vorlagen_dir, const gchar *anrede,
		const SondDokument *original);

/* Auswahl "an wen": die Beteiligten der Akte, der Mandant vorgewählt. @kontakte bekommt ein
 * GArray (gint64) passend zu den Einträgen. NULL mit @error: keiner da */
GtkWidget* sond_durchschrift_empfaenger(SondClient *client, gint64 akte_id, GArray **kontakte,
		GError **error);

/* Durchschrift von @dokument_id an @an_id: per E-Mail das ausgefüllte E-Mail-Fenster, per Post
 * das Anschreiben samt Ausfertigen. @fertig (nullable) lädt neu, @frei gibt @user_data frei */
void sond_durchschrift_ausfuehren(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 dokument_id, gboolean post, void (*fertig)(gpointer),
		gpointer user_data, GDestroyNotify frei);

/* fragt, an wen und auf welchem Weg */
void sond_durchschrift_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 dokument_id, void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei);

G_END_DECLS

#endif
