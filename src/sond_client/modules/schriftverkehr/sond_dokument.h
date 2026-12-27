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
 * Ein Schreiben oder eine Sendung: Knoten "Dokument", Empfänger an den Kanten "An". Ohne GTK.
 */

#ifndef SOND_DOKUMENT_H
#define SOND_DOKUMENT_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"
#include "../vorrat/sond_aufgabe.h"

G_BEGIN_DECLS

#define SOND_DOKUMENT_LABEL "Dokument"
#define SOND_DOKUMENT_KANTE_AKTE "Dokument"    /* Akte -> Dokument */
#define SOND_DOKUMENT_KANTE_AN "An"            /* Dokument -> Kontakt, je Empfänger */
#define SOND_DOKUMENT_ENTWURF "entwurf"        /* Stände eines Ausgangs */
#define SOND_DOKUMENT_AUSGEFERTIGT "ausgefertigt"
#define SOND_DOKUMENT_VERSANDT "versandt"
#define SOND_DOKUMENT_KANTE_VON "Von"          /* Eingang -> Absender */
#define SOND_DOKUMENT_ZU_VERFUEGEN "verfuegen" /* korb eines neuen Eingangs */

#define SOND_VERFUEGUNG_LABEL "Verfuegung"
#define SOND_VERFUEGUNG_KANTE "Verfuegung"     /* Dokument -> Verfuegung */
#define SOND_VERFUEGUNG_SEKRETARIAT "Sekretariat"  /* gemeinsamer Empfänger */
#define SOND_VERFUEGUNG_OFFEN "offen"
#define SOND_VERFUEGUNG_AUSGEFUEHRT "ausgefuehrt"

/* übliche Arten; andere Texte sind erlaubt */
#define SOND_VERFUEGUNG_ZU_DEN_AKTEN "zu den Akten"
#define SOND_VERFUEGUNG_SCHRANK "in den Schrank"
#define SOND_VERFUEGUNG_WIEDERVORLAGE "Wiedervorlage"
#define SOND_VERFUEGUNG_FRIST "Frist"
#define SOND_VERFUEGUNG_VORLAGE "Vorlage mit Akte"
#define SOND_VERFUEGUNG_DURCHSCHRIFT "Durchschrift an Mandant"
#define SOND_VERFUEGUNG_ANTWORT "Antwort"
#define SOND_VERFUEGUNG_FREITEXT "Aufgabe"
#define SOND_DOKUMENT_ORDNER "Entwürfe"  /* neue Schreiben, unterhalb der Aktenbibliothek */

/* ein Empfänger und sein Versand (Kante "An"); je Versandweg eine eigene Kante */
typedef struct {
	gint64 kante_id;        /* 0 = noch nicht gespeichert */
	gint64 an_id;
	gchar *name;
	gchar *anschrift;
	gchar *weg;             /* "Post", "beA", ... */
	gchar *datum;           /* "JJJJ-MM-TT", NULL = noch nicht versandt */
	gchar *zeit;            /* "HH:MM", darf fehlen */
	gchar *von;             /* Benutzer */
	gchar *ausfertigungen;  /* nur Papier */
	gchar *abschriften;
} SondEmpfaenger;

typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;         /* UUID */
	gchar *richtung;        /* "ausgang", "eingang" */
	gchar *art;             /* "Schreiben" */
	gchar *datum;           /* "JJJJ-MM-TT" */
	gchar *zeit;            /* "HH:MM" zum Datum, darf fehlen */
	gchar *betreff;
	gchar *anlage;          /* Datei, die dem Schreiben beizufügen ist */
	gchar *stand;           /* nur Ausgang: SOND_DOKUMENT_ENTWURF, ... */
	gchar *ausgefertigt_am; /* "JJJJ-MM-TT" */
	gchar *ausgefertigt_zeit;  /* "HH:MM" */
	gchar *ausgefertigt_von;
	/* relativ zur Aktenbibliothek, '/' als Trenner; nur die oberste Ebene (Ordner oder Datei),
	 * NULL-terminiert */
	gchar **dateien;
	/* nur Eingang; datum ist der Eingangstag */
	gchar *weg;             /* "Post", "beA", ... */
	gchar *korb;            /* SOND_DOKUMENT_ZU_VERFUEGEN oder NULL */
	gchar *verfuegt_am;     /* "JJJJ-MM-TT" */
	gchar *verfuegt_zeit;   /* "HH:MM" */
	gchar *verfuegt_von;
	gchar *fristen_geprueft_am;    /* "JJJJ-MM-TT", NULL = nicht vermerkt */
	gchar *fristen_geprueft_zeit;  /* "HH:MM" */
	gchar *fristen_geprueft_von;
	gchar *verschoben;      /* je Umzug aus einer anderen Akte eine Zeile */
	gint64 von_id;          /* Absender, 0 = kein Kontakt */
	gchar *von_name;
	gint64 an_id;           /* Empfänger */
	gchar *an_name;
	gchar *anschrift;       /* Anschriftfeld, mehrzeilig */
	GPtrArray *empfaenger;  /* SondEmpfaenger von den Kanten, NULL = nicht geladen */
} SondDokument;

/* ein Punkt einer Verfügung */
typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;
	gchar *art;             /* SOND_VERFUEGUNG_... */
	gchar *text;
	gchar *fuer;            /* Kürzel oder "Sekretariat"; NULL: nichts auszuführen */
	gchar *faellig;         /* "JJJJ-MM-TT" */
	gchar *stand;
	gchar *ausgefuehrt_am;
	gchar *ausgefuehrt_zeit;
	gchar *ausgefuehrt_von;
} SondVerfuegung;

SondDokument* sond_dokument_new(void);      /* neue Kennung, ausgehender Entwurf */
SondDokument* sond_dokument_eingang_new(void);  /* neue Kennung, noch zu verfügen */
void sond_dokument_free(SondDokument *d);
void sond_dokument_datei_anhaengen(SondDokument *d, const gchar *pfad);

void sond_empfaenger_free(SondEmpfaenger *e);
/* Kante "An" mit allen Angaben, von @dokument_id zum Empfänger */
SondGraphEdge* sond_empfaenger_in_kante(const SondEmpfaenger *e, gint64 dokument_id);
SondEmpfaenger* sond_empfaenger_aus_kante(SondGraphEdge *edge);
/* TRUE, wenn es Empfänger gibt und an jeden versandt ist */
gboolean sond_empfaenger_alle_versandt(const GPtrArray *empfaenger);
/* an wenigstens einen versandt */
gboolean sond_empfaenger_versandt_an_einen(const GPtrArray *empfaenger);
/* die NULL-terminierte Dateiliste eines ausgefertigten Schreibens: PDF, dann Entwurf */
const gchar* sond_dokument_entwurf(const SondDokument *d);  /* .odt, NULL = keiner */
const gchar* sond_dokument_pdf(const SondDokument *d);      /* .pdf, NULL = keines */

/* aufsteigend nach Datum, dann Uhrzeit; ohne Angabe zuerst */
/* Versandwege als Bits */
typedef enum {
	SOND_WEG_BEA = 1 << 0,
	SOND_WEG_POST = 1 << 1,
	SOND_WEG_FAX = 1 << 2,
	SOND_WEG_EMAIL = 1 << 3,
	SOND_WEG_UEBERGABE = 1 << 4
} SondVersandweg;

/* Wege laut Versandvermerk in der ersten Zeile von @anschrift, z. B. "per beA/vorab per E-Mail";
 * ohne Vermerk Post */
guint sond_versandwege(const gchar *anschrift);

/* der Vermerk selbst (g_free), NULL, wenn die erste Zeile keiner ist */
gchar* sond_versandvermerk(const gchar *anschrift);

gint sond_zeitpunkt_vergleich(const gchar *datum_a, const gchar *zeit_a, const gchar *datum_b,
		const gchar *zeit_b);

/* "TT.MM.JJJJ HH:MM", ohne Uhrzeit nur das Datum (g_free) */
gchar* sond_zeitpunkt_anzeige(const gchar *datum, const gchar *zeit);

/* ohne Empfänger gilt der Punkt sofort als ausgeführt */
SondVerfuegung* sond_verfuegung_new(const gchar *art, const gchar *fuer);
void sond_verfuegung_free(SondVerfuegung *v);
/* eine Aufgabe für die Anzeige als Punkt der Verfügung */
SondVerfuegung* sond_verfuegung_aus_aufgabe(const SondAufgabe *a);
/* eine Zeile für die Anzeige, z. B. "Vorlage mit Akte, ab, bis 31.12.2026 (offen)" (g_free) */
gchar* sond_verfuegung_text(const SondVerfuegung *v);
/* was an dem Dokument noch zu tun ist: "zu verfügen", "Entwurf", "zu versenden" oder die offenen
 * Aufgaben; NULL, wenn nichts. @punkte (SondVerfuegung) und @heute ("JJJJ-MM-TT") dürfen NULL sein,
 * @ueberfaellig (optional): eine Aufgabe ist vor @heute fällig (g_free) */
gchar* sond_dokument_offen_text(const SondDokument *d, const GPtrArray *punkte,
		const gchar *heute, gboolean *ueberfaellig);
/* mehrzeilig: Eingang bzw. Schreiben mit Ausfertigung und Versand, Verfügung mit Ausführung, Dateien. @kuerzel (optional):
 * Benutzername -> Kürzel (g_free) */
gchar* sond_dokument_verlauf(const SondDokument *d, const GPtrArray *punkte,
		GHashTable *kuerzel);
void sond_verfuegung_in_knoten(const SondVerfuegung *v, SondGraphNode *node);
SondVerfuegung* sond_verfuegung_aus_knoten(SondGraphNode *node);

/* Felder des Knotens; Empfänger und Absender stehen (auch) an Kanten */
void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node);
SondDokument* sond_dokument_aus_knoten(SondGraphNode *node);

/* "2026-12-25 Name - Betreff.odt", als Dateiname zulässig und gekürzt */
gchar* sond_dokument_dateiname(const gchar *datum, const gchar *name, const gchar *betreff);

G_END_DECLS

#endif
