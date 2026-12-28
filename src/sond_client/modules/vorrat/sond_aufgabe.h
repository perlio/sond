/*
 sond (sond_aufgabe.h) - Akten, Beweisstücke, Unterlagen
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
 * Laufende Arbeit an einer Akte: Knoten "Aufgabe", Kante von der Akte; vom Dokument nur, wenn
 * es einen Anlass gibt. Ohne GTK.
 */

#ifndef SOND_AUFGABE_H
#define SOND_AUFGABE_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

#define SOND_AUFGABE_LABEL "Aufgabe"
#define SOND_AUFGABE_KANTE_AKTE "Aufgabe"       /* Akte -> Aufgabe */
#define SOND_AUFGABE_KANTE_ANLASS "Anlass"      /* Aufgabe bzw. Termin -> Dokument */
#define SOND_AUFGABE_KANTE_AN "An"              /* Aufgabe -> Kontakt, bei Durchschrift */
#define SOND_AUFGABE_KANTE_WAHRT "wahrt"        /* Aufgabe -> Frist, die sie wahren soll */
#define SOND_AUFGABE_KANTE_FOLGE "Folge"        /* Aufgabe -> die, die an ihre Stelle tritt */
#define SOND_AUFGABE_KANTE_ERGEBNIS "Ergebnis"  /* Aufgabe -> entstandenes Schreiben */

#define SOND_AUFGABE_VORLAGE "Vorlage"          /* Akte auf den Stapel */
#define SOND_AUFGABE_AUFTRAG "Auftrag"          /* Sonstiges */
#define SOND_AUFGABE_DIKTAT "Diktat"            /* kann mehrere Schreiben ergeben, oder keines */
#define SOND_AUFGABE_DIKTATE "Diktate"          /* Ordner der Tondateien in der Library */
#define SOND_AUFGABE_DURCHSCHRIFT "Durchschrift"

#define SOND_AUFGABE_OFFEN "offen"
#define SOND_AUFGABE_ERLEDIGT "erledigt"
/* auch abgeschlossen, nichts wird gelöscht */
#define SOND_AUFGABE_WEITERGEGEBEN "weitergegeben"  /* der Entwurf liegt zur Durchsicht vor */
#define SOND_AUFGABE_ZURUECKGEGEBEN "zurückgegeben"
#define SOND_AUFGABE_AUFGEHOBEN "aufgehoben"        /* der Eingang ist verschoben */

typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;
	gchar *art;             /* SOND_AUFGABE_... */
	gchar *text;
	gchar *fuer;            /* Kürzel oder "Sekretariat" */
	gchar *faellig;         /* "JJJJ-MM-TT", darf fehlen */
	gchar *stand;
	gchar *angelegt_am;     /* "JJJJ-MM-TT" */
	gchar *angelegt_zeit;   /* "HH:MM" */
	gchar *angelegt_von;
	gchar *erledigt_am;
	gchar *erledigt_zeit;
	gchar *erledigt_von;
	gchar *tondatei;        /* Pfad in der Library der Akte, darf fehlen */
	gchar *tonquelle;       /* gewählte Datei vor dem Kopieren, wird nicht gespeichert */
	/* nicht am Knoten, sondern Kanten */
	gchar **gruende;        /* Knoten-IDs der Fristen, die sie wahren soll */
	gchar **ergebnisse;     /* Knoten-IDs der entstandenen Schreiben */
	gint64 akte_id;
	gint64 dokument_id;     /* 0 = ohne Anlass */
	gint64 an_id;           /* 0 = keiner; wird nur beim Anlegen gesetzt */
} SondAufgabe;

/* offen, mit neuer Kennung */
SondAufgabe* sond_aufgabe_new(const gchar *art, const gchar *fuer);
void sond_aufgabe_free(SondAufgabe *a);

gboolean sond_aufgabe_offen(const SondAufgabe *a);
/* schließt mit @stand ab und vermerkt wer und wann; FALSE, wenn nicht offen */
gboolean sond_aufgabe_abschliessen(SondAufgabe *a, const gchar *stand, const gchar *datum,
		const gchar *zeit, const gchar *von);
/* dasselbe mit SOND_AUFGABE_ERLEDIGT */
gboolean sond_aufgabe_erledigen(SondAufgabe *a, const gchar *datum, const gchar *zeit,
		const gchar *von);

void sond_aufgabe_in_knoten(const SondAufgabe *a, SondGraphNode *node);
SondAufgabe* sond_aufgabe_aus_knoten(SondGraphNode *node);

/* ein Stapelgrund als Satz, etwa "Frist bis 30.12.2026: Klage" (g_free). @konten (nullable):
 * Konto -> Kürzel dessen, der vorgelegt hat */
gchar* sond_aufgabe_grund_satz(SondGraphNode *node, GHashTable *konten);

/* "Diktate/name" zur Datei @quelle, unter @library noch nicht vorhanden (g_free) */
gchar* sond_aufgabe_tonziel(const gchar *library, const gchar *quelle);

/* dringendste zuerst: nach Fälligkeit, ohne sie nach dem Anlegen (für g_ptr_array_sort) */
gint sond_aufgabe_vergleich(gconstpointer a, gconstpointer b);

G_END_DECLS

#endif
