/*
 sond (sond_akten_kopie.h) - Akten, Beweisstücke, Unterlagen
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

/* Hält die lokale Aktenliste (sond_akten_db.h) auf dem Stand des Servers */

#ifndef SOND_AKTEN_KOPIE_H
#define SOND_AKTEN_KOPIE_H

#include "../sond_client.h"
#include "../sond_client_ereignisse.h"
#include "sond_akten.h"
#include "../../sond_graph/sond_graph_node.h"

G_BEGIN_DECLS

/* Nach jeder (neuen) Verbindung die ganze Liste, danach jede geänderte Akte. Freigeben mit
 * sond_ereignisse_free() */
SondEreignisse* sond_akten_kopie_starten(SondClient *client);

/* Eintrag zum Akten-Knoten; NULL ohne gültige Registernummer */
SondAkteEintrag* sond_akten_kopie_eintrag(SondGraphNode *node);

/* den Stand dieses Knotens in die Liste schreiben */
void sond_akten_kopie_merken(SondGraphNode *node);

void sond_akten_kopie_vergessen(gint64 id);

G_END_DECLS

#endif
