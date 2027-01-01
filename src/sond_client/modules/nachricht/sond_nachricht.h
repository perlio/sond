/*
 sond (sond_nachricht.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

/* Nachrichten zwischen Sachbearbeitern: Knoten "Nachricht", Kante "NachrichtVon" zum Absender und
 * je Empfänger eine Kante "NachrichtAn"; "gelesen" steht an dieser. Ohne GTK und Server. */

#ifndef SOND_NACHRICHT_H
#define SOND_NACHRICHT_H

#include <glib.h>

#include "../../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

#define SOND_NACHRICHT_LABEL "Nachricht"
#define SOND_NACHRICHT_AN "NachrichtAn"
#define SOND_NACHRICHT_VON "NachrichtVon"
#define SOND_NACHRICHT_GELESEN "gelesen"

#define SOND_NACHRICHT_ALLE "Alle"
#define SOND_NACHRICHT_ANWAELTE "Anwälte"
#define SOND_NACHRICHT_SEKRETARIAT "Sekretariat"

typedef struct {
	gchar *kuerzel;
	gboolean sekretariat;
} SondNachrichtSb;

typedef struct {
	gint64 id;
	gchar *text;
	gchar *von;             /* Kürzel */
	gchar *an;              /* Kürzel oder Gruppe */
	gchar *zeit;            /* "JJJJ-MM-TTTHH:MM:SS" */
	gchar *az;              /* Aktenzeichen, NULL ohne Akte */
	gint64 akte_id;
	gint64 kante_id;        /* eigene Kante "NachrichtAn", 0 bei eigenen Nachrichten */
	gboolean ungelesen;
} SondNachricht;

void sond_nachricht_free(SondNachricht *n);

gboolean sond_nachricht_ist_gruppe(const gchar *an);

/* zu welchem Gespräch die Nachricht für @ich gehört: Gruppe oder Kürzel des Gegenübers */
const gchar* sond_nachricht_gespraech(const SondNachricht *n, const gchar *ich);

/* Kürzel (g_free), die eine Nachricht an @an bekommen; @sb: SondNachrichtSb; nie @ich selbst */
GPtrArray* sond_nachricht_empfaenger(const gchar *an, const GPtrArray *sb, const gchar *ich);

void sond_nachricht_in_knoten(const SondNachricht *n, SondGraphNode *node);
SondNachricht* sond_nachricht_aus_knoten(SondGraphNode *node);

/* für g_ptr_array_sort: älteste zuerst */
gint sond_nachricht_vergleichen(gconstpointer a, gconstpointer b);

/* ungelesene in @gespraech, mit NULL alle */
guint sond_nachricht_ungelesen(const GPtrArray *nachrichten, const gchar *ich,
		const gchar *gespraech);

/* "14:32" für heute, sonst "31.12. 14:32", aus anderen Jahren mit Jahr (g_free) */
gchar* sond_nachricht_zeit_text(const gchar *zeit, const gchar *heute);

G_END_DECLS

#endif
