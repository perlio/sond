/*
 sond (sond_akten.h) - Akten, Beweisstücke, Unterlagen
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

/*
 * Akten, wie sie die lokale Kopie liefert (s. sond_akten_db.h), samt Suche darin und
 * Registernummern. Frei von GTK.
 */

#ifndef SOND_AKTEN_H
#define SOND_AKTEN_H

#include <glib.h>

/* Zustand einer Akte laut Server */
typedef enum {
    SOND_AKTE_ZUSTAND_UNBEKANNT = 0,
    SOND_AKTE_ZUSTAND_NICHT_ANGELEGT,
    SOND_AKTE_ZUSTAND_AKTIV,
    SOND_AKTE_ZUSTAND_ABGELEGT,
    SOND_AKTE_ZUSTAND_ARCHIVIERT
} SondAkteZustand;

typedef struct {
    gint64   id;                  /* Knoten der Akte */
    gchar   *library_name;        /* "2026-23" */
    guint    lfd_nr;              /* 23 */
    guint    year;                /* 2026 */
    gchar   *bezeichnung;         /* nullable: Aktenbezeichnung */
    gchar   *gegenstand;          /* nullable: Gegenstand (unterscheidet gleiche Bezeichnungen) */
    SondAkteZustand zustand;
    gchar   *archiv;              /* nullable: Name des Archivs, wenn archiviert */
    gchar   *sb;                  /* nullable: Kürzel, durch Komma getrennt */
    gchar   *ablnr;               /* nullable: Ablagenummer der letzten Ablage */
} SondAkteEintrag;

void sond_akte_eintrag_free(SondAkteEintrag *eintrag);

/**
 * sond_akten_suchen:
 * @alle: (element-type SondAkteEintrag)
 * @text: Suchtext
 *
 * Erkennt RegNr ("23/26", "23/2026", "2026-23", nur "23" = jedes Jahr) und
 * sonst Wörter: jedes Wort muss in Bezeichnung, Gegenstand oder Library-Name
 * vorkommen
 * (ohne Beachtung der Groß-/Kleinschreibung). Leerer Text liefert alle.
 *
 * Returns: (transfer container) (element-type SondAkteEintrag): Treffer in der
 *          Reihenfolge von @alle; die Einträge gehören @alle
 */
GPtrArray* sond_akten_suchen(GPtrArray *alle, const gchar *text);

/**
 * sond_akten_parse_regnr:
 * @regnr_str: Eingabe, z.B. "23/26" oder "2326"
 * @lfd_nr: (out): laufende Nummer
 * @year: (out): Jahr (vollständig)
 *
 * Returns: TRUE, wenn die Eingabe eine Registernummer ist
 */
gboolean sond_akten_parse_regnr(const gchar *regnr_str, guint *lfd_nr, guint *year);

/**
 * sond_akten_ist_regnr:
 *
 * Hat der Text die Form einer Registernummer (nur Ziffern, mindestens drei, oder
 * mit einem "/")?
 */
gboolean sond_akten_ist_regnr(const gchar *str);

/**
 * sond_akten_regnr_anzeige:
 *
 * Returns: (transfer full): Anzeigeform "23/26"
 */
gchar* sond_akten_regnr_anzeige(guint lfd_nr, guint year);

/**
 * sond_akten_library_name:
 *
 * Returns: (transfer full): Name der Library, z.B. "2026-23"
 */
gchar* sond_akten_library_name(guint lfd_nr, guint year);

#endif /* SOND_AKTEN_H */
