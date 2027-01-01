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
 * Der Stapel eines Sachbearbeiters: Kanten "Stapel" Sachbearbeiter -> Akte. Er legt sich Akten
 * selbst hinein; fällige Wiedervorlagen und nahe Fristen tun es beim Aufruf. Ohne GTK.
 */

#ifndef SOND_STAPEL_H
#define SOND_STAPEL_H

#include "sond_aufgabe.h"

G_BEGIN_DECLS

#define SOND_STAPEL_FRIST_VORLAUF 7     /* Tage vor Ablauf */
#define SOND_STAPEL_KANTE "Stapel"      /* Sachbearbeiter -> Akte */
/* an der Kante: "" bzw. fehlt = liegt im Stapel, sonst die beim Weglegen nahen Fristen */
#define SOND_STAPEL_WEGGELEGT "weggelegt"

typedef enum {
	SOND_STAPEL_WIEDERVORLAGE, SOND_STAPEL_FRIST
} SondStapelArt;

typedef struct {
	SondStapelArt art;
	gint64 id;              /* Termin */
	gint64 akte_id;
	gchar *datum;           /* "JJJJ-MM-TT": Ende des Termins */
	gchar *text;            /* Grund bzw. Text, darf fehlen */
	GPtrArray *sb;          /* nur Wiedervorlage: an wen; NULL: Sachbearbeiter der Akte */
	gchar *von;             /* nur Wiedervorlage: Konto dessen, der sie angelegt hat */
	gchar *bei;             /* nur Frist: an wen ein offener Auftrag dazu ging, sonst NULL */
} SondStapelPunkt;

void sond_stapel_punkt_free(SondStapelPunkt *p);

/* gehört eine Wiedervorlage bzw. Frist vom @datum am Tag @heute auf den Stapel? Beide
 * "JJJJ-MM-TT"; eine Uhrzeit dahinter zählt nicht */
gboolean sond_stapel_faellig(SondStapelArt art, const gchar *datum, const gchar *heute);

/* Montag bis Freitag ohne die Feiertage in NRW */
gboolean sond_stapel_arbeitstag(const GDate *datum);

/* "JJJJ-MM-TT" des ersten Arbeitstags nach @heute (g_free); NULL bei ungültigem Datum */
gchar* sond_stapel_naechster_arbeitstag(const gchar *heute);

/* bringt der Punkt seine Akte in den Stapel: fällige Wiedervorlage oder nahe Frist */
gboolean sond_stapel_anlass(const SondStapelPunkt *p, const gchar *heute);

/* verbietet er das Weglegen: fällige Wiedervorlage oder Frist, die spätestens am nächsten
 * Arbeitstag abläuft */
gboolean sond_stapel_sperrt(const SondStapelPunkt *p, const gchar *heute);

/* betrifft er den Sachbearbeiter @sb? @akte_sb: die der Akte (gchar*, darf fehlen). Eine
 * Wiedervorlage geht an die in ihr genannten, sonst alles an die der Akte; ohne solche an jeden. */
gboolean sond_stapel_gehoert(const SondStapelPunkt *p, const GPtrArray *akte_sb, const gchar *sb);

/* was an der Kante zu tun ist */
typedef enum {
	SOND_STAPEL_NICHTS, SOND_STAPEL_ANLEGEN, SOND_STAPEL_HERVORHOLEN, SOND_STAPEL_ENTFERNEN
} SondStapelTun;

/* @punkte: die einer Akte, die den Sachbearbeiter betreffen (SondStapelPunkt, darf NULL sein) */
SondStapelTun sond_stapel_abgleich(gboolean kante, const gchar *weggelegt, const GPtrArray *punkte,
		const gchar *heute);

/* liegt die Akte nach @tun im Stapel? */
gboolean sond_stapel_liegt(gboolean kante, const gchar *weggelegt, SondStapelTun tun);

/* Was beim Weglegen an die Kante kommt (g_free): die nahen Fristen. NULL: die Kante kann weg.
 * Vorher mit sond_stapel_sperrt() prüfen. */
gchar* sond_stapel_merkmal(const GPtrArray *punkte, const gchar *heute);

/* sortiert so, dass die Punkte einer Akte beisammenstehen (element-type SondStapelPunkt):
 * Akten mit Frist zuerst, die nächste oben; dann die übrigen, die am längsten liegende oben.
 * In einer Akte Fristen zuerst, sonst nach Datum. */
void sond_stapel_ordnen(GPtrArray *punkte);

G_END_DECLS

#endif
