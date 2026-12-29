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

/* Aktenbibliothek und Ordner der Vorlagen (g_free) */
gboolean sond_mail_verzeichnisse(SondClient *client, gint64 akte_id, gchar **akte_dir,
		gchar **vorlagen_dir, GError **error);

/* absolute Pfade der Anlagen von @d, je aus der Bibliothek der Akte, in der sie liegen
 * (g_strfreev; leer ohne Anlagen), NULL bei Fehler */
gchar** sond_mail_anlagen(SondClient *client, const SondDokument *d, GError **error);

/* Durchschrift: @anhang (absoluter Pfad) mit @text senden. @gesendet bekommt den Pfad der
 * abgelegten Mail relativ zu @akte_dir (Ordner "Ausgang", Name beginnt mit @name), NULL wenn
 * das Ablegen scheiterte. Bei Abbruch wird nichts gerufen. */
void sond_mail_fenster_durchschrift(GtkWindow *parent, SondClient *client, const gchar *akte_dir,
		const gchar *name, const gchar *adresse, const gchar *betreff, const gchar *text,
		const gchar *anhang, void (*gesendet)(const gchar *eml, gpointer user_data),
		gpointer user_data);

G_END_DECLS

#endif
