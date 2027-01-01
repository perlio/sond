/*
 sond (sond_rvg_konto.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_RVG_KONTO_H
#define SOND_RVG_KONTO_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

/* Die Rechnungen einer Akte. Eine gebuchte Rechnung wird nicht geändert, nur storniert. */
#define SOND_RECHNUNG_LABEL "Rechnung"
#define SOND_RECHNUNG_KANTE "Rechnung"    /* Akte -> Rechnung */

typedef struct {
	gint64 id;
	gchar *nummer;
	gchar *datum;               /* "JJJJ-MM-TT" */
	gchar *empfaenger;
	gint64 an_id;               /* Kontakt des Empfängers, 0 = keiner */
	gchar *eingaben;            /* JSON (sond_rvg_datei.h); NULL beim Storno */
	gchar *datei;               /* relativ zur Aktenbibliothek, mit "/" */
	gchar *bezug;               /* Stornorechnung: Nummer der stornierten */
	gchar *storniert;           /* Nummer der Stornorechnung */
	gchar *abgezogen;           /* Nummern der abgezogenen Rechnungen, je Zeile eine */
	gint64 netto, ust, durchlaufend;    /* was diese Rechnung berechnet, Cent */
	gint64 gebuehren;           /* laut Aufstellung, ohne Auslagen, vor den Abzügen (§ 58 RVG) */
	gint64 akonto;              /* abgezogene Zahlungen ohne Rechnung */
	gint ust_prozent;
} SondRechnung;

void sond_rechnung_free(SondRechnung *r);
gint64 sond_rechnung_brutto(const SondRechnung *r);

void sond_rechnung_in_knoten(const SondRechnung *r, SondGraphNode *node);
SondRechnung* sond_rechnung_aus_knoten(SondGraphNode *node);

/* weder Storno noch storniert */
gboolean sond_rechnung_abziehbar(const SondRechnung *r);

/* NULL, wenn @r storniert werden darf, sonst der Grund; @alle: die Rechnungen der Akte */
gchar* sond_rechnung_storno_hindernis(const SondRechnung *r, GPtrArray *alle);

/* die Nummern aller gebuchten Rechnungen ohne @ohne (nullable), sortiert: ändert sich, sobald
 * eine Rechnung oder ein Storno dazukommt */
gchar* sond_rechnung_stand(GPtrArray *alle, const gchar *ohne);

/* die Beträge eines Entwurfs, als Text am Dokument gespeichert; @stand: s. oben */
gchar* sond_rechnung_entwurf_text(const SondRechnung *r, const gchar *stand);
/* NULL bei unlesbarem Text */
SondRechnung* sond_rechnung_aus_entwurf(const gchar *text, gchar **stand);

/* Eine Zeile des Aktenkontos. Minus: uns steht etwas zu; Plus: Geld liegt bei uns. */
typedef struct {
	const SondRechnung *rechnung;       /* geborgt; NULL: keine Rechnung */
	gchar *datum;                       /* "JJJJ-MM-TT" */
	gchar *text;
	gint64 honorar, auslagen, fremdgeld;        /* Cent */
	gint64 folge;                       /* innerhalb eines Tages */
	gboolean grau;                      /* storniert oder Gegenbuchung */
} SondKontoZeile;

/* die Zeilen zu @rechnungen (element-type SondRechnung), älteste zuerst; eine Rechnung steht
 * mit Minus im Honorar, ein Storno mit Plus. Durchlaufende Posten stehen nicht darin: sie stehen
 * mit ihrer Zahlung unter Auslagen */
GPtrArray* sond_konto_zeilen(GPtrArray *rechnungen);
/* was von jeder Rechnung noch offen ist, ohne durchlaufende Posten; @offen hat Platz für alle.
 * Zahlungen auf eine gewählte Rechnung gehen dorthin, alles Übrige auf die älteste offene
 * (§ 366 Abs. 2 BGB) */
void sond_konto_offen(GPtrArray *rechnungen, GPtrArray *buchungen, GPtrArray *konten,
		gint64 *offen);
/* die Buchungen der Akte (SondBuchung) dazu, soweit ihr Gegenkonto (@konten) eine Spalte hat;
 * an den Rechnungen steht danach "bezahlt" oder was offen ist */
void sond_konto_buchungen(GPtrArray *zeilen, GPtrArray *buchungen, GPtrArray *konten);
void sond_konto_saldo(GPtrArray *zeilen, gint64 *honorar, gint64 *auslagen, gint64 *fremdgeld);

/* "+1.032,44", "-438,00", "0,00" (g_free) */
gchar* sond_konto_betrag_text(gint64 cent);

G_END_DECLS

#endif
