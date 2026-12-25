/*
 sond (sond_schriftverkehr_server.h) - Akten, Beweisstücke, Unterlagen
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

/* Schriftverkehr im Graph. Ohne GTK. */

#ifndef SOND_SCHRIFTVERKEHR_SERVER_H
#define SOND_SCHRIFTVERKEHR_SERVER_H

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

#define SOND_SCHRIFTVERKEHR_BIBLIOTHEK_STANDARD "Kanzlei"
#define SOND_SCHRIFTVERKEHR_VORLAGEN "Vorlagen"    /* Ordner in der Bibliothek */

/* Seafile-Bibliothek der Vorlagen (g_free), NULL bei Fehler */
gchar* sond_schriftverkehr_bibliothek(SondClient *client, GError **error);
gboolean sond_schriftverkehr_bibliothek_speichern(SondClient *client, const gchar *name,
		GError **error);

/* Knoten "Dokument" mit den Kanten zu Akte und Empfänger anlegen; alles oder nichts */
gboolean sond_schriftverkehr_eintragen(SondClient *client, gint64 akte_id, SondDokument *d,
		GError **error);

/* Die Schreiben der Akte, neueste zuerst (element-type SondDokument) */
GPtrArray* sond_schriftverkehr_liste(SondClient *client, gint64 akte_id, GError **error);

G_END_DECLS

#endif
