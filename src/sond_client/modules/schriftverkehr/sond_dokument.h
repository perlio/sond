/*
 sond (sond_dokument.h) - Akten, Beweisstücke, Unterlagen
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

/*
 * Ein Schreiben: Zettel in der Aktenbibliothek (führt) und Knoten "Dokument" (Verzeichnis dazu).
 * Ohne GTK.
 */

#ifndef SOND_DOKUMENT_H
#define SOND_DOKUMENT_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

#define SOND_DOKUMENT_LABEL "Dokument"
#define SOND_DOKUMENT_KANTE_AKTE "Dokument"    /* Akte -> Dokument */
#define SOND_DOKUMENT_KANTE_AN "An"            /* Dokument -> Kontakt, Property "anschrift" */
#define SOND_DOKUMENT_ORDNER "Schriftverkehr"  /* unterhalb der Aktenbibliothek */
#define SOND_DOKUMENT_ZETTEL_ORDNER ".sond/schriftverkehr"

typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;         /* UUID, verbindet Zettel und Knoten */
	gchar *richtung;        /* "ausgang" */
	gchar *art;             /* "Schreiben", "Schriftsatz" */
	gchar *datum;           /* "JJJJ-MM-TT" */
	gchar *betreff;
	gchar *stand;           /* "entwurf" */
	gchar *datei;           /* relativ zur Aktenbibliothek, '/' als Trenner */
	gint64 an_id;           /* Empfänger */
	gchar *an_name;
	gchar *anschrift;       /* Anschriftfeld, mehrzeilig */
} SondDokument;

SondDokument* sond_dokument_new(void);      /* neue Kennung, ausgehender Entwurf */
void sond_dokument_free(SondDokument *d);

/* Felder des Knotens; Empfänger steht an der Kante */
void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node);
SondDokument* sond_dokument_aus_knoten(SondGraphNode *node);

/* "2026-12-25 Name - Betreff.odt", als Dateiname zulässig und gekürzt */
gchar* sond_dokument_dateiname(const gchar *datum, const gchar *name, const gchar *betreff);

/* neuen Zettel schreiben (nie ändern); Rückgabe: sein Pfad, NULL bei Fehler */
gchar* sond_dokument_zettel_schreiben(const SondDokument *d, const gchar *bibliothek_dir,
		const gchar *vorgang, const gchar *benutzer, GError **error);
SondDokument* sond_dokument_zettel_lesen(const gchar *pfad, gchar **vorgang, GError **error);

G_END_DECLS

#endif
