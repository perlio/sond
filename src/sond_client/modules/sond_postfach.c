/*
 sond (sond_postfach.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_postfach.h"

#include "../../sond_mail.h"

/* so viele der neuesten Mails */
#define MAILS_MAX 200

void sond_postfach_konto_kopieren(SondImap *ziel, const SondImap *quelle) {
	*ziel = *quelle;
	ziel->host = g_strdup(quelle->host);
	ziel->user = g_strdup(quelle->user);
	ziel->password = g_strdup(quelle->password);
	ziel->trash = g_strdup(quelle->trash);
}

void sond_postfach_konto_leeren(SondImap *konto) {
	g_clear_pointer(&konto->host, g_free);
	g_clear_pointer(&konto->user, g_free);
	g_clear_pointer(&konto->password, g_free);
	g_clear_pointer(&konto->trash, g_free);
}

static void mail_free(gpointer data) {
	SondPostMail *m = data;

	g_free(m->name);
	g_free(m->adresse);
	g_free(m->betreff);
	g_free(m->datum);
	g_free(m);
}

static void konto_free(gpointer data) {
	sond_postfach_konto_leeren(data);
	g_free(data);
}

static void liste_thread(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
	GError *error = NULL;
	SondImapVerbindung *v = sond_imap_oeffnen(data, &error);
	GPtrArray *roh = v ? sond_imap_liste(v, MAILS_MAX, &error) : NULL;
	GPtrArray *mails = NULL;

	if (roh) {
		mails = g_ptr_array_new_with_free_func(mail_free);
		for (guint i = 0; i < roh->len; i++) {
			SondImapMail *m = g_ptr_array_index(roh, i);
			SondPostMail *mail = g_new0(SondPostMail, 1);

			mail->uid = m->uid;
			mail->eingang = m->eingang;
			mail->uidvalidity = sond_imap_uidvalidity(v);
			sond_mail_kopf(m->kopf, &mail->name, &mail->adresse, &mail->betreff, &mail->datum);
			g_ptr_array_add(mails, mail);
		}
		g_ptr_array_unref(roh);
	}
	sond_imap_schliessen(v);
	if (mails)
		g_task_return_pointer(task, mails, (GDestroyNotify) g_ptr_array_unref);
	else
		g_task_return_error(task, error);
}

void sond_postfach_liste_async(const SondImap *konto, GAsyncReadyCallback callback,
		gpointer user_data) {
	GTask *task = g_task_new(NULL, NULL, callback, user_data);
	SondImap *kopie = g_new0(SondImap, 1);

	sond_postfach_konto_kopieren(kopie, konto);
	g_task_set_task_data(task, kopie, konto_free);
	g_task_run_in_thread(task, liste_thread);
	g_object_unref(task);
}

GPtrArray* sond_postfach_liste_finish(GAsyncResult *result, GError **error) {
	return g_task_propagate_pointer(G_TASK(result), error);
}

/* die UID gilt nur zu ihrer UIDVALIDITY */
static SondImapVerbindung* oeffnen(const SondImap *konto, guint32 uidvalidity, GError **error) {
	SondImapVerbindung *v = sond_imap_oeffnen(konto, error);

	if (v && sond_imap_uidvalidity(v) != uidvalidity) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Postfach hat sich geändert, bitte neu abrufen.");
		sond_imap_schliessen(v);

		return NULL;
	}

	return v;
}

GBytes* sond_postfach_holen(const SondImap *konto, guint32 uidvalidity, guint32 uid,
		GError **error) {
	SondImapVerbindung *v = oeffnen(konto, uidvalidity, error);
	GBytes *mail = v ? sond_imap_holen(v, uid, error) : NULL;

	sond_imap_schliessen(v);

	return mail;
}

gboolean sond_postfach_entfernen(const SondImap *konto, guint32 uidvalidity, guint32 uid,
		GError **error) {
	SondImapVerbindung *v = oeffnen(konto, uidvalidity, error);
	gboolean ok = v && sond_imap_entfernen(v, uid, error);

	sond_imap_schliessen(v);

	return ok;
}

gchar* sond_postfach_dateiname(const gchar *datum, const gchar *von, const gchar *betreff) {
	g_autofree gchar *roh = g_strdup_printf("%.10s %.40s - %.80s", datum, von,
			*betreff ? betreff : "ohne Betreff");
	g_autofree gchar *gueltig = g_utf8_make_valid(roh, -1);

	g_strdelimit(gueltig, "/\\:*?\"<>|\r\n\t", '_');

	return g_strconcat(g_strstrip(gueltig), ".eml", NULL);
}
