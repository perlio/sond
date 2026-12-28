#include "sond_server_mail.h"

#include <string.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "../sond_mail.h"
#include "../sond_imap.h"
#include "../sond_log_and_error.h"

#define MAIL_MAX (50 * 1024 * 1024)

/* einmal beim Start gelesen, danach nur noch gelesen (auch aus den Sende-Threads) */
static SondSmtp smtp = { 0 };
static gchar *password_file = NULL;
static SondImap imap = { 0 };
static gchar *imap_password_file = NULL;

/* so viele der neuesten Mails zeigt der Posteingang */
#define INBOX_MAX 200

void sond_server_mail_config(GKeyFile *keyfile) {
	smtp.host = g_key_file_get_string(keyfile, "smtp", "host", NULL);
	smtp.port = g_key_file_get_integer(keyfile, "smtp", "port", NULL);
	smtp.security = g_key_file_get_string(keyfile, "smtp", "security", NULL);
	smtp.from = g_key_file_get_string(keyfile, "smtp", "from", NULL);
	smtp.user = g_key_file_get_string(keyfile, "smtp", "user", NULL);
	password_file = g_key_file_get_string(keyfile, "smtp", "password_file", NULL);
	if (!smtp.security)
		smtp.security = g_strdup("starttls");
	if (!smtp.port)
		smtp.port = g_strcmp0(smtp.security, "tls") == 0 ? 465 : 587;

	imap.host = g_key_file_get_string(keyfile, "imap", "host", NULL);
	imap.port = g_key_file_get_integer(keyfile, "imap", "port", NULL);
	imap.user = g_key_file_get_string(keyfile, "imap", "user", NULL);
	imap.trash = g_key_file_get_string(keyfile, "imap", "trash", NULL);
	imap_password_file = g_key_file_get_string(keyfile, "imap", "password_file", NULL);
	imap.tls = TRUE;
	if (!imap.port)
		imap.port = 993;
}

static void antwort(SoupServerMessage *msg, guint status, const gchar *key,
		JsonNode *wert) {
	JsonObject *obj = json_object_new();
	JsonNode *root = json_node_new(JSON_NODE_OBJECT);
	gchar *json = NULL;

	if (status == SOUP_STATUS_OK)
		json_object_set_boolean_member(obj, "success", TRUE);
	json_object_set_member(obj, key, wert);
	json_node_take_object(root, obj);
	json = json_to_string(root, FALSE);
	json_node_unref(root);
	soup_server_message_set_status(msg, status, NULL);
	soup_server_message_set_response(msg, "application/json", SOUP_MEMORY_TAKE,
			json, strlen(json));
}

static void fehler(SoupServerMessage *msg, guint status, const gchar *text) {
	JsonNode *wert = json_node_new(JSON_NODE_VALUE);

	json_node_set_string(wert, text);
	antwort(msg, status, "error", wert);
}

typedef struct {
	SoupServer *server;
	SoupServerMessage *msg;
	gchar **empfaenger;
	GBytes *nachricht;
	gchar *username;
} Auftrag;

static void auftrag_free(gpointer data) {
	Auftrag *a = data;

	g_object_unref(a->server);
	g_object_unref(a->msg);
	g_strfreev(a->empfaenger);
	g_bytes_unref(a->nachricht);
	g_free(a->username);
	g_free(a);
}

/* eigener Thread: der Mailserver darf die anderen Anfragen nicht aufhalten */
static void senden(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
	Auftrag *a = data;
	SondSmtp s = smtp;
	gchar *password = NULL;
	GError *error = NULL;

	if (password_file) {
		if (!g_file_get_contents(password_file, &password, NULL, &error)) {
			g_task_return_error(task, error);
			return;
		}
		g_strchomp(password);
		s.password = password;
	}
	if (sond_mail_senden(&s, (const gchar* const*) a->empfaenger, a->nachricht, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
	g_free(password);
}

static void gesendet(GObject *source, GAsyncResult *result, gpointer user_data) {
	Auftrag *a = g_task_get_task_data(G_TASK(result));
	GError *error = NULL;

	if (g_task_propagate_boolean(G_TASK(result), &error)) {
		gsize laenge = 0;
		const guchar *daten = g_bytes_get_data(a->nachricht, &laenge);
		gchar *kodiert = g_base64_encode(daten, laenge);
		JsonObject *obj = json_object_new();
		JsonNode *wert = json_node_new(JSON_NODE_OBJECT);

		LOG_INFO("E-Mail von '%s' an %u Empfänger gesendet\n", a->username,
				g_strv_length(a->empfaenger));
		/* die fertige Nachricht geht zurück, der Client legt sie in die Akte */
		json_object_set_string_member(obj, "message", kodiert);
		json_node_take_object(wert, obj);
		g_free(kodiert);
		antwort(a->msg, SOUP_STATUS_OK, "data", wert);
	} else {
		LOG_ERROR("E-Mail von '%s' nicht gesendet: %s\n", a->username, error->message);
		fehler(a->msg, SOUP_STATUS_BAD_GATEWAY, error->message);
		g_error_free(error);
	}
#if SOUP_CHECK_VERSION(3, 2, 0)
	soup_server_message_unpause(a->msg);
#else
	soup_server_unpause_message(a->server, a->msg);
#endif
}

/* "recipients" und "message" (base64) der Anfrage; FALSE: die Antwort ist gesetzt */
static gboolean anfrage_lesen(SoupServerMessage *msg, Auftrag *a) {
	SoupMessageBody *body = soup_server_message_get_request_body(msg);
	JsonParser *parser = json_parser_new();
	JsonObject *obj = NULL;
	const gchar *an = NULL, *kodiert = NULL;
	GBytes *roh = NULL;
	guchar *daten = NULL;
	gsize laenge = 0;
	GError *error = NULL;
	gboolean ok = FALSE;
	GPtrArray *alle = NULL;
	gchar **empfaenger = NULL;

	if (body->length <= 0 || body->length > MAIL_MAX
			|| !json_parser_load_from_data(parser, body->data, body->length, NULL)
			|| !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
		fehler(msg, SOUP_STATUS_BAD_REQUEST, "Anfrage fehlt oder ist zu groß");
		goto ende;
	}
	obj = json_node_get_object(json_parser_get_root(parser));
	an = json_object_get_string_member_with_default(obj, "recipients", "");
	kodiert = json_object_get_string_member_with_default(obj, "message", "");
	empfaenger = sond_mail_adressen(an, &error);
	if (!empfaenger || !kodiert[0]) {
		fehler(msg, SOUP_STATUS_BAD_REQUEST,
				error ? error->message : "Die Nachricht fehlt");
		g_clear_error(&error);
		goto ende;
	}
	daten = g_base64_decode(kodiert, &laenge);
	roh = g_bytes_new_take(daten, laenge);
	a->nachricht = sond_mail_absender(roh, smtp.from, &error);
	g_bytes_unref(roh);
	if (!a->nachricht) {
		fehler(msg, SOUP_STATUS_BAD_REQUEST, error->message);
		g_clear_error(&error);
		goto ende;
	}
	/* Blindkopie an die Kanzleiadresse */
	alle = g_ptr_array_new();
	for (guint i = 0; empfaenger[i]; i++)
		g_ptr_array_add(alle, g_strdup(empfaenger[i]));
	g_ptr_array_add(alle, g_strdup(smtp.from));
	g_ptr_array_add(alle, NULL);
	a->empfaenger = (gchar**) g_ptr_array_free(alle, FALSE);
	ok = TRUE;

ende:
	g_strfreev(empfaenger);
	g_object_unref(parser);

	return ok;
}

void sond_server_mail_handle(SoupServer *soup_server, SoupServerMessage *msg,
		const char *path, GHashTable *query, gpointer user_data) {
	SondServer *server = SOND_SERVER(user_data);
	const gchar *username = NULL;
	Auftrag *a = NULL;
	GTask *task = NULL;

	if (strcmp(soup_server_message_get_method(msg), "POST") != 0) {
		fehler(msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Only POST allowed");
		return;
	}
	if (!sond_server_check_authorization(server, msg, &username))
		return;
	if (!smtp.host || !smtp.from) {
		fehler(msg, SOUP_STATUS_SERVICE_UNAVAILABLE,
				"E-Mail ist nicht eingerichtet (Abschnitt [smtp] der Server-Konfiguration)");
		return;
	}
	a = g_new0(Auftrag, 1);
	if (!anfrage_lesen(msg, a)) {
		g_free(a);
		return;
	}
	a->server = g_object_ref(soup_server);
	a->msg = g_object_ref(msg);
	a->username = g_strdup(username);
#if SOUP_CHECK_VERSION(3, 2, 0)
	soup_server_message_pause(msg);
#else
	soup_server_pause_message(soup_server, msg);
#endif
	task = g_task_new(NULL, NULL, gesendet, NULL);
	g_task_set_task_data(task, a, auftrag_free);
	g_task_run_in_thread(task, senden);
	g_object_unref(task);
}

/* ---- Posteingang ------------------------------------------------------------------------- */

typedef enum { POST_LISTE, POST_HOLEN, POST_ENTFERNEN } PostArt;

typedef struct {
	SoupServer *server;
	SoupServerMessage *msg;
	PostArt art;
	guint32 uidvalidity, uid;
	gchar *username;
} Post;

static void post_free(gpointer data) {
	Post *p = data;

	g_object_unref(p->server);
	g_object_unref(p->msg);
	g_free(p->username);
	g_free(p);
}

static JsonNode* mail_liste(SondImapVerbindung *v, GError **error) {
	GPtrArray *mails = sond_imap_liste(v, INBOX_MAX, error);
	JsonObject *obj = NULL;
	JsonArray *liste = NULL;
	JsonNode *wert = NULL;

	if (!mails)
		return NULL;
	obj = json_object_new();
	liste = json_array_new();
	for (guint i = 0; i < mails->len; i++) {
		SondImapMail *m = g_ptr_array_index(mails, i);
		JsonObject *mail = json_object_new();
		g_autofree gchar *name = NULL, *adresse = NULL, *betreff = NULL, *datum = NULL;

		sond_mail_kopf(m->kopf, &name, &adresse, &betreff, &datum);
		json_object_set_int_member(mail, "uid", m->uid);
		json_object_set_string_member(mail, "name", name ? name : "");
		json_object_set_string_member(mail, "address", adresse ? adresse : "");
		json_object_set_string_member(mail, "subject", betreff ? betreff : "");
		json_object_set_string_member(mail, "date", datum ? datum : "");
		json_array_add_object_element(liste, mail);
	}
	g_ptr_array_unref(mails);
	json_object_set_int_member(obj, "uidvalidity", sond_imap_uidvalidity(v));
	json_object_set_array_member(obj, "mails", liste);
	wert = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(wert, obj);

	return wert;
}

static JsonNode* mail_ausfuehren(SondImapVerbindung *v, const Post *p, GError **error) {
	JsonObject *obj = NULL;
	JsonNode *wert = NULL;

	if (p->art == POST_LISTE)
		return mail_liste(v, error);
	/* die UID gilt nur zu ihrer UIDVALIDITY */
	if (p->uidvalidity != sond_imap_uidvalidity(v)) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Das Postfach hat sich geändert, bitte neu abrufen.");

		return NULL;
	}
	obj = json_object_new();
	if (p->art == POST_HOLEN) {
		GBytes *mail = sond_imap_holen(v, p->uid, error);
		g_autofree gchar *kodiert = NULL;
		gsize laenge = 0;
		const guchar *daten = NULL;

		if (!mail) {
			json_object_unref(obj);

			return NULL;
		}
		daten = g_bytes_get_data(mail, &laenge);
		kodiert = g_base64_encode(daten, laenge);
		json_object_set_string_member(obj, "message", kodiert);
		g_bytes_unref(mail);
	} else if (!sond_imap_entfernen(v, p->uid, error)) {
		json_object_unref(obj);

		return NULL;
	}
	wert = json_node_new(JSON_NODE_OBJECT);
	json_node_take_object(wert, obj);

	return wert;
}

static void post_thread(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
	Post *p = data;
	SondImap konto = imap;
	SondImapVerbindung *v = NULL;
	gchar *password = NULL;
	JsonNode *wert = NULL;
	GError *error = NULL;

	if (imap_password_file) {
		if (!g_file_get_contents(imap_password_file, &password, NULL, &error)) {
			g_task_return_error(task, error);
			return;
		}
		g_strchomp(password);
		konto.password = password;
	}
	v = sond_imap_oeffnen(&konto, &error);
	if (v)
		wert = mail_ausfuehren(v, p, &error);
	sond_imap_schliessen(v);
	g_free(password);
	if (wert)
		g_task_return_pointer(task, wert, (GDestroyNotify) json_node_unref);
	else
		g_task_return_error(task, error);
}

static void post_fertig(GObject *source, GAsyncResult *result, gpointer user_data) {
	Post *p = g_task_get_task_data(G_TASK(result));
	GError *error = NULL;
	JsonNode *wert = g_task_propagate_pointer(G_TASK(result), &error);

	if (wert) {
		if (p->art == POST_ENTFERNEN)
			LOG_INFO("'%s' hat die Mail %u in den Papierkorb gelegt\n", p->username, p->uid);
		antwort(p->msg, SOUP_STATUS_OK, "data", wert);
	} else {
		LOG_ERROR("Posteingang für '%s': %s\n", p->username, error->message);
		fehler(p->msg, SOUP_STATUS_BAD_GATEWAY, error->message);
		g_error_free(error);
	}
#if SOUP_CHECK_VERSION(3, 2, 0)
	soup_server_message_unpause(p->msg);
#else
	soup_server_unpause_message(p->server, p->msg);
#endif
}

/* GET /mail/inbox, GET /mail/message?uidvalidity=&uid=, POST /mail/delete?uidvalidity=&uid= */
void sond_server_mail_post_handle(SoupServer *soup_server, SoupServerMessage *msg,
		const char *path, GHashTable *query, gpointer user_data) {
	SondServer *server = SOND_SERVER(user_data);
	const gchar *username = NULL;
	const gchar *methode = soup_server_message_get_method(msg);
	const gchar *uid = query ? g_hash_table_lookup(query, "uid") : NULL;
	const gchar *gueltig = query ? g_hash_table_lookup(query, "uidvalidity") : NULL;
	Post *p = NULL;
	PostArt art;
	GTask *task = NULL;

	if (!g_strcmp0(path, "/mail/inbox"))
		art = POST_LISTE;
	else if (!g_strcmp0(path, "/mail/message"))
		art = POST_HOLEN;
	else
		art = POST_ENTFERNEN;
	if (strcmp(methode, art == POST_ENTFERNEN ? "POST" : "GET") != 0) {
		fehler(msg, SOUP_STATUS_METHOD_NOT_ALLOWED, "Falsche Methode");
		return;
	}
	if (!sond_server_check_authorization(server, msg, &username))
		return;
	if (!imap.host || !imap.user) {
		fehler(msg, SOUP_STATUS_SERVICE_UNAVAILABLE,
				"Das Postfach ist nicht eingerichtet (Abschnitt [imap] der Server-Konfiguration)");
		return;
	}
	if (art != POST_LISTE && (!uid || !gueltig)) {
		fehler(msg, SOUP_STATUS_BAD_REQUEST, "uid und uidvalidity fehlen");
		return;
	}
	p = g_new0(Post, 1);
	p->art = art;
	p->uid = uid ? (guint32) g_ascii_strtoull(uid, NULL, 10) : 0;
	p->uidvalidity = gueltig ? (guint32) g_ascii_strtoull(gueltig, NULL, 10) : 0;
	p->server = g_object_ref(soup_server);
	p->msg = g_object_ref(msg);
	p->username = g_strdup(username);
#if SOUP_CHECK_VERSION(3, 2, 0)
	soup_server_message_pause(msg);
#else
	soup_server_pause_message(soup_server, msg);
#endif
	task = g_task_new(NULL, NULL, post_fertig, NULL);
	g_task_set_task_data(task, p, post_free);
	g_task_run_in_thread(task, post_thread);
	g_object_unref(task);
}
