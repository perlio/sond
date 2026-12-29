/*
 sond (sond_eingang_fenster.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026  pelo america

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

#ifndef SOND_EINGANG_FENSTER_H
#define SOND_EINGANG_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* ein noch nicht verteilter Eingang */
typedef struct {
	gchar *schluessel;          /* Pfad, bei einer Mail "mail:<uidvalidity>:<uid>.eml" */
	gboolean is_dir, hinzugefuegt;
	gint64 mtime;
	/* nur Mails */
	guint32 uid, uidvalidity;
	gchar *von, *adresse, *betreff, *dateiname;
} SondPosten;

SondPosten* sond_posten_kopie(const SondPosten *p);
void sond_posten_free(gpointer data);

typedef struct {
	gboolean weiter;            /* "Importieren und weiter" */
	guint lfd_nr, year;         /* die gewählte Akte */
	const gchar *meldung;
} SondEingangErgebnis;

typedef void (*SondEingangFertig)(const SondPosten *posten, const SondEingangErgebnis *e,
		gpointer user_data);

/* Akte und Angaben zu @posten erfassen und importieren. @ordner ist der Posteingangsordner,
 * @konto das Postfach (beide nullable). @lfd_nr > 0 schlägt diese Akte vor. @fertig wird nur
 * nach einem Import gerufen; @halter lebt so lange wie das Fenster und geht als user_data mit. */
void sond_eingang_fenster_zeigen(GtkWindow *parent, SondClient *client, const SondPosten *posten,
		const gchar *ordner, const SondImap *konto, guint lfd_nr, guint year,
		gboolean mit_weiter,
		SondEingangFertig fertig, GObject *halter);

/* Dateien bzw. Ordner (@ordner_waehlen) wählen und eine Auswahl nach der anderen im
 * Eingangsfenster importieren; ausgelassen wird nichts, nur "Abbrechen" beendet die Folge. @lfd_nr > 0 legt
 * diese Akte fest. @fertig nach jedem Import. */
void sond_eingang_waehlen(GtkWindow *parent, SondClient *client, gboolean ordner_waehlen,
		guint lfd_nr, guint year, SondEingangFertig fertig, GObject *halter);

G_END_DECLS

#endif /* SOND_EINGANG_FENSTER_H */
