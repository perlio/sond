/*
 sond (sond_kalender_hilfen.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SOND_KALENDER_HILFEN_H
#define SOND_KALENDER_HILFEN_H

#include <gtk/gtk.h>
#include "../../sond_client.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_db.h"

G_BEGIN_DECLS

/* Gemeinsame Hilfen der Termin-, Wiedervorlage- und Fristfenster */

gchar* kal_heute_iso(void);                         /* "JJJJ-MM-TT" */
gchar* kal_datum_anzeige(const gchar *iso);         /* "TT.MM.JJJJ", leer bei Fehler */
gchar* kal_zeit_anzeige(const gchar *iso);          /* "HH:MM" aus "JJJJ-MM-TTTHH:MM" */
gchar* kal_datum_zu_iso(const gchar *text);         /* "TT.MM.JJJJ", "TT.MM." oder "TT.MM.JJ"; NULL bei Fehler */
gchar* kal_zeit_zu_text(const gchar *text);         /* "H:MM" -> "HH:MM"; NULL bei Fehler */
gchar* kal_akte_regnr(SondGraphNode *akte);         /* "69/26" */
gchar* kal_akte_text(SondGraphNode *akte);          /* "69/26 Kurzbezeichnung" */
gchar* kal_fehlertext(const GError *error);         /* auch "Gesperrt von X." */
void kal_eigenschaft_setzen(SondGraphNode *node, const gchar *key, const gchar *wert);   /* leer = entfernen */

/* Eigenschaft "rolle" eines Mitarbeiters (Knoten "Sachbearbeiter"); ohne Angabe Anwalt */
#define KAL_ROLLE_ANWALT "Anwalt"
#define KAL_ROLLE_SEKRETARIAT "Sekretariat"

/* Benutzername -> Kürzel aller Mitarbeiter, auch der ausgeschiedenen; nie NULL */
GHashTable* kal_sb_konten_laden(SondClient *client);
/* Kürzel der aktiven Mitarbeiter, sortiert; @eigenes (nullable) = Kürzel des angemeldeten Kontos */
GPtrArray* kal_sb_kuerzel_laden(SondClient *client, gchar **eigenes);
/* Ebenso; @sekretariat (nullable) = das angemeldete Konto gehört zum Sekretariat;
 * @nur_anwaelte: nur, auf wen eine Akte laufen kann */
GPtrArray* kal_sb_laden(SondClient *client, gchar **eigenes, gboolean *sekretariat,
        gboolean nur_anwaelte);

/* Die Terminkategorien stehen fest; im Termin und an der Terminart steht unter "kat" nur das Kürzel.
 * Die Terminarten sind Knoten Terminart im Graph. */
typedef struct {
    const gchar *kuerzel;   /* "G", "D", "P", "S" */
    const gchar *name;
    const gchar *akte;      /* "pflicht", "optional" oder "keine" */
    gboolean sperre;        /* Sperrzeiten: stehen oben in der Leiste */
    gboolean gericht;       /* Gerichtstermine: Gericht und Aktenzeichen statt Ort */
} KalKategorie;

/* Im Termin steht unter "art" das Kürzel der Art; es liegt fest, der Name ist änderbar */
typedef struct {
    gchar *kuerzel;
    gchar *name;
    gchar *kategorie;       /* Kürzel der Kategorie, leer = keiner zugeordnet */
    gboolean ausgelaufen;   /* wird nicht mehr angeboten */
    gint sort;
} KalArt;

typedef struct {
    GPtrArray *kategorien;  /* KalKategorie* */
    GPtrArray *arten;       /* KalArt* */
} KalListen;

KalListen* kal_listen_laden(SondClient *client);
void kal_listen_free(KalListen *listen);
/* Die festen Kategorien, @n Anzahl */
const KalKategorie* kal_kategorien(guint *n);

const KalKategorie* kal_listen_kategorie(const KalListen *listen, const gchar *kuerzel);

/* Name zum Kürzel der Art; das Kürzel selbst, wenn es keine solche Art gibt */
const gchar* kal_listen_art_name(const KalListen *listen, const gchar *kuerzel);

/* Gericht aus den Beteiligten einer Akte (Rolle Amtsgericht, Landgericht usw.) */
typedef struct {
    gchar *name;        /* Name des Kontakts */
    gchar *aktenzeichen;/* aus den Betreffzeilen der Beteiligter-Kante, leer = keines gefunden */
    gchar *instanz;
} KalGericht;

GPtrArray* kal_gerichte_der_akte(SondClient *client, gint64 akte_id);      /* KalGericht*, nie NULL */
gchar* kal_gericht_kurz(const gchar *name);                                 /* "Amtsgericht Bonn" -> "AG Bonn" */
gchar* kal_aktenzeichen_suchen(const gchar *text);                          /* "12 Ls 345/26" aus einem Text, sonst NULL */

G_END_DECLS

#endif /* SOND_KALENDER_HILFEN_H */
