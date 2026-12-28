/*
 * POST /mail/send: E-Mail eines angemeldeten Benutzers über den SMTP-Server der Kanzlei senden.
 * Abschnitt [smtp] der Konfiguration: host, port, security (starttls/tls), from, user,
 * password_file. Ohne Abschnitt ist E-Mail nicht eingerichtet.
 *
 * /mail/inbox, /mail/message, /mail/delete: das Kanzleipostfach, Abschnitt [imap]: host, port
 * (993, immer TLS), user, password_file, trash (nur, wenn der Server keinen Papierkorb
 * kennzeichnet).
 */
#ifndef SOND_SERVER_MAIL_H
#define SOND_SERVER_MAIL_H

#include <libsoup/soup.h>

#include "sond_server.h"

void sond_server_mail_config(GKeyFile *keyfile);

void sond_server_mail_handle(SoupServer *soup_server, SoupServerMessage *msg,
		const char *path, GHashTable *query, gpointer user_data);

void sond_server_mail_post_handle(SoupServer *soup_server, SoupServerMessage *msg,
		const char *path, GHashTable *query, gpointer user_data);

#endif
