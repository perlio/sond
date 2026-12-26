/*
 * Fenster "E-Mail senden": Empfänger, Betreff, Text; Anlagen sind das ausgefertigte PDF und
 * die Anlage des Schreibens. Gesendet wird über sond_server, die Mail liegt danach neben dem
 * PDF in der Akte.
 */
#ifndef SOND_MAIL_FENSTER_H_INCLUDED
#define SOND_MAIL_FENSTER_H_INCLUDED

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

/* @hinweis (nullable): was nach dem Senden geschieht. @fertig: nach dem Senden oder wenn der
 * Versand nur vermerkt werden soll; nicht bei Abbrechen */
void sond_mail_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		const SondDokument *d, const gchar *hinweis, void (*fertig)(gpointer),
		gpointer user_data);

G_END_DECLS

#endif
