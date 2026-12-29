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

/* Auftrag "Durchschrift": Mailtext und das Verwerfen eines unversandten Ergebnisses. Erzeugt wird
 * sie über "Neu" (sond_email_fenster, sond_schreiben_fenster). */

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

/* Der Auftrag @aufgabe_id wird anders erledigt: liegt ein unversandtes Anschreiben, wird
 * gefragt, ob es verworfen wird. Danach @weiter, außer bei "Abbrechen" (nur mit @abbrechbar);
 * @frei immer. */
void sond_durchschrift_aufraeumen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, gboolean abbrechbar, void (*weiter)(gpointer), gpointer user_data,
		GDestroyNotify frei);

G_END_DECLS

#endif
