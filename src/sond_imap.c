/*
 sond (sond_imap.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_imap.h"

#include <stdio.h>

#include <string.h>
#include <gio/gio.h>

#define LITERAL_MAX (60 * 1024 * 1024)
#define ZEITGRENZE 60

struct _SondImapVerbindung {
	GSocketConnection *socket;
	GDataInputStream *ein;
	GOutputStream *aus;
	guint nummer;
	guint32 uidvalidity;
	gchar *trash;
};

/* eine Antwortzeile des Servers; Literale stehen getrennt vom Text */
typedef struct {
	GString *text;
	GPtrArray *literale;    /* GBytes */
} Antwort;

void sond_imap_mail_free(SondImapMail *mail) {
	if (!mail)
		return;
	g_clear_pointer(&mail->kopf, g_bytes_unref);
	g_free(mail);
}

static void antwort_free(gpointer data) {
	Antwort *a = data;

	g_string_free(a->text, TRUE);
	g_ptr_array_unref(a->literale);
	g_free(a);
}

/* Länge des Literals "{n}" am Zeilenende, sonst -1 */
static gint64 literal_laenge(const gchar *zeile) {
	gsize len = strlen(zeile);
	const gchar *auf = NULL;
	gchar *ende = NULL;
	guint64 n = 0;

	if (!len || zeile[len - 1] != '}' || !(auf = strrchr(zeile, '{')))
		return -1;
	n = g_ascii_strtoull(auf + 1, &ende, 10);

	return ende != auf + 1 && *ende == '}' && !ende[1] ? (gint64) n : -1;
}

static gchar* zeile_lesen(SondImapVerbindung *v, GError **error) {
	gsize laenge = 0;
	gchar *zeile = g_data_input_stream_read_line(v->ein, &laenge, NULL, error);

	if (!zeile && error && !*error)
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED,
				"Der Mailserver hat die Verbindung beendet.");

	return zeile;
}

static Antwort* antwort_lesen(SondImapVerbindung *v, GError **error) {
	Antwort *a = g_new0(Antwort, 1);

	a->text = g_string_new(NULL);
	a->literale = g_ptr_array_new_with_free_func((GDestroyNotify) g_bytes_unref);
	for (;;) {
		g_autofree gchar *zeile = zeile_lesen(v, error);
		gint64 n = 0;
		guchar *daten = NULL;
		gsize gelesen = 0;

		if (!zeile)
			break;
		g_string_append(a->text, zeile);
		n = literal_laenge(zeile);
		if (n < 0)
			return a;
		if (n > LITERAL_MAX) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Die Mail ist zu groß.");
			break;
		}
		daten = g_malloc(n + 1);
		if (!g_input_stream_read_all(G_INPUT_STREAM(v->ein), daten, n, &gelesen, NULL, error)
				|| gelesen != (gsize) n) {
			if (error && !*error)
				g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED,
						"Der Mailserver hat die Verbindung beendet.");
			g_free(daten);
			break;
		}
		g_ptr_array_add(a->literale, g_bytes_new_take(daten, n));
		g_string_append_c(a->text, ' ');
	}
	antwort_free(a);

	return NULL;
}

static gboolean schreiben(SondImapVerbindung *v, const gchar *daten, GError **error) {
	return g_output_stream_write_all(v->aus, daten, strlen(daten), NULL, NULL, error);
}

/*
 * Befehl senden und bis zu seiner Statuszeile lesen. @literal (nullable) wird als letztes
 * Argument nachgereicht, sobald der Server "+" meldet. @antworten (nullable) sammelt die
 * unmarkierten Antworten.
 */
static gboolean befehl(SondImapVerbindung *v, const gchar *text, const gchar *literal,
		GPtrArray **antworten, GError **error) {
	g_autofree gchar *marke = g_strdup_printf("s%u", ++v->nummer);
	g_autofree gchar *zeile = literal ?
			g_strdup_printf("%s %s {%" G_GSIZE_FORMAT "}\r\n", marke, text, strlen(literal)) :
			g_strdup_printf("%s %s\r\n", marke, text);
	GPtrArray *liste = g_ptr_array_new_with_free_func(antwort_free);

	if (!schreiben(v, zeile, error))
		goto fehler;
	for (;;) {
		Antwort *a = antwort_lesen(v, error);
		const gchar *s = NULL;

		if (!a)
			goto fehler;
		s = a->text->str;
		if (s[0] == '+' && literal) {
			antwort_free(a);
			if (!schreiben(v, literal, error) || !schreiben(v, "\r\n", error))
				goto fehler;
			literal = NULL;
			continue;
		}
		if (g_str_has_prefix(s, marke) && s[strlen(marke)] == ' ') {
			gboolean ok = g_ascii_strncasecmp(s + strlen(marke) + 1, "OK", 2) == 0;

			if (!ok)
				g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Mailserver: %s",
						s + strlen(marke) + 1);
			antwort_free(a);
			if (!ok)
				goto fehler;
			break;
		}
		g_ptr_array_add(liste, a);
	}
	if (antworten)
		*antworten = liste;
	else
		g_ptr_array_unref(liste);

	return TRUE;

fehler:
	g_ptr_array_unref(liste);

	return FALSE;
}

/* als "..." für einen Befehl */
static gchar* zitiert(const gchar *s) {
	GString *z = g_string_new("\"");

	for (; *s; s++) {
		if (*s == '\r' || *s == '\n')
			continue;
		if (*s == '"' || *s == '\\')
			g_string_append_c(z, '\\');
		g_string_append_c(z, *s);
	}
	g_string_append_c(z, '"');

	return g_string_free(z, FALSE);
}

void sond_imap_schliessen(SondImapVerbindung *v) {
	if (!v)
		return;
	if (v->socket) {
		befehl(v, "LOGOUT", NULL, NULL, NULL);
		g_io_stream_close(G_IO_STREAM(v->socket), NULL, NULL);
	}
	g_clear_object(&v->ein);
	g_clear_object(&v->socket);
	g_free(v->trash);
	g_free(v);
}

SondImapVerbindung* sond_imap_oeffnen(const SondImap *konto, GError **error) {
	SondImapVerbindung *v = g_new0(SondImapVerbindung, 1);
	g_autoptr(GSocketClient) client = g_socket_client_new();
	g_autofree gchar *gruss = NULL, *user = NULL, *login = NULL;
	GPtrArray *antworten = NULL;

	g_socket_client_set_timeout(client, ZEITGRENZE);
	g_socket_client_set_tls(client, konto->tls);
	v->socket = g_socket_client_connect_to_host(client, konto->host, konto->port, NULL, error);
	if (!v->socket)
		goto fehler;
	v->ein = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(v->socket)));
	g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(v->ein), FALSE);
	g_data_input_stream_set_newline_type(v->ein, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
	v->aus = g_io_stream_get_output_stream(G_IO_STREAM(v->socket));
	v->trash = g_strdup(konto->trash ? konto->trash : "Trash");

	gruss = zeile_lesen(v, error);
	if (!gruss)
		goto fehler;
	if (!g_str_has_prefix(gruss, "* OK")) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Mailserver: %s", gruss);
		goto fehler;
	}
	/* das Passwort als Literal: es darf jedes Zeichen enthalten */
	user = zitiert(konto->user ? konto->user : "");
	login = g_strconcat("LOGIN ", user, NULL);
	if (!befehl(v, login, konto->password ? konto->password : "", NULL, error))
		goto fehler;
	if (!befehl(v, "SELECT INBOX", NULL, &antworten, error))
		goto fehler;
	for (guint i = 0; i < antworten->len; i++) {
		Antwort *a = g_ptr_array_index(antworten, i);
		const gchar *s = strstr(a->text->str, "[UIDVALIDITY ");

		if (s)
			v->uidvalidity = (guint32) g_ascii_strtoull(s + strlen("[UIDVALIDITY "), NULL, 10);
	}
	g_ptr_array_unref(antworten);

	return v;

fehler:
	/* ohne LOGOUT: die Verbindung steht nicht */
	g_clear_object(&v->socket);
	sond_imap_schliessen(v);

	return NULL;
}

guint32 sond_imap_uidvalidity(const SondImapVerbindung *v) {
	return v->uidvalidity;
}

/* die Zahl nach @name im Text einer FETCH-Antwort, 0 wenn es sie nicht gibt */
static guint64 wert(const gchar *text, const gchar *name) {
	const gchar *s = strstr(text, name);

	while (s && s != text && s[-1] != ' ' && s[-1] != '(')
		s = strstr(s + 1, name);

	return s ? g_ascii_strtoull(s + strlen(name), NULL, 10) : 0;
}

/* INTERNALDATE "17-Jul-2026 02:44:25 +0200" als Unix-Zeit, 0 wenn nicht lesbar */
static gint64 eingang(const gchar *text) {
	static const gchar *const monate[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul",
			"Aug", "Sep", "Oct", "Nov", "Dec" };
	const gchar *s = strstr(text, "INTERNALDATE \"");
	gint tag = 0, jahr = 0, stunde = 0, minute = 0, sekunde = 0;
	gchar monat[4] = { 0 }, zone[6] = { 0 };

	if (!s || sscanf(s + strlen("INTERNALDATE \""), "%d-%3s-%d %d:%d:%d %5[+0-9-]", &tag, monat,
			&jahr, &stunde, &minute, &sekunde, zone) != 7)
		return 0;
	for (guint i = 0; i < G_N_ELEMENTS(monate); i++)
		if (g_ascii_strcasecmp(monat, monate[i]) == 0) {
			g_autoptr(GTimeZone) z = g_time_zone_new_identifier(zone);
			g_autoptr(GDateTime) zeit = z ? g_date_time_new(z, jahr, i + 1, tag, stunde,
					minute, sekunde) : NULL;

			return zeit ? g_date_time_to_unix(zeit) : 0;
		}

	return 0;
}

static gint nach_uid(gconstpointer a, gconstpointer b) {
	guint32 x = *(const guint32*) a, y = *(const guint32*) b;

	return x < y ? -1 : x > y;
}

GPtrArray* sond_imap_liste(SondImapVerbindung *v, guint max, GError **error) {
	GPtrArray *antworten = NULL, *mails = NULL;
	g_autoptr(GArray) uids = g_array_new(FALSE, FALSE, sizeof(guint32));
	g_autoptr(GString) menge = g_string_new(NULL);
	g_autofree gchar *text = NULL;

	if (!befehl(v, "UID SEARCH UNDELETED", NULL, &antworten, error))
		return NULL;
	for (guint i = 0; i < antworten->len; i++) {
		Antwort *a = g_ptr_array_index(antworten, i);
		g_auto(GStrv) teile = NULL;

		if (!g_str_has_prefix(a->text->str, "* SEARCH "))
			continue;
		teile = g_strsplit(a->text->str + strlen("* SEARCH "), " ", -1);
		for (guint k = 0; teile[k]; k++) {
			guint32 uid = (guint32) g_ascii_strtoull(teile[k], NULL, 10);

			if (uid)
				g_array_append_val(uids, uid);
		}
	}
	g_ptr_array_unref(antworten);
	g_array_sort(uids, nach_uid);

	mails = g_ptr_array_new_with_free_func((GDestroyNotify) sond_imap_mail_free);
	for (guint i = uids->len > max ? uids->len - max : 0; i < uids->len; i++)
		g_string_append_printf(menge, "%s%u", menge->len ? "," : "",
				g_array_index(uids, guint32, i));
	if (!menge->len)
		return mails;

	text = g_strdup_printf("UID FETCH %s (UID RFC822.SIZE INTERNALDATE BODY.PEEK[HEADER.FIELDS "
			"(FROM SUBJECT DATE)])", menge->str);
	if (!befehl(v, text, NULL, &antworten, error)) {
		g_ptr_array_unref(mails);

		return NULL;
	}
	for (guint i = 0; i < antworten->len; i++) {
		Antwort *a = g_ptr_array_index(antworten, i);
		SondImapMail *mail = NULL;
		guint32 uid = (guint32) wert(a->text->str, "UID ");

		if (!uid || !a->literale->len || !strstr(a->text->str, " FETCH "))
			continue;
		mail = g_new0(SondImapMail, 1);
		mail->uid = uid;
		mail->groesse = wert(a->text->str, "RFC822.SIZE ");
		mail->eingang = eingang(a->text->str);
		mail->kopf = g_bytes_ref(g_ptr_array_index(a->literale, 0));
		g_ptr_array_add(mails, mail);
	}
	g_ptr_array_unref(antworten);

	return mails;
}

GBytes* sond_imap_holen(SondImapVerbindung *v, guint32 uid, GError **error) {
	g_autofree gchar *text = g_strdup_printf("UID FETCH %u (BODY.PEEK[])", uid);
	GPtrArray *antworten = NULL;
	GBytes *mail = NULL;

	if (!befehl(v, text, NULL, &antworten, error))
		return NULL;
	for (guint i = 0; !mail && i < antworten->len; i++) {
		Antwort *a = g_ptr_array_index(antworten, i);

		if (a->literale->len && strstr(a->text->str, " FETCH "))
			mail = g_bytes_ref(g_ptr_array_index(a->literale, 0));
	}
	g_ptr_array_unref(antworten);
	if (!mail)
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				"Die Mail ist nicht mehr im Posteingang.");

	return mail;
}

/* der als Papierkorb gekennzeichnete Ordner, sonst der konfigurierte */
static gchar* papierkorb(SondImapVerbindung *v) {
	GPtrArray *antworten = NULL;
	gchar *name = NULL;

	if (befehl(v, "LIST \"\" \"*\"", NULL, &antworten, NULL)) {
		for (guint i = 0; !name && i < antworten->len; i++) {
			const gchar *s = ((Antwort*) g_ptr_array_index(antworten, i))->text->str;
			const gchar *ende = s + strlen(s), *anfang = NULL;

			if (!strstr(s, "\\Trash"))
				continue;
			/* * LIST (\Trash) "/" "Name"  oder  ... "/" Name */
			if (ende > s && ende[-1] == '"') {
				for (anfang = ende - 2; anfang > s && *anfang != '"'; anfang--)
					;
				name = g_strndup(anfang + 1, ende - anfang - 2);
			} else if ((anfang = strrchr(s, ' ')))
				name = g_strdup(anfang + 1);
		}
		g_ptr_array_unref(antworten);
	}

	return name ? name : g_strdup(v->trash);
}

gboolean sond_imap_entfernen(SondImapVerbindung *v, guint32 uid, GError **error) {
	g_autofree gchar *ordner = papierkorb(v);
	g_autofree gchar *ziel = zitiert(ordner);
	g_autofree gchar *move = g_strdup_printf("UID MOVE %u %s", uid, ziel);
	g_autofree gchar *copy = g_strdup_printf("UID COPY %u %s", uid, ziel);
	g_autofree gchar *store = g_strdup_printf("UID STORE %u +FLAGS.SILENT (\\Deleted)", uid);
	g_autofree gchar *expunge = g_strdup_printf("UID EXPUNGE %u", uid);

	if (befehl(v, move, NULL, NULL, NULL))
		return TRUE;
	/* ohne MOVE: erst die Kopie, nur dann als gelöscht kennzeichnen */
	if (!befehl(v, copy, NULL, NULL, error) || !befehl(v, store, NULL, NULL, error))
		return FALSE;
	/* kennt der Server UID EXPUNGE nicht, bleibt sie gekennzeichnet; ein EXPUNGE ohne UID
	 * nähme auch anderes mit */
	befehl(v, expunge, NULL, NULL, NULL);

	return TRUE;
}
