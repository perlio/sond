/*
 sond (sond_server_ws.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_server_ws.h"

#include <json-glib/json-glib.h>

#include "../sond_log_and_error.h"

#define TOKEN "sond-token"
#define HALTEN_SEKUNDEN 30

struct _SondServerWs {
	SessionManager *sessions;
	GPtrArray *verbindungen;    /* SoupWebsocketConnection */
};

static void on_geschlossen(SoupWebsocketConnection *con, gpointer user_data) {
	SondServerWs *ws = user_data;

	g_ptr_array_remove(ws->verbindungen, con);
}

static void on_verbunden(SoupServer *soup_server, SoupServerMessage *msg, const char *path,
		SoupWebsocketConnection *con, gpointer user_data) {
	SondServerWs *ws = user_data;
	const gchar *auth = soup_message_headers_get_one(
			soup_server_message_get_request_headers(msg), "Authorization");

	/* ohne eigene Referenz wird die Verbindung gleich wieder geschlossen */
	if (!auth || !g_str_has_prefix(auth, "Bearer ") ||
			!session_manager_validate(ws->sessions, auth + 7, NULL))
		return;

	g_object_set_data_full(G_OBJECT(con), TOKEN, g_strdup(auth + 7), g_free);
	soup_websocket_connection_set_keepalive_interval(con, HALTEN_SEKUNDEN);
	g_signal_connect(con, "closed", G_CALLBACK(on_geschlossen), ws);
	g_ptr_array_add(ws->verbindungen, g_object_ref(con));
}

SondServerWs* sond_server_ws_new(SoupServer *soup_server, SessionManager *sessions) {
	SondServerWs *ws = g_new0(SondServerWs, 1);

	ws->sessions = sessions;
	ws->verbindungen = g_ptr_array_new_with_free_func(g_object_unref);
	soup_server_add_websocket_handler(soup_server, "/ws", NULL, NULL, on_verbunden, ws, NULL);

	return ws;
}

void sond_server_ws_free(SondServerWs *ws) {
	if (!ws)
		return;
	for (guint i = 0; i < ws->verbindungen->len; i++)
		g_signal_handlers_disconnect_by_data(g_ptr_array_index(ws->verbindungen, i), ws);
	g_ptr_array_unref(ws->verbindungen);
	g_free(ws);
}

static gchar* meldung(const gchar *art, const gchar *aktion, gint64 id, const gchar *label,
		gint64 quelle, gint64 ziel) {
	g_autoptr(JsonBuilder) b = json_builder_new();
	g_autoptr(JsonNode) wurzel = NULL;

	json_builder_begin_object(b);
	json_builder_set_member_name(b, "art");
	json_builder_add_string_value(b, art);
	json_builder_set_member_name(b, "aktion");
	json_builder_add_string_value(b, aktion);
	json_builder_set_member_name(b, "id");
	json_builder_add_int_value(b, id);
	json_builder_set_member_name(b, "label");
	json_builder_add_string_value(b, label ? label : "");
	json_builder_set_member_name(b, "quelle");
	json_builder_add_int_value(b, quelle);
	json_builder_set_member_name(b, "ziel");
	json_builder_add_int_value(b, ziel);
	json_builder_end_object(b);
	wurzel = json_builder_get_root(b);

	return json_to_string(wurzel, FALSE);
}

void sond_server_ws_melden(SondServerWs *ws, const gchar *art, const gchar *aktion, gint64 id,
		const gchar *label, gint64 quelle, gint64 ziel) {
	g_autofree gchar *text = NULL;

	if (!ws || !ws->verbindungen->len)
		return;
	text = meldung(art, aktion, id, label, quelle, ziel);
	for (guint i = ws->verbindungen->len; i > 0; i--) {
		SoupWebsocketConnection *con = g_ptr_array_index(ws->verbindungen, i - 1);

		if (soup_websocket_connection_get_state(con) != SOUP_WEBSOCKET_STATE_OPEN)
			continue;
		/* die Sitzung kann seit dem Verbinden abgelaufen oder abgemeldet sein */
		if (!session_manager_validate(ws->sessions, g_object_get_data(G_OBJECT(con), TOKEN),
				NULL))
			soup_websocket_connection_close(con, SOUP_WEBSOCKET_CLOSE_POLICY_VIOLATION,
					"Sitzung abgelaufen");
		else
			soup_websocket_connection_send_text(con, text);
	}
}
