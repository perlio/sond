/*
 * E-Mails der Akte: verfassen, als .eml unter "Ausgang" ablegen, später über sond_server senden.
 */
#ifndef SOND_MAIL_FENSTER_H_INCLUDED
#define SOND_MAIL_FENSTER_H_INCLUDED

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* Nachricht verfassen. @erzeugt bekommt sie ohne Absender, NULL bei Abbruch; gesendet wird
 * nichts. @dateien: absolute Pfade der Anlagen. */
void sond_mail_fenster(GtkWindow *parent, const gchar *adresse, const gchar *betreff,
		const gchar *text, const gchar *const *dateien,
		void (*erzeugt)(GBytes *nachricht, gpointer user_data), gpointer user_data);

/* Begleittext laut Vorlage (g_free) */
gchar* sond_mail_begleittext(const gchar *vorlagen_dir);

/* E-Mail-Adresse des ersten Empfängers von @d (g_free), NULL ohne */
gchar* sond_mail_adresse(SondClient *client, const SondDokument *d);

/* als "@ordner/@name.eml" (bei Bedarf mit Zähler) in @akte_dir ablegen; @relativ: g_free */
gboolean sond_mail_ablegen(const gchar *akte_dir, const gchar *ordner, const gchar *name,
		GBytes *nachricht,
		gchar **relativ, GError **error);

/* die abgelegte Nachricht senden und durch die gesendete ersetzen. TRUE mit @warnung (g_free),
 * wenn sie hinaus ist, aber nicht neu abgelegt werden konnte. */
gboolean sond_mail_datei_senden(SondClient *client, const gchar *pfad, gchar **warnung,
		GError **error);

/* Aktenbibliothek und Ordner der Vorlagen (g_free) */
gboolean sond_mail_verzeichnisse(SondClient *client, gint64 akte_id, gchar **akte_dir,
		gchar **vorlagen_dir, GError **error);

/* absolute Pfade der Anlagen von @d, je aus der Bibliothek der Akte, in der sie liegen
 * (g_strfreev; leer ohne Anlagen), NULL bei Fehler */
gchar** sond_mail_anlagen(SondClient *client, const SondDokument *d, GError **error);

G_END_DECLS

#endif
