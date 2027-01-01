/*
 sond (sond_kontakt_suche.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTAKT_SUCHE_H
#define SOND_KONTAKT_SUCHE_H

#include <gtk/gtk.h>
#include "../../sond_client.h"

G_BEGIN_DECLS

/* Gewählter oder neu angelegter Kontakt */
typedef void (*KontaktGewaehlt)(gint64 kontakt_id, const gchar *name, gpointer user_data);

/* Fenster: Name eingeben, vorhandene Kontakte wählen oder neu anlegen; @nur_art "P", "O" oder NULL für beide */
void sond_kontakt_suche(GtkWindow *parent, SondClient *client, const gchar *titel, const gchar *nur_art,
        KontaktGewaehlt gewaehlt, gpointer user_data);

/* Eingabefeld mit Trefferliste darunter, für Formulare. @gewaehlt meldet den gewählten Kontakt,
 * mit ID 0, sobald die Eingabe nicht mehr zu ihm passt. */
GtkWidget* sond_kontakt_feld_new(SondClient *client, KontaktGewaehlt gewaehlt, gpointer user_data);

/* den schon gewählten Kontakt zeigen, ohne Meldung; ID 0 = keiner */
void sond_kontakt_feld_setzen(GtkWidget *feld, gint64 kontakt_id, const gchar *name);

void sond_kontakt_feld_fokus(GtkWidget *feld);

G_END_DECLS

#endif
