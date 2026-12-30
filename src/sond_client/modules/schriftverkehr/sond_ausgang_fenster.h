/*
 sond (sond_ausgang_fenster.h) - Akten, Beweisstücke, Unterlagen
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

/* Ausfertigen, Versand vermerken und Ausfertigung zurücknehmen */

#ifndef SOND_AUSGANG_FENSTER_H
#define SOND_AUSGANG_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* nach einer Änderung am Dokument */
typedef void (*SondAusgangFertig)(gpointer user_data);

/* Alle drei übernehmen @d. @akte_id: Akte, deren Bibliothek die Dateien enthält.
 * @fertig (optional) nach Erfolg; @frei räumt @user_data ab, auch ohne Erfolg. */

/* PDF erzeugen, Wege wählen, E-Mail erzeugen bzw. drucken; erst wenn alles geklappt hat, ist
 * das Schreiben ausgefertigt */
void sond_ausfertigen_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, SondAusgangFertig fertig, gpointer user_data, GDestroyNotify frei);
/* einen offenen Weg senden bzw. vermerken; @an_id (0) und @weg (NULL) wählen ihn vor. Ohne
 * offenen Weg wird nach einem weiteren gefragt. */
/* die Eingangsbestätigung zum beA-Versand an @an_id (0: der erste ohne) nachtragen: Datei wählen
 * und ablegen. Übernimmt @d. */
void sond_ausgang_bestaetigung(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, gint64 an_id, SondAusgangFertig fertig, gpointer user_data,
		GDestroyNotify frei);

/* PDF und Anlagen von @d drucken. @weg "Post"/"Übergabe": das Original, erste Seite auf den
 * Briefbogen. @mit_auswahl: mit dem Druckdialog, sonst direkt. FALSE ohne @error: abgebrochen */
gboolean sond_ausgang_drucken(GtkWindow *parent, SondClient *client, const SondDokument *d,
		gint64 akte_id, const gchar *weg, gboolean mit_auswahl, GError **error);

void sond_versand_fenster_zeigen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, gint64 an_id, const gchar *weg, SondAusgangFertig fertig,
		gpointer user_data, GDestroyNotify frei);
void sond_ausgang_zuruecknehmen(GtkWindow *parent, SondClient *client, SondDokument *d,
		gint64 akte_id, SondAusgangFertig fertig, gpointer user_data, GDestroyNotify frei);

G_END_DECLS

#endif
