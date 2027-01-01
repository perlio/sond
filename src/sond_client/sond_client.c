/*
 sond (sond_client.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#include "sond_client.h"
#include "../sond_log_and_error.h"
#include "../sond_graph/sond_graph_db.h"
#include "../sond_graph/sond_graph_node.h"
#include "modules/sond_import.h"

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>

struct _SondClient {
    GObject parent_instance;
    
    /* Konfiguration */
    gchar *server_url;
    
    /* Authentifizierung */
    gchar *session_token;  /* Session-Token vom Server */
    gchar *seafile_token; /* Seafile Auth-Token für user */
    gchar *username;       /* Seafile-Username */
    gchar *client_id;      /* Instanz-ID (UUID pro Prozess) - Lock-Identitaet */
    gchar *seafile_url;    /* Seafile-Server URL */
    gchar *seadrive_root;  /* Konfiguration [seadrive] root (optional) */
    SondImap imap;         /* Konfiguration [imap] (optional), Kanzleipostfach */
    gchar *zond_exe;       /* Konfiguration [zond] exe (optional) */

    /* Zuletzt verwendete RegNr (während Laufzeit) */
    guint last_regnr_lfd;
    guint last_regnr_year;
    gboolean has_last_regnr;

    /* Aktuell im Aktenmodul angezeigte Akte (Vorschlag fuer andere Module) */
    guint current_akte_lfd;
    guint current_akte_year;
    gboolean has_current_akte;

    /* Auth-Callback */
    void (*auth_failed_callback)(SondClient *client, gpointer user_data);
    gpointer auth_failed_user_data;
    
    /* >0: ein Timer arbeitet, kein Anmeldedialog (s. sond_client_hintergrund_beginn) */
    gint hintergrund;

    /* Anmeldefenster offen / dort "Ohne Verbindung arbeiten" gewählt */
    gboolean anmeldung_laeuft, ohne_verbindung;
    /* die letzte Anfrage blieb ohne Antwort; dann wird regelmäßig nachgefragt */
    gboolean keine_verbindung;
    guint pruef_quelle;
    SoupSession *pruef_session;
    /* Anfragen, die auf dem Server etwas geändert haben oder haben können */
    guint aenderungen;
    /* Kennung ist fest: nach der ersten Anmeldung die eigenen Sperren freigeben */
    gboolean freigeben;

    /* Lazy-Login Callback */
    gboolean (*login_callback)(SondClient *client, gpointer user_data);
    gpointer login_callback_user_data;
    
    /* HTTP-Client */
    SoupSession *session;

    /* Node-IDs, die wir aktuell selbst gesperrt halten (Keys: heap-allokierte
     * gint64*, Values: ungenutzt). Dient dazu, beim Entsperren nur dann beim
     * Server nachzufragen, wenn wir den Lock wirklich halten (s.
     * sond_client_unlock_node). */
    GHashTable *held_locks;

    /* TRUE sobald einmal erfolgreich eingeloggt wurde (erster Login ODER
     * stiller Re-Login nach 401) - steuert, ob beim naechsten Login noch die
     * "gib alte Locks frei"-Anfrage geschickt wird (nur beim allerersten
     * Login dieses Prozesslaufs, s. sond_client_set_auth()). */
};

G_DEFINE_TYPE(SondClient, sond_client, G_TYPE_OBJECT)

#define ANFRAGE_SEKUNDEN 30

/* ========================================================================
 * SondClientError - Fehlerdomaene mit Zusatzdaten (fehlende IDs, Lock-Inhaber)
 * ======================================================================== */

typedef struct {
    GArray *missing_ids;   /* gint64, nur bei GONE */
    gchar *locked_by;      /* nur bei LOCK_NOT_HELD */
    gchar *locked_at;      /* nur bei LOCK_NOT_HELD */
} SondClientErrorPrivate;

static void sond_client_error_private_init(SondClientErrorPrivate *priv) {
    priv->missing_ids = NULL;
    priv->locked_by = NULL;
    priv->locked_at = NULL;
}

static void sond_client_error_private_copy(const SondClientErrorPrivate *src,
                                           SondClientErrorPrivate *dest) {
    dest->missing_ids = src->missing_ids ? g_array_ref(src->missing_ids) : NULL;
    dest->locked_by = g_strdup(src->locked_by);
    dest->locked_at = g_strdup(src->locked_at);
}

static void sond_client_error_private_clear(SondClientErrorPrivate *priv) {
    if (priv->missing_ids) g_array_unref(priv->missing_ids);
    g_free(priv->locked_by);
    g_free(priv->locked_at);
    priv->missing_ids = NULL;
    priv->locked_by = NULL;
    priv->locked_at = NULL;
}

G_DEFINE_EXTENDED_ERROR(SondClientError, sond_client_error)

gboolean sond_client_error_is_conflict(const GError *error) {
    return error && error->domain == SOND_CLIENT_ERROR &&
           (error->code == SOND_CLIENT_ERROR_LOCK_NOT_HELD ||
            error->code == SOND_CLIENT_ERROR_GONE);
}

const GArray* sond_client_error_get_missing_ids(const GError *error) {
    g_return_val_if_fail(error && error->domain == SOND_CLIENT_ERROR, NULL);
    return sond_client_error_get_private(error)->missing_ids;
}

const gchar* sond_client_error_get_locked_by(const GError *error) {
    g_return_val_if_fail(error && error->domain == SOND_CLIENT_ERROR, NULL);
    return sond_client_error_get_private(error)->locked_by;
}

const gchar* sond_client_error_get_locked_at(const GError *error) {
    g_return_val_if_fail(error && error->domain == SOND_CLIENT_ERROR, NULL);
    return sond_client_error_get_private(error)->locked_at;
}

/**
 * set_write_error:
 *
 * Wertet eine Nicht-200-Antwort eines schreibenden Knoten-Endpunkts
 * (save/delete) aus. Enthaelt sie einen "code" (LOCK_NOT_HELD/GONE), wird ein
 * SOND_CLIENT_ERROR mit benutzerlesbarer Meldung und Zusatzdaten erzeugt,
 * sonst ein allgemeiner Fehler mit dem Servertext.
 *
 * Returns: der gesetzte #SondClientErrorCode
 */
static SondClientErrorCode set_write_error(guint status, GBytes *response, GError **error) {
    gsize len = 0;
    const gchar *data = response ? g_bytes_get_data(response, &len) : NULL;

    const gchar *code_str = NULL;
    const gchar *server_msg = NULL;
    const gchar *locked_by = NULL;
    const gchar *locked_at = NULL;
    JsonArray *missing = NULL;

    JsonParser *parser = json_parser_new();
    JsonObject *obj = NULL;
    if (data && json_parser_load_from_data(parser, data, len, NULL)) {
        JsonNode *root = json_parser_get_root(parser);
        if (root && JSON_NODE_HOLDS_OBJECT(root)) {
            obj = json_node_get_object(root);
        }
    }

    if (obj) {
        if (json_object_has_member(obj, "code"))
            code_str = json_object_get_string_member(obj, "code");
        if (json_object_has_member(obj, "error"))
            server_msg = json_object_get_string_member(obj, "error");
        if (json_object_has_member(obj, "locked_by"))
            locked_by = json_object_get_string_member(obj, "locked_by");
        if (json_object_has_member(obj, "locked_at"))
            locked_at = json_object_get_string_member(obj, "locked_at");
        if (json_object_has_member(obj, "missing_ids"))
            missing = json_object_get_array_member(obj, "missing_ids");
    }

    SondClientErrorCode code = SOND_CLIENT_ERROR_FAILED;
    if (status == 409 && code_str) {
        if (g_strcmp0(code_str, "LOCK_NOT_HELD") == 0) code = SOND_CLIENT_ERROR_LOCK_NOT_HELD;
        else if (g_strcmp0(code_str, "GONE") == 0) code = SOND_CLIENT_ERROR_GONE;
    }

    if (code == SOND_CLIENT_ERROR_FAILED) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Server returned status %u%s%s", status,
                   server_msg ? ": " : "", server_msg ? server_msg : "");
        g_object_unref(parser);
        return code;
    }

    gchar *msg = NULL;
    switch (code) {
        case SOND_CLIENT_ERROR_LOCK_NOT_HELD:
            if (locked_by && *locked_by) {
                msg = g_strdup_printf(
                    "Der Datensatz ist inzwischen von '%s' gesperrt (z.B. weil Ihre "
                    "Sperre gebrochen wurde). Ihre Aenderungen wurden nicht gespeichert.",
                    locked_by);
            } else {
                msg = g_strdup("Sie halten die Sperre auf den Datensatz nicht (mehr). "
                               "Ihre Aenderungen wurden nicht gespeichert.");
            }
            break;
        default:
            msg = g_strdup("Der Datensatz (oder ein damit verknuepfter Eintrag) wurde "
                           "zwischenzeitlich geloescht.");
            break;
    }

    if (error) {
        GError *e = g_error_new_literal(SOND_CLIENT_ERROR, code, msg);
        SondClientErrorPrivate *priv = sond_client_error_get_private(e);
        if (code == SOND_CLIENT_ERROR_LOCK_NOT_HELD) {
            priv->locked_by = g_strdup(locked_by);
            priv->locked_at = g_strdup(locked_at);
        } else if (code == SOND_CLIENT_ERROR_GONE && missing) {
            priv->missing_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
            for (guint i = 0; i < json_array_get_length(missing); i++) {
                gint64 id = json_array_get_int_element(missing, i);
                g_array_append_val(priv->missing_ids, id);
            }
        }
        g_propagate_error(error, e);
    }

    g_free(msg);
    g_object_unref(parser);
    return code;
}

static void sond_client_finalize(GObject *object) {
    SondClient *self = SOND_CLIENT(object);

    g_clear_handle_id(&self->pruef_quelle, g_source_remove);
    g_clear_object(&self->pruef_session);

    if (self->held_locks) {
        g_hash_table_destroy(self->held_locks);
    }

    g_free(self->server_url);
    g_free(self->session_token);
    g_free(self->seafile_token);
    g_free(self->username);
    g_free(self->client_id);
    g_free(self->seafile_url);
    g_free(self->seadrive_root);
    g_free(self->imap.host);
    g_free(self->imap.user);
    g_free(self->imap.password);
    g_free(self->imap.trash);
    g_free(self->zond_exe);

    if (self->session) {
        g_object_unref(self->session);
    }

    G_OBJECT_CLASS(sond_client_parent_class)->finalize(object);
}

enum {
    SIGNAL_NODE_CONFLICT,
    SIGNAL_ZUSTAND,
    N_SIGNALS
};
static guint client_signals[N_SIGNALS] = { 0 };

static void sond_client_class_init(SondClientClass *klass) {
    GObjectClass *object_class = G_OBJECT_CLASS(klass);
    object_class->finalize = sond_client_finalize;

    /* "node-conflict": node_id, code (SondClientErrorCode), locked_by, locked_at */
    client_signals[SIGNAL_NODE_CONFLICT] =
        g_signal_new("node-conflict",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0, NULL, NULL, NULL,
                     G_TYPE_NONE, 4,
                     G_TYPE_INT64, G_TYPE_UINT, G_TYPE_STRING, G_TYPE_STRING);

    /* "zustand": Anmeldung oder "ohne Verbindung" hat sich geändert */
    client_signals[SIGNAL_ZUSTAND] =
        g_signal_new("zustand",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0, NULL, NULL, NULL,
                     G_TYPE_NONE, 0);
}

static void sond_client_init(SondClient *self) {
    self->server_url = NULL;
    self->session = NULL;
    self->session_token = NULL;
    self->username = NULL;
    /* Instanz-ID: bleibt ueber Re-Logins/Session-Timeouts stabil, unterscheidet
     * aber zwei Prozesse (auch desselben Users, auch auf verschiedenen Rechnern) */
    self->client_id = g_uuid_string_random();
    self->auth_failed_callback = NULL;
    self->auth_failed_user_data = NULL;
    self->login_callback = NULL;
    self->login_callback_user_data = NULL;

    /* Letzte RegNr initialisieren */
    self->last_regnr_lfd = 0;
    self->last_regnr_year = 0;
    self->has_last_regnr = FALSE;

    /* Eigene Locks */
    self->held_locks = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
}

static gboolean sond_client_load_config(SondClient *client,
                                        const gchar *config_file,
                                        GError **error) {
    GKeyFile *keyfile = g_key_file_new();
    
    if (!g_key_file_load_from_file(keyfile, config_file,
                                    G_KEY_FILE_NONE, error)) {
        g_key_file_free(keyfile);
        return FALSE;
    }
    
    /* Vollständige Adresse, auch https hinter einem Reverse-Proxy */
    gchar *url = g_key_file_get_string(keyfile, "server", "url", NULL);

    if (url == NULL || (!g_str_has_prefix(g_strstrip(url), "http://") && !g_str_has_prefix(url, "https://"))) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Invalid server configuration: [server] url=http://host:port or https://... expected");
        g_free(url);
        g_key_file_free(keyfile);
        return FALSE;
    }
    /* Die Pfade werden mit führendem "/" angehängt */
    for (gsize len = strlen(url); len > 0 && url[len - 1] == '/'; len--)
        url[len - 1] = '\0';
    client->server_url = url;

    /* SeaDrive-Wurzel (optional): Konto-Verzeichnis von SeaDrive. Ohne Angabe
     * wird sie beim Import automatisch ermittelt. */
    client->seadrive_root = g_key_file_get_string(keyfile, "seadrive", "root", NULL);
    if (client->seadrive_root && !*client->seadrive_root) {
        g_free(client->seadrive_root);
        client->seadrive_root = NULL;
    }

    /* zond-Programm (optional): ohne Angabe wird zond.exe neben dem Client und
     * im Suchpfad gesucht */
    client->zond_exe = g_key_file_get_string(keyfile, "zond", "exe", NULL);
    if (client->zond_exe && !*client->zond_exe) {
        g_free(client->zond_exe);
        client->zond_exe = NULL;
    }

    /* Kanzleipostfach (optional); das Passwort unverändert, auch mit "\" */
    client->imap.host = g_key_file_get_string(keyfile, "imap", "host", NULL);
    client->imap.port = g_key_file_get_integer(keyfile, "imap", "port", NULL);
    client->imap.user = g_key_file_get_string(keyfile, "imap", "user", NULL);
    client->imap.password = g_key_file_get_value(keyfile, "imap", "password", NULL);
    client->imap.trash = g_key_file_get_string(keyfile, "imap", "trash", NULL);
    client->imap.tls = TRUE;
    if (!client->imap.port)
        client->imap.port = 993;

    g_key_file_free(keyfile);
    return TRUE;
}

SondClient* sond_client_new(const gchar *config_file, GError **error) {
    SondClient *client = g_object_new(SOND_TYPE_CLIENT, NULL);

    if (!sond_client_load_config(client, config_file, error)) {
        g_object_unref(client);
        return NULL;
    }

    client->session = soup_session_new();
    soup_session_set_timeout(client->session, ANFRAGE_SEKUNDEN);

    return client;
}

const gchar* sond_client_get_server_url(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->server_url;
}

static void add_auth_header(SondClient *client, SoupMessage *msg);

SoupMessage* sond_client_websocket_anfrage(SondClient *client, const gchar *pfad) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);

    if (!client->session_token || client->ohne_verbindung)
        return NULL;

    g_autofree gchar *url = g_strdup_printf("%s%s", client->server_url, pfad);
    SoupMessage *msg = soup_message_new("GET", url);

    if (msg)
        add_auth_header(client, msg);

    return msg;
}

const gchar* sond_client_get_seafile_url(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->seafile_url;
}

const gchar* sond_client_get_user_id(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->username;
}

gboolean sond_client_is_logged_in(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    return client->session_token != NULL && client->username != NULL;
}

const gchar* sond_client_get_user_token(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->seafile_token;
}

static GBytes* graph_anfrage(SondClient *client, const gchar *methode, const gchar *pfad,
        const gchar *body, GError **error);

/* was unter der Kennung dieses Rechners noch gesperrt ist, stammt aus einem früheren Lauf */
static void eigene_sperren_freigeben(SondClient *client) {
    GError *error = NULL;
    GBytes *antwort = graph_anfrage(client, "POST", "/node/unlock_mine", "{}", &error);

    if (!antwort) {
        LOG_WARN("Alte Sperren nicht freigegeben: %s\n", error ? error->message : "unbekannt");
        g_clear_error(&error);

        return;
    }
    g_bytes_unref(antwort);
}

void sond_client_set_auth(SondClient *client,
                          const gchar *username,
                          const gchar *session_token,
						  const gchar *seafile_token,
						  const gchar *seafile_url) {
    g_return_if_fail(SOND_IS_CLIENT(client));

    g_free(client->username);
    g_free(client->session_token);
    g_free(client->seafile_token);
    g_free(client->seafile_url);

    client->username = g_strdup(username);
    client->session_token = g_strdup(session_token);
    client->seafile_token = g_strdup(seafile_token);
    client->seafile_url = g_strdup(seafile_url);

    /* nur beim ersten Mal: später hält dieser Prozess selbst Sperren */
    if (client->freigeben && client->session_token) {
        client->freigeben = FALSE;
        eigene_sperren_freigeben(client);
    }
}

void sond_client_set_kennung(SondClient *client, const gchar *kennung) {
    g_return_if_fail(SOND_IS_CLIENT(client));

    if (!kennung || !kennung[0])
        return;
    g_free(client->client_id);
    client->client_id = g_strdup(kennung);
    client->freigeben = TRUE;
}

void sond_client_set_auth_failed_callback(SondClient *client,
                                          void (*callback)(SondClient*, gpointer),
                                          gpointer user_data) {
    g_return_if_fail(SOND_IS_CLIENT(client));
    
    client->auth_failed_callback = callback;
    client->auth_failed_user_data = user_data;
}

void sond_client_set_login_callback(SondClient *client,
                                    gboolean (*callback)(SondClient*, gpointer),
                                    gpointer user_data) {
    g_return_if_fail(SOND_IS_CLIENT(client));
    
    client->login_callback = callback;
    client->login_callback_user_data = user_data;
}

/* ========================================================================
 * Verbindung zum Server: hier laufen alle Anfragen durch
 * ======================================================================== */

#define PRUEFEN_ALLE 15
#define PRUEFEN_SEKUNDEN 5

static void verbindung_setzen(SondClient *client, gboolean da);

static gboolean anmelden(SondClient *client);
static void add_auth_header(SondClient *client, SoupMessage *msg);

static void on_geprueft(GObject *quelle, GAsyncResult *ergebnis, gpointer user_data) {
    g_autoptr(SondClient) client = user_data;
    GBytes *antwort = soup_session_send_and_read_finish(SOUP_SESSION(quelle), ergebnis, NULL);
    SoupMessage *msg = soup_session_get_async_result_message(SOUP_SESSION(quelle), ergebnis);
    guint status = msg ? soup_message_get_status(msg) : 0;
    const gchar *token = msg ? g_object_get_data(G_OBJECT(msg), "token") : NULL;
    gboolean abgelaufen = FALSE;

    if (!antwort || (status >= 502 && status <= 504)) {
        g_clear_pointer(&antwort, g_bytes_unref);
        return;
    }
    g_bytes_unref(antwort);

    /* die Sitzung hat den Ausfall nicht überlebt (Neustart des Servers, Ruhezeit) */
    abgelaufen = status == 401 && token && !g_strcmp0(token, client->session_token);
    if (abgelaufen) {
        g_clear_pointer(&client->session_token, g_free);
        g_clear_pointer(&client->username, g_free);
    }
    verbindung_setzen(client, TRUE);
    if (abgelaufen && client->login_callback)
        anmelden(client);
}

void sond_client_verbindung_pruefen(SondClient *client) {
    g_return_if_fail(SOND_IS_CLIENT(client));

    /* mit der Sitzung gefragt: so zeigt sich zugleich, ob sie noch gilt */
    g_autofree gchar *url = g_strdup_printf("%s/auth/validate", client->server_url);
    SoupMessage *msg = soup_message_new("GET", url);

    if (!msg)
        return;
    if (!client->pruef_session) {
        client->pruef_session = soup_session_new();
        soup_session_set_timeout(client->pruef_session, PRUEFEN_SEKUNDEN);
    }
    add_auth_header(client, msg);
    if (client->session_token)
        g_object_set_data_full(G_OBJECT(msg), "token", g_strdup(client->session_token), g_free);
    soup_session_send_and_read_async(client->pruef_session, msg, G_PRIORITY_DEFAULT, NULL,
            on_geprueft, g_object_ref(client));
    g_object_unref(msg);
}

static gboolean nachfragen(gpointer data) {
    sond_client_verbindung_pruefen(data);

    return G_SOURCE_CONTINUE;
}

static void verbindung_setzen(SondClient *client, gboolean da) {
    if (client->keine_verbindung == !da)
        return;
    client->keine_verbindung = !da;
    if (!da)
        client->pruef_quelle = g_timeout_add_seconds(PRUEFEN_ALLE, nachfragen, client);
    else
        g_clear_handle_id(&client->pruef_quelle, g_source_remove);
    g_signal_emit(client, client_signals[SIGNAL_ZUSTAND], 0);
}

gboolean sond_client_ist_verbunden(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);

    return !client->keine_verbindung;
}

guint sond_client_get_aenderungen(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), 0);

    return client->aenderungen;
}

static void on_gesendet(SoupMessage *msg, gpointer user_data) {
    *(gboolean*) user_data = TRUE;
}

/* ändert die Anfrage etwas auf dem Server? Sperren und Suchen tun das nicht */
static gboolean aendert(SoupMessage *msg) {
    const gchar *pfad = g_uri_get_path(soup_message_get_uri(msg));

    return g_strcmp0(soup_message_get_method(msg), "GET") &&
            !strstr(pfad, "/node/search") && !strstr(pfad, "/node/lock") &&
            !strstr(pfad, "/node/unlock");
}

/* die Meldung, die der Nutzer statt der der Netzbibliothek sieht.
 * @gesendet: die Anfrage kann beim Server angekommen sein */
static void meldung_setzen(SoupMessage *msg, gboolean gesendet, GError **error) {
    gboolean mail = strstr(g_uri_get_path(soup_message_get_uri(msg)), "/mail/") != NULL;
    const gchar *text = "Keine Verbindung zum Server.";

    if (aendert(msg)) {
        if (!gesendet)
            text = mail ? "Keine Verbindung zum Server. Nicht gesendet."
                    : "Keine Verbindung zum Server. Nicht gespeichert.";
        else
            text = mail ? "Der Server hat nicht geantwortet. Ob die E-Mail gesendet wurde, "
                    "ist unklar – bitte prüfen."
                    : "Der Server hat nicht geantwortet. Ob gespeichert wurde, ist unklar – "
                    "bitte prüfen.";
    }
    g_clear_error(error);
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED, text);
}

/* Antwort eines Proxys, hinter dem der Server fehlt: wie keine Antwort */
static gboolean antwort_fehlt(SoupMessage *msg) {
    guint status = soup_message_get_status(msg);

    return status >= 502 && status <= 504;
}

static GBytes* senden(SondClient *client, SoupMessage *msg, GError **error) {
    gboolean gesendet = FALSE;
    gulong id = g_signal_connect(msg, "wrote-headers", G_CALLBACK(on_gesendet), &gesendet);
    GBytes *antwort = soup_session_send_and_read(client->session, msg, NULL, error);

    g_signal_handler_disconnect(msg, id);
    if (antwort && antwort_fehlt(msg)) {
        gesendet = soup_message_get_status(msg) == 504;
        g_clear_pointer(&antwort, g_bytes_unref);
    }
    if (aendert(msg) && (antwort ? soup_message_get_status(msg) == 200 : gesendet))
        client->aenderungen++;
    if (!antwort)
        meldung_setzen(msg, gesendet, error);
    verbindung_setzen(client, antwort != NULL);

    return antwort;
}

/**
 * notify_node_conflict:
 *
 * Wertet einen von set_write_error() erzeugten Fehler aus und meldet einen
 * Konflikt, der den Knoten selbst betrifft, per Signal "node-conflict"
 * (s. sond_client.h). GONE nur, wenn der Knoten selbst fehlt - fehlt nur ein
 * verknuepfter Knoten, bekommt das ausschliesslich der Aufrufer ueber den Fehler.
 * Wird der Lock dadurch hinfaellig (LOCK_NOT_HELD/GONE), wird er aus held_locks entfernt.
 */
static void notify_node_conflict(SondClient *client, gint64 node_id, const GError *werr) {
    if (!sond_client_error_is_conflict(werr)) {
        return;
    }

    if (werr->code == SOND_CLIENT_ERROR_GONE) {
        const GArray *missing = sond_client_error_get_missing_ids(werr);
        gboolean self_gone = FALSE;
        for (guint i = 0; missing && i < missing->len; i++) {
            if (g_array_index(missing, gint64, i) == node_id) {
                self_gone = TRUE;
            }
        }
        if (!self_gone) {
            return;
        }
    }

    if (werr->code == SOND_CLIENT_ERROR_LOCK_NOT_HELD || werr->code == SOND_CLIENT_ERROR_GONE) {
        g_hash_table_remove(client->held_locks, &node_id);
    }

    g_signal_emit(client, client_signals[SIGNAL_NODE_CONFLICT], 0,
                  node_id, (guint)werr->code,
                  werr->code == SOND_CLIENT_ERROR_LOCK_NOT_HELD ?
                      sond_client_error_get_locked_by(werr) : NULL,
                  werr->code == SOND_CLIENT_ERROR_LOCK_NOT_HELD ?
                      sond_client_error_get_locked_at(werr) : NULL);
}

static void add_auth_header(SondClient *client, SoupMessage *msg) {
    /* Instanz-ID bei JEDER Anfrage: der Server prueft damit vor schreibenden
     * Zugriffen generisch, ob ein fremder Lock besteht. */
    if (client->client_id) {
        soup_message_headers_append(soup_message_get_request_headers(msg),
                                    "X-Sond-Client-Id", client->client_id);
    }

    if (client->session_token) {
        gchar *auth_value = g_strdup_printf("Bearer %s", client->session_token);
        soup_message_headers_append(soup_message_get_request_headers(msg),
                                    "Authorization", auth_value);
        g_free(auth_value);
    }
}

/* Fragt nach der Anmeldung. Wird dort "Ohne Verbindung arbeiten" gewählt, scheitern alle
 * weiteren Anfragen ohne Fenster, bis sond_client_verbinden() gerufen wird */
static gboolean anmelden(SondClient *client) {
    gboolean ok = FALSE;

    if (client->anmeldung_laeuft || client->ohne_verbindung)
        return FALSE;
    client->anmeldung_laeuft = TRUE;
    ok = client->login_callback(client, client->login_callback_user_data);
    client->anmeldung_laeuft = FALSE;
    client->ohne_verbindung = !ok;
    if (ok)
        verbindung_setzen(client, TRUE);
    g_signal_emit(client, client_signals[SIGNAL_ZUSTAND], 0);

    return ok;
}

gboolean sond_client_verbinden(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);

    if (sond_client_is_logged_in(client))
        return TRUE;
    if (!client->login_callback)
        return FALSE;
    client->ohne_verbindung = FALSE;

    return anmelden(client);
}

gboolean sond_client_ist_ohne_verbindung(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);

    return client->ohne_verbindung;
}

static gboolean ensure_authenticated(SondClient *client, GError **error) {
    if (client->session_token && client->username) {
        return TRUE;
    }
    
    if (client->hintergrund > 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Anmeldung erforderlich");
        return FALSE;
    }

    if (!client->login_callback) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Not authenticated and no login callback set");
        return FALSE;
    }
    
    if (!anmelden(client)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Ohne Verbindung zum Server");
        return FALSE;
    }
    
    if (!client->session_token || !client->username) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Login callback succeeded but no token was set");
        return FALSE;
    }
    
    return TRUE;
}

static gboolean handle_auth_error(SondClient *client, GError **error) {
    LOG_ERROR("=== Authentication failed (401) - session expired or invalid ===\n");
    
    g_free(client->session_token);
    g_free(client->username);
    client->session_token = NULL;
    client->username = NULL;
    g_signal_emit(client, client_signals[SIGNAL_ZUSTAND], 0);
    
    if (client->auth_failed_callback) {
        client->auth_failed_callback(client, client->auth_failed_user_data);
    }
    
    //ein Timer öffnet keinen Dialog: die Anmeldung folgt bei der nächsten Aktion des Nutzers
    if (client->hintergrund > 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Anmeldung erforderlich");
        return FALSE;
    }

    if (!client->login_callback) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Authentication failed and no login callback set");
        return FALSE;
    }
    
    LOG_INFO("=== Attempting re-login... ===\n");
    
    if (!anmelden(client)) {
        LOG_ERROR("=== Re-login callback returned FALSE ===\n");
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Ohne Verbindung zum Server");
        return FALSE;
    }
    
    if (!client->session_token || !client->username) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Re-login succeeded but no token was set");
        return FALSE;
    }
    
    LOG_INFO("=== Re-login successful - token set ===\n");
    return TRUE;
}

gboolean sond_client_create_and_lock_node(SondClient *client,
                                           gpointer node_ptr,
                                           const gchar *lock_reason,
                                           GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(node_ptr != NULL, FALSE);
    
    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }
    
    SondGraphNode *node = SOND_GRAPH_NODE(node_ptr);
    gchar *node_json = sond_graph_node_to_json(node);
    
    if (!node_json) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Failed to serialize node");
        return FALSE;
    }
    
    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);
    
    json_builder_set_member_name(builder, "node");
    JsonParser *node_parser = json_parser_new();
    if (json_parser_load_from_data(node_parser, node_json, -1, NULL)) {
        JsonNode *node_node = json_parser_get_root(node_parser);
        json_builder_add_value(builder, json_node_copy(node_node));
    }
    g_object_unref(node_parser);
    g_free(node_json);
    
    json_builder_set_member_name(builder, "user_id");
    json_builder_add_string_value(builder, client->username);
    json_builder_set_member_name(builder, "client_id");
    json_builder_add_string_value(builder, client->client_id);
    
    if (lock_reason) {
        json_builder_set_member_name(builder, "lock_reason");
        json_builder_add_string_value(builder, lock_reason);
    }
    
    json_builder_end_object(builder);
    
    JsonGenerator *generator = json_generator_new();
    JsonNode *root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    gchar *request_json = json_generator_to_data(generator, NULL);
    
    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);
    
    gboolean retry = TRUE;
    gboolean success = FALSE;
    
    while (retry) {
        retry = FALSE;
        
        gchar *url = g_strdup_printf("%s/node/create_and_lock", client->server_url);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);
        
        add_auth_header(client, msg);
        
        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(request_json, strlen(request_json)));
        
        GBytes *response = senden(client, msg, error);
        
        if (!response) {
            g_object_unref(msg);
            break;
        }
        
        guint status = soup_message_get_status(msg);
        
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        
        if (status != 200) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Server returned status %u", status);
            g_bytes_unref(response);
            g_object_unref(msg);
            break;
        }
        
        gsize size;
        const gchar *data = g_bytes_get_data(response, &size);
        
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, data, size, NULL)) {
            JsonNode *root_node = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root_node);
            
            if (json_object_has_member(obj, "data")) {
                JsonNode *data_node = json_object_get_member(obj, "data");
                JsonGenerator *data_gen = json_generator_new();
                json_generator_set_root(data_gen, data_node);
                gchar *saved_json = json_generator_to_data(data_gen, NULL);
                
                SondGraphNode *updated_node = sond_graph_node_from_json(saved_json, NULL);
                if (updated_node) {
                    gint64 node_id = sond_graph_node_get_id(updated_node);
                    sond_graph_node_set_id(node, node_id);
                    g_object_unref(updated_node);

                    /* Der Server hat gesperrt: merken, sonst gibt
                     * sond_client_unlock_node die Sperre nie zurück */
                    gint64 *key = g_new(gint64, 1);

                    *key = node_id;
                    g_hash_table_replace(client->held_locks, key, GINT_TO_POINTER(1));
                }
                
                g_free(saved_json);
                g_object_unref(data_gen);
            }
        }
        
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
        success = TRUE;
    }
    
    g_free(request_json);
    return success;
}

/* Gemeinsame Umsetzung von sond_client_lock_node_ex() und
 * sond_client_lock_node_timed(). out_server_time (optional) erhaelt bei Erfolg
 * den Sperrzeitpunkt laut Server ("JJJJ-MM-TT HH:MM:SS"). */
static gboolean lock_node_impl(SondClient *client,
                                gint64 node_id,
                                const gchar *lock_reason,
                                gchar **out_locked_by,
                                gchar **out_locked_at,
                                gchar **out_lock_reason,
                                gchar **out_server_time,
                                GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(node_id > 0, FALSE);

    if (out_locked_by) *out_locked_by = NULL;
    if (out_locked_at) *out_locked_at = NULL;
    if (out_lock_reason) *out_lock_reason = NULL;
    if (out_server_time) *out_server_time = NULL;

    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }

    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "user_id");
    json_builder_add_string_value(builder, client->username);
    json_builder_set_member_name(builder, "client_id");
    json_builder_add_string_value(builder, client->client_id);

    if (lock_reason) {
        json_builder_set_member_name(builder, "reason");
        json_builder_add_string_value(builder, lock_reason);
    }

    json_builder_end_object(builder);

    JsonGenerator *generator = json_generator_new();
    JsonNode *root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    gchar *request_json = json_generator_to_data(generator, NULL);

    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);

    gboolean retry = TRUE;
    gboolean success = FALSE;

    while (retry) {
        retry = FALSE;

        gchar *url = g_strdup_printf("%s/node/lock/%" G_GINT64_FORMAT,
                                    client->server_url, node_id);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);

        add_auth_header(client, msg);

        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(request_json, strlen(request_json)));

        GBytes *response = senden(client, msg, error);

        if (!response) {
            g_object_unref(msg);
            break;
        }

        guint status = soup_message_get_status(msg);

        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);

            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }

        success = (status == 200);

        if (!success) {
            /* Bei Konflikt (409) stehen locked_by/locked_at im Body - fuer
             * die Anzeige im Client ("Gesperrt von X, seit Y"). */
            if (status == 409 && (out_locked_by || out_locked_at || out_lock_reason)) {
                gsize resp_len = 0;
                const gchar *resp_data = g_bytes_get_data(response, &resp_len);
                JsonParser *resp_parser = json_parser_new();
                if (json_parser_load_from_data(resp_parser, resp_data, resp_len, NULL)) {
                    JsonObject *resp_obj = json_node_get_object(json_parser_get_root(resp_parser));
                    if (out_locked_by && json_object_has_member(resp_obj, "locked_by")) {
                        *out_locked_by = g_strdup(json_object_get_string_member(resp_obj, "locked_by"));
                    }
                    if (out_locked_at && json_object_has_member(resp_obj, "locked_at")) {
                        *out_locked_at = g_strdup(json_object_get_string_member(resp_obj, "locked_at"));
                    }
                    if (out_lock_reason && json_object_has_member(resp_obj, "lock_reason")) {
                        const gchar *grund = json_object_get_string_member(resp_obj, "lock_reason");

                        *out_lock_reason = (grund && *grund) ? g_strdup(grund) : NULL;
                    }
                }
                g_object_unref(resp_parser);
            }
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Lock failed with status %u", status);
        } else {
            /* Eigenen Lock-Bestand merken (s. held_locks). */
            gint64 *key = g_new(gint64, 1);
            *key = node_id;
            g_hash_table_replace(client->held_locks, key, GINT_TO_POINTER(1));

            if (out_server_time) {
                gsize resp_len = 0;
                const gchar *resp_data = g_bytes_get_data(response, &resp_len);
                JsonParser *resp_parser = json_parser_new();

                if (resp_data && json_parser_load_from_data(resp_parser,
                        resp_data, resp_len, NULL)) {
                    JsonNode *resp_root = json_parser_get_root(resp_parser);
                    JsonObject *resp_obj = (resp_root &&
                            JSON_NODE_HOLDS_OBJECT(resp_root)) ?
                            json_node_get_object(resp_root) : NULL;

                    if (resp_obj && json_object_has_member(resp_obj, "data")) {
                        JsonNode *data_node = json_object_get_member(resp_obj, "data");

                        if (JSON_NODE_HOLDS_OBJECT(data_node)) {
                            JsonObject *data_obj = json_node_get_object(data_node);

                            if (json_object_has_member(data_obj, "locked_at"))
                                *out_server_time = g_strdup(
                                        json_object_get_string_member(data_obj,
                                                "locked_at"));
                        }
                    }
                }
                g_object_unref(resp_parser);
            }
        }

        g_bytes_unref(response);
        g_object_unref(msg);
    }

    g_free(request_json);
    return success;
}

gboolean sond_client_lock_node_ex(SondClient *client,
                                   gint64 node_id,
                                   const gchar *lock_reason,
                                   gchar **out_locked_by,
                                   gchar **out_locked_at,
                                   gchar **out_lock_reason,
                                   GError **error) {
    return lock_node_impl(client, node_id, lock_reason, out_locked_by,
            out_locked_at, out_lock_reason, NULL, error);
}

gboolean sond_client_lock_node_timed(SondClient *client,
                                      gint64 node_id,
                                      const gchar *lock_reason,
                                      gchar **out_server_time,
                                      gchar **out_locked_by,
                                      gchar **out_locked_at,
                                      GError **error) {
    return lock_node_impl(client, node_id, lock_reason, out_locked_by,
            out_locked_at, NULL, out_server_time, error);
}

gboolean sond_client_lock_node(SondClient *client,
                                gint64 node_id,
                                const gchar *lock_reason,
                                GError **error) {
    return sond_client_lock_node_ex(client, node_id, lock_reason, NULL, NULL, NULL, error);
}

gboolean sond_client_unlock_node(SondClient *client,
                                  gint64 node_id,
                                  GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(node_id > 0, FALSE);

    /* Generischer No-Op, wenn wir den Lock laut unserer eigenen
     * Buchhaltung (held_locks) gar nicht halten - z.B. beim Schliessen
     * einer nur lesend (READONLY, weil von jemand anderem gelockt)
     * angezeigten Akte. Das gehoert hier in die generische Client-Schicht
     * und nicht als Spezialfall in ein einzelnes Modul (sond_module_akte
     * o.ae.), denn jedes Modul, das Nodes locken kann, braucht dieselbe
     * Absicherung. Server wuerde sonst zu Recht mit 403 ablehnen
     * ("Node ist nicht gelockt" / "nur vom Lock-Inhaber") - kein
     * Server-Roundtrip noetig, wenn wir es lokal schon wissen. */
    if (!g_hash_table_contains(client->held_locks, &node_id)) {
        return TRUE;
    }

    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }
    
    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);
    
    json_builder_set_member_name(builder, "user_id");
    json_builder_add_string_value(builder, client->username);
    json_builder_set_member_name(builder, "client_id");
    json_builder_add_string_value(builder, client->client_id);
    
    json_builder_end_object(builder);
    
    JsonGenerator *generator = json_generator_new();
    JsonNode *root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    gchar *request_json = json_generator_to_data(generator, NULL);
    
    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);
    
    gboolean retry = TRUE;
    gboolean success = FALSE;
    
    while (retry) {
        retry = FALSE;
        
        gchar *url = g_strdup_printf("%s/node/unlock/%" G_GINT64_FORMAT,
                                    client->server_url, node_id);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);
        
        add_auth_header(client, msg);
        
        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(request_json, strlen(request_json)));
        
        GBytes *response = senden(client, msg, error);
        
        if (!response) {
            g_object_unref(msg);
            break;
        }
        
        guint status = soup_message_get_status(msg);
        
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        
        success = (status == 200);

        if (!success) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Unlock failed with status %u: %s", status,
                       (gchar*) g_bytes_get_data(response, NULL));
        } else {
            g_hash_table_remove(client->held_locks, &node_id);
        }

        g_bytes_unref(response);
        g_object_unref(msg);
    }

    g_free(request_json);
    return success;
}

gboolean sond_client_force_unlock_node(SondClient *client,
                                        gint64 node_id,
                                        GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(node_id > 0, FALSE);

    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }

    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "user_id");
    json_builder_add_string_value(builder, client->username);
    json_builder_set_member_name(builder, "client_id");
    json_builder_add_string_value(builder, client->client_id);

    json_builder_set_member_name(builder, "force");
    json_builder_add_boolean_value(builder, TRUE);

    json_builder_end_object(builder);

    JsonGenerator *generator = json_generator_new();
    JsonNode *root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    gchar *request_json = json_generator_to_data(generator, NULL);

    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);

    gboolean retry = TRUE;
    gboolean success = FALSE;

    while (retry) {
        retry = FALSE;

        gchar *url = g_strdup_printf("%s/node/unlock/%" G_GINT64_FORMAT,
                                    client->server_url, node_id);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);

        add_auth_header(client, msg);

        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(request_json, strlen(request_json)));

        GBytes *response = senden(client, msg, error);

        if (!response) {
            g_object_unref(msg);
            break;
        }

        guint status = soup_message_get_status(msg);

        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);

            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }

        success = (status == 200);

        if (!success) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Force unlock failed with status %u: %s", status,
                       (gchar*) g_bytes_get_data(response, NULL));
        } else {
            /* Falls wir selbst (warum auch immer) in held_locks standen */
            g_hash_table_remove(client->held_locks, &node_id);
        }

        g_bytes_unref(response);
        g_object_unref(msg);
    }

    g_free(request_json);
    return success;
}

GPtrArray* sond_client_search_nodes(SondClient *client,
                                     gpointer criteria_ptr,
                                     GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(criteria_ptr != NULL, NULL);
    
    if (!ensure_authenticated(client, error)) {
        return NULL;
    }
    
    SondGraphNodeSearchCriteria *criteria = (SondGraphNodeSearchCriteria*)criteria_ptr;
    gchar *criteria_json = sond_graph_node_search_criteria_to_json(criteria);
    
    if (!criteria_json) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Failed to serialize search criteria");
        return NULL;
    }
    
    gboolean retry = TRUE;
    GPtrArray *result_nodes = NULL;
    
    while (retry) {
        retry = FALSE;
        
        gchar *url = g_strdup_printf("%s/node/search", client->server_url);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);
        
        add_auth_header(client, msg);
        
        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(criteria_json, strlen(criteria_json)));
        
        GBytes *response = senden(client, msg, error);
        
        if (!response) {
            g_object_unref(msg);
            break;
        }
        
        guint status = soup_message_get_status(msg);
        
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        
        if (status != 200) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Server returned status %u", status);
            g_bytes_unref(response);
            g_object_unref(msg);
            break;
        }
        
        /* Response parsen */
        gsize size;
        const gchar *data = g_bytes_get_data(response, &size);
        
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, data, size, NULL)) {
            JsonNode *root = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root);
            
            if (json_object_has_member(obj, "data")) {
                JsonArray *nodes_array = json_object_get_array_member(obj, "data");
                
                result_nodes = g_ptr_array_new_with_free_func(g_object_unref);
                
                for (guint i = 0; i < json_array_get_length(nodes_array); i++) {
                    JsonNode *node_json = json_array_get_element(nodes_array, i);
                    
                    JsonGenerator *gen = json_generator_new();
                    json_generator_set_root(gen, node_json);
                    gchar *node_str = json_generator_to_data(gen, NULL);
                    
                    SondGraphNode *node = sond_graph_node_from_json(node_str, NULL);
                    if (node) {
                        g_ptr_array_add(result_nodes, node);
                    }
                    
                    g_free(node_str);
                    g_object_unref(gen);
                }
            }
        }
        
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
    }
    
    g_free(criteria_json);
    return result_nodes;
}

void sond_client_edge_node_free(SondClientEdgeNode *en) {
    if (en == NULL)
        return;

    g_clear_object(&en->edge);
    g_clear_object(&en->node);
    g_free(en);
}

/* Gemeinsamer Teil: url enthält den Pfad mit Richtung und Label, ids (nullable)
 * die Knoten-IDs für ?ids= */
static GPtrArray* load_edges_url(SondClient *client, GString *url, GError **error);

GPtrArray* sond_client_load_edges(SondClient *client, gint64 node_id,
                                  const gchar *label, gboolean incoming,
                                  GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(node_id > 0, NULL);

    if (!ensure_authenticated(client, error))
        return NULL;

    GString *url = g_string_new(NULL);
    g_string_append_printf(url, "%s/node/edges/%" G_GINT64_FORMAT "?direction=%s",
            client->server_url, node_id, incoming ? "in" : "out");
    if (label != NULL && label[0] != '\0') {
        gchar *escaped = g_uri_escape_string(label, NULL, FALSE);

        g_string_append_printf(url, "&label=%s", escaped);
        g_free(escaped);
    }

    GPtrArray *result = load_edges_url(client, url, error);

    g_string_free(url, TRUE);

    return result;
}

GPtrArray* sond_client_load_edges_multi(SondClient *client, const gint64 *ids, guint n_ids,
                                        const gchar *label, gboolean incoming,
                                        GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(ids != NULL && n_ids > 0, NULL);

    if (!ensure_authenticated(client, error))
        return NULL;

    GString *url = g_string_new(NULL);
    g_string_append_printf(url, "%s/node/edges?direction=%s&ids=", client->server_url,
            incoming ? "in" : "out");
    for (guint i = 0; i < n_ids; i++)
        g_string_append_printf(url, "%s%" G_GINT64_FORMAT, i ? "," : "", ids[i]);
    if (label != NULL && label[0] != '\0') {
        gchar *escaped = g_uri_escape_string(label, NULL, FALSE);

        g_string_append_printf(url, "&label=%s", escaped);
        g_free(escaped);
    }

    GPtrArray *result = load_edges_url(client, url, error);

    g_string_free(url, TRUE);

    return result;
}

static GPtrArray* load_edges_url(SondClient *client, GString *url, GError **error) {

    GPtrArray *result = NULL;
    gboolean retry = TRUE;

    while (retry) {
        retry = FALSE;

        SoupMessage *msg = soup_message_new("GET", url->str);

        add_auth_header(client, msg);

        GBytes *response = senden(client, msg, error);
        if (!response) {
            g_object_unref(msg);
            break;
        }

        guint status = soup_message_get_status(msg);

        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        if (status != 200) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Server returned status %u", status);
            g_bytes_unref(response);
            g_object_unref(msg);
            break;
        }

        gsize size;
        const gchar *data = g_bytes_get_data(response, &size);
        JsonParser *parser = json_parser_new();

        if (json_parser_load_from_data(parser, data, size, NULL)) {
            JsonNode *root = json_parser_get_root(parser);
            JsonObject *obj = JSON_NODE_HOLDS_OBJECT(root) ? json_node_get_object(root) : NULL;
            JsonArray *arr = (obj != NULL && json_object_has_member(obj, "data")) ?
                    json_object_get_array_member(obj, "data") : NULL;

            if (arr != NULL) {
                result = g_ptr_array_new_with_free_func((GDestroyNotify)sond_client_edge_node_free);

                for (guint i = 0; i < json_array_get_length(arr); i++) {
                    JsonObject *entry = json_array_get_object_element(arr, i);

                    if (entry == NULL || !json_object_has_member(entry, "edge") ||
                            !json_object_has_member(entry, "node"))
                        continue;

                    JsonGenerator *gen = json_generator_new();
                    gchar *edge_str, *node_str;

                    json_generator_set_root(gen, json_object_get_member(entry, "edge"));
                    edge_str = json_generator_to_data(gen, NULL);
                    json_generator_set_root(gen, json_object_get_member(entry, "node"));
                    node_str = json_generator_to_data(gen, NULL);
                    g_object_unref(gen);

                    SondClientEdgeNode *en = g_new0(SondClientEdgeNode, 1);

                    en->edge = sond_graph_edge_from_json(edge_str, NULL);
                    en->node = sond_graph_node_from_json(node_str, NULL);
                    g_free(edge_str);
                    g_free(node_str);

                    if (en->edge != NULL && en->node != NULL)
                        g_ptr_array_add(result, en);
                    else
                        sond_client_edge_node_free(en);
                }
            } else {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Unerwartete Antwort des Servers");
            }
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                       "Antwort des Servers nicht lesbar");
        }

        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
    }

    return result;
}

gboolean sond_client_save_node(SondClient *client,
                                gpointer node_ptr,
                                GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(node_ptr != NULL, FALSE);
    
    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }
    
    SondGraphNode *node = SOND_GRAPH_NODE(node_ptr);
    gchar *node_json = sond_graph_node_to_json(node);
    
    if (!node_json) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Failed to serialize node");
        return FALSE;
    }
    
    gboolean retry = TRUE;
    gboolean success = FALSE;
    
    while (retry) {
        retry = FALSE;
        
        gchar *url = g_strdup_printf("%s/node/save", client->server_url);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);
        
        add_auth_header(client, msg);
        
        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(node_json, strlen(node_json)));
        
        GBytes *response = senden(client, msg, error);
        
        if (!response) {
            g_object_unref(msg);
            break;
        }
        
        guint status = soup_message_get_status(msg);
        
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        
        if (status != 200) {
            GError *werr = NULL;
            set_write_error(status, response, &werr);

            /* Konflikt (gesperrt/geaendert/geloescht) per Signal melden; bei
             * LOCK_NOT_HELD/GONE wird der Lock dabei aus held_locks entfernt. */
            notify_node_conflict(client, sond_graph_node_get_id(node), werr);
            g_propagate_error(error, werr);

            g_bytes_unref(response);
            g_object_unref(msg);
            break;
        }
        
        /* Gespeicherten Node zurückladen */
        gsize size;
        const gchar *data = g_bytes_get_data(response, &size);
        
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, data, size, NULL)) {
            JsonNode *root_node = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root_node);
            
            if (json_object_has_member(obj, "data")) {
                JsonNode *data_node = json_object_get_member(obj, "data");
                JsonGenerator *data_gen = json_generator_new();
                json_generator_set_root(data_gen, data_node);
                gchar *saved_json = json_generator_to_data(data_gen, NULL);
                
                /* Node-ID aktualisieren */
                SondGraphNode *updated_node = sond_graph_node_from_json(saved_json, NULL);
                if (updated_node) {
                    gint64 node_id = sond_graph_node_get_id(updated_node);
                    sond_graph_node_set_id(node, node_id);
                    g_object_unref(updated_node);
                }
                
                g_free(saved_json);
                g_object_unref(data_gen);
            }
        }
        
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
        success = TRUE;
    }
    
    g_free(node_json);
    return success;
}

gboolean sond_client_delete_node(SondClient *client,
                                  gpointer node_ptr,
                                  GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(SOND_IS_GRAPH_NODE(node_ptr), FALSE);

    SondGraphNode *node = SOND_GRAPH_NODE(node_ptr);
    gint64 node_id = sond_graph_node_get_id(node);
    g_return_val_if_fail(node_id > 0, FALSE);

    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }

    gboolean retry = TRUE;
    gboolean success = FALSE;

    while (retry) {
        retry = FALSE;

        gchar *url = g_strdup_printf("%s/node/delete/%" G_GINT64_FORMAT,
                                    client->server_url, node_id);
        SoupMessage *msg = soup_message_new("DELETE", url);
        g_free(url);

        add_auth_header(client, msg);

        GBytes *response = senden(client, msg, error);

        if (!response) {
            g_object_unref(msg);
            break;
        }

        guint status = soup_message_get_status(msg);

        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);

            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }

        success = (status == 200);

        if (success) {
            /* Lock-Zeile verschwindet serverseitig per CASCADE mit dem Knoten */
            g_hash_table_remove(client->held_locks, &node_id);
        } else {
            GError *werr = NULL;
            set_write_error(status, response, &werr);
            notify_node_conflict(client, node_id, werr);
            g_propagate_error(error, werr);
        }

        g_bytes_unref(response);
        g_object_unref(msg);
    }

    return success;
}

/* Anfrage an den Graph-Server mit Auto-Login; liefert den Antwortkörper oder NULL (error gesetzt) */
static GBytes* graph_anfrage(SondClient *client, const gchar *methode, const gchar *pfad,
        const gchar *body, GError **error) {
    if (!ensure_authenticated(client, error)) {
        return NULL;
    }

    for (;;) {
        gchar *url = g_strdup_printf("%s%s", client->server_url, pfad);
        SoupMessage *msg = soup_message_new(methode, url);

        g_free(url);
        add_auth_header(client, msg);
        if (body != NULL)
            soup_message_set_request_body_from_bytes(msg, "application/json",
                    g_bytes_new(body, strlen(body)));

        GBytes *response = senden(client, msg, error);

        if (!response) {
            g_object_unref(msg);
            return NULL;
        }

        guint status = soup_message_get_status(msg);

        g_object_unref(msg);
        if (status == 401) {
            g_bytes_unref(response);
            if (handle_auth_error(client, error))
                continue;
            return NULL;
        }
        if (status != 200) {
            set_write_error(status, response, error);
            g_bytes_unref(response);
            return NULL;
        }

        return response;
    }
}

gboolean sond_client_mail_senden(SondClient *client, const gchar *empfaenger,
        GBytes *nachricht, GBytes **gesendet, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);

    gsize len = 0;
    const guchar *daten = g_bytes_get_data(nachricht, &len);
    g_autofree gchar *kodiert = g_base64_encode(daten, len);
    g_autoptr(JsonObject) obj = json_object_new();
    g_autoptr(JsonNode) root = json_node_new(JSON_NODE_OBJECT);
    g_autofree gchar *body = NULL;

    json_object_set_string_member(obj, "recipients", empfaenger);
    json_object_set_string_member(obj, "message", kodiert);
    json_node_set_object(root, obj);
    body = json_to_string(root, FALSE);

    /* der Server antwortet erst, wenn der Mailserver die Mail angenommen hat */
    guint alt = sond_client_set_io_timeout(client, 180);
    GBytes *response = graph_anfrage(client, "POST", "/mail/send", body, error);

    sond_client_set_io_timeout(client, alt);
    if (!response)
        return FALSE;

    g_autoptr(JsonParser) parser = json_parser_new();
    gsize laenge = 0;
    const gchar *text = g_bytes_get_data(response, &laenge);
    const gchar *fertig = NULL;

    if (json_parser_load_from_data(parser, text, laenge, NULL) &&
            JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser))) {
        JsonObject *antwort = json_node_get_object(json_parser_get_root(parser));
        JsonObject *data = json_object_has_member(antwort, "data") ?
                json_object_get_object_member(antwort, "data") : NULL;

        if (data && json_object_has_member(data, "message"))
            fertig = json_object_get_string_member(data, "message");
    }
    if (fertig) {
        gsize n = 0;
        guchar *roh = g_base64_decode(fertig, &n);

        *gesendet = g_bytes_new_take(roh, n);
    } else
        *gesendet = g_bytes_ref(nachricht);     /* gesendet ist sie trotzdem */
    g_bytes_unref(response);

    return TRUE;
}

gboolean sond_client_save_edge(SondClient *client, gpointer edge_ptr, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(SOND_IS_GRAPH_EDGE(edge_ptr), FALSE);

    SondGraphEdge *edge = SOND_GRAPH_EDGE(edge_ptr);
    gchar *edge_json = sond_graph_edge_to_json(edge);
    GBytes *response = graph_anfrage(client, "POST", "/edge/save", edge_json, error);

    g_free(edge_json);
    if (!response)
        return FALSE;

    gsize size;
    const gchar *data = g_bytes_get_data(response, &size);
    JsonParser *parser = json_parser_new();

    if (json_parser_load_from_data(parser, data, size, NULL)) {
        JsonNode *root = json_parser_get_root(parser);
        JsonObject *obj = JSON_NODE_HOLDS_OBJECT(root) ? json_node_get_object(root) : NULL;

        if (obj != NULL && json_object_has_member(obj, "data")) {
            JsonGenerator *gen = json_generator_new();

            json_generator_set_root(gen, json_object_get_member(obj, "data"));

            gchar *saved = json_generator_to_data(gen, NULL);
            SondGraphEdge *neu = sond_graph_edge_from_json(saved, NULL);

            if (neu != NULL) {
                sond_graph_edge_set_id(edge, sond_graph_edge_get_id(neu));
                g_object_unref(neu);
            }
            g_free(saved);
            g_object_unref(gen);
        }
    }
    g_object_unref(parser);
    g_bytes_unref(response);

    return TRUE;
}

SondGraphNode* sond_client_load_node(SondClient *client, gint64 node_id, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(node_id > 0, NULL);

    gchar *pfad = g_strdup_printf("/node/load/%" G_GINT64_FORMAT, node_id);
    GBytes *response = graph_anfrage(client, "GET", pfad, NULL, error);

    g_free(pfad);
    if (!response)
        return NULL;

    gsize size;
    const gchar *data = g_bytes_get_data(response, &size);
    JsonParser *parser = json_parser_new();
    SondGraphNode *node = NULL;

    if (json_parser_load_from_data(parser, data, size, NULL)) {
        JsonNode *root = json_parser_get_root(parser);
        JsonObject *obj = JSON_NODE_HOLDS_OBJECT(root) ? json_node_get_object(root) : NULL;

        if (obj != NULL && json_object_has_member(obj, "data")) {
            JsonGenerator *gen = json_generator_new();

            json_generator_set_root(gen, json_object_get_member(obj, "data"));

            gchar *text = json_generator_to_data(gen, NULL);

            node = sond_graph_node_from_json(text, error);
            g_free(text);
            g_object_unref(gen);
        }
    }
    if (node == NULL && (error == NULL || *error == NULL))
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Knoten %" G_GINT64_FORMAT
                " nicht lesbar", node_id);
    g_object_unref(parser);
    g_bytes_unref(response);

    return node;
}

gboolean sond_client_delete_edge(SondClient *client, gint64 edge_id, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(edge_id > 0, FALSE);

    gchar *pfad = g_strdup_printf("/edge/delete/%" G_GINT64_FORMAT, edge_id);
    GBytes *response = graph_anfrage(client, "DELETE", pfad, NULL, error);

    g_free(pfad);
    if (!response)
        return FALSE;
    g_bytes_unref(response);

    return TRUE;
}

gchar* sond_client_check_lock(SondClient *client,
                               gint64 node_id,
                               GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(node_id > 0, NULL);
    
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
               "check_lock not yet implemented on server");
    return NULL;
}

gchar* sond_client_create_seafile_library(SondClient *client,
                                          const gchar *name,
                                          const gchar *description,
                                          const gchar *bezeichnung,
                                          const gchar *gegenstand,
                                          GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(name != NULL, NULL);
    
    if (!ensure_authenticated(client, error)) {
        return NULL;
    }
    
    /* JSON Body erstellen */
    JsonBuilder *builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "name");
    json_builder_add_string_value(builder, name);
    
    if (description) {
        json_builder_set_member_name(builder, "desc");
        json_builder_add_string_value(builder, description);
    }

    if (bezeichnung && *bezeichnung) {
        json_builder_set_member_name(builder, "bezeichnung");
        json_builder_add_string_value(builder, bezeichnung);
    }

    if (gegenstand && *gegenstand) {
        json_builder_set_member_name(builder, "gegenstand");
        json_builder_add_string_value(builder, gegenstand);
    }

    json_builder_end_object(builder);

    JsonGenerator *gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(builder));
    gchar *request_json = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    g_object_unref(builder);
    
    gboolean retry = TRUE;
    gchar *library_id = NULL;
    
    while (retry) {
        retry = FALSE;
        
        gchar *url = g_strdup_printf("%s/seafile/library", client->server_url);
        SoupMessage *msg = soup_message_new("POST", url);
        g_free(url);
        
        add_auth_header(client, msg);
        
        soup_message_set_request_body_from_bytes(msg, "application/json",
            g_bytes_new(request_json, strlen(request_json)));
        
        GBytes *response = senden(client, msg, error);
        
        if (!response) {
            g_object_unref(msg);
            break;
        }
        
        guint status = soup_message_get_status(msg);
        
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);
            
            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }
        
        if (status != 200) {
            gsize size;
            const gchar *body = g_bytes_get_data(response, &size);
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Server returned status %u: %.*s", status, (int)size, body);
            g_bytes_unref(response);
            g_object_unref(msg);
            break;
        }
        
        /* Response parsen */
        gsize size;
        const gchar *data = g_bytes_get_data(response, &size);
        
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, data, size, NULL)) {
            JsonNode *root = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root);
            
            if (json_object_has_member(obj, "data")) {
                JsonObject *data_obj = json_object_get_object_member(obj, "data");
                if (json_object_has_member(data_obj, "library_id")) {
                    const gchar *lib_id = json_object_get_string_member(data_obj, "library_id");
                    library_id = g_strdup(lib_id);
                    LOG_INFO("Seafile Library '%s' created (ID: %s)\n", name, library_id);
                }
            }
        }
        
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
        
        if (!library_id) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Failed to create Seafile library");
        }
    }
    
    g_free(request_json);
    return library_id;
}

gboolean sond_client_set_library_bezeichnung(SondClient *client,
                                             const gchar *library_name,
                                             const gchar *bezeichnung,
                                             const gchar *gegenstand,
                                             GError **error) {
    JsonBuilder *builder = NULL;
    JsonGenerator *gen = NULL;
    gchar *request_json = NULL;
    gboolean ok = FALSE;
    gboolean retry = TRUE;

    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(library_name != NULL, FALSE);
    g_return_val_if_fail(bezeichnung != NULL || gegenstand != NULL, FALSE);

    if (!ensure_authenticated(client, error))
        return FALSE;

    builder = json_builder_new();
    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "name");
    json_builder_add_string_value(builder, library_name);
    if (bezeichnung) {
        json_builder_set_member_name(builder, "bezeichnung");
        json_builder_add_string_value(builder, bezeichnung);
    }
    if (gegenstand) {
        json_builder_set_member_name(builder, "gegenstand");
        json_builder_add_string_value(builder, gegenstand);
    }
    json_builder_end_object(builder);

    gen = json_generator_new();
    json_generator_set_root(gen, json_builder_get_root(builder));
    request_json = json_generator_to_data(gen, NULL);
    g_object_unref(gen);
    g_object_unref(builder);

    while (retry) {
        gchar *url = g_strdup_printf("%s/seafile/library-bezeichnung",
                client->server_url);
        SoupMessage *msg = soup_message_new("POST", url);
        GBytes *body = g_bytes_new(request_json, strlen(request_json));
        GBytes *response = NULL;
        guint status = 0;

        retry = FALSE;
        g_free(url);
        add_auth_header(client, msg);
        soup_message_set_request_body_from_bytes(msg, "application/json", body);
        g_bytes_unref(body);

        response = senden(client, msg, error);
        if (!response) {
            g_object_unref(msg);
            break;
        }

        status = soup_message_get_status(msg);
        if (status == 401) {
            g_bytes_unref(response);
            g_object_unref(msg);

            if (handle_auth_error(client, error)) {
                retry = TRUE;
                continue;
            }
            break;
        }

        if (status != 200) {
            gsize size = 0;
            const gchar *text = g_bytes_get_data(response, &size);

            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Server returned status %u: %.*s", status, (int) size,
                       text ? text : "");
        } else
            ok = TRUE;

        g_bytes_unref(response);
        g_object_unref(msg);
    }

    g_free(request_json);

    return ok;
}

gchar* sond_client_get_seafile_library_id(SondClient *client,
                                           const gchar *library_name,
                                           GError **error) {
    g_return_val_if_fail(client != NULL, NULL);
    g_return_val_if_fail(library_name != NULL, NULL);

    /* Sicherstellen dass wir eingeloggt sind */
    if (!ensure_authenticated(client, error)) {
        return NULL;
    }

    /* URL konstruieren */
    gchar *escaped_name = g_uri_escape_string(library_name, NULL, FALSE);
    gchar *path = g_strdup_printf("/seafile/library-id?name=%s", escaped_name);
    g_free(escaped_name);

    gchar *url = g_strdup_printf("%s%s", client->server_url, path);
    g_free(path);

    /* HTTP GET Request */
    SoupMessage *msg = soup_message_new("GET", url);
    g_free(url);

    /* Authorization Header */
    gchar *auth_header = g_strdup_printf("Bearer %s", client->session_token);
    soup_message_headers_append(soup_message_get_request_headers(msg),
                                "Authorization", auth_header);
    g_free(auth_header);

    /* Request senden */
    GInputStream *stream = soup_session_send(client->session, msg, NULL, error);

    if (!stream)
        meldung_setzen(msg, FALSE, error);
    verbindung_setzen(client, stream != NULL);

    if (!stream) {
        g_object_unref(msg);
        return NULL;
    }

    /* Status Code prüfen */
    guint status = soup_message_get_status(msg);

    if (status == 401) {
        /* Unauthorized - Re-Login versuchen */
        g_object_unref(stream);
        g_object_unref(msg);

        if (handle_auth_error(client, error)) {
            /* Retry nach Re-Login */
            return sond_client_get_seafile_library_id(client, library_name, error);
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                       "Nicht authentifiziert");
            return NULL;
        }
    }

    if (status == 404) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "Library '%s' nicht gefunden", library_name);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    if (status != 200) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Server-Fehler: HTTP %u", status);
        g_object_unref(stream);
        g_object_unref(msg);
        return NULL;
    }

    /* Response lesen */
    GByteArray *bytes = g_byte_array_new();
    guint8 buffer[4096];
    gssize read_size;

    while ((read_size = g_input_stream_read(stream, buffer, sizeof(buffer), NULL, error)) > 0) {
        g_byte_array_append(bytes, buffer, read_size);
    }

    g_object_unref(stream);
    g_object_unref(msg);

    if (read_size < 0) {
        g_byte_array_free(bytes, TRUE);
        return NULL;
    }

    /* NULL-terminieren */
    g_byte_array_append(bytes, (guint8*)"\0", 1);
    gchar *response_body = (gchar*)g_byte_array_free(bytes, FALSE);

    /* JSON parsen */
    JsonParser *parser = json_parser_new();

    if (!json_parser_load_from_data(parser, response_body, -1, error)) {
        g_free(response_body);
        g_object_unref(parser);
        return NULL;
    }

    g_free(response_body);

    JsonNode *root = json_parser_get_root(parser);
    if (!root || !JSON_NODE_HOLDS_OBJECT(root)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Ungültige JSON-Response");
        g_object_unref(parser);
        return NULL;
    }

    JsonObject *obj = json_node_get_object(root);
    const gchar *library_id_str = json_object_get_string_member(obj, "library_id");

    gchar *library_id = NULL;
    if (library_id_str && strlen(library_id_str) > 0) {
        library_id = g_strdup(library_id_str);
    } else {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "Library '%s' auf Server nicht gefunden", library_name);
    }

    g_object_unref(parser);

    return library_id;
}

void sond_client_set_current_akte(SondClient *client, guint lfd_nr, guint year) {
    g_return_if_fail(SOND_IS_CLIENT(client));
    client->current_akte_lfd = lfd_nr;
    client->current_akte_year = year;
    client->has_current_akte = TRUE;
}

void sond_client_clear_current_akte(SondClient *client) {
    g_return_if_fail(SOND_IS_CLIENT(client));
    client->has_current_akte = FALSE;
}

gboolean sond_client_get_current_akte(SondClient *client, guint *lfd_nr, guint *year) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    if (!client->has_current_akte) {
        return FALSE;
    }
    if (lfd_nr) *lfd_nr = client->current_akte_lfd;
    if (year) *year = client->current_akte_year;
    return TRUE;
}

const SondImap* sond_client_get_imap(SondClient *client) {
    return client->imap.host && client->imap.user && client->imap.password ?
            &client->imap : NULL;
}

const gchar* sond_client_get_seadrive_root(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->seadrive_root;
}

gchar* sond_client_find_seadrive_root(SondClient *client, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);

    if (client->seadrive_root)
        return g_strdup(client->seadrive_root);

    return sond_import_detect_seadrive_root(client->seafile_url, error);
}

const gchar* sond_client_get_zond_exe(SondClient *client) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    return client->zond_exe;
}

void sond_client_hintergrund_beginn(SondClient *client) {
    g_return_if_fail(SOND_IS_CLIENT(client));

    client->hintergrund++;
}

void sond_client_hintergrund_ende(SondClient *client) {
    g_return_if_fail(SOND_IS_CLIENT(client));

    if (client->hintergrund > 0)
        client->hintergrund--;
}

guint sond_client_set_io_timeout(SondClient *client, guint seconds) {
    guint alt = 0;

    g_return_val_if_fail(SOND_IS_CLIENT(client), 0);

    alt = soup_session_get_timeout(client->session);
    soup_session_set_timeout(client->session, seconds);

    return alt;
}

gboolean sond_client_login(SondClient *client, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);

    return ensure_authenticated(client, error);
}

void sond_client_set_last_regnr(SondClient *client, guint lfd_nr, guint year) {
    g_return_if_fail(SOND_IS_CLIENT(client));
    
    client->last_regnr_lfd = lfd_nr;
    client->last_regnr_year = year;
    client->has_last_regnr = TRUE;
}

gboolean sond_client_get_last_regnr(SondClient *client, guint *lfd_nr, guint *year) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(lfd_nr != NULL, FALSE);
    g_return_val_if_fail(year != NULL, FALSE);
    
    if (!client->has_last_regnr) {
        return FALSE;
    }
    
    *lfd_nr = client->last_regnr_lfd;
    *year = client->last_regnr_year;
    
    return TRUE;
}

/* =======================================================================
 * OCR API
 * ======================================================================= */

/**
 * sond_client_ocr_start_job_ex:
 *
 * Startet einen OCR-/Index-Job auf dem Server (ganze Library oder Auswahl)
 */
gboolean sond_client_ocr_start_job_ex(SondClient *client,
                                      const gchar *library_name,
                                      gboolean force_reprocess,
                                      SondClientOcrMode mode,
                                      const gchar * const *files,
                                      const gchar * const *dirs,
                                      const gchar *job_token,
                                      GError **error) {
    g_return_val_if_fail(client != NULL, FALSE);
    g_return_val_if_fail(library_name != NULL, FALSE);

    /* Lazy-Auth falls nötig */
    if (!ensure_authenticated(client, error)) {
        return FALSE;
    }

    /* URL: POST /ocr/start?library_name=XXX&force_reprocess=false&ocr_mode=check */
    gchar *escaped_name = g_uri_escape_string(library_name, NULL, FALSE);
    gchar *url = g_strdup_printf("%s/ocr/start?library_name=%s&force_reprocess=%s&ocr_mode=%s%s%s",
                                 client->server_url,
                                 escaped_name,
                                 force_reprocess ? "true" : "false",
                                 mode == SOND_CLIENT_OCR_NONE ? "none" :
                                 mode == SOND_CLIENT_OCR_FORCE ? "force" : "check",
                                 job_token ? "&job_token=" : "",
                                 job_token ? job_token : "");
    g_free(escaped_name);

    SoupMessage *msg = soup_message_new("POST", url);
    g_free(url);

    /* Auswahl als JSON-Body {"files":[...],"dirs":[...]} */
    if ((files && files[0]) || (dirs && dirs[0])) {
        JsonBuilder *builder = json_builder_new();
        const gchar * const *lists[] = { files, dirs };
        const gchar *names[] = { "files", "dirs" };

        json_builder_begin_object(builder);
        for (guint k = 0; k < 2; k++) {
            if (!lists[k] || !lists[k][0])
                continue;
            json_builder_set_member_name(builder, names[k]);
            json_builder_begin_array(builder);
            for (guint i = 0; lists[k][i]; i++)
                json_builder_add_string_value(builder, lists[k][i]);
            json_builder_end_array(builder);
        }
        json_builder_end_object(builder);

        JsonGenerator *gen = json_generator_new();
        JsonNode *root_node = json_builder_get_root(builder);
        gsize len = 0;

        json_generator_set_root(gen, root_node);
        gchar *json = json_generator_to_data(gen, &len);
        GBytes *bytes = g_bytes_new_take(json, len);

        soup_message_set_request_body_from_bytes(msg, "application/json", bytes);
        g_bytes_unref(bytes);
        json_node_free(root_node);
        g_object_unref(gen);
        g_object_unref(builder);
    }

    /* Session-Token im Header */
    add_auth_header(client, msg);

    GBytes *response = senden(client, msg, error);

    if (!response) {
        g_object_unref(msg);
        return FALSE;
    }

    guint status_code = soup_message_get_status(msg);

    /* 401 = Session abgelaufen -> Re-Login */
    if (status_code == 401) {
        g_bytes_unref(response);
        g_object_unref(msg);

        if (!handle_auth_error(client, error)) {
            return FALSE;
        }

        /* Retry */
        return sond_client_ocr_start_job_ex(client, library_name, force_reprocess, mode,
                                            files, dirs, job_token, error);
    }

    if (status_code != 200) {
        gsize size;
        const gchar *body = g_bytes_get_data(response, &size);

        /* Parse error message */
        JsonParser *parser = json_parser_new();
        if (json_parser_load_from_data(parser, body, size, NULL)) {
            JsonNode *root = json_parser_get_root(parser);
            JsonObject *obj = json_node_get_object(root);

            if (json_object_has_member(obj, "error")) {
                const gchar *err_msg = json_object_get_string_member(obj, "error");
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "OCR start failed: %s", err_msg);
            } else {
                g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "OCR start failed (HTTP %u)", status_code);
            }
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "OCR start failed (HTTP %u)", status_code);
        }
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    g_bytes_unref(response);
    g_object_unref(msg);

    LOG_INFO("OCR job started for library: %s", library_name);
    return TRUE;
}

/**
 * sond_client_ocr_cancel_job:
 *
 * Fordert den Abbruch des laufenden OCR-/Index-Jobs an
 */
gboolean sond_client_ocr_cancel_job(SondClient *client,
                                    const gchar *library_name,
                                    GError **error) {
    g_return_val_if_fail(client != NULL, FALSE);
    g_return_val_if_fail(library_name != NULL, FALSE);

    if (!ensure_authenticated(client, error))
        return FALSE;

    gchar *escaped_name = g_uri_escape_string(library_name, NULL, FALSE);
    gchar *url = g_strdup_printf("%s/ocr/cancel?library_name=%s", client->server_url,
                                 escaped_name);
    g_free(escaped_name);

    SoupMessage *msg = soup_message_new("POST", url);
    g_free(url);
    add_auth_header(client, msg);

    GBytes *response = senden(client, msg, error);
    if (!response) {
        g_object_unref(msg);
        return FALSE;
    }

    guint status_code = soup_message_get_status(msg);

    if (status_code == 401) {
        g_bytes_unref(response);
        g_object_unref(msg);
        if (!handle_auth_error(client, error))
            return FALSE;

        return sond_client_ocr_cancel_job(client, library_name, error);
    }

    g_bytes_unref(response);
    g_object_unref(msg);

    if (status_code != 200) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    status_code == 409 ? "Es läuft kein Job" :
                    "Abbruch nicht möglich (HTTP %u)", status_code);
        return FALSE;
    }

    return TRUE;
}

static void ocr_locked_part_free(gpointer p) {
    OcrLockedPart *part = p;

    g_free(part->filepart);
    g_free(part);
}

/**
 * sond_client_ocr_get_status:
 *
 * Holt OCR-Status vom Server
 */
OcrStatus* sond_client_ocr_get_status(SondClient *client,
                                      const gchar *library_name,
                                      GError **error) {
    g_return_val_if_fail(client != NULL, NULL);
    g_return_val_if_fail(library_name != NULL, NULL);

    /* Lazy-Auth falls nötig */
    if (!ensure_authenticated(client, error)) {
        return NULL;
    }

    /* URL: GET /ocr/status?library_name=XXX */
    gchar *escaped_name = g_uri_escape_string(library_name, NULL, FALSE);
    gchar *url = g_strdup_printf("%s/ocr/status?library_name=%s",
                                 client->server_url,
                                 escaped_name);
    g_free(escaped_name);

    SoupMessage *msg = soup_message_new("GET", url);
    g_free(url);

    /* Session-Token im Header */
    add_auth_header(client, msg);

    GBytes *response = senden(client, msg, error);

    if (!response) {
        g_object_unref(msg);
        return NULL;
    }

    guint status_code = soup_message_get_status(msg);

    /* 401 = Session abgelaufen -> Re-Login */
    if (status_code == 401) {
        g_bytes_unref(response);
        g_object_unref(msg);

        if (!handle_auth_error(client, error)) {
            return NULL;
        }

        /* Retry */
        return sond_client_ocr_get_status(client, library_name, error);
    }

    if (status_code == 404) {
        /* Kein Job gefunden - das ist OK, nicht als Fehler behandeln */
        g_bytes_unref(response);
        g_object_unref(msg);
        return NULL;
    }

    if (status_code != 200) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "OCR status failed (HTTP %u)", status_code);
        g_bytes_unref(response);
        g_object_unref(msg);
        return NULL;
    }

    /* Parse Response */
    gsize size;
    const gchar *body = g_bytes_get_data(response, &size);

    JsonParser *parser = json_parser_new();
    if (!json_parser_load_from_data(parser, body, size, error)) {
        g_object_unref(parser);
        g_bytes_unref(response);
        g_object_unref(msg);
        return NULL;
    }

    JsonNode *root = json_parser_get_root(parser);
    JsonObject *obj = json_node_get_object(root);

    OcrStatus *status = g_new0(OcrStatus, 1);

    status->running = json_object_get_boolean_member(obj, "running");
    status->total_files = json_object_get_int_member(obj, "total_files");
    status->processed_files = json_object_get_int_member(obj, "processed_files");
    status->processed_pdfs = json_object_get_int_member(obj, "processed_pdfs");

    if (json_object_has_member(obj, "current_file")) {
        status->current_file = g_strdup(json_object_get_string_member(obj, "current_file"));
    }

    if (json_object_has_member(obj, "job_token"))
        status->job_token = g_strdup(json_object_get_string_member(obj, "job_token"));
    if (json_object_has_member(obj, "cancelled"))
        status->cancelled = json_object_get_boolean_member(obj, "cancelled");
    if (json_object_has_member(obj, "error"))
        status->error_message = g_strdup(json_object_get_string_member(obj, "error"));

    if (json_object_has_member(obj, "locked") &&
            JSON_NODE_HOLDS_ARRAY(json_object_get_member(obj, "locked"))) {
        JsonArray *arr = json_object_get_array_member(obj, "locked");

        status->locked = g_ptr_array_new_with_free_func(ocr_locked_part_free);
        for (guint i = 0; i < json_array_get_length(arr); i++) {
            JsonObject *o = json_array_get_object_element(arr, i);
            OcrLockedPart *part = NULL;

            if (!o || !json_object_has_member(o, "filepart"))
                continue;
            part = g_new0(OcrLockedPart, 1);
            part->filepart = g_strdup(json_object_get_string_member(o, "filepart"));
            part->is_pdf = json_object_has_member(o, "kind") &&
                    !g_strcmp0(json_object_get_string_member(o, "kind"), "pdf");
            g_ptr_array_add(status->locked, part);
        }
    }

    if (json_object_has_member(obj, "start_time")) {
        const gchar *start_str = json_object_get_string_member(obj, "start_time");
        status->start_time = g_date_time_new_from_iso8601(start_str, NULL);
    }

    if (json_object_has_member(obj, "end_time")) {
        const gchar *end_str = json_object_get_string_member(obj, "end_time");
        status->end_time = g_date_time_new_from_iso8601(end_str, NULL);
    }

    g_object_unref(parser);
    g_bytes_unref(response);
    g_object_unref(msg);

    return status;
}

/**
 * sond_client_ocr_status_free:
 *
 * Gibt OcrStatus frei
 */
void sond_client_ocr_status_free(OcrStatus *status) {
    if (!status) return;

    g_free(status->current_file);
    g_free(status->job_token);
    g_free(status->error_message);
    if (status->locked)
        g_ptr_array_unref(status->locked);

    if (status->start_time) {
        g_date_time_unref(status->start_time);
    }
    if (status->end_time) {
        g_date_time_unref(status->end_time);
    }

    g_free(status);
}

/* =======================================================================
 * Archivierung und Wiederherstellung (Jobs auf dem Server)
 * ======================================================================= */

void sond_archiv_job_free(SondArchivJob *job) {
    if (!job)
        return;
    g_free(job->library_name);
    g_free(job->archiv_name);
    g_free(job->user);
    g_free(job->message);
    g_free(job);
}

/* Anfrage an den Server; bei 401 wird einmal neu angemeldet und wiederholt.
 * Rückgabe TRUE, wenn eine Antwort eintraf (HTTP-Status in @status_out, der
 * Körper, falls JSON, in @parser_out - sonst NULL); FALSE bei Verbindungs- oder
 * Anmeldefehlern. */
static gboolean archiv_request(SondClient *client, const gchar *method,
                               const gchar *path_query, const gchar *json_body,
                               guint *status_out, JsonParser **parser_out,
                               GError **error) {
    *parser_out = NULL;

    for (gint versuch = 0; versuch < 2; versuch++) {
        gchar *url = NULL;
        SoupMessage *msg = NULL;
        GBytes *response = NULL;
        guint status = 0;

        if (!ensure_authenticated(client, error))
            return FALSE;

        url = g_strdup_printf("%s%s", client->server_url, path_query);
        msg = soup_message_new(method, url);
        g_free(url);
        add_auth_header(client, msg);
        if (json_body) {
            GBytes *body = g_bytes_new(json_body, strlen(json_body));

            soup_message_set_request_body_from_bytes(msg, "application/json", body);
            g_bytes_unref(body);
        }

        response = senden(client, msg, error);
        if (!response) {
            g_object_unref(msg);

            return FALSE;
        }
        status = soup_message_get_status(msg);

        if (status == 401 && versuch == 0) {
            g_bytes_unref(response);
            g_object_unref(msg);
            if (!handle_auth_error(client, error))
                return FALSE;

            continue;
        }

        {
            gsize size = 0;
            const gchar *data = g_bytes_get_data(response, &size);
            JsonParser *parser = json_parser_new();

            if (!data || !json_parser_load_from_data(parser, data, (gssize) size, NULL) ||
                    !JSON_NODE_HOLDS_OBJECT(json_parser_get_root(parser)))
                g_clear_object(&parser);
            *parser_out = parser;
        }
        *status_out = status;
        g_bytes_unref(response);
        g_object_unref(msg);

        return TRUE;
    }

    g_set_error(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "Anmeldung fehlgeschlagen");

    return FALSE;
}

/* Fehlertext der Serverantwort ("error"), sonst NULL */
static const gchar* archiv_server_error(JsonParser *parser) {
    JsonObject *obj = NULL;

    if (!parser)
        return NULL;
    obj = json_node_get_object(json_parser_get_root(parser));

    return json_object_has_member(obj, "error") ?
            json_object_get_string_member(obj, "error") : NULL;
}

static gint64 archiv_parse_time(JsonObject *obj, const gchar *member) {
    GDateTime *dt = NULL;
    gint64 unix_secs = 0;

    if (!json_object_has_member(obj, member))
        return 0;
    dt = g_date_time_new_from_iso8601(json_object_get_string_member(obj, member), NULL);
    if (dt) {
        unix_secs = g_date_time_to_unix(dt);
        g_date_time_unref(dt);
    }

    return unix_secs;
}

static const gchar* archiv_string(JsonObject *obj, const gchar *member) {
    return json_object_has_member(obj, member) ?
            json_object_get_string_member(obj, member) : NULL;
}

static SondArchivJob* archiv_job_from_json(JsonObject *obj) {
    SondArchivJob *job = g_new0(SondArchivJob, 1);
    const gchar *state = archiv_string(obj, "state");

    job->library_name = g_strdup(archiv_string(obj, "library_name"));
    job->archiv_name = g_strdup(archiv_string(obj, "archiv_name"));
    job->user = g_strdup(archiv_string(obj, "user"));
    job->message = g_strdup(archiv_string(obj, "message"));
    job->restore = !g_strcmp0(archiv_string(obj, "art"), "wiederherstellen");
    job->start_time = archiv_parse_time(obj, "start_time");
    job->end_time = archiv_parse_time(obj, "end_time");

    if (!g_strcmp0(state, "running"))
        job->state = SOND_ARCHIV_RUNNING;
    else if (!g_strcmp0(state, "ok"))
        job->state = SOND_ARCHIV_OK;
    else if (!g_strcmp0(state, "error"))
        job->state = SOND_ARCHIV_ERROR;
    else
        job->state = SOND_ARCHIV_NONE;

    return job;
}

gboolean sond_client_archiv_start(SondClient *client, const gchar *library_name,
                                  const gchar *archiv_name, gboolean restore,
                                  GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), FALSE);
    g_return_val_if_fail(library_name != NULL && archiv_name != NULL, FALSE);

    JsonBuilder *builder = json_builder_new();
    JsonGenerator *generator = json_generator_new();
    JsonNode *root = NULL;
    gchar *body = NULL;
    JsonParser *parser = NULL;
    guint status = 0;
    gboolean ok = FALSE;

    json_builder_begin_object(builder);
    json_builder_set_member_name(builder, "library_name");
    json_builder_add_string_value(builder, library_name);
    json_builder_set_member_name(builder, "archiv_name");
    json_builder_add_string_value(builder, archiv_name);
    json_builder_end_object(builder);
    root = json_builder_get_root(builder);
    json_generator_set_root(generator, root);
    body = json_generator_to_data(generator, NULL);
    json_node_free(root);
    g_object_unref(generator);
    g_object_unref(builder);

    if (archiv_request(client, "POST", restore ? "/archiv/restore" : "/archiv/start",
            body, &status, &parser, error)) {
        const gchar *text = archiv_server_error(parser);

        if (status == 200) {
            ok = TRUE;
        } else if (status == 409) {
            g_set_error(error, SOND_CLIENT_ERROR, SOND_CLIENT_ERROR_BUSY, "%s",
                    text ? text : "Auf dem Server läuft bereits ein Archivierungsjob");
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "%s fehlgeschlagen (HTTP %u): %s",
                    restore ? "Wiederherstellung" : "Archivierung", status,
                    text ? text : "");
        }
    }

    g_clear_object(&parser);
    g_free(body);

    return ok;
}

SondArchivJob* sond_client_archiv_status(SondClient *client, const gchar *library_name,
                                         GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);
    g_return_val_if_fail(library_name != NULL, NULL);

    gchar *esc = g_uri_escape_string(library_name, NULL, FALSE);
    gchar *query = g_strdup_printf("/archiv/status?library_name=%s", esc);
    JsonParser *parser = NULL;
    guint status = 0;
    SondArchivJob *job = NULL;

    g_free(esc);
    if (archiv_request(client, "GET", query, NULL, &status, &parser, error)) {
        if (status == 200 && parser) {
            job = archiv_job_from_json(json_node_get_object(json_parser_get_root(parser)));
            if (!job->library_name)
                job->library_name = g_strdup(library_name);
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Status der Archivierung nicht lesbar (HTTP %u)", status);
        }
    }

    g_clear_object(&parser);
    g_free(query);

    return job;
}

GPtrArray* sond_client_archiv_jobs(SondClient *client, GError **error) {
    g_return_val_if_fail(SOND_IS_CLIENT(client), NULL);

    JsonParser *parser = NULL;
    guint status = 0;
    GPtrArray *jobs = NULL;

    if (archiv_request(client, "GET", "/archiv/status", NULL, &status, &parser, error)) {
        JsonObject *obj = parser ? json_node_get_object(json_parser_get_root(parser)) : NULL;

        if (status == 200 && obj && json_object_has_member(obj, "jobs") &&
                JSON_NODE_HOLDS_ARRAY(json_object_get_member(obj, "jobs"))) {
            JsonArray *arr = json_object_get_array_member(obj, "jobs");

            jobs = g_ptr_array_new_with_free_func((GDestroyNotify) sond_archiv_job_free);
            for (guint i = 0; i < json_array_get_length(arr); i++) {
                JsonObject *o = json_array_get_object_element(arr, i);

                if (o)
                    g_ptr_array_add(jobs, archiv_job_from_json(o));
            }
        } else {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Jobliste der Archivierung nicht lesbar (HTTP %u)", status);
        }
    }

    g_clear_object(&parser);

    return jobs;
}
