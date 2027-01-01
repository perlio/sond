/*
 sond (sond_module_kalender.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_kalender.h"
#include "../../sond_client_auffrischen.h"
#include "../../sond_client.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"
#include "../../../sond_graph/sond_graph_db.h"
#include "../sond_akten.h"
#include "sond_kalender_termin.h"
#include "sond_kalender_frist.h"
#include "sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"

#include <string.h>
#include <stdio.h>
#include <time.h>

#define KALENDER_TIMEOUT 15
#define KALENDER_MAX_TERMINE 3000
#define KALENDER_ID_STAPEL 1000

#define ACHSE 46.0          /* Breite der Zeitachse in Tages- und Wochenansicht */
#define RAND_RECHTS 14.0
#define STUNDE 40.0         /* Höhe einer Stunde im Raster */
#define KOPF_TAG 26.0       /* Höhe der Tagesüberschriften */
#define BAND_ZEILE 18.0     /* Höhe einer Zeile für ganztägige und mehrtägige Einträge */
#define BAND_MAX_ZEILEN 6   /* höher wird die Leiste nicht, darüber hinaus scrollt sie */
#define MONAT_KOPF 22.0
#define MONAT_ZEILE 120.0
#define MONAT_TEXT 15.0
#define MAX_SPALTEN 12

typedef enum {
    ANSICHT_TAG,
    ANSICHT_WOCHE,
    ANSICHT_MONAT
} Ansicht;

/* Ein Termin im Zwischenspeicher, mit den Werten, die das Zeichnen braucht */
typedef struct {
    gint64 id;              /* Knoten-ID des Termins */
    gint art;               /* 0 Termin, 1 Wiedervorlage, 2 Frist */
    gchar *titel;
    gchar *akte_text;
    gchar *tooltip;
    gchar **sb;             /* Kürzel, NULL-terminiert */
    gint tag_von;           /* Julianischer Tag */
    gint tag_bis;
    gint min_von;           /* Minuten seit Mitternacht am ersten Tag */
    gint min_bis;           /* Minuten am letzten Tag */
    gboolean ganz;          /* 00:00 bis 23:59 */
    gboolean band;          /* ganztägig oder mehrtägig: in der Leiste statt im Raster */
    gboolean vorlaeufig;
    gboolean aufgehoben;
    gboolean erledigt;          /* Frist */
    gboolean eilig;         /* Frist, die im Lauf des Tages endet: rot, mit Uhrzeit */
    gboolean sperre;        /* Kategorie Sperrzeit: steht in der Leiste ganz oben */
    gboolean akte_im_titel; /* der Titel nennt die Akte schon */
    gint lane;              /* Zeile in der Leiste, -1 = nicht im sichtbaren Bereich */
    GdkRGBA farbe;
} Eintrag;

typedef struct {
    gdouble x, y, w, h;
    gchar *text;
    gint64 id;              /* Termin hinter dem Feld, 0 = keiner */
    gint art;               /* wie Eintrag.art */
} Treffer;

typedef struct {
    SondClient *client;

    /* Bedienelemente */
    GtkWidget *entry_datum;
    GtkWidget *btn_tag;
    GtkWidget *btn_woche;
    GtkWidget *btn_monat;
    GtkWidget *titel;
    GtkWidget *sb_box;
    GtkWidget *chk_ehemalige;
    GtkWidget *chk_vorlaeufig;
    GtkWidget *chk_aufgehoben;
    GtkWidget *kopf_tage;   /* Tagesüberschriften, stehen fest */
    GtkWidget *kopf_scroll; /* Leiste der ganz- und mehrtägigen Einträge, begrenzt hoch */
    GtkWidget *kopf;
    GtkWidget *koerper;
    GtkWidget *scroll;
    GtkWidget *status;

    /* Zustand */
    Ansicht ansicht;
    GDate *datum;           /* gewählter Tag */
    gint erster;            /* Julianischer Tag des ersten dargestellten Tages */
    gint letzter;
    gboolean sb_geladen;
    gboolean aufbau;        /* Schalter werden gerade gesetzt: nichts auslösen */
    gboolean zu_scrollen;   /* beim nächsten Aufbau zu 7 Uhr scrollen */
    guint laden_timer;
    guint scroll_timer;

    /* Zwischenspeicher: alle Termine des Zeitraums, und die davon sichtbaren */
    GPtrArray *eintraege;   /* Eintrag*, Besitzer */
    GPtrArray *sichtbar;    /* Eintrag*, nicht Besitzer */
    GPtrArray *treffer_kopf;
    GPtrArray *treffer_koerper;
	SondAuffrischen *auffrischen;
} KalenderPrivate;

static const gchar *WOCHENTAGE[] = { "", "Mo", "Di", "Mi", "Do", "Fr", "Sa", "So" };
static const gchar *MONATE[] = { "", "Januar", "Februar", "März", "April", "Mai", "Juni", "Juli",
        "August", "September", "Oktober", "November", "Dezember" };

static void anzeige_neu(KalenderPrivate *priv);
static void laden(KalenderPrivate *priv);
static void laden_planen(KalenderPrivate *priv);

/* ========================================================================
 * Zeit und Datum
 * ======================================================================== */

static gboolean iso_zerlegen(const gchar *iso, gint *tag, gint *monat, gint *jahr) {
    if (iso == NULL || strlen(iso) < 10)
        return FALSE;

    return sscanf(iso, "%4d-%2d-%2d", jahr, monat, tag) == 3;
}

static const gchar* wochentag(gint tag, gint monat, gint jahr) {
    if (!g_date_valid_dmy((GDateDay)tag, (GDateMonth)monat, (GDateYear)jahr))
        return "";

    GDate *d = g_date_new_dmy((GDateDay)tag, (GDateMonth)monat, (GDateYear)jahr);
    GDateWeekday w = g_date_get_weekday(d);

    g_date_free(d);

    return WOCHENTAGE[(gint)w];
}

/* "Mo 20.07.2026", "Mo 20.07.2026 09:00-10:30" oder "Mo 20.07.2026 - Di 01.09.2026".
 * Von 00:00 bis 23:59 gilt als ganztägig (nur Datum). */
static gchar* zeit_anzeige(const gchar *beginn, const gchar *ende) {
    gint t1, m1, j1, t2, m2, j2;

    if (!iso_zerlegen(beginn, &t1, &m1, &j1))
        return g_strdup(beginn ? beginn : "");
    if (!iso_zerlegen(ende, &t2, &m2, &j2)) {
        t2 = t1;
        m2 = m1;
        j2 = j1;
        ende = beginn;
    }

    gboolean uhr_b = strlen(beginn) >= 16;
    gboolean uhr_e = strlen(ende) >= 16;
    gboolean ganz = uhr_b && uhr_e && strncmp(beginn + 11, "00:00", 5) == 0 &&
            strncmp(ende + 11, "23:59", 5) == 0;
    gboolean gleicher_tag = strncmp(beginn, ende, 10) == 0;

    if (ganz && gleicher_tag)
        return g_strdup_printf("%s %02d.%02d.%04d", wochentag(t1, m1, j1), t1, m1, j1);
    if (ganz)
        return g_strdup_printf("%s %02d.%02d.%04d - %s %02d.%02d.%04d",
                wochentag(t1, m1, j1), t1, m1, j1, wochentag(t2, m2, j2), t2, m2, j2);
    if (gleicher_tag) {
        if (uhr_b && uhr_e && strncmp(beginn + 11, ende + 11, 5) != 0)
            return g_strdup_printf("%s %02d.%02d.%04d %.5s-%.5s",
                    wochentag(t1, m1, j1), t1, m1, j1, beginn + 11, ende + 11);
        return g_strdup_printf("%s %02d.%02d.%04d%s%.5s", wochentag(t1, m1, j1), t1, m1, j1,
                uhr_b ? " " : "", uhr_b ? beginn + 11 : "");
    }

    return g_strdup_printf("%s %02d.%02d.%04d%s%.5s - %s %02d.%02d.%04d%s%.5s",
            wochentag(t1, m1, j1), t1, m1, j1, uhr_b ? " " : "", uhr_b ? beginn + 11 : "",
            wochentag(t2, m2, j2), t2, m2, j2, uhr_e ? " " : "", uhr_e ? ende + 11 : "");
}

static void datum_iso(const GDate *d, gchar *iso /* mindestens 11 Zeichen */) {
    g_snprintf(iso, 11, "%04d-%02d-%02d", (gint)g_date_get_year(d), (gint)g_date_get_month(d),
            (gint)g_date_get_day(d));
}

static gint julian_aus_iso(const gchar *iso) {
    gint t, m, j;

    if (!iso_zerlegen(iso, &t, &m, &j) || !g_date_valid_dmy((GDateDay)t, (GDateMonth)m, (GDateYear)j))
        return 0;

    GDate *d = g_date_new_dmy((GDateDay)t, (GDateMonth)m, (GDateYear)j);
    gint julian = (gint)g_date_get_julian(d);

    g_date_free(d);

    return julian;
}

static gint minuten_aus_iso(const gchar *iso, gint vorgabe) {
    gint h, m;

    if (iso == NULL || strlen(iso) < 16 || sscanf(iso + 11, "%2d:%2d", &h, &m) != 2)
        return vorgabe;

    return h * 60 + m;
}

static gint heute_julian(void) {
    GDate *d = g_date_new();
    gint julian;

    g_date_set_time_t(d, time(NULL));
    julian = (gint)g_date_get_julian(d);
    g_date_free(d);

    return julian;
}

/* Dargestellter Zeitraum: Tag, Woche (Montag bis Sonntag) oder Monat mit den
 * angrenzenden Tagen der ersten und letzten Woche */
static void bereich_berechnen(KalenderPrivate *priv, GDate *von, GDate *bis) {
    g_date_set_julian(von, g_date_get_julian(priv->datum));
    g_date_set_julian(bis, g_date_get_julian(priv->datum));

    if (priv->ansicht == ANSICHT_WOCHE) {
        g_date_subtract_days(von, (guint)g_date_get_weekday(von) - 1);
        g_date_add_days(bis, 7 - (guint)g_date_get_weekday(bis));
    } else if (priv->ansicht == ANSICHT_MONAT) {
        g_date_set_day(von, 1);
        g_date_subtract_days(von, (guint)g_date_get_weekday(von) - 1);
        g_date_set_day(bis, g_date_get_days_in_month(g_date_get_month(bis), g_date_get_year(bis)));
        g_date_add_days(bis, 7 - (guint)g_date_get_weekday(bis));
    }
}

/* ========================================================================
 * Zwischenspeicher
 * ======================================================================== */

static void eintrag_free(Eintrag *e) {
    if (e == NULL)
        return;
    g_free(e->titel);
    g_free(e->akte_text);
    g_free(e->tooltip);
    g_strfreev(e->sb);
    g_free(e);
}

static void treffer_free(Treffer *t) {
    g_free(t->text);
    g_free(t);
}

static void treffer_merken(GPtrArray *liste, gdouble x, gdouble y, gdouble w, gdouble h, const gchar *text,
        gint64 id, gint art) {
    Treffer *t = g_new0(Treffer, 1);

    t->id = id;
    t->art = art;
    t->x = x;
    t->y = y;
    t->w = w;
    t->h = h;
    t->text = g_strdup(text);
    g_ptr_array_add(liste, t);
}

static void priv_free(gpointer data) {
    KalenderPrivate *priv = data;

    sond_auffrischen_free(priv->auffrischen);
    if (priv->laden_timer)
        g_source_remove(priv->laden_timer);
    if (priv->scroll_timer)
        g_source_remove(priv->scroll_timer);
    g_ptr_array_unref(priv->eintraege);
    g_ptr_array_unref(priv->sichtbar);
    g_ptr_array_unref(priv->treffer_kopf);
    g_ptr_array_unref(priv->treffer_koerper);
    g_date_free(priv->datum);
    g_free(priv);
}

/* Akte-Anzeige "69/26 Kurzbezeichnung" zu einem Aktenknoten */
static gchar* akte_anzeige(SondGraphNode *akte) {
    GPtrArray *regnr = sond_graph_node_get_property(akte, "regnr");
    gchar *kurzb = sond_graph_node_get_property_string(akte, "kurzb");
    gchar *regnr_text = NULL;
    gchar *ergebnis = NULL;

    if (regnr != NULL && regnr->len >= 2) {
        guint jahr = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
        guint lfd = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);

        regnr_text = sond_akten_regnr_anzeige(lfd, jahr);
    }
    if (regnr != NULL)
        g_ptr_array_unref(regnr);

    ergebnis = g_strdup_printf("%s%s%s", regnr_text ? regnr_text : "",
            (regnr_text && kurzb && kurzb[0]) ? " " : "", kurzb ? kurzb : "");
    g_free(regnr_text);
    g_free(kurzb);

    return ergebnis;
}

static Eintrag* eintrag_aus_knoten(SondGraphNode *termin, SondGraphNode *akte, const KalListen *listen) {
    Eintrag *e = g_new0(Eintrag, 1);
    gchar *beginn = sond_graph_node_get_property_string(termin, "beginn");
    gchar *ende = sond_graph_node_get_property_string(termin, "ende");
    gchar *typ = sond_graph_node_get_property_string(termin, "typ");
    gchar *titel = sond_graph_node_get_property_string(termin, "titel");
    gchar *grund = sond_graph_node_get_property_string(termin, "grund");
    gchar *ausloeser = sond_graph_node_get_property_string(termin, "ausloeser");
    gchar *ort = sond_graph_node_get_property_string(termin, "ort");
    gchar *raum = sond_graph_node_get_property_string(termin, "raum");
    gchar *status = sond_graph_node_get_property_string(termin, "status");
    gchar *notiz = sond_graph_node_get_property_string(termin, "notiz");
    gchar *kategorie = sond_graph_node_get_property_string(termin, "kat");
    gchar *art = sond_graph_node_get_property_string(termin, "art");     /* Kürzel */
    const gchar *art_name = kal_listen_art_name(listen, art);
    gchar *wichtig = sond_graph_node_get_property_string(termin, "wichtig");
    gchar *video = sond_graph_node_get_property_string(termin, "video");
    gchar *zugang = sond_graph_node_get_property_string(termin, "zugang");
    gchar *gericht = sond_graph_node_get_property_string(termin, "gericht");
    gchar *aktenzeichen = sond_graph_node_get_property_string(termin, "aktenzeichen");
    GPtrArray *sb_werte = sond_graph_node_get_property(termin, "sb");

    if (ende == NULL || ende[0] == '\0') {
        g_free(ende);
        ende = g_strdup(beginn);
    }

    gchar *zeit = zeit_anzeige(beginn, ende);
    GString *tip = g_string_new(zeit);

    e->id = sond_graph_node_get_id(termin);
    e->tag_von = julian_aus_iso(beginn);
    e->tag_bis = julian_aus_iso(ende);
    if (e->tag_bis < e->tag_von)
        e->tag_bis = e->tag_von;
    e->min_von = minuten_aus_iso(beginn, 0);
    e->min_bis = minuten_aus_iso(ende, 24 * 60 - 1);
    e->ganz = e->min_von == 0 && e->min_bis == 24 * 60 - 1;
    e->band = e->ganz || e->tag_bis > e->tag_von;
    e->vorlaeufig = g_strcmp0(status, "vorläufig") == 0;
    e->aufgehoben = g_strcmp0(status, "aufgehoben") == 0;
    g_autofree gchar *erledigt_am = sond_graph_node_get_property_string(termin, "erledigt_am");

    e->erledigt = erledigt_am != NULL;
    e->lane = -1;

    const KalKategorie *kat = kal_listen_kategorie(listen, kategorie);

    e->sperre = kat != NULL && kat->sperre;
    e->akte_text = akte ? akte_anzeige(akte) : g_strdup("");

    /* Wiedervorlage und Frist: Symbol statt "[Typ]", und die Akte als Text, wenn der Titel nur den
     * Typ wiederholt oder fehlt. Frist: Flagge, weil das Ende zählt. */
    gboolean wv = g_strcmp0(typ, "Wiedervorlage") == 0;
    gboolean frist = g_strcmp0(typ, "Frist") == 0;

    e->art = wv ? 1 : (frist ? 2 : 0);

    /* Eine Frist zählt nur am letzten Tag; ihr Lauf wird nicht über die Tage gezogen */
    if (frist) {
        e->tag_von = e->tag_bis;
        e->band = TRUE;
        e->eilig = !e->erledigt && e->min_bis != 24 * 60 - 1;
    }

    /* Wiedervorlage und Frist: der Grund steht in "grund", Einträge aus dem Import noch im Titel */
    if ((wv || frist) && grund != NULL && grund[0] != '\0') {
        g_free(titel);
        titel = g_strdup(grund);
    }

    gboolean eigener_titel = titel != NULL && titel[0] != '\0' && g_strcmp0(titel, typ) != 0;
    GString *kopf = g_string_new(NULL);

    if (!e->band)
        g_string_append_printf(kopf, "%02d:%02d ", e->min_von / 60, e->min_von % 60);
    if (g_strcmp0(wichtig, "ja") == 0)
        g_string_append(kopf, "\xE2\x98\x85 ");
    if (wv || frist) {
        if (e->eilig)
            g_string_append_printf(kopf, "\xE2\x8F\xB0 %02d:%02d ", e->min_bis / 60, e->min_bis % 60);
        else
            g_string_append(kopf, wv ? "\xE2\x86\xBB " :
                    (e->erledigt ? "\xE2\x9C\x93 " : "\xE2\x9A\x91 "));
        if (e->akte_text[0] != '\0') {
            g_string_append(kopf, e->akte_text);
            if (eigener_titel)
                g_string_append_printf(kopf, " \xE2\x80\x93 %s", titel);
            e->akte_im_titel = TRUE;
        } else {
            g_string_append(kopf, eigener_titel ? titel : (typ ? typ : ""));
        }
    } else if (kat != NULL && kat->gericht && gericht != NULL && gericht[0] != '\0') {
        /* Gerichtstermin: Akte, Gericht, Aktenzeichen, Art als Kürzel, ein abweichender Ort */
        gchar *kurz = kal_gericht_kurz(gericht);

        if (e->akte_text[0] != '\0')
            g_string_append_printf(kopf, "%s \xC2\xB7 ", e->akte_text);
        g_string_append(kopf, kurz);
        if (aktenzeichen != NULL && aktenzeichen[0] != '\0')
            g_string_append_printf(kopf, " \xC2\xB7 %s", aktenzeichen);
        if (art != NULL && art[0] != '\0')
            g_string_append_printf(kopf, " \xC2\xB7 %s", art);
        if (ort != NULL && ort[0] != '\0')
            g_string_append_printf(kopf, " \xC2\xB7 %s", ort);
        e->akte_im_titel = TRUE;
        g_free(kurz);
    } else {
        if (typ != NULL && typ[0] != '\0' && g_strcmp0(typ, "Termin") != 0)
            g_string_append_printf(kopf, "[%s] ", typ);
        g_string_append(kopf, titel ? titel : "");
        /* ein eingetragener Ort heißt außer Haus: in der Zeile zeigen */
        if (ort != NULL && ort[0] != '\0')
            g_string_append_printf(kopf, " \xC2\xB7 %s", ort);
    }
    if (g_strcmp0(video, "ja") == 0)
        g_string_append(kopf, " \xC2\xB7 Video m\xC3\xB6glich");
    e->titel = g_string_free(kopf, FALSE);

    g_string_append_printf(tip, "\n%s", titel ? titel : "");
    if (kat != NULL || (art_name && art_name[0]))
        g_string_append_printf(tip, "\n%s%s%s", kat ? kat->name : "", (kat && art_name && art_name[0]) ? ": " : "",
                art_name ? art_name : "");
    if (gericht != NULL && gericht[0] != '\0')
        g_string_append_printf(tip, "\nGericht: %s%s%s", gericht, (aktenzeichen && aktenzeichen[0]) ? ", Az. " : "",
                aktenzeichen ? aktenzeichen : "");
    if (ausloeser != NULL && ausloeser[0] != '\0')
        g_string_append_printf(tip, "\nAuslöser: %s", ausloeser);
    if ((ort && ort[0]) || (raum && raum[0]))
        g_string_append_printf(tip, "\n%s%s%s", ort ? ort : "", (ort && ort[0] && raum && raum[0]) ? ", " : "",
                raum ? raum : "");
    if (g_strcmp0(video, "ja") == 0)
        g_string_append(tip, "\nTeilnahme per Video möglich");
    if (zugang != NULL && zugang[0] != '\0')
        g_string_append_printf(tip, "\nZugang: %s", zugang);
    if (sb_werte != NULL && sb_werte->len > 0) {
        GStrvBuilder *b = g_strv_builder_new();

        g_string_append(tip, "\nSachbearbeiter: ");
        for (guint k = 0; k < sb_werte->len; k++) {
            g_string_append_printf(tip, "%s%s", k ? ", " : "", (gchar*)g_ptr_array_index(sb_werte, k));
            g_strv_builder_add(b, g_ptr_array_index(sb_werte, k));
        }
        e->sb = g_strv_builder_end(b);
        g_strv_builder_unref(b);
    }
    if (e->akte_text[0] != '\0')
        g_string_append_printf(tip, "\nAkte: %s", e->akte_text);
    if (e->vorlaeufig)
        g_string_append(tip, "\nvorläufig");
    if (e->aufgehoben)
        g_string_append(tip, "\naufgehoben");
    if (e->erledigt) {
        g_autofree gchar *tag = kal_datum_anzeige(erledigt_am);

        g_string_append_printf(tip, "\nerledigt am %s", tag);
    }
    if (notiz != NULL && notiz[0] != '\0')
        g_string_append_printf(tip, "\n%s", notiz);
    e->tooltip = g_string_free(tip, FALSE);

    if (sb_werte != NULL)
        g_ptr_array_unref(sb_werte);
    g_free(zeit);
    g_free(beginn);
    g_free(ende);
    g_free(typ);
    g_free(titel);
    g_free(grund);
    g_free(ausloeser);
    g_free(ort);
    g_free(raum);
    g_free(status);
    g_free(notiz);
    g_free(kategorie);
    g_free(art);
    g_free(wichtig);
    g_free(video);
    g_free(zugang);
    g_free(gericht);
    g_free(aktenzeichen);

    return e;
}

/* ========================================================================
 * Sachbearbeiter
 * ======================================================================== */

/* Sichtbare, eingeschaltete Schalter entscheiden, ob ein Termin gezeigt wird. Ein Termin,
 * dessen Kürzel kein Sachbearbeiter-Knoten kennt, bleibt sichtbar. */
static gboolean sb_gewaehlt(KalenderPrivate *priv, gchar **sb_werte) {
    gboolean bekannt = FALSE;

    if (sb_werte == NULL)
        return TRUE;

    for (guint i = 0; sb_werte[i] != NULL; i++) {
        for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL;
                w = gtk_widget_get_next_sibling(w)) {
            if (g_strcmp0(g_object_get_data(G_OBJECT(w), "kuerzel"), sb_werte[i]) != 0)
                continue;
            bekannt = TRUE;
            if (gtk_widget_get_visible(w) && gtk_check_button_get_active(GTK_CHECK_BUTTON(w)))
                return TRUE;
        }
    }

    return !bekannt;
}

/* Farbe des ersten Sachbearbeiters, dessen Knoten eine Farbe hat */
static void farbe_bestimmen(KalenderPrivate *priv, Eintrag *e) {
    gdk_rgba_parse(&e->farbe, "#808080");

    for (guint i = 0; e->sb != NULL && e->sb[i] != NULL; i++) {
        for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL;
                w = gtk_widget_get_next_sibling(w)) {
            const gchar *farbe = g_object_get_data(G_OBJECT(w), "farbe");

            if (g_strcmp0(g_object_get_data(G_OBJECT(w), "kuerzel"), e->sb[i]) == 0 && farbe != NULL) {
                if (gdk_rgba_parse(&e->farbe, farbe))
                    return;
            }
        }
    }
}

static void on_filter_toggled(GtkCheckButton *button, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    if (!priv->aufbau)
        anzeige_neu(priv);
}

static gint sb_vergleich(gconstpointer a, gconstpointer b) {
    gchar *ka = sond_graph_node_get_property_string(*(SondGraphNode* const*)a, "kuerzel");
    gchar *kb = sond_graph_node_get_property_string(*(SondGraphNode* const*)b, "kuerzel");
    gint cmp = g_strcmp0(ka, kb);

    g_free(ka);
    g_free(kb);

    return cmp;
}

/* Sachbearbeiter-Knoten laden und je einen Schalter anlegen. Ehemalige (bis in der
 * Vergangenheit) sind nur sichtbar, wenn "Ehemalige" eingeschaltet ist. Gehört ein Konto
 * zum angemeldeten Nutzer, ist anfangs nur dessen Kürzel gewählt, sonst alle aktiven. */
static void sb_laden(KalenderPrivate *priv) {
    GError *error = NULL;
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;

    GPtrArray *knoten = sond_client_search_nodes(priv->client, criteria, &error);

    sond_graph_node_search_criteria_free(criteria);
    if (!knoten) {
        g_clear_error(&error);
        return;
    }
    g_ptr_array_sort(knoten, sb_vergleich);

    GDateTime *jetzt = g_date_time_new_now_local();
    gchar *heute = g_date_time_format(jetzt, "%Y-%m-%d");
    const gchar *nutzer = sond_client_get_user_id(priv->client);
    gboolean eigener = FALSE;

    g_date_time_unref(jetzt);
    for (guint i = 0; nutzer != NULL && i < knoten->len; i++) {
        gchar *konto = sond_graph_node_get_property_string(g_ptr_array_index(knoten, i), "konto");

        if (g_strcmp0(konto, nutzer) == 0)
            eigener = TRUE;
        g_free(konto);
    }

    /* Bei erneutem Laden bleibt die Wahl der bekannten Sachbearbeiter erhalten */
    GHashTable *alt = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL; w = gtk_widget_get_next_sibling(w)) {
        const gchar *k = g_object_get_data(G_OBJECT(w), "kuerzel");

        if (k != NULL)
            g_hash_table_insert(alt, g_strdup(k), GINT_TO_POINTER(gtk_check_button_get_active(GTK_CHECK_BUTTON(w)) ? 2 : 1));
    }

    priv->aufbau = TRUE;
    for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL; w = gtk_widget_get_first_child(priv->sb_box))
        gtk_box_remove(GTK_BOX(priv->sb_box), w);
    for (guint i = 0; i < knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(knoten, i);
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
        gchar *name = sond_graph_node_get_property_string(n, "name");
        gchar *farbe = sond_graph_node_get_property_string(n, "farbe");
        gchar *bis = sond_graph_node_get_property_string(n, "bis");
        gchar *konto = sond_graph_node_get_property_string(n, "konto");

        if (kuerzel != NULL && kuerzel[0] != '\0') {
            gboolean ehemalig = bis != NULL && bis[0] != '\0' && strcmp(bis, heute) <= 0;
            GtkWidget *button = gtk_check_button_new();
            GtkWidget *label = gtk_label_new(NULL);
            gchar *markup = g_markup_printf_escaped("<span foreground=\"%s\" weight=\"bold\">%s</span>",
                    (farbe && farbe[0]) ? farbe : "#444444", kuerzel);

            gtk_label_set_markup(GTK_LABEL(label), markup);
            g_free(markup);
            gtk_check_button_set_child(GTK_CHECK_BUTTON(button), label);
            if (name != NULL && name[0] != '\0')
                gtk_widget_set_tooltip_text(button, name);
            g_object_set_data_full(G_OBJECT(button), "kuerzel", g_strdup(kuerzel), g_free);
            g_object_set_data_full(G_OBJECT(button), "farbe", g_strdup(farbe), g_free);
            g_object_set_data(G_OBJECT(button), "ehemalig", GINT_TO_POINTER(ehemalig ? 1 : 0));
            gpointer vorher = g_hash_table_lookup(alt, kuerzel);

            gtk_check_button_set_active(GTK_CHECK_BUTTON(button), vorher != NULL ? GPOINTER_TO_INT(vorher) == 2
                    : (eigener ? g_strcmp0(konto, nutzer) == 0 : !ehemalig));
            gtk_widget_set_visible(button, !ehemalig || gtk_check_button_get_active(GTK_CHECK_BUTTON(priv->chk_ehemalige)));
            g_signal_connect(button, "toggled", G_CALLBACK(on_filter_toggled), priv);
            gtk_box_append(GTK_BOX(priv->sb_box), button);
        }

        g_free(kuerzel);
        g_free(name);
        g_free(farbe);
        g_free(bis);
        g_free(konto);
    }
    priv->aufbau = FALSE;
    priv->sb_geladen = TRUE;

    g_hash_table_unref(alt);
    g_free(heute);
    g_ptr_array_unref(knoten);
}

static void on_ehemalige_toggled(GtkCheckButton *button, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    gboolean zeigen = gtk_check_button_get_active(button);

    priv->aufbau = TRUE;
    for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL;
            w = gtk_widget_get_next_sibling(w)) {
        if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "ehemalig")))
            gtk_widget_set_visible(w, zeigen);
    }
    priv->aufbau = FALSE;
    anzeige_neu(priv);
}

/* ========================================================================
 * Zeichnen
 * ======================================================================== */

static void text_zeichnen(GtkWidget *widget, cairo_t *cr, const GdkRGBA *farbe,
        gdouble x, gdouble y, gdouble breite, gdouble hoehe, const gchar *text,
        gdouble skala, gboolean kursiv, gboolean durchgestrichen, gboolean fett, PangoAlignment ausrichtung) {
    if (breite < 4 || hoehe < 4 || text == NULL || text[0] == '\0')
        return;

    PangoLayout *layout = gtk_widget_create_pango_layout(widget, text);
    PangoAttrList *attrs = pango_attr_list_new();

    pango_attr_list_insert(attrs, pango_attr_scale_new(skala));
    if (kursiv)
        pango_attr_list_insert(attrs, pango_attr_style_new(PANGO_STYLE_ITALIC));
    if (durchgestrichen)
        pango_attr_list_insert(attrs, pango_attr_strikethrough_new(TRUE));
    if (fett)
        pango_attr_list_insert(attrs, pango_attr_weight_new(PANGO_WEIGHT_BOLD));
    pango_layout_set_attributes(layout, attrs);
    pango_attr_list_unref(attrs);
    pango_layout_set_width(layout, (gint)(breite * PANGO_SCALE));
    pango_layout_set_height(layout, (gint)(hoehe * PANGO_SCALE));
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_alignment(layout, ausrichtung);

    cairo_save(cr);
    cairo_rectangle(cr, x, y, breite, hoehe);
    cairo_clip(cr);
    gdk_cairo_set_source_rgba(cr, farbe);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);
    g_object_unref(layout);
}

static void linie_zeichnen(cairo_t *cr, const GdkRGBA *farbe, gdouble alpha,
        gdouble x1, gdouble y1, gdouble x2, gdouble y2) {
    cairo_set_source_rgba(cr, farbe->red, farbe->green, farbe->blue, alpha);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x1 + 0.5, y1 + 0.5);
    cairo_line_to(cr, x2 + 0.5, y2 + 0.5);
    cairo_stroke(cr);
}

/* Kasten eines Eintrags: Farbfläche, Streifen links; vorläufig gestrichelt und blasser */
static void kasten_zeichnen(cairo_t *cr, const Eintrag *e, gdouble x, gdouble y, gdouble w, gdouble h) {
    gdouble alpha = (e->aufgehoben || e->erledigt) ? 0.12 : (e->vorlaeufig ? 0.18 : 0.40);

    if (e->eilig) {
        /* Frist mit Uhrzeit: rot und kräftiger, damit sie nicht mit den Fristen bis Tagesende verwechselt wird */
        cairo_set_source_rgba(cr, 0.85, 0.1, 0.1, 0.35);
        cairo_rectangle(cr, x, y, w, h);
        cairo_fill(cr);
        cairo_set_source_rgba(cr, 0.85, 0.1, 0.1, 1.0);
        cairo_rectangle(cr, x, y, 5, h);
        cairo_fill(cr);

        return;
    }

    cairo_set_source_rgba(cr, e->farbe.red, e->farbe.green, e->farbe.blue, alpha);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);

    cairo_set_source_rgba(cr, e->farbe.red, e->farbe.green, e->farbe.blue, (e->aufgehoben || e->erledigt) ? 0.4 : 1.0);
    if (e->vorlaeufig) {
        const gdouble strich[] = { 4.0, 3.0 };

        cairo_set_dash(cr, strich, 2, 0);
        cairo_set_line_width(cr, 1.5);
        cairo_rectangle(cr, x + 0.75, y + 0.75, w - 1.5, h - 1.5);
        cairo_stroke(cr);
        cairo_set_dash(cr, NULL, 0, 0);
    } else {
        cairo_rectangle(cr, x, y, 3, h);
        cairo_fill(cr);
    }
}

static gint spaltenzahl(KalenderPrivate *priv) {
    return priv->ansicht == ANSICHT_TAG ? 1 : 7;
}

static gint eintrag_vergleich(gconstpointer a, gconstpointer b) {
    const Eintrag *x = *(Eintrag* const*)a;
    const Eintrag *y = *(Eintrag* const*)b;

    if (x->sperre != y->sperre)
        return x->sperre ? -1 : 1;
    if (x->tag_von != y->tag_von)
        return x->tag_von < y->tag_von ? -1 : 1;
    if (x->band != y->band)
        return x->band ? -1 : 1;
    if (x->min_von != y->min_von)
        return x->min_von < y->min_von ? -1 : 1;

    return g_strcmp0(x->titel, y->titel);
}

/* Zeilen der Leiste für ganztägige und mehrtägige Einträge vergeben; liefert die Zeilenzahl.
 * Die Einträge sind sortiert, Sperrzeiten zuerst: sie belegen die obersten Zeilen, alle anderen
 * beginnen darunter, damit keine Sperrzeit unter einem anderen Eintrag steht. */
static gint baender_anordnen(KalenderPrivate *priv) {
    gint *enden = g_new0(gint, priv->sichtbar->len + 1);
    gint zeilen = 0;
    gint sperr_zeilen = 0;
    gboolean sperren_fertig = FALSE;

    for (guint i = 0; i < priv->sichtbar->len; i++) {
        Eintrag *e = g_ptr_array_index(priv->sichtbar, i);
        gint von, bis, l;

        e->lane = -1;
        if (!e->band)
            continue;
        if (!e->sperre && !sperren_fertig) {
            sperr_zeilen = zeilen;
            sperren_fertig = TRUE;
        }
        von = MAX(e->tag_von, priv->erster);
        bis = MIN(e->tag_bis, priv->letzter);
        if (von > bis)
            continue;
        for (l = e->sperre ? 0 : sperr_zeilen; l < zeilen; l++) {
            if (enden[l] < von)
                break;
        }
        if (l == zeilen)
            zeilen++;
        enden[l] = bis;
        e->lane = l;
    }
    g_free(enden);

    return zeilen;
}

/* Tagesüberschriften; stehen fest über der scrollbaren Leiste */
static void kopf_tage_zeichnen(GtkDrawingArea *area, cairo_t *cr, gint breite, gint hoehe, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GtkWidget *widget = GTK_WIDGET(area);
    GdkRGBA fg;
    gboolean monat = priv->ansicht == ANSICHT_MONAT;
    gint n = spaltenzahl(priv);
    gdouble ax = monat ? 0.0 : ACHSE;
    gdouble cw = (breite - ax - RAND_RECHTS) / n;
    gint heute = heute_julian();

    gtk_widget_get_color(widget, &fg);

    for (gint j = 0; j < n; j++) {
        gdouble x = ax + j * cw;
        gchar *text;

        if (monat) {
            text = g_strdup(WOCHENTAGE[j + 1]);
        } else {
            GDate *d = g_date_new_julian((guint32)(priv->erster + j));

            text = g_strdup_printf("%s %02d.%02d.", WOCHENTAGE[(gint)g_date_get_weekday(d)],
                    (gint)g_date_get_day(d), (gint)g_date_get_month(d));
            g_date_free(d);
            if (priv->erster + j == heute) {
                cairo_set_source_rgba(cr, 0.2, 0.5, 0.9, 0.18);
                cairo_rectangle(cr, x, 0, cw, KOPF_TAG);
                cairo_fill(cr);
            }
        }
        text_zeichnen(widget, cr, &fg, x + 2, 4, cw - 4, KOPF_TAG - 6, text, 0.95, FALSE, FALSE, TRUE,
                PANGO_ALIGN_CENTER);
        g_free(text);
        if (!monat)
            linie_zeichnen(cr, &fg, 0.25, x, 0, x, hoehe);
    }
    if (!monat)
        linie_zeichnen(cr, &fg, 0.3, 0, hoehe - 1, breite, hoehe - 1);
}

/* Leiste der ganz- und mehrtägigen Einträge (nur Wochen- und Tagesansicht) */
static void kopf_zeichnen(GtkDrawingArea *area, cairo_t *cr, gint breite, gint hoehe, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GtkWidget *widget = GTK_WIDGET(area);
    GdkRGBA fg;
    gint n = spaltenzahl(priv);
    gdouble cw = (breite - ACHSE - RAND_RECHTS) / n;
    gint heute = heute_julian();

    gtk_widget_get_color(widget, &fg);
    g_ptr_array_set_size(priv->treffer_kopf, 0);

    if (priv->ansicht == ANSICHT_MONAT)
        return;

    for (gint j = 0; j < n; j++) {
        gdouble x = ACHSE + j * cw;

        if (priv->erster + j == heute) {
            cairo_set_source_rgba(cr, 0.2, 0.5, 0.9, 0.18);
            cairo_rectangle(cr, x, 0, cw, hoehe);
            cairo_fill(cr);
        }
        linie_zeichnen(cr, &fg, 0.25, x, 0, x, hoehe);
    }
    linie_zeichnen(cr, &fg, 0.3, 0, hoehe - 1, breite, hoehe - 1);

    for (guint i = 0; i < priv->sichtbar->len; i++) {
        Eintrag *e = g_ptr_array_index(priv->sichtbar, i);

        if (e->lane < 0)
            continue;

        gint von = MAX(e->tag_von, priv->erster);
        gint bis = MIN(e->tag_bis, priv->letzter);
        gdouble x = ACHSE + (von - priv->erster) * cw + 1;
        gdouble w = (bis - von + 1) * cw - 2;
        gdouble y = 2 + e->lane * BAND_ZEILE;

        kasten_zeichnen(cr, e, x, y, w, BAND_ZEILE - 2);
        text_zeichnen(widget, cr, &fg, x + 7, y + 1, w - 9, BAND_ZEILE - 4, e->titel, 0.85, e->vorlaeufig,
                e->aufgehoben || e->erledigt, e->eilig, PANGO_ALIGN_LEFT);
        treffer_merken(priv->treffer_kopf, x, y, w, BAND_ZEILE - 2, e->tooltip, e->id, e->art);
    }
}

/* Eintrag im Raster: ein Tag, mit Spalte und Spaltenzahl bei Überlappung */
static void raster_eintrag(KalenderPrivate *priv, GtkWidget *widget, cairo_t *cr, const GdkRGBA *fg,
        Eintrag *e, gdouble x, gdouble breite, gint spalte, gint spalten, gint min_bis) {
    gdouble sb = breite / spalten;
    gdouble ex = x + spalte * sb + 1;
    gdouble ey = e->min_von / 60.0 * STUNDE;
    gdouble eh = MAX((min_bis - e->min_von) / 60.0 * STUNDE, 14.0);
    gchar *text = (e->akte_text[0] && !e->akte_im_titel) ? g_strdup_printf("%s\n%s", e->titel, e->akte_text)
            : g_strdup(e->titel);

    kasten_zeichnen(cr, e, ex, ey, sb - 2, eh - 1);
    text_zeichnen(widget, cr, fg, ex + 5, ey + 1, sb - 8, eh - 3, text, 0.85, e->vorlaeufig, e->aufgehoben || e->erledigt,
            FALSE, PANGO_ALIGN_LEFT);
    treffer_merken(priv->treffer_koerper, ex, ey, sb - 2, eh - 1, e->tooltip, e->id, e->art);
    g_free(text);
}

static void raster_zeichnen(KalenderPrivate *priv, GtkWidget *widget, cairo_t *cr, const GdkRGBA *fg,
        gint breite, gint hoehe, gint heute) {
    gint n = spaltenzahl(priv);
    gdouble cw = (breite - ACHSE - RAND_RECHTS) / n;

    for (gint h = 0; h <= 24; h++) {
        gdouble y = h * STUNDE;
        gchar *label = g_strdup_printf("%02d:00", h);

        linie_zeichnen(cr, fg, h % 24 == 0 ? 0.3 : 0.15, ACHSE, y, breite, y);
        if (h < 24)
            text_zeichnen(widget, cr, fg, 2, y + 1, ACHSE - 6, 14, label, 0.8, FALSE, FALSE, FALSE,
                    PANGO_ALIGN_RIGHT);
        g_free(label);
    }
    for (gint j = 0; j <= n; j++) {
        gdouble x = ACHSE + j * cw;

        if (j < n && priv->erster + j == heute) {
            cairo_set_source_rgba(cr, 0.2, 0.5, 0.9, 0.08);
            cairo_rectangle(cr, x, 0, cw, hoehe);
            cairo_fill(cr);
        }
        linie_zeichnen(cr, fg, 0.25, x, 0, x, hoehe);
    }

    for (gint j = 0; j < n; j++) {
        GPtrArray *tag = g_ptr_array_new();
        gdouble x = ACHSE + j * cw;

        for (guint i = 0; i < priv->sichtbar->len; i++) {
            Eintrag *e = g_ptr_array_index(priv->sichtbar, i);

            if (!e->band && e->tag_von == priv->erster + j)
                g_ptr_array_add(tag, e);
        }

        guint m = tag->len;
        guint ci = 0;
        gint *spalte = g_new0(gint, m + 1);
        gint *bis = g_new0(gint, m + 1);

        for (guint k = 0; k < m; k++) {
            Eintrag *e = g_ptr_array_index(tag, k);

            bis[k] = MAX(e->min_bis, e->min_von + 25);
        }
        while (ci < m) {
            gint ende_gruppe = bis[ci];
            gint spalten_ende[MAX_SPALTEN];
            gint ns = 0;
            guint k = ci;

            while (k < m && (k == ci || ((Eintrag*)g_ptr_array_index(tag, k))->min_von < ende_gruppe)) {
                Eintrag *e = g_ptr_array_index(tag, k);
                gint c;

                for (c = 0; c < ns; c++) {
                    if (spalten_ende[c] <= e->min_von)
                        break;
                }
                if (c == ns) {
                    if (ns < MAX_SPALTEN)
                        ns++;
                    else
                        c = ns - 1;
                }
                spalten_ende[c] = bis[k];
                spalte[k] = c;
                if (bis[k] > ende_gruppe)
                    ende_gruppe = bis[k];
                k++;
            }
            for (guint q = ci; q < k; q++)
                raster_eintrag(priv, widget, cr, fg, g_ptr_array_index(tag, q), x, cw, spalte[q], ns, bis[q]);
            ci = k;
        }
        g_free(spalte);
        g_free(bis);
        g_ptr_array_unref(tag);
    }
}

static void monat_zeichnen(KalenderPrivate *priv, GtkWidget *widget, cairo_t *cr, const GdkRGBA *fg,
        gint breite, gint heute) {
    gint tage = priv->letzter - priv->erster + 1;
    gdouble cw = (breite - RAND_RECHTS) / 7.0;
    guint monat_aktuell = g_date_get_month(priv->datum);

    for (gint i = 0; i < tage; i++) {
        gint col = i % 7;
        gint row = i / 7;
        gdouble x = col * cw;
        gdouble y = row * MONAT_ZEILE;
        GDate *d = g_date_new_julian((guint32)(priv->erster + i));
        gboolean fremd = g_date_get_month(d) != monat_aktuell;
        gchar *nummer = g_strdup_printf("%d", (gint)g_date_get_day(d));
        GPtrArray *tag = g_ptr_array_new();

        if (priv->erster + i == heute) {
            cairo_set_source_rgba(cr, 0.2, 0.5, 0.9, 0.12);
            cairo_rectangle(cr, x, y, cw, MONAT_ZEILE);
            cairo_fill(cr);
        } else if (fremd) {
            cairo_set_source_rgba(cr, fg->red, fg->green, fg->blue, 0.05);
            cairo_rectangle(cr, x, y, cw, MONAT_ZEILE);
            cairo_fill(cr);
        }
        linie_zeichnen(cr, fg, 0.25, x, y, x + cw, y);
        linie_zeichnen(cr, fg, 0.25, x, y, x, y + MONAT_ZEILE);
        text_zeichnen(widget, cr, fg, x + 4, y + 2, cw - 8, MONAT_TEXT, nummer, 0.9, FALSE, FALSE,
                priv->erster + i == heute, PANGO_ALIGN_RIGHT);

        for (guint k = 0; k < priv->sichtbar->len; k++) {
            Eintrag *e = g_ptr_array_index(priv->sichtbar, k);

            if (e->tag_von <= priv->erster + i && e->tag_bis >= priv->erster + i)
                g_ptr_array_add(tag, e);
        }

        gint platz = (gint)((MONAT_ZEILE - MONAT_TEXT - 4) / MONAT_TEXT);
        gint zeigen = (gint)tag->len > platz ? platz - 1 : (gint)tag->len;
        GString *rest = g_string_new(NULL);

        for (guint k = 0; k < tag->len; k++) {
            Eintrag *e = g_ptr_array_index(tag, k);

            if ((gint)k < zeigen) {
                gdouble ey = y + MONAT_TEXT + 3 + k * MONAT_TEXT;

                kasten_zeichnen(cr, e, x + 2, ey, cw - 4, MONAT_TEXT - 1);
                text_zeichnen(widget, cr, fg, x + 6, ey, cw - 10, MONAT_TEXT - 1, e->titel, 0.82,
                        e->vorlaeufig, e->aufgehoben || e->erledigt, FALSE, PANGO_ALIGN_LEFT);
                treffer_merken(priv->treffer_koerper, x + 2, ey, cw - 4, MONAT_TEXT - 1, e->tooltip, e->id, e->art);
            } else {
                g_string_append_printf(rest, "%s%s", rest->len ? "\n" : "", e->titel);
            }
        }
        if (rest->len > 0) {
            gdouble ey = y + MONAT_TEXT + 3 + zeigen * MONAT_TEXT;
            gchar *mehr = g_strdup_printf("+ %u weitere", tag->len - (guint)zeigen);

            text_zeichnen(widget, cr, fg, x + 6, ey, cw - 10, MONAT_TEXT - 1, mehr, 0.82, TRUE, FALSE, FALSE,
                    PANGO_ALIGN_LEFT);
            treffer_merken(priv->treffer_koerper, x + 2, ey, cw - 4, MONAT_TEXT - 1, rest->str, 0, 0);
            g_free(mehr);
        }
        g_string_free(rest, TRUE);
        g_ptr_array_unref(tag);
        g_free(nummer);
        g_date_free(d);
    }
    linie_zeichnen(cr, fg, 0.25, 0, (tage / 7) * MONAT_ZEILE, breite, (tage / 7) * MONAT_ZEILE);
    linie_zeichnen(cr, fg, 0.25, 7 * cw, 0, 7 * cw, (tage / 7) * MONAT_ZEILE);
}

static void koerper_zeichnen(GtkDrawingArea *area, cairo_t *cr, gint breite, gint hoehe, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GtkWidget *widget = GTK_WIDGET(area);
    GdkRGBA fg;
    gint heute = heute_julian();

    gtk_widget_get_color(widget, &fg);
    g_ptr_array_set_size(priv->treffer_koerper, 0);

    if (priv->ansicht == ANSICHT_MONAT)
        monat_zeichnen(priv, widget, cr, &fg, breite, heute);
    else
        raster_zeichnen(priv, widget, cr, &fg, breite, hoehe, heute);
}

static gboolean on_query_tooltip(GtkWidget *widget, gint x, gint y, gboolean keyboard, GtkTooltip *tooltip,
        gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GPtrArray *liste = widget == priv->kopf ? priv->treffer_kopf : priv->treffer_koerper;

    for (gint i = (gint)liste->len - 1; i >= 0; i--) {
        Treffer *t = g_ptr_array_index(liste, i);

        if (x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h && t->text[0] != '\0') {
            gtk_tooltip_set_text(tooltip, t->text);
            return TRUE;
        }
    }

    return FALSE;
}

/* ========================================================================
 * Anzeige aufbauen
 * ======================================================================== */

static gboolean scroll_zu_sieben(gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(priv->scroll));

    priv->scroll_timer = 0;
    gtk_adjustment_set_value(adj, 7 * STUNDE);

    return G_SOURCE_REMOVE;
}

static void titel_setzen(KalenderPrivate *priv) {
    GDate *von = g_date_new();
    GDate *bis = g_date_new();
    gchar *text;

    bereich_berechnen(priv, von, bis);
    if (priv->ansicht == ANSICHT_TAG) {
        text = g_strdup_printf("%s %02d.%02d.%04d", WOCHENTAGE[(gint)g_date_get_weekday(priv->datum)],
                (gint)g_date_get_day(priv->datum), (gint)g_date_get_month(priv->datum),
                (gint)g_date_get_year(priv->datum));
    } else if (priv->ansicht == ANSICHT_WOCHE) {
        text = g_strdup_printf("KW %u   %02d.%02d. - %02d.%02d.%04d", g_date_get_iso8601_week_of_year(von),
                (gint)g_date_get_day(von), (gint)g_date_get_month(von), (gint)g_date_get_day(bis),
                (gint)g_date_get_month(bis), (gint)g_date_get_year(bis));
    } else {
        text = g_strdup_printf("%s %04d", MONATE[(gint)g_date_get_month(priv->datum)],
                (gint)g_date_get_year(priv->datum));
    }
    gtk_label_set_text(GTK_LABEL(priv->titel), text);
    g_free(text);
    g_date_free(von);
    g_date_free(bis);
}

/* Sichtbare Einträge nach Sachbearbeiter und Status auswählen, Größen setzen, neu zeichnen */
static void anzeige_neu(KalenderPrivate *priv) {
    gboolean vorlaeufige = gtk_check_button_get_active(GTK_CHECK_BUTTON(priv->chk_vorlaeufig));
    gboolean aufgehobene = gtk_check_button_get_active(GTK_CHECK_BUTTON(priv->chk_aufgehoben));
    guint ausgeblendet = 0;

    g_ptr_array_set_size(priv->sichtbar, 0);
    g_ptr_array_set_size(priv->treffer_kopf, 0);
    g_ptr_array_set_size(priv->treffer_koerper, 0);

    for (guint i = 0; i < priv->eintraege->len; i++) {
        Eintrag *e = g_ptr_array_index(priv->eintraege, i);

        if (!sb_gewaehlt(priv, e->sb))
            continue;
        if ((e->aufgehoben && !aufgehobene) || (e->vorlaeufig && !vorlaeufige)) {
            ausgeblendet++;
            continue;
        }
        farbe_bestimmen(priv, e);
        g_ptr_array_add(priv->sichtbar, e);
    }
    g_ptr_array_sort(priv->sichtbar, eintrag_vergleich);

    gint zeilen = priv->ansicht == ANSICHT_MONAT ? 0 : baender_anordnen(priv);
    gdouble tage_hoehe = priv->ansicht == ANSICHT_MONAT ? MONAT_KOPF : KOPF_TAG;
    gdouble leiste_hoehe = zeilen * BAND_ZEILE + 4;
    gdouble koerper_hoehe = priv->ansicht == ANSICHT_MONAT
            ? ((priv->letzter - priv->erster + 1) / 7) * MONAT_ZEILE + 2 : 24 * STUNDE + 2;

    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->kopf_tage), (gint)tage_hoehe);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->kopf), (gint)leiste_hoehe);
    gtk_widget_set_visible(priv->kopf_scroll, zeilen > 0);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->koerper), (gint)koerper_hoehe);
    gtk_widget_queue_draw(priv->kopf_tage);
    gtk_widget_queue_draw(priv->kopf);
    gtk_widget_queue_draw(priv->koerper);

    if (priv->zu_scrollen && priv->ansicht != ANSICHT_MONAT) {
        if (priv->scroll_timer)
            g_source_remove(priv->scroll_timer);
        priv->scroll_timer = g_timeout_add(60, scroll_zu_sieben, priv);
    }
    priv->zu_scrollen = FALSE;

    gchar *meldung = g_strdup_printf("%u Einträge%s", priv->sichtbar->len,
            ausgeblendet ? " (weitere durch Filter ausgeblendet)" : "");

    if (priv->eintraege->len >= KALENDER_MAX_TERMINE) {
        gchar *mit_hinweis = g_strdup_printf("%s - Anzeige bei %u Terminen begrenzt", meldung, KALENDER_MAX_TERMINE);

        g_free(meldung);
        meldung = mit_hinweis;
    }
    gtk_label_set_text(GTK_LABEL(priv->status), meldung);
    g_free(meldung);
}

static void datum_anzeigen(KalenderPrivate *priv) {
    gchar text[16];

    g_snprintf(text, sizeof(text), "%02d.%02d.%04d", (gint)g_date_get_day(priv->datum),
            (gint)g_date_get_month(priv->datum), (gint)g_date_get_year(priv->datum));

    priv->aufbau = TRUE;
    gtk_editable_set_text(GTK_EDITABLE(priv->entry_datum), text);

    priv->aufbau = FALSE;
}

/* Termine des dargestellten Zeitraums vom Server holen, samt Akten, und anzeigen */
static void laden(KalenderPrivate *priv) {
    GError *error = NULL;
    GDate *von = g_date_new();
    GDate *bis = g_date_new();
    gchar von_iso[11], bis_iso[11];

    if (priv->laden_timer) {
        g_source_remove(priv->laden_timer);
        priv->laden_timer = 0;
    }

    sb_laden(priv);

    bereich_berechnen(priv, von, bis);
    priv->erster = (gint)g_date_get_julian(von);
    priv->letzter = (gint)g_date_get_julian(bis);
    datum_iso(von, von_iso);
    datum_iso(bis, bis_iso);
    g_date_free(von);
    g_date_free(bis);
    titel_setzen(priv);
    datum_anzeigen(priv);

    g_ptr_array_set_size(priv->eintraege, 0);
    g_ptr_array_set_size(priv->sichtbar, 0);

    /* Ein Eintrag berührt den Zeitraum, wenn er beginnt, bevor der Zeitraum endet,
     * und endet, nachdem der Zeitraum beginnt */
    gchar *bis_zeit = g_strdup_printf("%sT23:59", bis_iso);
    gchar *von_zeit = g_strdup_printf("%sT00:00", von_iso);
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();

    criteria->label = g_strdup("Termin");
    criteria->limit = KALENDER_MAX_TERMINE;
    sond_graph_node_search_criteria_add_property_filter_op(criteria, "beginn", bis_zeit, SOND_FILTER_OP_LE);
    sond_graph_node_search_criteria_add_property_filter_op(criteria, "ende", von_zeit, SOND_FILTER_OP_GE);
    g_free(bis_zeit);
    g_free(von_zeit);

    guint alt_timeout = sond_client_set_io_timeout(priv->client, KALENDER_TIMEOUT);
    GPtrArray *termine = sond_client_search_nodes(priv->client, criteria, &error);

    sond_graph_node_search_criteria_free(criteria);

    if (!termine) {
        sond_client_set_io_timeout(priv->client, alt_timeout);
        gchar *meldung = g_strdup_printf("Termine konnten nicht geladen werden: %s",
                error ? error->message : "unbekannter Fehler");

        anzeige_neu(priv);
        gtk_label_set_text(GTK_LABEL(priv->status), meldung);
        g_free(meldung);
        g_clear_error(&error);
        return;
    }

    /* Akten zu den Terminen: eingehende Kanten "Termin", in Stapeln */
    GHashTable *akte_zu_termin = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
    GPtrArray *kanten_ergebnisse = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);
    gboolean akten_fehler = FALSE;

    for (guint start = 0; start < termine->len; start += KALENDER_ID_STAPEL) {
        guint n = MIN(KALENDER_ID_STAPEL, termine->len - start);
        gint64 *ids = g_new(gint64, n);

        for (guint i = 0; i < n; i++)
            ids[i] = sond_graph_node_get_id(g_ptr_array_index(termine, start + i));

        GPtrArray *en_liste = sond_client_load_edges_multi(priv->client, ids, n, "Termin", TRUE, &error);

        g_free(ids);
        if (!en_liste) {
            akten_fehler = TRUE;
            g_clear_error(&error);
            break;
        }
        g_ptr_array_add(kanten_ergebnisse, en_liste);
        for (guint i = 0; i < en_liste->len; i++) {
            SondClientEdgeNode *en = g_ptr_array_index(en_liste, i);
            gint64 *schluessel = g_new(gint64, 1);

            *schluessel = sond_graph_edge_get_target_id(en->edge);
            g_hash_table_replace(akte_zu_termin, schluessel, g_object_ref(en->node));
        }
    }
    sond_client_set_io_timeout(priv->client, alt_timeout);

    KalListen *listen = kal_listen_laden(priv->client);

    for (guint i = 0; i < termine->len; i++) {
        SondGraphNode *termin = g_ptr_array_index(termine, i);
        gint64 tid = sond_graph_node_get_id(termin);
        Eintrag *e = eintrag_aus_knoten(termin, g_hash_table_lookup(akte_zu_termin, &tid), listen);

        g_ptr_array_add(priv->eintraege, e);
    }

    kal_listen_free(listen);
    g_hash_table_unref(akte_zu_termin);
    g_ptr_array_unref(kanten_ergebnisse);
    g_ptr_array_unref(termine);

    anzeige_neu(priv);
    if (akten_fehler) {
        const gchar *alt = gtk_label_get_text(GTK_LABEL(priv->status));
        gchar *meldung = g_strdup_printf("%s - Akten konnten nicht geladen werden", alt);

        gtk_label_set_text(GTK_LABEL(priv->status), meldung);
        g_free(meldung);
    }
}

static gboolean laden_timeout(gpointer user_data) {
    KalenderPrivate *priv = user_data;

    priv->laden_timer = 0;
    laden(priv);

    return G_SOURCE_REMOVE;
}

/* Bei schnellen Folgeänderungen (Kalender-Popover) nur einmal laden */
static void laden_planen(KalenderPrivate *priv) {
    titel_setzen(priv);
    if (priv->laden_timer)
        g_source_remove(priv->laden_timer);
    priv->laden_timer = g_timeout_add(250, laden_timeout, priv);
}

/* ========================================================================
 * Bedienung
 * ======================================================================== */

static void schritt(KalenderPrivate *priv, gint richtung) {
    if (priv->ansicht == ANSICHT_TAG) {
        if (richtung > 0)
            g_date_add_days(priv->datum, 1);
        else
            g_date_subtract_days(priv->datum, 1);
    } else if (priv->ansicht == ANSICHT_WOCHE) {
        if (richtung > 0)
            g_date_add_days(priv->datum, 7);
        else
            g_date_subtract_days(priv->datum, 7);
    } else {
        if (richtung > 0)
            g_date_add_months(priv->datum, 1);
        else
            g_date_subtract_months(priv->datum, 1);
    }
    laden(priv);
}

static void on_zurueck(GtkButton *button, gpointer user_data) {
    schritt(user_data, -1);
}

static void on_vor(GtkButton *button, gpointer user_data) {
    schritt(user_data, 1);
}

static void on_heute(GtkButton *button, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    g_date_set_time_t(priv->datum, time(NULL));
    laden(priv);
}

static void auffrischen(gpointer user_data) {
    laden(user_data);
}

static void on_datum_activate(GtkEntry *entry, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    GDate *neu = g_date_new();

    if (sond_datum_feld_parse(gtk_editable_get_text(GTK_EDITABLE(entry)), neu)) {
        g_date_set_julian(priv->datum, g_date_get_julian(neu));
        laden(priv);
    } else {
        gtk_label_set_text(GTK_LABEL(priv->status), "Datum bitte als TT.MM.JJJJ eingeben.");
    }
    g_date_free(neu);
}

static void ansicht_setzen(KalenderPrivate *priv, Ansicht ansicht) {
    if (priv->ansicht == ansicht)
        return;
    priv->ansicht = ansicht;
    priv->zu_scrollen = TRUE;
    laden(priv);
}

static void on_ansicht_toggled(GtkToggleButton *button, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    if (priv->aufbau || !gtk_toggle_button_get_active(button))
        return;
    if (GTK_WIDGET(button) == priv->btn_tag)
        ansicht_setzen(priv, ANSICHT_TAG);
    else if (GTK_WIDGET(button) == priv->btn_woche)
        ansicht_setzen(priv, ANSICHT_WOCHE);
    else
        ansicht_setzen(priv, ANSICHT_MONAT);
}

/* Doppelklick auf einen Tag im Monat oder Klick auf eine Tagesüberschrift: Tagesansicht */
static void zu_tag_wechseln(KalenderPrivate *priv, gint julian) {
    g_date_set_julian(priv->datum, (guint32)julian);
    priv->aufbau = TRUE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(priv->btn_tag), TRUE);
    priv->aufbau = FALSE;
    priv->ansicht = ANSICHT_TAG;
    priv->zu_scrollen = TRUE;
    laden(priv);
}

static void on_kopf_pressed(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    if (priv->ansicht != ANSICHT_WOCHE || y > KOPF_TAG || x < ACHSE)
        return;

    gint n = spaltenzahl(priv);
    gdouble cw = (gtk_widget_get_width(priv->kopf_tage) - ACHSE - RAND_RECHTS) / n;
    gint j = (gint)((x - ACHSE) / cw);

    if (j >= 0 && j < n)
        zu_tag_wechseln(priv, priv->erster + j);
}

/* Termin hinter der Stelle (x, y) der Trefferliste, 0 = keiner */
static gint64 termin_bei(GPtrArray *liste, gdouble x, gdouble y, gint *art) {
    for (gint i = (gint)liste->len - 1; i >= 0; i--) {
        Treffer *t = g_ptr_array_index(liste, i);

        if (t->id > 0 && x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h) {
            if (art)
                *art = t->art;
            return t->id;
        }
    }

    return 0;
}

static void on_termin_fertig(gpointer user_data) {
    laden(user_data);
}

/* Kürzel der sichtbaren Sachbearbeiter-Schalter */
static void sb_listen(KalenderPrivate *priv, GPtrArray *alle) {
    for (GtkWidget *w = gtk_widget_get_first_child(priv->sb_box); w != NULL; w = gtk_widget_get_next_sibling(w)) {
        const gchar *k = g_object_get_data(G_OBJECT(w), "kuerzel");

        if (k != NULL && gtk_widget_get_visible(w))
            g_ptr_array_add(alle, g_strdup(k));
    }
}

/* Dialog öffnen: vorhandener Eintrag (id > 0) oder neuer Termin mit Vorgabe für den Beginn. Wiedervorlagen
 * und Fristen (art 1, 2) haben ein eigenes Fenster und werden nur hier bearbeitet, nicht angelegt. */
static void termin_dialog_oeffnen(KalenderPrivate *priv, gint64 id, gint art, const gchar *beginn_vorgabe) {
    GtkRoot *root = gtk_widget_get_root(priv->koerper);

    if (id > 0 && art > 0) {
        kalender_wvfrist_dialog(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, priv->client, id, art == 2, 0,
                on_termin_fertig, priv);
        return;
    }

    GPtrArray *alle = g_ptr_array_new_with_free_func(g_free);

    sb_listen(priv, alle);
    kalender_termin_dialog(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, priv->client, id, beginn_vorgabe,
            alle, on_termin_fertig, priv);
    g_ptr_array_unref(alle);
}

static void iso_aus_julian(gint julian, gchar *aus, gsize groesse) {
    GDate *d = g_date_new_julian((guint32)julian);

    g_snprintf(aus, groesse, "%04d-%02d-%02d", (gint)g_date_get_year(d), (gint)g_date_get_month(d),
            (gint)g_date_get_day(d));
    g_date_free(d);
}

static void on_neu_termin(GtkButton *button, gpointer user_data) {
    KalenderPrivate *priv = user_data;
    gchar iso[16];

    iso_aus_julian((gint)g_date_get_julian(priv->datum), iso, sizeof(iso));
    termin_dialog_oeffnen(priv, 0, 0, iso);
}

/* Doppelklick in der Leiste: Termin bearbeiten */
static void on_leiste_pressed(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    if (n_press < 2)
        return;

    gint art = 0;
    gint64 id = termin_bei(priv->treffer_kopf, x, y, &art);

    if (id > 0)
        termin_dialog_oeffnen(priv, id, art, NULL);
}

/* Doppelklick im Körper: auf einen Eintrag = bearbeiten; sonst im Raster ein neuer Termin zu dieser
 * Zeit, im Monat Wechsel zur Tagesansicht */
static void on_koerper_pressed(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y, gpointer user_data) {
    KalenderPrivate *priv = user_data;

    if (n_press < 2)
        return;

    gint art = 0;
    gint64 id = termin_bei(priv->treffer_koerper, x, y, &art);

    if (id > 0) {
        termin_dialog_oeffnen(priv, id, art, NULL);
        return;
    }

    if (priv->ansicht == ANSICHT_MONAT) {
        gdouble cw = (gtk_widget_get_width(priv->koerper) - RAND_RECHTS) / 7.0;
        gint col = (gint)(x / cw);
        gint row = (gint)(y / MONAT_ZEILE);
        gint i = row * 7 + col;

        if (col >= 0 && col < 7 && i >= 0 && priv->erster + i <= priv->letzter)
            zu_tag_wechseln(priv, priv->erster + i);
        return;
    }

    gint n = spaltenzahl(priv);
    gdouble cw = (gtk_widget_get_width(priv->koerper) - ACHSE - RAND_RECHTS) / n;
    gint j = (gint)((x - ACHSE) / cw);

    if (x < ACHSE || j < 0 || j >= n)
        return;

    gint minuten = MIN((gint)(y / STUNDE * 2), 47) * 30;
    gchar iso[16];
    gchar *beginn;

    iso_aus_julian(priv->erster + j, iso, sizeof(iso));
    beginn = g_strdup_printf("%sT%02d:%02d", iso, minuten / 60, minuten % 60);
    termin_dialog_oeffnen(priv, 0, 0, beginn);
    g_free(beginn);
}

static GtkWidget* ansicht_knopf(const gchar *text, GtkWidget *gruppe, KalenderPrivate *priv) {
    GtkWidget *b = gtk_toggle_button_new_with_label(text);

    if (gruppe != NULL)
        gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(b), GTK_TOGGLE_BUTTON(gruppe));
    g_signal_connect(b, "toggled", G_CALLBACK(on_ansicht_toggled), priv);

    return b;
}

static void on_main_box_map(GtkWidget *widget, gpointer user_data) {
    laden_planen(user_data);
}

GtkWidget* sond_module_kalender_new(SondClient *client) {
    KalenderPrivate *priv = g_new0(KalenderPrivate, 1);

    priv->client = client;
    priv->ansicht = ANSICHT_WOCHE;
    priv->datum = g_date_new();
    g_date_set_time_t(priv->datum, time(NULL));
    priv->eintraege = g_ptr_array_new_with_free_func((GDestroyNotify)eintrag_free);
    priv->sichtbar = g_ptr_array_new();
    priv->treffer_kopf = g_ptr_array_new_with_free_func((GDestroyNotify)treffer_free);
    priv->treffer_koerper = g_ptr_array_new_with_free_func((GDestroyNotify)treffer_free);
    priv->zu_scrollen = TRUE;

    GtkWidget *main_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    gtk_widget_set_margin_start(main_box, 10);
    gtk_widget_set_margin_end(main_box, 10);
    gtk_widget_set_margin_top(main_box, 10);
    gtk_widget_set_margin_bottom(main_box, 10);
    g_object_set_data_full(G_OBJECT(main_box), "kalender-priv", priv, priv_free);

    /* Zeile 1: Navigation und Ansicht */
    GtkWidget *navi = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *btn_heute = gtk_button_new_with_label("Heute");
    GtkWidget *btn_zurueck = gtk_button_new_with_label("<");
    GtkWidget *btn_vor = gtk_button_new_with_label(">");
    gtk_box_append(GTK_BOX(main_box), navi);
    gtk_box_append(GTK_BOX(navi), btn_heute);
    gtk_box_append(GTK_BOX(navi), btn_zurueck);
    gtk_box_append(GTK_BOX(navi), btn_vor);
    g_signal_connect(btn_heute, "clicked", G_CALLBACK(on_heute), priv);
    g_signal_connect(btn_zurueck, "clicked", G_CALLBACK(on_zurueck), priv);
    g_signal_connect(btn_vor, "clicked", G_CALLBACK(on_vor), priv);

    priv->entry_datum = sond_datum_feld_new();
    gtk_box_append(GTK_BOX(navi), priv->entry_datum);
    g_signal_connect(priv->entry_datum, "activate", G_CALLBACK(on_datum_activate), priv);

    priv->btn_tag = ansicht_knopf("Tag", NULL, priv);
    priv->btn_woche = ansicht_knopf("Woche", priv->btn_tag, priv);
    priv->btn_monat = ansicht_knopf("Monat", priv->btn_tag, priv);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(priv->btn_woche), TRUE);
    gtk_widget_set_margin_start(priv->btn_tag, 12);
    gtk_box_append(GTK_BOX(navi), priv->btn_tag);
    gtk_box_append(GTK_BOX(navi), priv->btn_woche);
    gtk_box_append(GTK_BOX(navi), priv->btn_monat);

    priv->titel = gtk_label_new("");
    gtk_widget_set_hexpand(priv->titel, TRUE);
    gtk_widget_set_margin_start(priv->titel, 12);
    gtk_label_set_xalign(GTK_LABEL(priv->titel), 0.0f);
    gtk_widget_add_css_class(priv->titel, "title-3");
    gtk_box_append(GTK_BOX(navi), priv->titel);
    GtkWidget *btn_neu_termin = gtk_button_new_with_label("Neuer Termin");

    g_signal_connect(btn_neu_termin, "clicked", G_CALLBACK(on_neu_termin), priv);
    gtk_box_append(GTK_BOX(navi), btn_neu_termin);

    /* Zeile 2: Sachbearbeiter und Status */
    GtkWidget *filter = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    gtk_box_append(GTK_BOX(main_box), filter);
    gtk_box_append(GTK_BOX(filter), gtk_label_new("Sachbearbeiter:"));
    priv->sb_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(filter), priv->sb_box);
    priv->chk_ehemalige = gtk_check_button_new_with_label("Ehemalige");
    gtk_box_append(GTK_BOX(filter), priv->chk_ehemalige);
    g_signal_connect(priv->chk_ehemalige, "toggled", G_CALLBACK(on_ehemalige_toggled), priv);

    GtkWidget *trenner = gtk_separator_new(GTK_ORIENTATION_VERTICAL);

    gtk_box_append(GTK_BOX(filter), trenner);
    priv->chk_vorlaeufig = gtk_check_button_new_with_label("Vorläufige");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(priv->chk_vorlaeufig), TRUE);
    gtk_box_append(GTK_BOX(filter), priv->chk_vorlaeufig);
    g_signal_connect(priv->chk_vorlaeufig, "toggled", G_CALLBACK(on_filter_toggled), priv);
    priv->chk_aufgehoben = gtk_check_button_new_with_label("Aufgehobene");
    gtk_box_append(GTK_BOX(filter), priv->chk_aufgehoben);
    g_signal_connect(priv->chk_aufgehoben, "toggled", G_CALLBACK(on_filter_toggled), priv);

    /* Tagesüberschriften (fest), Leiste der ganz- und mehrtägigen Einträge (begrenzt hoch, scrollt)
     * und scrollbarer Körper */
    priv->kopf_tage = gtk_drawing_area_new();
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->kopf_tage), (gint)KOPF_TAG);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(priv->kopf_tage), kopf_tage_zeichnen, priv, NULL);
    gtk_widget_set_hexpand(priv->kopf_tage, TRUE);
    gtk_box_append(GTK_BOX(main_box), priv->kopf_tage);

    GtkGesture *klick_kopf = gtk_gesture_click_new();

    g_signal_connect(klick_kopf, "pressed", G_CALLBACK(on_kopf_pressed), priv);
    gtk_widget_add_controller(priv->kopf_tage, GTK_EVENT_CONTROLLER(klick_kopf));

    priv->kopf = gtk_drawing_area_new();
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->kopf), 4);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(priv->kopf), kopf_zeichnen, priv, NULL);
    gtk_widget_set_hexpand(priv->kopf, TRUE);
    gtk_widget_set_has_tooltip(priv->kopf, TRUE);
    g_signal_connect(priv->kopf, "query-tooltip", G_CALLBACK(on_query_tooltip), priv);

    GtkGesture *klick_leiste = gtk_gesture_click_new();

    g_signal_connect(klick_leiste, "pressed", G_CALLBACK(on_leiste_pressed), priv);
    gtk_widget_add_controller(priv->kopf, GTK_EVENT_CONTROLLER(klick_leiste));

    priv->kopf_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(priv->kopf_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(priv->kopf_scroll), TRUE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(priv->kopf_scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(priv->kopf_scroll),
            (gint)(BAND_MAX_ZEILEN * BAND_ZEILE + 4));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(priv->kopf_scroll), priv->kopf);
    gtk_widget_set_hexpand(priv->kopf_scroll, TRUE);
    gtk_widget_set_visible(priv->kopf_scroll, FALSE);
    gtk_box_append(GTK_BOX(main_box), priv->kopf_scroll);

    priv->koerper = gtk_drawing_area_new();
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(priv->koerper), (gint)(24 * STUNDE));
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(priv->koerper), koerper_zeichnen, priv, NULL);
    gtk_widget_set_hexpand(priv->koerper, TRUE);
    gtk_widget_set_has_tooltip(priv->koerper, TRUE);
    g_signal_connect(priv->koerper, "query-tooltip", G_CALLBACK(on_query_tooltip), priv);

    GtkGesture *klick_koerper = gtk_gesture_click_new();

    g_signal_connect(klick_koerper, "pressed", G_CALLBACK(on_koerper_pressed), priv);
    gtk_widget_add_controller(priv->koerper, GTK_EVENT_CONTROLLER(klick_koerper));

    priv->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(priv->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(priv->scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(priv->scroll), priv->koerper);
    gtk_widget_set_vexpand(priv->scroll, TRUE);
    gtk_widget_set_hexpand(priv->scroll, TRUE);
    gtk_box_append(GTK_BOX(main_box), priv->scroll);

    priv->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(priv->status), 0.0f);
    gtk_box_append(GTK_BOX(main_box), priv->status);

    /* Geladen wird erst, wenn die Seite angezeigt wird: so kommt beim Start keine Anmeldung, und Änderungen
     * aus anderen Modulen (neue Wiedervorlage) sind beim Wechsel hierher sichtbar */
    titel_setzen(priv);
    datum_anzeigen(priv);
    g_signal_connect(main_box, "map", G_CALLBACK(on_main_box_map), priv);
    priv->auffrischen = sond_auffrischen_new(priv->client, main_box, NULL, priv->scroll, NULL,
            auffrischen, priv);

    return main_box;
}
