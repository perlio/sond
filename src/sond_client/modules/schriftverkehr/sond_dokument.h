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
#define SOND_DOKUMENT_KANTE_ANLAGE "Anlage"    /* Dokument -> beigefügtes Dokument */
#define SOND_DOKUMENT_ENTWURF "entwurf"        /* Stände eines Ausgangs */
#define SOND_DOKUMENT_AUSGEFERTIGT "ausgefertigt"
#define SOND_DOKUMENT_VERSANDT "versandt"
#define SOND_DOKUMENT_NEU "true"               /* neu: Eingang, noch zu verfügen */
#define SOND_DOKUMENT_INTERN "intern"          /* Richtung: Aktenvermerk */
/* förmliche Zustellung eines Eingangs; ohne: keine */
#define SOND_ZUSTELLUNG_PZU "PZU"
#define SOND_ZUSTELLUNG_EB "EB"

#define SOND_VERFUEGUNG_SEKRETARIAT "Sekretariat"  /* gemeinsamer Empfänger */
#define SOND_VERFUEGUNG_OFFEN "offen"
#define SOND_VERFUEGUNG_AUSGEFUEHRT "ausgefuehrt"

/* übliche Arten; andere Texte sind erlaubt */
#define SOND_VERFUEGUNG_ZU_DEN_AKTEN "zu den Akten"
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
	gchar *datum;           /* Zeitpunkt, NULL = noch nicht versandt */
	gchar *von;             /* Benutzer */
	gchar *ausfertigungen;  /* nur Papier */
	gchar *abschriften;
	gchar *bestaetigung;    /* nur beA: die Eingangsbestätigung, relativ zur Aktenbibliothek */
} SondEmpfaenger;

/* ein beigefügtes Dokument (Kante "Anlage") */
typedef struct {
	gint64 id;
	gchar *datei;           /* seine PDF, relativ zur Bibliothek seiner Akte */
} SondAnlage;

typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;         /* UUID */
	gchar *richtung;        /* "ausgang", "eingang", SOND_DOKUMENT_INTERN */
	gchar *datum;           /* Zeitpunkt, siehe sond_zeitpunkt */
	gchar *betreff;         /* nur Ausgang und Notiz */
	gchar *text;            /* nur Notiz */
	gchar *stand;           /* nur Ausgang: SOND_DOKUMENT_ENTWURF, ... */
	gchar *ausgefertigt_am; /* Zeitpunkt */
	gchar *ausgefertigt_von;
	/* relativ zur Aktenbibliothek, '/' als Trenner; nur die oberste Ebene (Ordner oder Datei),
	 * NULL-terminiert */
	gchar **dateien;
	/* nur Eingang; datum ist der Eingangstag */
	gchar *weg;             /* "Post", "beA", ... */
	gchar *neu;             /* SOND_DOKUMENT_NEU oder NULL */
	gchar *zustellung;      /* SOND_ZUSTELLUNG_... oder NULL */
	gchar *zugestellt_am;   /* "JJJJ-MM-TT"; bei EB der Tag der Kenntnisnahme, NULL: offen */
	gchar *verfuegt_am;     /* Zeitpunkt */
	gchar *verfuegt_von;
	gchar *fristen_geprueft_am;    /* Zeitpunkt, NULL = nicht vermerkt */
	gchar *fristen_geprueft_von;
	gchar *verschoben;      /* je Umzug aus einer anderen Akte eine Zeile */
	gchar *von_name;        /* Absender, freier Vermerk */
	gchar *begleitmail;     /* "1": hat ein Schreiben übersandt, steht nicht im Ausgangsbuch */
	/* Art "Rechnung": die Beträge des Entwurfs (sond_rvg_konto.h), sonst NULL */
	gchar *rechnung;
	gchar *rechnungsnummer; /* vergeben beim Ausfertigen */
	gchar *rechnungseingaben; /* JSON (sond_rvg_datei.h), zum Wiederladen */
	gint64 an_id;           /* Empfänger */
	gchar *an_name;
	gchar *anschrift;       /* Anschriftfeld, mehrzeilig */
	GPtrArray *empfaenger;  /* SondEmpfaenger von den Kanten, NULL = nicht geladen */
	GPtrArray *anlagen;     /* SondAnlage von den Kanten, NULL = keine */
} SondDokument;

/* ein Punkt für die Anzeige: Aufgabe oder Termin zu einem Dokument; kein eigener Knoten */
typedef struct {
	gint64 id;              /* Knoten, 0 = noch nicht gespeichert */
	gchar *kennung;
	gchar *art;             /* SOND_VERFUEGUNG_... */
	gchar *text;
	gchar *fuer;            /* Kürzel oder "Sekretariat"; NULL: nichts auszuführen */
	gchar *faellig;         /* "JJJJ-MM-TT" */
	gchar *stand;
	gchar *ausgefuehrt_am;
	gchar *ausgefuehrt_von;
} SondVerfuegung;

SondDokument* sond_dokument_new(void);      /* neue Kennung, ausgehender Entwurf */
void sond_dokument_anlage_anhaengen(SondDokument *d, gint64 id, const gchar *datei);
SondDokument* sond_dokument_eingang_new(void);  /* neue Kennung, noch zu verfügen */
/* Aktenvermerk: liegt im Eingangskorb, bis er erledigt ist; ohne Datei */
SondDokument* sond_dokument_notiz_new(const gchar *betreff, const gchar *text);
void sond_dokument_free(SondDokument *d);
/* gegen EB zugestellt, aber noch kein Zustelldatum */
gboolean sond_dokument_eb_offen(const SondDokument *d);
/* "EB offen", "zugestellt 14.12.2026 (EB)" oder NULL ohne Zustellung (g_free) */
gchar* sond_dokument_zustellung_text(const SondDokument *d);
/* die Wege, auf denen @zustellung (nullable) möglich ist, NULL-terminiert; NULL: jeder */
const gchar* const* sond_zustellung_wege(const gchar *zustellung);
void sond_dokument_datei_anhaengen(SondDokument *d, const gchar *pfad);
/* die gesendete E-Mail zu @brief als eigener Eintrag an @an; sie geht von @brief an ihn über.
 * NULL, wenn @brief keine E-Mail hat */
SondDokument* sond_dokument_begleitmail(SondDokument *brief, const SondEmpfaenger *an,
		const gchar *betreff);

void sond_empfaenger_free(SondEmpfaenger *e);
/* Kante "An" mit allen Angaben, von @dokument_id zum Empfänger */
SondGraphEdge* sond_empfaenger_in_kante(const SondEmpfaenger *e, gint64 dokument_id);
SondEmpfaenger* sond_empfaenger_aus_kante(SondGraphEdge *edge);
/* TRUE, wenn es Empfänger gibt und an jeden versandt ist */
gboolean sond_empfaenger_alle_versandt(const GPtrArray *empfaenger);
/* an wenigstens einen versandt */
gboolean sond_empfaenger_versandt_an_einen(const GPtrArray *empfaenger);
/* der erste beA-Empfänger, an den ohne Eingangsbestätigung versandt ist, oder NULL */
SondEmpfaenger* sond_dokument_bestaetigung_offen(const SondDokument *d);
/* die erste abgelegte Eingangsbestätigung oder NULL */
const gchar* sond_dokument_bestaetigung(const SondDokument *d);
/* die NULL-terminierte Dateiliste eines ausgefertigten Schreibens: PDF, dann Entwurf */
const gchar* sond_dokument_entwurf(const SondDokument *d);  /* .odt, NULL = keiner */
const gchar* sond_dokument_pdf(const SondDokument *d);      /* .pdf, NULL = keines */
#define SOND_PDF_OHNE " (ohne Briefkopf).pdf"
/* die Fassung zum Druck auf Briefbogen, NULL = keine */
const gchar* sond_dokument_pdf_ohne(const SondDokument *d);
/* ein eigenes Schreiben (mit Entwurf) oder eine wartende E-Mail, an niemanden versandt */
gboolean sond_dokument_unversandt(const SondDokument *d);

/* Versandwege als Bits */
typedef enum {
	SOND_WEG_BEA = 1 << 0,
	SOND_WEG_POST = 1 << 1,
	SOND_WEG_FAX = 1 << 2,
	SOND_WEG_EMAIL = 1 << 3,
	SOND_WEG_UEBERGABE = 1 << 4
} SondVersandweg;

/* Namen der Wege in der Reihenfolge der Bits, NULL-terminiert */
extern const gchar *const sond_weg_namen[];
#define SOND_WEGE 5
#define SOND_WEGE_PAPIER (SOND_WEG_POST | SOND_WEG_FAX | SOND_WEG_UEBERGABE)

/* Weg festgelegt, aber noch nicht versandt */
gboolean sond_empfaenger_offen(const SondEmpfaenger *e);

/* je Adressat und Weg in @wege eine offene Kante vorsehen: erst eine ohne Weg verwenden, sonst
 * eine neue an @d->empfaenger anhängen. Zurück die zu speichernden (gehören @d). */
GPtrArray* sond_empfaenger_planen(SondDokument *d, guint wege);

/* die gespeicherte, noch nicht oder schon gesendete E-Mail: die letzte .eml, NULL = keine */
const gchar* sond_dokument_mail(const SondDokument *d);
/* eine erzeugte E-Mail wartet auf den Versand */
gboolean sond_dokument_mail_offen(const SondDokument *d);

/* Wege laut Versandvermerk in der ersten Zeile von @anschrift, z. B. "per beA/vorab per E-Mail";
 * ohne Vermerk Post */
guint sond_versandwege(const gchar *anschrift);

/* der Vermerk selbst (g_free), NULL, wenn die erste Zeile keiner ist */
gchar* sond_versandvermerk(const gchar *anschrift);

/* der Vermerk zu den gewählten Wegen (SOND_WEG_...), "" bei reiner Post (g_free). Passen sie zu
 * dem in @anschrift, bleibt dessen Wortlaut. */
gchar* sond_vermerk_bilden(guint wege, const gchar *anschrift);

/* der Anschriftblock ohne seine Vermerkzeile (g_free) */
gchar* sond_anschrift_ohne_vermerk(const gchar *anschrift);

/* Zeitpunkte sind Texte "JJJJ-MM-TTTHH:MM", ohne Uhrzeit "JJJJ-MM-TT"; sie ordnen sich als Text.
 * NULL ohne @datum, @zeit darf fehlen (g_free) */
gchar* sond_zeitpunkt(const gchar *datum, const gchar *zeit);
gchar* sond_zeitpunkt_jetzt(void);
/* nur das Datum (g_free), NULL bei NULL */
gchar* sond_zeitpunkt_tag(const gchar *zeitpunkt);
/* "TT.MM.JJJJ HH:MM", ohne Uhrzeit nur das Datum (g_free) */
gchar* sond_zeitpunkt_anzeige(const gchar *zeitpunkt);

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
/* Frist bzw. Wiedervorlage, die der Eingang ausgelöst hat */
SondVerfuegung* sond_verfuegung_aus_termin(SondGraphNode *node);

/* Felder des Knotens; Empfänger stehen (auch) an Kanten */
void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node);
SondDokument* sond_dokument_aus_knoten(SondGraphNode *node);

/* ein Ausgang in Listen: "Entwurf Schreiben", "Entwurf E-Mail", "Entwurf Rechnung",
 * "Rechnung Nr. x", "Ausfertigung", "E-Mail" oder "Schreiben" (g_free) */
gchar* sond_dokument_art_text(const SondDokument *d);

/* wie das Dokument in Listen heißt: der Betreff, sonst der Name der ersten Datei; nie NULL.
 * Zeigt in @d hinein. */
const gchar* sond_dokument_titel(const SondDokument *d);

/* "2026-12-25 Name - Betreff.odt", als Dateiname zulässig und gekürzt */
gchar* sond_dokument_dateiname(const gchar *datum, const gchar *name, const gchar *betreff);

G_END_DECLS

#endif
