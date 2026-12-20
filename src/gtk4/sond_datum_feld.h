/*
 sond (gtk4/sond_datum_feld.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_DATUM_FELD_H
#define SOND_DATUM_FELD_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

/**
 * sond_datum_feld_new:
 *
 * Eingabefeld für ein Datum (TT.MM.JJJJ) mit Kalender-Symbol im Feld: ein Klick darauf öffnet einen
 * Kalender, ein Tag darin trägt das Datum ein. Das Feld ist ein GtkEntry und wird wie ein solches gelesen
 * und gesetzt (gtk_editable_get_text/_set_text). Nach der Wahl im Kalender löst es "activate" aus.
 * Eingaben "TT.MM.", "TT.MM.JJ" und "TT.MM.JJJJ" lesen sich mit sond_datum_feld_parse.
 *
 * Returns: (transfer none): das neue Feld
 */
GtkWidget* sond_datum_feld_new(void);

/**
 * sond_datum_feld_parse:
 * @text: Eingabe "TT.MM.", "TT.MM.JJ" oder "TT.MM.JJJJ" (ohne Jahr: das laufende)
 * @datum: (out): gelesenes Datum
 *
 * Returns: TRUE, wenn @text ein gültiges Datum ist
 */
gboolean sond_datum_feld_parse(const gchar *text, GDate *datum);

G_END_DECLS

#endif /* SOND_DATUM_FELD_H */
