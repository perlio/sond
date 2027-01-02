/*
 sond (sond_rvg.h) - Akten, Beweisstücke, Unterlagen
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

/**
 * @file sond_rvg.h
 * @brief Rechenkern für Abrechnungen nach dem RVG (ohne GTK)
 *
 * Geldbeträge sind Cent (gint64), Gebührensätze Tausendstel (1300 = 1,3).
 * Hinterlegt ist der Rechtsstand des KostBRÄG 2025 (Aufträge ab 01.06.2025),
 * vom Vergütungsverzeichnis die Teile 1 bis 5 und 7.
 */

#ifndef SOND_RVG_H
#define SOND_RVG_H

#include <glib.h>

G_BEGIN_DECLS

#define SOND_RVG_ERROR (sond_rvg_error_quark())
GQuark sond_rvg_error_quark(void);

typedef enum {
	SOND_RVG_ERROR_VV,       /* unbekannte oder hier nicht zulässige VV-Nummer */
	SOND_RVG_ERROR_EINGABE,  /* Angabe fehlt oder liegt außerhalb des Rahmens */
	SOND_RVG_ERROR_RECHTSSTAND
} SondRvgError;

/* wie sich die Gebühr bestimmt - davon hängt ab, was abzufragen ist */
typedef enum {
	SOND_RVG_TYP_SATZ,          /* Wertgebühr mit festem Satz (satz_min) */
	SOND_RVG_TYP_SATZRAHMEN,    /* Wertgebühr, Satz wählbar (satz) */
	SOND_RVG_TYP_BETRAGSRAHMEN, /* Betrag wählbar (betrag), sonst Mittelgebühr */
	SOND_RVG_TYP_FESTBETRAG,    /* betrag_min */
	SOND_RVG_TYP_FREIBETRAG,    /* Betrag wird eingegeben (betrag) */
	SOND_RVG_TYP_HEBEGEBUEHR,   /* aus dem ausgezahlten Betrag (betrag) */
	SOND_RVG_TYP_ERHOEHUNG,     /* 1008: nicht als Position, s. weitere_auftraggeber */
	SOND_RVG_TYP_DOKUMENTE,     /* 7000 Kopien: menge = Seiten s/w, menge_farbe */
	SOND_RVG_TYP_DATEIEN,       /* 7000 Nr. 2: menge = Dateien eines Arbeitsgangs */
	SOND_RVG_TYP_PAUSCHALE,     /* 7002 */
	SOND_RVG_TYP_KILOMETER,     /* 7003: menge = km */
	SOND_RVG_TYP_ABWESENHEIT,   /* 7005: menge = Minuten, ausland */
	SOND_RVG_TYP_AUSLAGE        /* in voller Höhe (betrag) */
} SondRvgTyp;

typedef enum {
	SOND_RVG_ART_SONSTIGE,
	SOND_RVG_ART_GESCHAEFT,
	SOND_RVG_ART_BERATUNG,
	SOND_RVG_ART_PRUEFUNG,   /* Erfolgsaussicht eines Rechtsmittels */
	SOND_RVG_ART_VERFAHREN,
	SOND_RVG_ART_TERMIN,
	SOND_RVG_ART_EINIGUNG,
	SOND_RVG_ART_AUSLAGE
} SondRvgArt;

typedef struct {
	const gchar *nummer;     /* "3100"; Varianten mit Zusatz: "1000.2", "7000.2" */
	const gchar *text;
	SondRvgTyp typ;
	SondRvgArt art;
	gint satz_min, satz_max; /* Tausendstel */
	gint64 betrag_min, betrag_max; /* Cent */
	const gchar *gruppe;     /* Kappung nach § 15 Abs. 3 innerhalb der Gruppe, sonst NULL */
	gint64 betrag_best;      /* Teile 4 und 5: Festgebühr des bestellten Anwalts, Cent */
} SondRvgVV;

const SondRvgVV* sond_rvg_vv_suchen(const gchar *nummer);
const SondRvgVV* sond_rvg_vv_katalog(guint *anzahl);

/* Gebühr 1,0 nach § 13 bzw. (PKH, über 4.000 €) § 49; wert in Cent */
gint64 sond_rvg_wertgebuehr(gint64 wert, gboolean pkh);

/* wert * satz, kaufmännisch gerundet, mindestens 15 € (§ 13 Abs. 3) */
gint64 sond_rvg_gebuehr(gint64 wert, gint satz, gboolean pkh);

typedef struct _SondRvgPosition SondRvgPosition;

/* Anrechnung auf die Position, an der sie hängt */
typedef struct {
	SondRvgPosition *quelle;    /* in derselben Abrechnung; NULL = von Hand */
	/* nur ohne quelle: früher abgerechnete Gebühr */
	gchar *quelle_vv;
	gint64 quelle_wert;
	gint quelle_satz;           /* einschließlich Erhöhung nach 1008 */
	gint64 quelle_betrag;       /* bei Betragsrahmen- und Festgebühren */
	gchar *quelle_hinweis;      /* z.B. Rechnungsnummer */
	/* immer */
	gint64 wert_uebergegangen;  /* 0 = ganzer Gegenstand */
	gint64 betrag_fest;         /* > 0: genau dieser Betrag, ohne Regel */
	gint quelle_erledigt_jahr;  /* § 15 Abs. 5 S. 2; 0 = unbekannt/läuft */
} SondRvgAnrechnung;

struct _SondRvgPosition {
	const SondRvgVV *vv;        /* NULL = freie Position */
	gint64 wert;                /* 0 = vorgeschlagener Wert, s. sond_rvg_wert_vorschlag() */
	gint satz;                  /* 0 = Vorschlag */
	gint64 betrag;              /* 0 = Vorschlag (Mittelgebühr) */
	guint menge;
	guint menge_farbe;
	gboolean ausland;
	guint weitere_auftraggeber; /* 1008 */
	gint64 erhoehung_wert;      /* 1008 Anm. Abs. 2; 0 = wert */
	gchar *text;                /* freie Position bzw. Zusatz */
	gboolean ohne_ust;          /* durchlaufender Posten */
	gboolean auslage;           /* freie Position: gezahlte Auslage, keine Vergütung */
	gchar *gruppe;              /* gezahlte Auslage unter "7004"/"7006", NULL = Vorb. 7 */
	gchar *posten;              /* ids aus dem Kostenblatt ("12,15"), NULL = keine */
	/* freie Position aus einem Zeiteintrag (minuten > 0); text ist dann nur die Tätigkeit */
	guint minuten;
	gint64 stundensatz;
	gchar *tag, *bearbeiter;    /* "TT.MM.JJJJ", Kürzel */
	GPtrArray *anrechnungen;    /* SondRvgAnrechnung* */
};

typedef struct {
	gchar *bezeichnung;
	guint32 auftrag;            /* JJJJMMTT; 0 = geltendes Recht */
	gboolean pauschale;         /* VV 7002, Standard: ja */
	gboolean pkh;               /* bestellt/beigeordnet: § 49 bzw. Festgebühren in Teil 4, 5 */
	/* keine Angelegenheit, sondern Auslagen ohne Zuordnung (Anlage zur Rechnung); höchstens
	 * eine, immer die letzte */
	gboolean anlage;
	GPtrArray *positionen;      /* SondRvgPosition* */
} SondRvgAngelegenheit;

typedef struct {
	GPtrArray *angelegenheiten; /* SondRvgAngelegenheit* */
	gint ust_prozent;           /* 19; 0 = § 19 UStG */
	gint64 vorschuss;           /* brutto */
	/* tatsächliche Post- und Telekommunikationsentgelte des Mandats; sind sie höher als die
	 * Pauschalen, tritt VV 7001 an deren Stelle */
	gint64 entgelte;
	/* Zeiten einzeln in der Rechnung statt als Leistungsnachweis in der Anlage */
	gboolean zeiten_einzeln;
} SondRvgAbrechnung;

SondRvgAbrechnung* sond_rvg_abrechnung_new(void);
void sond_rvg_abrechnung_free(SondRvgAbrechnung *abr);
SondRvgAngelegenheit* sond_rvg_angelegenheit_new(SondRvgAbrechnung *abr,
		const gchar *bezeichnung);
/* der Block für die Anlage; bei Bedarf angelegt */
SondRvgAngelegenheit* sond_rvg_anlage(SondRvgAbrechnung *abr);
/* Angelegenheiten ohne die Anlage; sie stehen vorn */
guint sond_rvg_anzahl(const SondRvgAbrechnung *abr);
/* nummer NULL = freie Position; unbekannte Nummer: NULL */
SondRvgPosition* sond_rvg_position_new(SondRvgAngelegenheit *ang, const gchar *nummer);
SondRvgAnrechnung* sond_rvg_anrechnung_new(SondRvgPosition *ziel, SondRvgPosition *quelle);
/* entfernen auch die Anrechnungen, die auf Entferntes verweisen */
void sond_rvg_position_entfernen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang,
		SondRvgPosition *pos);
void sond_rvg_angelegenheit_entfernen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang);

/* Gegenstandswert, der gilt, wenn die Position keinen eigenen hat: der erste davor in derselben
 * Angelegenheit, sonst der letzte aus einer früheren; 0 = keiner */
gint64 sond_rvg_wert_vorschlag(const SondRvgAbrechnung *abr, const SondRvgPosition *pos);

/* Gebühr bzw. Auslage einer Position vor Anrechnung (mit Erhöhung nach 1008); FALSE, solange
 * Angaben fehlen. wert und satz: nur bei Wertgebühren, sonst 0 */
gboolean sond_rvg_position_betrag(const SondRvgAbrechnung *abr, const SondRvgPosition *pos,
		gint64 *wert, gint *satz, gint64 *betrag);

/* Rechnungsnummer nach Format: JJJJ oder JJ = Jahr, N-Folge = laufende Nummer mit so vielen
 * Stellen, alles andere bleibt */
gchar* sond_rvg_nummer_text(const gchar *format, guint jahr, guint nummer);

/* "2.1": Angelegenheit und Position, ab 1; NULL, wenn pos nicht in der Abrechnung steht */
gchar* sond_rvg_position_nummer(const SondRvgAbrechnung *abr, const SondRvgPosition *pos);

/* Gibt es eine Vorschrift, quelle aus einer anderen Angelegenheit auf ziel anzurechnen? */
gboolean sond_rvg_anrechnung_moeglich(const SondRvgAbrechnung *abr, const SondRvgPosition *quelle,
		const SondRvgPosition *ziel);
/* Kommt auf ziel eine früher abgerechnete Gebühr in Betracht? */
gboolean sond_rvg_anrechnung_frueher(const SondRvgVV *ziel);

/* Satz, mit dem gerechnet wird, wenn keiner angegeben ist */
gint sond_rvg_satz_vorschlag(const SondRvgVV *vv);

/* "1.234,56" (auch "1234.5") -> Cent; leer = 0; FALSE bei unlesbarer Eingabe */
gboolean sond_rvg_betrag_lesen(const gchar *text, gint64 *cent);
/* "1.234,56" */
gchar* sond_rvg_betrag_text(gint64 cent);
/* "1,3" (auch "1.3") -> Tausendstel; leer = 0 */
gboolean sond_rvg_satz_lesen(const gchar *text, gint *satz);
/* "1,3", "0,65" */
gchar* sond_rvg_satz_text(gint satz);

/* Schlägt die Anrechnungen der Geschäfts- und Mahnverfahrensgebühren auf die
 * Verfahrensgebühr einer anderen Angelegenheit vor und hängt sie an.
 * Returns: Zahl der neuen Anrechnungen */
guint sond_rvg_anrechnungen_vorschlagen(SondRvgAbrechnung *abr);

typedef enum {
	SOND_RVG_ZEILE_GEBUEHR,
	SOND_RVG_ZEILE_ANRECHNUNG,  /* betrag negativ */
	SOND_RVG_ZEILE_KAPPUNG,     /* § 15 Abs. 3: negativ, § 15a Abs. 2: positiv */
	SOND_RVG_ZEILE_AUSLAGE,
	SOND_RVG_ZEILE_FREI
} SondRvgZeilenArt;

#define SOND_RVG_GESAMTMANDAT G_MAXUINT

typedef struct {
	SondRvgZeilenArt art;
	guint angelegenheit;        /* Index bzw. SOND_RVG_GESAMTMANDAT */
	guint position;             /* Nummer in der Angelegenheit ab 1, 0 = keine Position */
	const gchar *nummer;        /* kann NULL sein */
	gchar *text;
	gint64 wert;                /* 0 = keine Wertgebühr */
	gint satz;                  /* 0 = keine Wertgebühr */
	gint64 betrag;
	gboolean ohne_ust;
	const SondRvgPosition *leistung;    /* Zeiteintrag, sonst NULL; gehört der Abrechnung */
} SondRvgZeile;

/* früher gestellte Rechnung, die von dieser abgezogen wird (§ 14 Abs. 5 UStG, § 14c) */
typedef struct {
	gchar *nummer;
	gchar *datum;               /* "TT.MM.JJJJ" */
	gint64 netto, ust, durchlaufend;    /* was sie berechnet hat */
	gint64 offen;               /* davon noch nicht bezahlt, brutto */
} SondRvgAbzug;

typedef struct {
	GPtrArray *zeilen;          /* SondRvgZeile* */
	GPtrArray *hinweise;        /* gchar* */
	gint64 netto;               /* umsatzsteuerpflichtig */
	gint64 ust;
	gint64 durchlaufend;
	gint64 brutto;              /* netto + ust + durchlaufend */
	gint64 zahlbetrag;          /* brutto - vorschuss */
	/* netto, ust, durchlaufend, brutto sind nach den Abzügen */
	GPtrArray *abzuege;         /* SondRvgAbzug* */
	gint64 netto_voll;          /* netto vor den Abzügen */
	gint64 gebuehren;           /* davon Gebühren und Vergütung, ohne Auslagen */
	gint64 offen;               /* noch offen aus abgezogenen Rechnungen */
} SondRvgErgebnis;

/* die Auslagen einer Berechnung, je VV-Nummer zusammengefasst */
typedef struct {
	const gchar *nummer;
	const gchar *text;          /* bei nur einer Zeile deren Text, sonst der des VV */
	gchar *eigener_text;        /* zusammengesetzt, s. text */
	gint64 betrag;
	gboolean anlage;            /* aufgeschlüsselt: 7003-7006 immer, sonst bei mehreren */
	GPtrArray *zeilen;          /* SondRvgZeile*, gehören der Berechnung */
} SondRvgAuslage;

/* "1:15" */
gchar* sond_rvg_dauer_text(guint minuten);

/* Auslagenzeile, die nicht durchlaufend ist */
gboolean sond_rvg_zeile_ist_auslage(const SondRvgZeile *z);
/* Returns: SondRvgAuslage*, nach Nummer geordnet; gilt nur, solange @erg besteht */
GPtrArray* sond_rvg_auslagen(const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg);

/* Returns: (transfer full): NULL bei Fehler */
SondRvgErgebnis* sond_rvg_berechnen(const SondRvgAbrechnung *abr, GError **error);
void sond_rvg_ergebnis_free(SondRvgErgebnis *erg);

/* eine frühere Rechnung abziehen */
void sond_rvg_abziehen(SondRvgErgebnis *erg, const gchar *nummer, const gchar *datum,
		gint64 netto, gint64 ust, gint64 durchlaufend, gint64 offen);

/* Ergebnis einer Stornorechnung: die Beträge mit umgekehrtem Vorzeichen */
SondRvgErgebnis* sond_rvg_storno(const gchar *text, gint64 netto, gint64 ust,
		gint64 durchlaufend);

G_END_DECLS

#endif /* SOND_RVG_H */
