/*
 sond (sond_schriftverkehr.h) - Akten, Beweisstücke, Unterlagen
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

/* Schriftverkehr einer Akte: Liste, neues Schreiben, Einstellung der Vorlagen */

#ifndef SOND_SCHRIFTVERKEHR_H
#define SOND_SCHRIFTVERKEHR_H

#include <gtk/gtk.h>

#include "../../sond_client.h"

G_BEGIN_DECLS

/* Seite der Akte: Liste mit den Knöpfen "Neues Schreiben" und "Öffnen" */
GtkWidget* sond_schriftverkehr_new(void);

/* Schreiben der Akte laden und anzeigen; @akte_id <= 0 leert die Liste */
void sond_schriftverkehr_laden(GtkWidget *seite, SondClient *client, gint64 akte_id);

/* @knopf der Akte in die Leiste der E-Akte, neben "Neu"; freigeschaltet wird er vom Aufrufer */
void sond_schriftverkehr_neben_neu(GtkWidget *seite, GtkWidget *knopf);

/* FALSE sperrt "Neues Schreiben" (abgelegte Akte) */
void sond_schriftverkehr_set_aenderbar(GtkWidget *seite, gboolean aenderbar);

/* der Pfeil, der in der E-Akte einen Eingang kennzeichnet */
GtkWidget* sond_schriftverkehr_zeichen_eingang(void);

/* Datei @datei (relativ zur Library der Akte) mit der Anwendung des Systems öffnen */
void sond_schriftverkehr_datei_oeffnen(GtkWindow *parent, SondClient *client, guint lfd_nr,
		guint year, const gchar *datei);

/* Seite der Verwaltung: Bibliothek mit dem Ordner "Vorlagen" */
GtkWidget* sond_schriftverkehr_einstellungen_seite_new(SondClient *client);

G_END_DECLS

#endif
