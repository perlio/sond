/*
 * E-Mail bauen (GMime) und per SMTP senden (libcurl). Ohne GTK; der Client baut die Nachricht,
 * sond_server setzt den Absender und sendet.
 */
#ifndef SOND_MAIL_H_INCLUDED
#define SOND_MAIL_H_INCLUDED

#include <glib.h>

G_BEGIN_DECLS

typedef struct {
	gchar *host;
	gint port;
	gchar *security;    /* "starttls", "tls" oder "none" */
	gchar *from;        /* Absenderadresse */
	gchar *user;        /* nullable: ohne Anmeldung */
	gchar *password;
} SondSmtp;

/* Adressen aus "a@x.de, b@y.de" (g_strfreev); NULL, wenn keine oder eine ungültige dabei ist */
gchar** sond_mail_adressen(const gchar *liste, GError **error);

/* Nachricht ohne Absender; @dateien (NULL-terminiert, nullable) werden angehängt */
GBytes* sond_mail_bauen(const gchar *an, const gchar *betreff, const gchar *text,
		const gchar *const *dateien, GError **error);

/* wie oben, ohne Anlagen; @an darf leer sein (Entwurf) */
GBytes* sond_mail_entwurf(const gchar *an, const gchar *betreff, const gchar *text,
		GError **error);

/* Empfänger, Betreff und Text einer so gebauten Nachricht; alles nullable, fehlt etwas: "" */
void sond_mail_lesen(GBytes *nachricht, gchar **an, gchar **betreff, gchar **text);

/* dieselbe Nachricht mit Absender, Datum und Message-ID */
GBytes* sond_mail_absender(GBytes *nachricht, const gchar *from, GError **error);

gboolean sond_mail_senden(const SondSmtp *smtp, const gchar *const *empfaenger,
		GBytes *nachricht, GError **error);

/* die Adressen aus "An" einer gespeicherten Nachricht, mit Komma getrennt, und ihr Betreff
 * (nullable); NULL ohne Empfänger (g_free) */
gchar* sond_mail_an(GBytes *nachricht, gchar **betreff);

/* Absender, Betreff und Datum aus den Kopfzeilen einer Mail; alle Ausgaben nullable,
 * @datum als Ortszeit "JJJJ-MM-TTTHH:MM" */
void sond_mail_kopf(GBytes *kopf, gchar **name, gchar **adresse, gchar **betreff,
		gchar **datum);

G_END_DECLS

#endif
