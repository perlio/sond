/*
 sond (sond_stapel.h) - Akten, Beweisstücke, Unterlagen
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
 * Der Stapel: je Akte einmal. Auf ihn bringen sie Vorlagen, fällige Wiedervorlagen und bald
 * ablaufende Fristen; liegt sie dort, gehören alle ihre offenen Fristen dazu.
 * Ohne GTK.
 */

#ifndef SOND_STAPEL_H
#define SOND_STAPEL_H

#include "sond_aufgabe.h"

G_BEGIN_DECLS

#define SOND_STAPEL_FRIST_VORLAUF 7     /* Tage vor Ablauf */
#define SOND_STAPEL_FRIST_RUECKKEHR 2   /* Arbeitstage vor Ablauf, wenn weggelegt */

typedef enum {
	SOND_STAPEL_VORLAGE, SOND_STAPEL_WIEDERVORLAGE, SOND_STAPEL_FRIST
} SondStapelArt;

typedef struct {
	SondStapelArt art;
	gint64 id;              /* Aufgabe bzw. Termin */
	gint64 akte_id;
	gint64 dokument_id;     /* Anlass einer Vorlage, 0 = keiner */
	gchar *datum;           /* "JJJJ-MM-TT": Ende des Termins, bei einer Vorlage der Tag des Vorlegens */
	gchar *text;            /* Grund bzw. Text, darf fehlen */
	gchar *fuer;            /* nur Vorlage */
	gchar *von;             /* nur Vorlage: Konto dessen, der vorgelegt hat */
	gboolean weggelegt;     /* nur Frist: vom Stapel genommen */
	gchar *bei;             /* nur Frist: an wen ein offener Auftrag dazu ging, sonst NULL */
} SondStapelPunkt;

void sond_stapel_punkt_free(SondStapelPunkt *p);

SondStapelPunkt* sond_stapel_punkt_aus_vorlage(const SondAufgabe *a);

/* gehört eine Wiedervorlage bzw. Frist vom @datum am Tag @heute auf den Stapel? Beide
 * "JJJJ-MM-TT"; eine Uhrzeit dahinter zählt nicht */
gboolean sond_stapel_faellig(SondStapelArt art, const gchar *datum, const gchar *heute);

/* Montag bis Freitag ohne die Feiertage in NRW */
gboolean sond_stapel_arbeitstag(const GDate *datum);

/* "JJJJ-MM-TT", an dem eine weggelegte Frist mit Ablauf @ende wiederkommt (g_free); NULL bei
 * ungültigem Datum */
gchar* sond_stapel_rueckkehr(const gchar *ende);

/* bringt der Punkt seine Akte auf den Stapel? Alle außer einer noch fernen Frist und einer
 * weggelegten vor ihrer Rückkehr */
gboolean sond_stapel_traegt(const SondStapelPunkt *p, const gchar *heute);

/* sortiert so, dass die Punkte einer Akte beisammenstehen (element-type SondStapelPunkt):
 * Akten mit Frist zuerst, die nächste oben; dann die übrigen, die am längsten liegende oben.
 * In einer Akte Fristen zuerst, sonst nach Datum. */
void sond_stapel_ordnen(GPtrArray *punkte);

G_END_DECLS

#endif
