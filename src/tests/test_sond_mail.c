/* Tests für sond_mail: Adressen, Nachricht, Senden an einen nachgestellten SMTP-Server */
#include <string.h>
#include <glib/gstdio.h>
#include <gio/gio.h>

#include "../sond_mail.h"

static void test_adressen(void) {
    g_auto(GStrv) zwei = sond_mail_adressen(" a@x.de; b@y.de, ", NULL);
    static const gchar *falsch[] = { "", "ax.de", "@x.de", "a@", "a@x.de>", "a@x.de\r\nBcc: b@y.de" };

    g_assert_cmpuint(g_strv_length(zwei), ==, 2);
    g_assert_cmpstr(zwei[0], ==, "a@x.de");
    g_assert_cmpstr(zwei[1], ==, "b@y.de");
    for (guint i = 0; i < G_N_ELEMENTS(falsch); i++) {
        GError *error = NULL;

        g_assert_null(sond_mail_adressen(falsch[i], &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
    }
}

typedef struct {
    GSocketListener *listener;
    GString *kommandos;
    GString *daten;
} FakeSmtp;

static void antworten(GOutputStream *aus, const gchar *zeile) {
    g_output_stream_write_all(aus, zeile, strlen(zeile), NULL, NULL, NULL);
}

static gpointer fake_smtp(gpointer data) {
    FakeSmtp *f = data;
    GSocketConnection *verbindung = g_socket_listener_accept(f->listener, NULL, NULL, NULL);
    GDataInputStream *ein = NULL;
    GOutputStream *aus = NULL;
    gboolean in_daten = FALSE;
    gchar *zeile = NULL;

    g_assert_nonnull(verbindung);
    ein = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(verbindung)));
    g_data_input_stream_set_newline_type(ein, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
    aus = g_io_stream_get_output_stream(G_IO_STREAM(verbindung));
    antworten(aus, "220 test\r\n");
    while ((zeile = g_data_input_stream_read_line(ein, NULL, NULL, NULL))) {
        if (in_daten) {
            if (!strcmp(zeile, ".")) {
                in_daten = FALSE;
                antworten(aus, "250 ok\r\n");
            } else
                g_string_append_printf(f->daten, "%s\n", zeile);
        } else {
            g_string_append_printf(f->kommandos, "%s\n", zeile);
            if (g_str_has_prefix(zeile, "DATA")) {
                in_daten = TRUE;
                antworten(aus, "354 los\r\n");
            } else if (strstr(zeile, "abgelehnt@"))
                antworten(aus, "550 unbekannt\r\n");
            else if (g_str_has_prefix(zeile, "QUIT")) {
                antworten(aus, "221 ende\r\n");
                g_free(zeile);
                break;
            } else
                antworten(aus, "250 ok\r\n");
        }
        g_free(zeile);
    }
    g_object_unref(ein);
    g_object_unref(verbindung);

    return NULL;
}

static void test_senden(void) {
    g_autofree gchar *pfad = NULL;
    const gchar *dateien[] = { NULL, NULL };
    const gchar *empfaenger[] = { "gericht@example.org", "kanzlei@example.org", NULL };
    const gchar *abgelehnt[] = { "abgelehnt@example.org", NULL };
    g_autoptr(GBytes) nachricht = NULL;
    g_autoptr(GBytes) fertig = NULL;
    GError *error = NULL;
    gint fd = g_file_open_tmp("sond-mail-XXXXXX.pdf", &pfad, NULL);

    g_assert_cmpint(fd, >=, 0);
    g_close(fd, NULL);
    g_assert_true(g_file_set_contents(pfad, "%PDF-test", -1, NULL));
    dateien[0] = pfad;

    nachricht = sond_mail_bauen("gericht@example.org", "Müller ./. Meier",
            "Sehr geehrte Damen und Herren,\n.\nanbei.", dateien, &error);
    g_assert_no_error(error);
    fertig = sond_mail_absender(nachricht, "kanzlei@example.org", &error);
    g_assert_no_error(error);
    {
        g_autofree gchar *betreff = NULL;
        g_autofree gchar *an = sond_mail_an(nachricht, &betreff);

        g_assert_cmpstr(an, ==, "gericht@example.org");
        g_assert_cmpstr(betreff, ==, "Müller ./. Meier");
    }
    /* Entwurf: ohne Empfänger möglich, Text und Betreff kommen unverändert zurück */
    {
        g_autoptr(GBytes) entwurf = sond_mail_entwurf("", "Grüße", "Zeile eins\n\nZeile zwei\n",
                &error);
        g_autofree gchar *an = NULL, *betreff = NULL, *text = NULL;

        g_assert_no_error(error);
        sond_mail_lesen(entwurf, &an, &betreff, &text);
        g_assert_cmpstr(an, ==, "");
        g_assert_cmpstr(betreff, ==, "Grüße");
        g_assert_cmpstr(text, ==, "Zeile eins\n\nZeile zwei\n");
        g_assert_null(sond_mail_entwurf("kaputt", "x", "y", &error));
        g_assert_nonnull(error);
        g_clear_error(&error);
    }

    for (guint runde = 0; runde < 2; runde++) {
        FakeSmtp f = { g_socket_listener_new(), g_string_new(NULL), g_string_new(NULL) };
        guint16 port = g_socket_listener_add_any_inet_port(f.listener, NULL, NULL);
        SondSmtp smtp = { "127.0.0.1", port, "none", "kanzlei@example.org", NULL, NULL };
        GThread *thread = g_thread_new("smtp", fake_smtp, &f);
        gboolean ok = sond_mail_senden(&smtp, runde ? abgelehnt : empfaenger, fertig, &error);

        g_thread_join(thread);
        if (runde) {
            g_assert_false(ok);
            g_assert_nonnull(error);
            g_clear_error(&error);
            g_assert_cmpuint(f.daten->len, ==, 0);
        } else {
            g_assert_no_error(error);
            g_assert_true(ok);
            g_assert_nonnull(strstr(f.kommandos->str, "MAIL FROM:<kanzlei@example.org>"));
            g_assert_nonnull(strstr(f.kommandos->str, "RCPT TO:<gericht@example.org>"));
            g_assert_nonnull(strstr(f.kommandos->str, "RCPT TO:<kanzlei@example.org>"));
            g_assert_nonnull(strstr(f.daten->str, "From: kanzlei@example.org\n"));
            g_assert_nonnull(strstr(f.daten->str, "To: gericht@example.org\n"));
            g_assert_nonnull(strstr(f.daten->str, "Message-Id: <"));
            g_assert_nonnull(strstr(f.daten->str, "application/pdf"));
            g_assert_nonnull(strstr(f.daten->str, "JVBERi10ZXN0"));   /* "%PDF-test" */
            /* die Blindkopie steht nicht in den Kopfzeilen */
            g_assert_null(strstr(f.daten->str, "Bcc:"));
        }
        g_string_free(f.kommandos, TRUE);
        g_string_free(f.daten, TRUE);
        g_object_unref(f.listener);
    }
    g_remove(pfad);
}

void test_sond_mail_register(void) {
    g_test_add_func("/sond_mail/adressen", test_adressen);
    g_test_add_func("/sond_mail/senden", test_senden);
}
