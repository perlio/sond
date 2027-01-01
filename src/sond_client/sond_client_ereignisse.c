/*
 sond (sond_client_ereignisse.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_client_ereignisse.h"

#include <json-glib/json-glib.h>

#define NACHSEHEN_SEKUNDEN 5

/* die eine Verbindung eines Clients; hängt an ihm, solange es Abnehmer gibt */
typedef struct {
	SondClient *client;
	GPtrArray *abnehmer;        /* SondEreignisse */
	SoupSession *session;       /* eigene: ohne Zeitgrenze der Anfragen */
	SoupWebsocketConnection *con;
	GCancellable *abbruch;      /* gesetzt, solange verbunden wird */
	guint quelle;
} Leitung;

struct _SondEreignisse {
	Leitung *leitung;
	SondEreignisFunc func;
	gpointer user_data;
};

#define LEITUNG "sond-ereignisse"

static void verteilen(Leitung *l, const SondEreignis *ereignis) {
	for (guint i = 0; i < l->abnehmer->len; i++) {
		SondEreignisse *e = g_ptr_array_index(l->abnehmer, i);

		e->func(ereignis, e->user_data);
	}
}

static void on_nachricht(SoupWebsocketConnection *con, gint typ, GBytes *bytes,
		gpointer user_data) {
	Leitung *l = user_data;
	g_autoptr(JsonParser) parser = json_parser_new();
	gsize laenge = 0;
	const gchar *daten = g_bytes_get_data(bytes, &laenge);
	JsonNode *wurzel = NULL;
	JsonObject *o = NULL;
	SondEreignis ereignis = { 0 };

	if (typ != SOUP_WEBSOCKET_DATA_TEXT ||
			!json_parser_load_from_data(parser, daten, laenge, NULL))
		return;
	wurzel = json_parser_get_root(parser);
	if (!wurzel || !JSON_NODE_HOLDS_OBJECT(wurzel))
		return;
	o = json_node_get_object(wurzel);
	ereignis.art = json_object_get_string_member_with_default(o, "art", "");
	ereignis.aktion = json_object_get_string_member_with_default(o, "aktion", "");
	ereignis.label = json_object_get_string_member_with_default(o, "label", "");
	ereignis.id = json_object_get_int_member_with_default(o, "id", 0);
	ereignis.quelle = json_object_get_int_member_with_default(o, "quelle", 0);
	ereignis.ziel = json_object_get_int_member_with_default(o, "ziel", 0);
	verteilen(l, &ereignis);
}

static void trennen(Leitung *l) {
	if (l->abbruch) {
		g_cancellable_cancel(l->abbruch);
		g_clear_object(&l->abbruch);
	}
	if (l->con) {
		g_signal_handlers_disconnect_by_data(l->con, l);
		if (soup_websocket_connection_get_state(l->con) == SOUP_WEBSOCKET_STATE_OPEN)
			soup_websocket_connection_close(l->con, SOUP_WEBSOCKET_CLOSE_NORMAL, NULL);
		g_clear_object(&l->con);
	}
}

static void on_geschlossen(SoupWebsocketConnection *con, gpointer user_data) {
	trennen(user_data);     /* der Zeitgeber verbindet neu */
}

static void on_verbunden(GObject *quelle, GAsyncResult *ergebnis, gpointer user_data) {
	g_autoptr(GError) error = NULL;
	SoupWebsocketConnection *con = soup_session_websocket_connect_finish(SOUP_SESSION(quelle),
			ergebnis, &error);
	Leitung *l = user_data;

	/* abgebrochen: @l kann schon freigegeben sein */
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	g_clear_object(&l->abbruch);
	if (!con)
		return;             /* z.B. älterer Server: später wieder versuchen */
	l->con = con;
	soup_websocket_connection_set_keepalive_interval(con, 30);
	soup_websocket_connection_set_max_incoming_payload_size(con, 64 * 1024);
	g_signal_connect(con, "message", G_CALLBACK(on_nachricht), l);
	g_signal_connect(con, "closed", G_CALLBACK(on_geschlossen), l);
	verteilen(l, NULL);
}

static void pruefen(Leitung *l) {
	g_autoptr(SoupMessage) msg = NULL;

	if (!sond_client_is_logged_in(l->client) || sond_client_ist_ohne_verbindung(l->client)) {
		trennen(l);

		return;
	}
	if (l->con || l->abbruch)
		return;
	msg = sond_client_websocket_anfrage(l->client, "/ws");
	if (!msg)
		return;
	l->abbruch = g_cancellable_new();
	soup_session_websocket_connect_async(l->session, msg, NULL, NULL, G_PRIORITY_DEFAULT,
			l->abbruch, on_verbunden, l);
}

static gboolean nachsehen(gpointer user_data) {
	pruefen(user_data);

	return G_SOURCE_CONTINUE;
}

static void on_zustand(SondClient *client, gpointer user_data) {
	pruefen(user_data);
}

SondEreignisse* sond_ereignisse_new(SondClient *client, SondEreignisFunc func, gpointer user_data) {
	Leitung *l = g_object_get_data(G_OBJECT(client), LEITUNG);
	SondEreignisse *e = g_new0(SondEreignisse, 1);

	if (!l) {
		l = g_new0(Leitung, 1);
		l->client = g_object_ref(client);
		l->abnehmer = g_ptr_array_new();
		l->session = soup_session_new();
		l->quelle = g_timeout_add_seconds(NACHSEHEN_SEKUNDEN, nachsehen, l);
		g_signal_connect(client, "zustand", G_CALLBACK(on_zustand), l);
		g_object_set_data(G_OBJECT(client), LEITUNG, l);
	}
	e->leitung = l;
	e->func = func;
	e->user_data = user_data;
	g_ptr_array_add(l->abnehmer, e);
	pruefen(l);

	return e;
}

void sond_ereignisse_free(SondEreignisse *e) {
	Leitung *l = NULL;

	if (!e)
		return;
	l = e->leitung;
	g_ptr_array_remove(l->abnehmer, e);
	g_free(e);
	if (l->abnehmer->len)
		return;
	g_object_set_data(G_OBJECT(l->client), LEITUNG, NULL);
	g_signal_handlers_disconnect_by_data(l->client, l);
	g_clear_handle_id(&l->quelle, g_source_remove);
	trennen(l);
	g_object_unref(l->session);
	g_ptr_array_unref(l->abnehmer);
	g_object_unref(l->client);
	g_free(l);
}
