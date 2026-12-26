#include "sond_server_mail.h"

#include <string.h>
#include <gio/gio.h>
#include <json-glib/json-glib.h>

#include "../sond_mail.h"
#include "../sond_log_and_error.h"

#define MAIL_MAX (50 * 1024 * 1024)

/* einmal beim Start gelesen, danach nur noch gelesen (auch aus den Sende-Threads) */
static SondSmtp smtp = { 0 };
static gchar *password_file = NULL;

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
