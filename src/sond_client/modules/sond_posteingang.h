/*
 sond (sond_posteingang.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_POSTEINGANG_H
#define SOND_POSTEINGANG_H

#include <glib.h>

G_BEGIN_DECLS

/* Der Posteingangsordner eines Arbeitsplatzes (Scanner, gespeicherte beA-ZIPs und E-Mails):
 * jede Datei und jeder Unterordner darin ist ein noch nicht verteilter Eingang. Frei von GTK. */

/* dorthin wandert, was importiert ist */
#define SOND_POSTEINGANG_ERLEDIGT "importiert"

typedef struct {
	gchar *pfad;
	gboolean is_dir;
	gint64 mtime;
} SondPostDatei;

void sond_post_datei_free(SondPostDatei *datei);

/* Inhalt von @ordner, ältestes zuerst; ohne Verstecktes, halb Heruntergeladenes und den
 * Ordner für Erledigtes */
GPtrArray* sond_posteingang_lesen(const gchar *ordner, GError **error);

/* der Versandweg laut Endung ("beA", "E-Mail") oder NULL */
const gchar* sond_posteingang_weg(const gchar *pfad);

/* liegt @pfad unmittelbar in @ordner? */
gboolean sond_posteingang_liegt_in(const gchar *ordner, const gchar *pfad);

/* verschiebt @pfad nach @ordner/importiert, bei gleichem Namen mit Zähler */
gboolean sond_posteingang_ablegen(const gchar *ordner, const gchar *pfad, GError **error);

/* der gemerkte Ordner dieses Arbeitsplatzes oder NULL */
gchar* sond_posteingang_ordner_laden(void);
void sond_posteingang_ordner_merken(const gchar *ordner);

/* am Arbeitsplatz ausgeblendete Mails (Schlüssel); im Postfach ändert sich nichts */
GHashTable* sond_posteingang_ausgeblendet(void);
void sond_posteingang_ausblenden(const gchar *schluessel);
void sond_posteingang_alle_einblenden(void);

G_END_DECLS

#endif /* SOND_POSTEINGANG_H */
