/*
 sond (sond_vormerkung.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_VORMERKUNG_H
#define SOND_VORMERKUNG_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"
#include "../buch/sond_buchung.h"

G_BEGIN_DECLS

/* Vorgemerkte Zeiten und Auslagen einer Akte, für die spätere Abrechnung. Gezahlte Auslagen
 * sind keine eigenen Knoten, sondern die Buchungen der Akte selbst (id = die der Buchung). */
#define SOND_VORMERKUNG_LABEL "Vormerkung"
#define SOND_VORMERKUNG_KANTE "Vormerkung"    /* Akte -> Vormerkung */
/* Rechnung -> Vormerkung oder Buchung. Abgerechnet ist, was eine nicht stornierte Rechnung
 * berechnet */
#define SOND_VORMERKUNG_BERECHNET "berechnet"

#define SOND_VORMERKUNG_ZEIT        "Zeit"
#define SOND_VORMERKUNG_KILOMETER   "Kilometer"
#define SOND_VORMERKUNG_ABWESENHEIT "Abwesenheit"   /* VV 7005 */
#define SOND_VORMERKUNG_KOPIEN      "Kopien"
#define SOND_VORMERKUNG_AUSLAGE     "Auslage"       /* nur aus dem Journal */

/* die von Hand erfassbaren; NULL-terminiert, in der Reihenfolge der Auswahl */
extern const gchar *const sond_vormerkung_arten[];
/* Stufen des Abwesenheitsgeldes; die Menge ist 1, 2 oder 3 */
extern const gchar *const sond_vormerkung_stufen[];

typedef struct {
	gint64 id;
	gchar *art;
	gchar *datum;           /* "JJJJ-MM-TT" */
	gchar *bearbeiter;      /* Kürzel */
	gchar *text;
	gchar *von, *bis;       /* Zeit: "HH:MM" */
	gboolean laeuft;        /* Zeit: die Stoppuhr läuft, "bis" fehlt noch */
	gint64 satz;            /* Zeit: Stundensatz in Cent */
	gint64 menge;           /* Kilometer, Seiten oder Stufe */
	gint64 betrag;          /* Auslage: netto in Cent, Minus: Erstattung oder Storno */
	gint64 buchung;         /* Auslage: Buchungsnummer */
	gchar *vv;              /* Auslage: "7004"/"7006" vom Konto, NULL = Vorb. 7 */
	gchar *rechnung;        /* abgerechnet mit dieser Nummer, aus den Kanten; NULL = offen */
	gboolean aus_journal;   /* ist eine Buchung: nur dort zu ändern */
	gboolean grau;          /* storniert oder Gegenbuchung */
	gint64 storno_zu;       /* Gegenbuchung: der Posten, den sie aufhebt */
	gboolean ohne_haken;    /* in der Übernahme nicht vorgewählt */
} SondVormerkung;

SondVormerkung* sond_vormerkung_new(const gchar *art);
void sond_vormerkung_free(SondVormerkung *v);

/* der Posten zu einer gezahlten Auslage (sond_buchung_ist_auslage), netto */
SondVormerkung* sond_vormerkung_aus_buchung(const SondBuchung *b);
/* Buchung und ihr Storno, beide noch nicht abgerechnet: nicht vorwählen */
void sond_vormerkung_vorwahl(GPtrArray *liste);

void sond_vormerkung_in_knoten(const SondVormerkung *v, SondGraphNode *node);
SondVormerkung* sond_vormerkung_aus_knoten(SondGraphNode *node);

/* Dauer in Minuten; -1 ohne gültige Zeiten oder wenn "bis" nicht nach "von" liegt */
gint sond_vormerkung_minuten(const SondVormerkung *v);

/* Minuten seit dem Start der laufenden Uhr, auch über Tage; @heute "JJJJ-MM-TT", @jetzt "HH:MM" */
gint sond_vormerkung_laufzeit(const SondVormerkung *v, const gchar *heute, const gchar *jetzt);

/* Vorschlag für "bis" beim Stoppen, mindestens eine Minute nach "von"; NULL, wenn die Uhr nicht
 * heute gestartet wurde */
gchar* sond_vormerkung_ende(const SondVormerkung *v, const gchar *heute, const gchar *jetzt);

/* FALSE mit Meldung, solange eine nötige Angabe fehlt */
gboolean sond_vormerkung_pruefen(const SondVormerkung *v, GError **error);

/* die Angabe zur Art für die Liste, z. B. "09:00–10:15 (1:15 Std.) zu 250,00 €" */
gchar* sond_vormerkung_angabe(const SondVormerkung *v);

G_END_DECLS

#endif
