/*
 sond (sond_buchung.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_BUCHUNG_H
#define SOND_BUCHUNG_H

#include "sond_konto.h"

G_BEGIN_DECLS

/* Das Journal: Buchungen als Knoten, je Kontoauszug zusammen gespeichert. Der Knoten "Auszug"
 * entsteht zuletzt; Buchungen ohne ihn gelten nicht. Beträge brutto in Cent, Vorzeichen aus Sicht
 * des Kontos (Bank, Kasse, Umbuchungen). */
#define SOND_BUCHUNG_LABEL "Buchung"
#define SOND_BUCHUNG_KANTE "Buchung"    /* Akte -> Buchung */
/* Rechnung -> Buchung: auf sie wird gezahlt; ohne Kante gilt § 366 Abs. 2 BGB */
#define SOND_BUCHUNG_BEZAHLT "bezahlt"
#define SOND_AUSZUG_LABEL  "Auszug"
/* Gegenbuchung -> stornierte Buchung */
#define SOND_BUCHUNG_STORNIERT "storniert"

typedef struct {
	gint64 id;
	guint nummer;               /* Buchungsnummer, je Zeile des Auszugs eine */
	guint unter;                /* ab 1; beim Erfassen: > 1 = Teil der Zeile darüber */
	gchar *datum;               /* "JJJJ-MM-TT" */
	gchar *konto, *gegenkonto;  /* Kontonummern */
	gint64 betrag;
	gint ust;
	gint64 akte_id;             /* 0 = ohne Akte */
	gchar *akte;                /* Registernummer zur Anzeige; aus der Kante */
	gchar *sb;                  /* Sachbearbeiter (Kürzel), NULL ohne */
	gint64 rechnung_id;         /* 0 = keine gewählt; aus der Kante, nicht am Knoten */
	gchar *rechnung;            /* ihre Nummer zur Anzeige */
	gint64 storno_zu;           /* Gegenbuchung zu dieser ID; aus der Kante */
	gboolean storniert;         /* aus der Kante */
	gchar *text;
	gchar *auszug;              /* Kennung des Auszugs */
	gchar *erfasst_am, *erfasst_von;
} SondBuchung;

typedef struct {
	gint64 id;
	gchar *kennung;
	gchar *konto;
	gchar *nummer;              /* Nummer des Auszugs; bei Umbuchungen leer */
	gchar *datum;
	gint64 anfang, ende;
} SondAuszug;

/* die erste Auslage in @neu für die Akte mit diesem Nettobetrag, die in @vergeben noch frei ist;
 * sie wird dort belegt. Returns: der Index, -1 ohne */
gint sond_buchung_passende_zeile(GPtrArray *neu, GPtrArray *konten, gint64 akte_id,
		gint64 netto, gboolean *vergeben);

SondBuchung* sond_buchung_new(void);
SondBuchung* sond_buchung_kopie(const SondBuchung *b);
void sond_buchung_free(SondBuchung *b);
SondAuszug* sond_auszug_new(const gchar *konto);
void sond_auszug_free(SondAuszug *a);

void sond_buchung_in_knoten(const SondBuchung *b, SondGraphNode *node);
SondBuchung* sond_buchung_aus_knoten(SondGraphNode *node);
void sond_auszug_in_knoten(const SondAuszug *a, SondGraphNode *node);
SondAuszug* sond_auszug_aus_knoten(SondGraphNode *node);

/* weder storniert noch Gegenbuchung */
gboolean sond_buchung_gilt(const SondBuchung *b);
/* FALSE, wenn alles aus dem Auszug storniert ist; seine Nummer ist dann wieder frei */
gboolean sond_buchung_auszug_gilt(const SondAuszug *a, GPtrArray *buchungen);
/* Was mit @b zusammen storniert wird: die Teile derselben Nummer, bei Umbuchungen der ganze
 * Beleg. Returns: Zeiger in @buchungen, nach Nummer und Unternummer */
GPtrArray* sond_buchung_gruppe(GPtrArray *buchungen, const SondBuchung *b, GPtrArray *konten);
/* die Gegenbuchungen dazu (neue SondBuchung, Nummern wie die Originale) */
GPtrArray* sond_buchung_gegenbuchungen(GPtrArray *originale);
/* "+1.234,50", "-500", "12,5" */
gboolean sond_buchung_betrag_lesen(const gchar *text, gint64 *cent);
/* Ausgabe mit Akte auf ein Konto ohne Spalte im Aktenkonto: gehört ins Kostenblatt */
gboolean sond_buchung_ist_auslage(const SondBuchung *b, GPtrArray *konten);
/* im Bruttobetrag enthaltene Umsatzsteuer, mit dem Vorzeichen des Betrags */
gint64 sond_buchung_steuer(gint64 brutto, gint ust);
/* Geldkonto: Anfangsbestand und seine Buchungen; Sachkonto: was darauf gegengebucht ist */
gint64 sond_buchung_saldo(const SondKonto *k, GPtrArray *buchungen);
gboolean sond_buchung_bebucht(GPtrArray *buchungen, const gchar *nummer);
/* FALSE mit Meldung, wenn ein bebuchtes Konto so nicht geändert werden darf */
gboolean sond_buchung_konto_aenderbar(const SondKonto *alt, const SondKonto *neu, GError **error);

/* Alles, was vor dem Buchen stimmen muss. @konto ist Bank, Kasse oder Umbuchungen, @konten der
 * Kontenplan, @zeilen element-type SondBuchung */
gboolean sond_buchung_pruefen(const SondKonto *konto, const SondAuszug *auszug, GPtrArray *zeilen,
		GPtrArray *konten, GError **error);
/* Buchungs- und Unternummern ab @erste vergeben; Teile einer Zeile teilen die Nummer.
 * Returns: die Zahl der verbrauchten Buchungsnummern */
guint sond_buchung_nummerieren(GPtrArray *zeilen, guint erste);

G_END_DECLS

#endif
