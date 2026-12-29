/*
 sond (sond_imap.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_IMAP_H
#define SOND_IMAP_H

#include <glib.h>

G_BEGIN_DECLS

/* Kleiner IMAP-Zugriff auf den Posteingang, nur GIO. Lesen lässt die Mails ungelesen. */

typedef struct {
	gchar *host;
	gint port;
	gboolean tls;           /* TLS ab dem Verbindungsaufbau (Port 993); FALSE nur für Tests */
	gchar *user;
	gchar *password;
	gchar *trash;           /* Papierkorb, falls der Server keinen als solchen kennzeichnet */
} SondImap;

typedef struct {
	guint32 uid;
	guint64 groesse;
	gint64 eingang;         /* im Postfach eingegangen (Unix-Zeit), 0: unbekannt */
	GBytes *kopf;           /* die Kopfzeilen From, Subject, Date */
} SondImapMail;

typedef struct _SondImapVerbindung SondImapVerbindung;

void sond_imap_mail_free(SondImapMail *mail);

/* anmelden und den Posteingang öffnen */
SondImapVerbindung* sond_imap_oeffnen(const SondImap *konto, GError **error);
void sond_imap_schliessen(SondImapVerbindung *v);

/* gilt für die UIDs; ändert er sich, meinen sie etwas anderes */
guint32 sond_imap_uidvalidity(const SondImapVerbindung *v);

/* die neuesten höchstens @max Mails (SondImapMail), älteste zuerst */
GPtrArray* sond_imap_liste(SondImapVerbindung *v, guint max, GError **error);

/* die ganze Mail */
GBytes* sond_imap_holen(SondImapVerbindung *v, guint32 uid, GError **error);

/* in den Papierkorb */
gboolean sond_imap_entfernen(SondImapVerbindung *v, guint32 uid, GError **error);

G_END_DECLS

#endif /* SOND_IMAP_H */
