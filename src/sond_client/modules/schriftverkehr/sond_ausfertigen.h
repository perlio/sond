/*
 sond (sond_ausfertigen.h) - Akten, Beweisstücke, Unterlagen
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

/* Aus dem Entwurf (.odt) die ausgefertigte PDF erzeugen, mit LibreOffice. Ohne GTK. */

#ifndef SOND_AUSFERTIGEN_H
#define SOND_AUSFERTIGEN_H

#include <glib.h>

G_BEGIN_DECLS

/* Pfad zu LibreOffice (g_free), NULL: nicht gefunden */
gchar* sond_ausfertigen_soffice(void);

/* LibreOffice hat die Datei geöffnet (Sperrdatei daneben) */
gboolean sond_ausfertigen_offen(const gchar *odt);

/* TRUE: in @odt steht der Platzhalter {{@name}} */
gboolean sond_ausfertigen_hat_feld(const gchar *odt, const gchar *name);

/* @ziel darf noch nicht vorhanden sein; {{datum}} wird mit @datum ("TT.MM.JJJJ"), {{vermerk}} mit
 * @vermerk (nullable) gefüllt, der Entwurf bleibt unverändert. Blockiert, bis LibreOffice fertig
 * ist. */
gboolean sond_ausfertigen_pdf(const gchar *odt, const gchar *datum, const gchar *vermerk,
		const gchar *nummer, const gchar *ziel, GError **error);

/* @pdf mit Seite 1 von @briefbogen unter seiner ersten Seite als @ziel (darf noch nicht
 * vorhanden sein) */
gboolean sond_ausfertigen_briefkopf(const gchar *pdf, const gchar *briefbogen,
		const gchar *ziel, GError **error);

#define SOND_BRIEFVORLAGE "Schreiben.ott"

/* die einfache Briefvorlage für Schreiben und Rechnungen anlegen; Vorhandenes bleibt */
gboolean sond_ausfertigen_vorlage_anlegen(const gchar *pfad, GError **error);

G_END_DECLS

#endif
