#include "sond_mail.h"

#include <string.h>
#include <gio/gio.h>
#include <gmime/gmime.h>
#include <curl/curl.h>

static void gmime_bereit(void) {
	static gsize bereit = 0;

	if (g_once_init_enter(&bereit)) {
		g_mime_init();
		g_once_init_leave(&bereit, 1);
	}
}

gchar** sond_mail_adressen(const gchar *liste, GError **error) {
	g_auto(GStrv) teile = g_strsplit_set(liste ? liste : "", ",;", -1);
	GPtrArray *adressen = g_ptr_array_new_with_free_func(g_free);

	for (guint i = 0; teile[i]; i++) {
		const gchar *a = g_strstrip(teile[i]);
		const gchar *at = strchr(a, '@');

		if (!a[0])
			continue;
		/* nur die reine Adresse: alles andere könnte Kopfzeilen einschleusen */
		if (!at || at == a || !at[1] || strchr(at + 1, '@') || strpbrk(a, " \t\r\n<>\"")) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Ungültige E-Mail-Adresse: %s", a);
			g_ptr_array_unref(adressen);

			return NULL;
		}
		g_ptr_array_add(adressen, g_strdup(a));
	}
	if (!adressen->len) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
				"Es ist keine E-Mail-Adresse angegeben.");
		g_ptr_array_unref(adressen);

		return NULL;
	}
	g_ptr_array_add(adressen, NULL);

	return (gchar**) g_ptr_array_free(adressen, FALSE);
}

static GBytes* schreiben(GMimeMessage *message) {
	GMimeStream *stream = g_mime_stream_mem_new();
	GMimeFormatOptions *options = g_mime_format_options_new();
	GByteArray *puffer = NULL;
	GBytes *bytes = NULL;

	g_mime_format_options_set_newline_format(options, GMIME_NEWLINE_FORMAT_DOS);
	g_mime_object_write_to_stream(GMIME_OBJECT(message), options, stream);
	puffer = g_mime_stream_mem_get_byte_array(GMIME_STREAM_MEM(stream));
	bytes = g_bytes_new(puffer->data, puffer->len);
	g_mime_format_options_free(options);
	g_object_unref(stream);

	return bytes;
}

static GMimeObject* anlage(const gchar *pfad, GError **error) {
	gchar *inhalt = NULL;
	gsize laenge = 0;
	g_autofree gchar *name = g_path_get_basename(pfad);
	g_autofree gchar *klein = g_ascii_strdown(name, -1);
	GMimePart *teil = NULL;
	GMimeStream *stream = NULL;
	GMimeDataWrapper *wrapper = NULL;

	if (!g_file_get_contents(pfad, &inhalt, &laenge, error))
		return NULL;
	teil = g_str_has_suffix(klein, ".pdf") ?
			g_mime_part_new_with_type("application", "pdf") :
			g_mime_part_new_with_type("application", "octet-stream");
	stream = g_mime_stream_mem_new_with_buffer(inhalt, laenge);
	wrapper = g_mime_data_wrapper_new_with_stream(stream, GMIME_CONTENT_ENCODING_BINARY);
	g_mime_part_set_content(teil, wrapper);
	g_mime_part_set_content_encoding(teil, GMIME_CONTENT_ENCODING_BASE64);
	g_mime_object_set_disposition(GMIME_OBJECT(teil), "attachment");
	g_mime_part_set_filename(teil, name);
	g_object_unref(wrapper);
	g_object_unref(stream);
	g_free(inhalt);

	return GMIME_OBJECT(teil);
}

static GBytes* bauen(const gchar *an, const gchar *betreff, const gchar *text,
		const gchar *const *dateien, gboolean ohne_an, GError **error) {
	g_auto(GStrv) adressen = NULL;
	GMimeMessage *message = NULL;
	GMimeMultipart *teile = NULL;
	GMimeTextPart *brief = NULL;
	GBytes *bytes = NULL;

	gmime_bereit();
	if (!ohne_an || (an && an[0])) {
		adressen = sond_mail_adressen(an, error);
		if (!adressen)
			return NULL;
	}
	message = g_mime_message_new(TRUE);
	for (guint i = 0; adressen && adressen[i]; i++)
		g_mime_message_add_mailbox(message, GMIME_ADDRESS_TYPE_TO, NULL, adressen[i]);
	g_mime_message_set_subject(message, betreff ? betreff : "", "utf-8");

	teile = g_mime_multipart_new_with_subtype("mixed");
	brief = g_mime_text_part_new_with_subtype("plain");
	g_mime_text_part_set_charset(brief, "utf-8");
	g_mime_text_part_set_text(brief, text ? text : "");
	g_mime_multipart_add(teile, GMIME_OBJECT(brief));
	g_object_unref(brief);

	for (guint i = 0; dateien && dateien[i]; i++) {
		GMimeObject *teil = anlage(dateien[i], error);

		if (!teil)
			goto ende;
		g_mime_multipart_add(teile, teil);
		g_object_unref(teil);
	}
	g_mime_message_set_mime_part(message, GMIME_OBJECT(teile));
	bytes = schreiben(message);

ende:
	g_object_unref(teile);
	g_object_unref(message);

	return bytes;
}

GBytes* sond_mail_bauen(const gchar *an, const gchar *betreff, const gchar *text,
		const gchar *const *dateien, GError **error) {
	return bauen(an, betreff, text, dateien, FALSE, error);
}

GBytes* sond_mail_entwurf(const gchar *an, const gchar *betreff, const gchar *text,
		GError **error) {
	return bauen(an, betreff, text, NULL, TRUE, error);
}

void sond_mail_lesen(GBytes *nachricht, gchar **an, gchar **betreff, gchar **text) {
	gsize laenge = 0;
	const gchar *daten = g_bytes_get_data(nachricht, &laenge);
	GMimeStream *stream = NULL;
	GMimeParser *parser = NULL;
	GMimeMessage *message = NULL;
	g_autofree gchar *adressen = sond_mail_an(nachricht, betreff);

	if (an)
		*an = g_strdup(adressen ? adressen : "");
	if (betreff && !*betreff)
		*betreff = g_strdup("");
	if (!text)
		return;
	*text = NULL;
	stream = g_mime_stream_mem_new_with_buffer(daten, laenge);
	parser = g_mime_parser_new_with_stream(stream);
	message = g_mime_parser_construct_message(parser, NULL);
	if (message) {
		GMimeObject *teil = g_mime_message_get_mime_part(message);

		if (GMIME_IS_MULTIPART(teil) && g_mime_multipart_get_count(GMIME_MULTIPART(teil)))
			teil = g_mime_multipart_get_part(GMIME_MULTIPART(teil), 0);
		if (GMIME_IS_TEXT_PART(teil)) {
			g_autofree gchar *roh = g_mime_text_part_get_text(GMIME_TEXT_PART(teil));
			g_auto(GStrv) zeilen = roh ? g_strsplit(roh, "\r", -1) : NULL;

			if (zeilen)
				*text = g_strjoinv(NULL, zeilen);
		}
		g_object_unref(message);
	}
	g_object_unref(parser);
	g_object_unref(stream);
	if (!*text)
		*text = g_strdup("");
}

GBytes* sond_mail_absender(GBytes *nachricht, const gchar *from, GError **error) {
	gsize laenge = 0;
	const gchar *daten = g_bytes_get_data(nachricht, &laenge);
	GMimeStream *stream = NULL;
	GMimeParser *parser = NULL;
	GMimeMessage *message = NULL;
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	const gchar *at = strchr(from, '@');
	g_autofree gchar *id = NULL;
	GBytes *bytes = NULL;

	gmime_bereit();
	stream = g_mime_stream_mem_new_with_buffer(daten, laenge);
	parser = g_mime_parser_new_with_stream(stream);
	message = g_mime_parser_construct_message(parser, NULL);
	g_object_unref(parser);
	g_object_unref(stream);
	if (!message) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
				"Die Nachricht ist nicht lesbar.");

		return NULL;
	}
	internet_address_list_clear(g_mime_message_get_from(message));
	g_mime_message_add_mailbox(message, GMIME_ADDRESS_TYPE_FROM, NULL, from);
	g_mime_message_set_date(message, jetzt);
	id = g_mime_utils_generate_message_id(at ? at + 1 : "localhost");
	g_mime_message_set_message_id(message, id);
	bytes = schreiben(message);
	g_object_unref(message);

	return bytes;
}

typedef struct {
	const gchar *daten;
	gsize rest;
} Quelle;

static size_t lesen(char *puffer, size_t groesse, size_t anzahl, void *data) {
	Quelle *q = data;
	gsize n = MIN(q->rest, groesse * anzahl);

	memcpy(puffer, q->daten, n);
	q->daten += n;
	q->rest -= n;

	return n;
}

gboolean sond_mail_senden(const SondSmtp *smtp, const gchar *const *empfaenger,
		GBytes *nachricht, GError **error) {
	gboolean tls = g_strcmp0(smtp->security, "tls") == 0;
	g_autofree gchar *url = g_strdup_printf("%s://%s:%d", tls ? "smtps" : "smtp",
			smtp->host, smtp->port);
	g_autofree gchar *von = g_strdup_printf("<%s>", smtp->from);
	gsize laenge = 0;
	Quelle quelle = { g_bytes_get_data(nachricht, &laenge), 0 };
	char meldung[CURL_ERROR_SIZE] = "";
	struct curl_slist *an = NULL;
	CURL *curl = curl_easy_init();
	CURLcode code;

	if (!curl) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "libcurl nicht verfügbar");

		return FALSE;
	}
	quelle.rest = laenge;
	for (guint i = 0; empfaenger[i]; i++) {
		g_autofree gchar *adresse = g_strdup_printf("<%s>", empfaenger[i]);

		an = curl_slist_append(an, adresse);
	}
	curl_easy_setopt(curl, CURLOPT_URL, url);
	/* nichts anderes als STARTTLS darf unverschlüsselt durchgehen */
	if (g_strcmp0(smtp->security, "none") != 0)
		curl_easy_setopt(curl, CURLOPT_USE_SSL, (long) CURLUSESSL_ALL);
	if (smtp->user && smtp->user[0]) {
		curl_easy_setopt(curl, CURLOPT_USERNAME, smtp->user);
		curl_easy_setopt(curl, CURLOPT_PASSWORD, smtp->password ? smtp->password : "");
	}
	curl_easy_setopt(curl, CURLOPT_MAIL_FROM, von);
	curl_easy_setopt(curl, CURLOPT_MAIL_RCPT, an);
	curl_easy_setopt(curl, CURLOPT_READFUNCTION, lesen);
	curl_easy_setopt(curl, CURLOPT_READDATA, &quelle);
	curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, meldung);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 120L);

	code = curl_easy_perform(curl);
	if (code != CURLE_OK)
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Mailserver: %s",
				meldung[0] ? meldung : curl_easy_strerror(code));
	curl_slist_free_all(an);
	curl_easy_cleanup(curl);

	return code == CURLE_OK;
}

gchar* sond_mail_an(GBytes *nachricht, gchar **betreff) {
	gsize laenge = 0;
	const gchar *daten = g_bytes_get_data(nachricht, &laenge);
	GMimeStream *stream = NULL;
	GMimeParser *parser = NULL;
	GMimeMessage *message = NULL;
	GString *an = g_string_new(NULL);

	gmime_bereit();
	if (betreff)
		*betreff = NULL;
	stream = g_mime_stream_mem_new_with_buffer(daten, laenge);
	parser = g_mime_parser_new_with_stream(stream);
	message = g_mime_parser_construct_message(parser, NULL);
	if (message) {
		InternetAddressList *liste = g_mime_message_get_addresses(message,
				GMIME_ADDRESS_TYPE_TO);

		for (int i = 0; i < internet_address_list_length(liste); i++) {
			InternetAddress *a = internet_address_list_get_address(liste, i);

			if (INTERNET_ADDRESS_IS_MAILBOX(a))
				g_string_append_printf(an, "%s%s", an->len ? ", " : "",
						internet_address_mailbox_get_addr(INTERNET_ADDRESS_MAILBOX(a)));
		}
		if (betreff)
			*betreff = g_strdup(g_mime_message_get_subject(message));
		g_object_unref(message);
	}
	g_object_unref(parser);
	g_object_unref(stream);

	return g_string_free(an, !an->len);
}

void sond_mail_kopf(GBytes *kopf, gchar **name, gchar **adresse, gchar **betreff,
		gchar **datum) {
	gsize laenge = 0;
	const gchar *daten = g_bytes_get_data(kopf, &laenge);
	GMimeStream *stream = NULL;
	GMimeParser *parser = NULL;
	GMimeMessage *message = NULL;

	gmime_bereit();
	*name = *adresse = *betreff = *datum = NULL;
	stream = g_mime_stream_mem_new_with_buffer(daten, laenge);
	parser = g_mime_parser_new_with_stream(stream);
	message = g_mime_parser_construct_message(parser, NULL);
	if (message) {
		InternetAddressList *von = g_mime_message_get_from(message);
		GDateTime *zeit = g_mime_message_get_date(message);
		InternetAddress *a = internet_address_list_length(von) > 0 ?
				internet_address_list_get_address(von, 0) : NULL;

		if (a) {
			*name = g_strdup(internet_address_get_name(a));
			if (INTERNET_ADDRESS_IS_MAILBOX(a))
				*adresse = g_strdup(internet_address_mailbox_get_addr(
						INTERNET_ADDRESS_MAILBOX(a)));
		}
		*betreff = g_strdup(g_mime_message_get_subject(message));
		if (zeit) {
			g_autoptr(GDateTime) lokal = g_date_time_to_local(zeit);

			*datum = g_date_time_format(lokal, "%Y-%m-%dT%H:%M");
		}
		g_object_unref(message);
	}
	g_object_unref(parser);
	g_object_unref(stream);
}
