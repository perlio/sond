/*
 sond (sond_client_ereignisse.h) - Akten, Beweisstücke, Unterlagen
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

/* Änderungsmeldungen des Servers über den WebSocket "/ws". Solange angemeldet, wird die Verbindung
 * gehalten und nach einem Abbruch neu aufgebaut. */

#ifndef SOND_CLIENT_EREIGNISSE_H
#define SOND_CLIENT_EREIGNISSE_H

#include "sond_client.h"

G_BEGIN_DECLS

typedef struct {
	const gchar *art;       /* "node" oder "edge" */
	const gchar *aktion;    /* "save" oder "delete" */
	const gchar *label;     /* "" beim Löschen */
	gint64 id, quelle, ziel;
} SondEreignis;

/* @ereignis NULL: (neu) verbunden, Meldungen können gefehlt haben */
typedef void (*SondEreignisFunc)(const SondEreignis *ereignis, gpointer user_data);

typedef struct _SondEreignisse SondEreignisse;

SondEreignisse* sond_ereignisse_new(SondClient *client, SondEreignisFunc func, gpointer user_data);
void sond_ereignisse_free(SondEreignisse *e);

G_END_DECLS

#endif
