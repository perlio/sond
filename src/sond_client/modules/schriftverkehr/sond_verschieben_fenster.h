/*
 * Fenster "In andere Akte": einen falsch zugeordneten Eingang samt Dateien und Eingangsstempel
 * in eine andere Akte verschieben; dort ist er neu zu verfügen.
 */
#ifndef SOND_VERSCHIEBEN_FENSTER_H_INCLUDED
#define SOND_VERSCHIEBEN_FENSTER_H_INCLUDED

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* @akte_id, @lfd_nr, @year: die Akte, in der der Eingang jetzt liegt. @fertig nur nach dem
 * Verschieben */
void sond_verschieben_fenster(GtkWindow *parent, SondClient *client, gint64 dokument_id,
		gint64 akte_id, guint lfd_nr, guint year, void (*fertig)(gpointer), gpointer user_data,
		GDestroyNotify destroy);

G_END_DECLS

#endif
