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
 * Akten-Liste des Clients, ohne Server: Die Akten ergeben sich aus den
 * Libraries im SeaDrive-Laufwerk (Verzeichnisnamen der Form "Jahr-Nr"); die
 * Bezeichnung und der Gegenstand stehen als Dateinamen (B~..., G~...) in
 * <Library>/.sond/akte (s. sond_akte_name.h), ein Verzeichnis für beide. Sind sie
 * offline nicht lesbar, greift eine lokale Merkliste (Library-Name -> Bezeichnung und
 * Gegenstand), die bei jedem erfolgreichen Lesen nachgeführt wird.
 *
 * Frei von GTK; nur glib und json-glib.
 */

#ifndef SOND_AKTEN_H
#define SOND_AKTEN_H

#include <glib.h>

/* Zustand einer Akte laut Server; die Merkliste hält den letzten bekannten Stand fest, damit er
 * auch ohne Server zur Verfügung steht (NICHT_ANGELEGT wird nie gemerkt) */
typedef enum {
    SOND_AKTE_ZUSTAND_UNBEKANNT = 0,
    SOND_AKTE_ZUSTAND_NICHT_ANGELEGT,
    SOND_AKTE_ZUSTAND_AKTIV,
    SOND_AKTE_ZUSTAND_ABGELEGT,
    SOND_AKTE_ZUSTAND_ARCHIVIERT
} SondAkteZustand;

typedef struct {
    gchar   *library_name;        /* "2026-23" */
    guint    lfd_nr;              /* 23 */
    guint    year;                /* 2026 */
    gchar   *library_dir;         /* Verzeichnis der Library im SeaDrive */
    gchar   *bezeichnung;         /* nullable: Aktenbezeichnung */
    gchar   *gegenstand;          /* nullable: Gegenstand (unterscheidet gleiche Bezeichnungen) */
    gboolean bezeichnung_gemerkt; /* aus der Merkliste, nicht aus der Library */
    SondAkteZustand zustand;      /* zuletzt bekannter Stand (Merkliste) */
    gchar   *archiv;              /* nullable: Name des Archivs, wenn archiviert */
} SondAkteEintrag;

void sond_akte_eintrag_free(SondAkteEintrag *eintrag);

/**
 * sond_akten_merkliste_pfad:
 *
 * Returns: (transfer full): Standardpfad der Merkliste
 *          (<Konfigurationsverzeichnis>/sond/akten.json)
 */
gchar* sond_akten_merkliste_pfad(void);

/**
 * sond_akten_lese_bezeichnung:
 * @library_dir: Verzeichnis einer Library
 *
 * Liest die Aktenbezeichnung aus dem einzigen Eintrag von .sond/akte. Bei
 * mehreren Einträgen gilt der in der Sortierung erste.
 *
 * Returns: (transfer full) (nullable): Bezeichnung oder NULL (kein Eintrag,
 *          Verzeichnis nicht lesbar)
 */
gchar* sond_akten_lese_bezeichnung(const gchar *library_dir);

/**
 * sond_akten_lese_gegenstand:
 * @library_dir: Verzeichnis einer Library
 *
 * Wie sond_akten_lese_bezeichnung(), für den G~-Eintrag in .sond/akte.
 *
 * Returns: (transfer full) (nullable): Gegenstand oder NULL
 */
gchar* sond_akten_lese_gegenstand(const gchar *library_dir);

/**
 * sond_akten_scan:
 * @seadrive_root: Wurzel des SeaDrive-Laufwerks
 * @merkliste: (nullable): Pfad der Merkliste; NULL = keine
 * @error: (nullable)
 *
 * Alle Akten-Libraries im SeaDrive, neueste zuerst (Jahr, dann Nummer
 * absteigend). Eine Library, die in mehreren Kategorien auftaucht, zählt
 * einmal. Gelesene Bezeichnungen werden in die Merkliste übernommen. Als archiviert gemerkte Akten,
 * die es im SeaDrive nicht mehr gibt, stehen ebenfalls in der Liste (library_dir NULL); liegt die
 * Library trotz "archiviert" im SeaDrive, ist der Stand veraltet (zustand UNBEKANNT).
 *
 * Returns: (transfer full) (element-type SondAkteEintrag) (nullable): Liste
 *          (g_ptr_array_unref()); NULL, wenn die Wurzel nicht lesbar ist
 */
GPtrArray* sond_akten_scan(const gchar *seadrive_root, const gchar *merkliste,
        GError **error);

/**
 * sond_akten_suchen:
 * @alle: Liste aus sond_akten_scan()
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
 * sond_akten_merken:
 * @merkliste: Pfad der Merkliste
 *
 * @bezeichnung: (nullable): NULL oder leer = unverändert
 * @gegenstand: (nullable): NULL = unverändert, "" = löschen
 *
 * Trägt Angaben in die Merkliste ein (z. B. nach einer Serverabfrage).
 */
void sond_akten_merken(const gchar *merkliste, const gchar *library_name,
        const gchar *bezeichnung, const gchar *gegenstand);

/**
 * sond_akten_zustand_merken:
 * @merkliste: Pfad der Merkliste
 * @zustand: Stand laut Server; UNBEKANNT und NICHT_ANGELEGT werden nicht gemerkt
 * @archiv: (nullable): Name des Archivs, nur bei ARCHIVIERT
 *
 * Merkt den Zustand einer Akte für die Arbeit ohne Server.
 */
void sond_akten_zustand_merken(const gchar *merkliste, const gchar *library_name,
        SondAkteZustand zustand, const gchar *archiv);

/**
 * sond_akten_bereinigen:
 * @merkliste: Pfad der Merkliste
 * @bekannt: (element-type utf8): Library-Namen, die der Server kennt
 *
 * Entfernt alle Merkeinträge, die nicht in @bekannt stehen. Nur aufrufen, wenn
 * der Server die vollständige Liste geliefert hat.
 */
void sond_akten_bereinigen(const gchar *merkliste, GPtrArray *bekannt);

/**
 * sond_akten_instanz_pruefen:
 * @merkliste: Pfad der Merkliste
 * @instanz_id: Kennung der Datenbank des Servers
 *
 * Die Merkliste gehört zu einem bestimmten Server. Weicht die gemerkte Kennung
 * ab (neue Volumes, anderer Server), wird die Merkliste verworfen; die Kennung
 * liegt in <merkliste>.instanz.
 */
void sond_akten_instanz_pruefen(const gchar *merkliste, const gchar *instanz_id);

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
