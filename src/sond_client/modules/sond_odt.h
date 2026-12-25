/*
 sond (sond_odt.h) - Akten, Beweisstücke, Unterlagen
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

/* Textdokumente aus Vorlagen (.ott) mit Platzhaltern {{name}} */

#ifndef SOND_ODT_H
#define SOND_ODT_H

#include <glib.h>
#include <libxml/parser.h>
#include <libxml/tree.h>

G_BEGIN_DECLS

#define SOND_ODT_NS_OFFICE "urn:oasis:names:tc:opendocument:xmlns:office:1.0"
#define SOND_ODT_NS_TEXT "urn:oasis:names:tc:opendocument:xmlns:text:1.0"
#define SOND_ODT_NS_TABLE "urn:oasis:names:tc:opendocument:xmlns:table:1.0"
#define SOND_ODT_NS_STYLE "urn:oasis:names:tc:opendocument:xmlns:style:1.0"
#define SOND_ODT_NS_FO "urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"

typedef struct {
	/* Wert zum Platzhalter (g_free), NULL: er bleibt stehen */
	gchar* (*wert)(const gchar *name, gpointer data);
	/* optional: eigene automatische Stile in content.xml */
	void (*stile)(xmlDocPtr content, gpointer data);
	/* optional: Absatz durch Eigenes ersetzen; bei TRUE wird er entfernt */
	gboolean (*absatz)(xmlNodePtr p, gpointer data);
	/* optional: nach dem Füllen prüfen, ob alles Nötige in der Vorlage stand */
	gboolean (*pruefen)(gpointer data, GError **error);
	gpointer data;
} SondOdtFuellung;

/* ziel aus der Vorlage erzeugen; es darf noch nicht vorhanden sein */
gboolean sond_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondOdtFuellung *f,
		GError **error);

/* einfache Vorlage anlegen, je Eintrag ein Absatz (ohne &, < und >); Vorhandenes bleibt */
gboolean sond_odt_vorlage_schreiben(const gchar *pfad, const gchar *const *absaetze, guint n,
		GError **error);

/* XML-Hilfen für eigene Inhalte */
xmlNsPtr sond_odt_ns(xmlNodePtr bei, const gchar *href, const gchar *praefix);
xmlNodePtr sond_odt_element(xmlNodePtr eltern, const gchar *href, const gchar *praefix,
		const gchar *name);
void sond_odt_attribut(xmlNodePtr n, const gchar *href, const gchar *praefix, const gchar *name,
		const gchar *wert);
gboolean sond_odt_ist(xmlNodePtr n, const gchar *href, const gchar *name);
gboolean sond_odt_ist_absatz(xmlNodePtr n);

G_END_DECLS

#endif
