/*
 sond (sond_kontakt_adresse.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KONTAKT_ADRESSE_H
#define SOND_KONTAKT_ADRESSE_H

#include <glib.h>

G_BEGIN_DECLS

/* Alle Zeichenketten dürfen NULL sein */
typedef struct {
    gboolean person;
    const gchar *geschlecht;    /* "m", "w" */
    const gchar *titel, *vorname, *adel, *name, *beruf;
    const gchar *organisation;  /* sonst: Zeilen von der Behörde bis zur Einheit, durch "\n" getrennt */
} KontaktEmpfaenger;

typedef struct {
    const gchar *strasse, *plz, *ort, *land;
    const gchar *pf_nr, *pf_plz, *pf_ort;
} KontaktPost;

/* Anschriftenblock. Mehrere Empfänger: Frauen zuerst. @adressat ersetzt Anrede und Namen, @bei ist die
 * Zeile "c/o Name" oder die Organisation, über die erreichbar; @vertreter ergibt "z. Hd. ..." unter
 * den Namen; @postfach: Postfach statt Straße. (g_free) */
gchar* kontakt_adressblock(const KontaktEmpfaenger *e, guint n, const gchar *vermerk, const gchar *adressat,
        const gchar *zusatz, const gchar *bei, const KontaktPost *post, gboolean postfach,
        const KontaktEmpfaenger *vertreter);

/* "Sehr geehrte Frau X, sehr geehrter Herr Y," (g_free) */
gchar* kontakt_briefanrede(const KontaktEmpfaenger *e, guint n);

/* Zweite Anredezeile für den Ansprechpartner einer Organisation, "sehr geehrte Frau X,": @name frei
 * eingegeben ("Dr. Erika von X"), genommen wird der Nachname samt Titel. NULL ohne "m"/"w". (g_free) */
gchar* kontakt_anrede_ansprechpartner(const gchar *geschlecht, const gchar *name);

G_END_DECLS

#endif
