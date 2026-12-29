/* Tests für sond_imap: Lesen und Löschen an einem nachgestellten IMAP-Server */

#include <string.h>
#include <gio/gio.h>

#include "../sond_imap.h"

#define KOPF "From: =?utf-8?q?M=C3=BCller?= <m@example.org>\r\nSubject: 23/26 Termin\r\n\r\n"

typedef struct {
    GSocketListener *listener;
    gboolean move;          /* kennt der Server UID MOVE? */
    GString *befehle;       /* was er bekommen hat */
    gchar *passwort;
} Server;

static void senden(GOutputStream *aus, const gchar *text) {
    g_output_stream_write_all(aus, text, strlen(text), NULL, NULL, NULL);
}

static gpointer server_thread(gpointer data) {
    Server *s = data;
    g_autoptr(GSocketConnection) c = g_socket_listener_accept(s->listener, NULL, NULL, NULL);
    g_autoptr(GDataInputStream) ein = g_data_input_stream_new(
            g_io_stream_get_input_stream(G_IO_STREAM(c)));
    GOutputStream *aus = g_io_stream_get_output_stream(G_IO_STREAM(c));
    gchar *zeile = NULL;

    g_data_input_stream_set_newline_type(ein, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
    senden(aus, "* OK bereit\r\n");
    while ((zeile = g_data_input_stream_read_line(ein, NULL, NULL, NULL))) {
        gchar *leer = strchr(zeile, ' ');
        g_autofree gchar *marke = g_strndup(zeile, leer ? leer - zeile : 0);
        const gchar *b = leer ? leer + 1 : "";
        g_autofree gchar *ok = g_strdup_printf("%s OK\r\n", marke);
        gboolean ende = FALSE;

        g_string_append_printf(s->befehle, "%s\n", b);
        if (g_str_has_prefix(b, "LOGIN ")) {
            senden(aus, "+ weiter\r\n");
            s->passwort = g_data_input_stream_read_line(ein, NULL, NULL, NULL);
        } else if (g_str_has_prefix(b, "SELECT "))
            senden(aus, "* 2 EXISTS\r\n* OK [UIDVALIDITY 7] ok\r\n");
        else if (g_str_has_prefix(b, "UID SEARCH"))
            senden(aus, "* SEARCH 12 5\r\n");
        else if (g_str_has_prefix(b, "UID FETCH") && strstr(b, "HEADER")) {
            g_autofree gchar *a = g_strdup_printf("* 1 FETCH (UID 5 RFC822.SIZE 100 "
                    "INTERNALDATE \" 7-Dec-2026 09:15:00 +0100\" BODY[HEADER.FIELDS (FROM SUBJECT DATE)] {%" G_GSIZE_FORMAT "}\r\n%s)\r\n",
                    strlen(KOPF), KOPF);
            /* UID hinter dem Literal */
            g_autofree gchar *z = g_strdup_printf("* 2 FETCH (BODY[HEADER.FIELDS (FROM SUBJECT "
                    "DATE)] {%" G_GSIZE_FORMAT "}\r\n%s UID 12 RFC822.SIZE 200 "
                    "INTERNALDATE \"28-Dec-2026 17:30:05 +0000\")\r\n",
                    strlen(KOPF), KOPF);

            senden(aus, a);
            senden(aus, z);
        } else if (g_str_has_prefix(b, "UID FETCH"))
            senden(aus, "* 1 FETCH (UID 5 BODY[] {7}\r\na\r\nb}\r\n)\r\n");
        else if (g_str_has_prefix(b, "LIST "))
            senden(aus, "* LIST (\\HasNoChildren) \"/\" INBOX\r\n"
                    "* LIST (\\Trash) \"/\" \"Gel&APY-schte\"\r\n");
        else if (g_str_has_prefix(b, "UID MOVE") && !s->move) {
            g_free(ok);
            ok = g_strdup_printf("%s BAD unbekannt\r\n", marke);
        } else if (g_str_has_prefix(b, "LOGOUT"))
            ende = TRUE;
        senden(aus, ok);
        g_free(zeile);
        if (ende)
            break;
    }

    return NULL;
}

static void durchlauf(gboolean move) {
    Server s = { g_socket_listener_new(), move, g_string_new(NULL), NULL };
    guint16 port = g_socket_listener_add_any_inet_port(s.listener, NULL, NULL);
    GThread *thread = g_thread_new("imap", server_thread, &s);
    SondImap konto = { "127.0.0.1", port, FALSE, "kanzlei", "ge\"heim ö", NULL };
    SondImapVerbindung *v = sond_imap_oeffnen(&konto, NULL);
    GPtrArray *mails = NULL;
    GBytes *mail = NULL;
    SondImapMail *m = NULL;
    gsize n = 0;

    g_assert_nonnull(v);
    g_assert_cmpuint(sond_imap_uidvalidity(v), ==, 7);
    mails = sond_imap_liste(v, 100, NULL);
    g_assert_cmpuint(mails->len, ==, 2);
    m = g_ptr_array_index(mails, 1);
    g_assert_cmpuint(m->uid, ==, 12);
    g_assert_cmpuint(m->groesse, ==, 200);
    g_assert_cmpint(m->eingang, ==, 1798479005);
    g_assert_cmpint(((SondImapMail*) g_ptr_array_index(mails, 0))->eingang, ==, 1796631300);
    g_assert_cmpuint(g_bytes_get_size(m->kopf), ==, strlen(KOPF));
    mail = sond_imap_holen(v, 5, NULL);
    g_assert_cmpmem(g_bytes_get_data(mail, &n), g_bytes_get_size(mail), "a\r\nb}\r\n", 7);
    g_assert_true(sond_imap_entfernen(v, 5, NULL));
    sond_imap_schliessen(v);
    g_thread_join(thread);

    g_assert_cmpstr(s.passwort, ==, "ge\"heim ö");
    g_assert_nonnull(strstr(s.befehle->str, "UID FETCH 5,12 "));
    g_assert_nonnull(strstr(s.befehle->str, "UID MOVE 5 \"Gel&APY-schte\""));
    g_assert_cmpint(strstr(s.befehle->str, "UID EXPUNGE 5") != NULL, ==, !move);
    /* nie ein EXPUNGE, das auch anderes mitnähme */
    g_assert_null(strstr(s.befehle->str, "\nEXPUNGE"));

    g_bytes_unref(mail);
    g_ptr_array_unref(mails);
    g_string_free(s.befehle, TRUE);
    g_free(s.passwort);
    g_object_unref(s.listener);
}

static void test_move(void) {
    durchlauf(TRUE);
}

static void test_ohne_move(void) {
    durchlauf(FALSE);
}

void test_sond_imap_register(void) {
    g_test_add_func("/sond_imap/move", test_move);
    g_test_add_func("/sond_imap/ohne_move", test_ohne_move);
}
