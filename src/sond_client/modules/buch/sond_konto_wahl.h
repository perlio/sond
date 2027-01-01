/*
 sond (sond_konto_wahl.h) - Akten, Beweisstücke, Unterlagen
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

/* Konten zum Ankreuzen: Knopf mit Liste, "Alle", "Keines" und Haken je Gruppe */

#ifndef SOND_KONTO_WAHL_H
#define SOND_KONTO_WAHL_H

#include <gtk/gtk.h>

#include "sond_konto.h"

G_BEGIN_DECLS

typedef void (*SondKontoWahlGeaendert)(gpointer user_data);

/* @geld: nur Konten, von denen gebucht wird (Bank, Kasse, Umbuchungen); sonst alle, nach
 * Kontenklassen gruppiert. @geaendert, wenn der Benutzer die Auswahl ändert */
GtkWidget* sond_konto_wahl_new(gboolean geld, SondKontoWahlGeaendert geaendert,
		gpointer user_data);
/* @konten element-type SondKonto, nach Nummer; abgewählt bleibt abgewählt, Neues ist angehakt */
void sond_konto_wahl_fuellen(GtkWidget *wahl, GPtrArray *konten);
/* FALSE nur für abgewählte Nummern */
gboolean sond_konto_wahl_hat(GtkWidget *wahl, const gchar *nummer);

G_END_DECLS

#endif
