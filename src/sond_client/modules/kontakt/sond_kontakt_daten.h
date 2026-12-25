/*
 sond (sond_kontakt_daten.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#ifndef SOND_KONTAKT_DATEN_H
#define SOND_KONTAKT_DATEN_H

#include <gtk/gtk.h>
#include "../../sond_client.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"

G_BEGIN_DECLS

/* So viele Stufen "Teil von" werden verfolgt (Einheit -> Behörde -> Träger) */
#define KONTAKT_STUFEN 3

/* Geladene Kontakte mit ihren ausgehenden Kanten */
typedef struct _KontaktUmfeld KontaktUmfeld;

KontaktUmfeld* kontakt_umfeld_new(void);
void kontakt_umfeld_free(KontaktUmfeld *u);
void kontakt_umfeld_merken(KontaktUmfeld *u, SondGraphNode *node);

/* Ausgehende Kanten der Kontakte @ids laden, dann die der übergeordneten; @ids wird verbraucht */
gboolean kontakt_umfeld_laden(KontaktUmfeld *u, SondClient *client, GArray *ids, GError **error);

SondGraphNode* kontakt_knoten(const KontaktUmfeld *u, gint64 id);
/* (element-type SondClientEdgeNode), NULL ohne Kanten */
GPtrArray* kontakt_kanten(const KontaktUmfeld *u, gint64 id);
/* Der Kontakt und seine übergeordneten Kontakte, er selbst zuerst (g_array_unref) */
GArray* kontakt_kette(const KontaktUmfeld *u, gint64 id);

/* Eigenschaft als Text, "" wenn nicht vorhanden (g_free) */
gchar* kontakt_wert(SondGraphNode *node, const gchar *key);
gchar* kontakt_kante_wert(SondGraphEdge *edge, const gchar *key);
void kontakt_teil_anhaengen(GString *s, const gchar *trenner, const gchar *teil);

/* Beginnt ein Wort in @wert mit @eingabe (Groß/klein egal)? Mit '*' gilt die Eingabe als Muster ab
 * Feldanfang. Der Server sucht vorab mit "*eingabe*". */
gboolean kontakt_wortanfang(const gchar *wert, const gchar *eingabe);

gchar* kontakt_name(const KontaktUmfeld *u, GArray *ids);
gchar* kontakt_anschrift_text(SondGraphNode *anschrift);
/* Die Anschrift @wunsch, sonst die erste gültige des Kontakts, sonst die der übergeordneten */
SondGraphNode* kontakt_anschrift_suchen(const KontaktUmfeld *u, GArray *ids, gint64 wunsch);
typedef struct {
    gchar *bei;                 /* "", "c/o Name" oder die Organisation */
    SondGraphNode *anschrift;   /* gehört dem Umfeld */
} KontaktErreichbarkeit;

/* Alle Erreichbarkeiten des ersten Kontakts in der Reihenfolge von kontakt_anschriften() */
GPtrArray* kontakt_erreichbarkeiten(const KontaktUmfeld *u, GArray *ids, gint64 wunsch);

/* Alle Erreichbarkeiten des ersten Kontakts, je eine Zeile "Teil, Teil": seine gültigen Anschriften
 * (ohne eigene die geerbten) und die aller Kontakte, über die er erreichbar ist, mit deren Namen davor
 * (bei einer Person "c/o"). Die Anschrift @wunsch steht vorn. (element-type utf8), ggf. leer. */
GPtrArray* kontakt_anschriften(const KontaktUmfeld *u, GArray *ids, gint64 wunsch);
/* Dieselben, durch @trenner verbunden (g_free) */
gchar* kontakt_anschriften_text(const KontaktUmfeld *u, GArray *ids, gint64 wunsch, const gchar *trenner);
gchar* kontakt_nummer_text(const gchar *stamm, const gchar *durchwahl);
/* Nummern einer Verwendung ("telefon", "fax", "mobil"), geerbt, wenn der Kontakt keine hat */
GPtrArray* kontakt_nummern(const KontaktUmfeld *u, GArray *ids, const gchar *verwendung);
gchar* kontakt_email(const KontaktUmfeld *u, GArray *ids);

/* Kante ohne "bis" oder mit einem "bis" in der Zukunft */
gboolean kontakt_kante_aktiv(SondGraphEdge *edge);
/* Laufende Kanten "erreichbar über" (element-type SondClientEdgeNode, ohne Eigentum) */
GPtrArray* kontakt_taetigkeiten(const KontaktUmfeld *u, gint64 id);
/* Stammnummer der Kette für eine Verwendung, NULL ohne */
gchar* kontakt_stamm(const KontaktUmfeld *u, GArray *ids, const gchar *verwendung);
/* Die Durchwahlen an einer Kante "erreichbar über", mit dem Stamm des Arbeitgebers zusammengesetzt */
GPtrArray* kontakt_durchwahlen(const KontaktUmfeld *u, const SondClientEdgeNode *taetig, const gchar *verwendung);

G_END_DECLS

#endif
