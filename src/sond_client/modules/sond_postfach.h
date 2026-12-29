/*
 sond (sond_postfach.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_POSTFACH_H
#define SOND_POSTFACH_H

#include <gio/gio.h>

#include "../../sond_imap.h"

G_BEGIN_DECLS

/* Das Kanzleipostfach vom Arbeitsplatz aus */

typedef struct {
	guint32 uid, uidvalidity;
	gchar *name, *adresse, *betreff, *datum;    /* datum: "JJJJ-MM-TTTHH:MM" oder leer */
	gint64 eingang;                             /* im Postfach (Unix-Zeit), 0: unbekannt */
} SondPostMail;

/* kopiert @quelle samt Zeichenketten; leeren gibt sie frei */
void sond_postfach_konto_kopieren(SondImap *ziel, const SondImap *quelle);
void sond_postfach_konto_leeren(SondImap *konto);

/* die Mails (SondPostMail), älteste zuerst; läuft in einem eigenen Thread */
void sond_postfach_liste_async(const SondImap *konto, GAsyncReadyCallback callback,
		gpointer user_data);
GPtrArray* sond_postfach_liste_finish(GAsyncResult *result, GError **error);

/* beides blockiert */
GBytes* sond_postfach_holen(const SondImap *konto, guint32 uidvalidity, guint32 uid,
		GError **error);
gboolean sond_postfach_entfernen(const SondImap *konto, guint32 uidvalidity, guint32 uid,
		GError **error);

/* "2026-12-28 Müller - Betreff.eml" */
gchar* sond_postfach_dateiname(const gchar *datum, const gchar *von, const gchar *betreff);

G_END_DECLS

#endif /* SOND_POSTFACH_H */
