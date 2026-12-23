/*
 sond (sond_caldav.c) - Akten, Beweisstücke, Unterlagen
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

/**
 * @file sond_caldav.c
 * @brief CalDAV-Brücke (nur lesend): stellt die Termine des Graphen als Kalender bereit
 *
 * Eigenes Programm, das wie der Client mit dem SondServer spricht (Anmeldung, Suche,
 * Kanten) und CalDAV nach außen anbietet. Der SondServer weiß davon nichts. Was ein
 * Termin ist (Label "Termin", Properties beginn, ende, titel, ...), steht nur hier.
 *
 * Kalender: je Sachbearbeiter-Knoten einer ("<Kürzel>") und "alle". Zeitraum: ein
 * Fenster um heute (Conf). Anmeldung: HTTP Basic mit den Zugangsdaten des SondServers.
 */

#include "../sond_graph/sond_graph_node.h"
#include "../sond_graph/sond_graph_edge.h"
#include "../sond_graph/sond_graph_db.h"

#include <libsoup/soup.h>
#include <json-glib/json-glib.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#define NS_DAV "DAV:"
#define NS_CALDAV "urn:ietf:params:xml:ns:caldav"
#define NS_CS "http://calendarserver.org/ns/"
#define NS_IC "http://apple.com/ns/ical/"

#define ID_STAPEL 1000
#define SITZUNG_SEKUNDEN 600

/* ========================================================================
 * Konfiguration und Zustand
 * ======================================================================== */

typedef struct {
    gchar *server_url;      /* SondServer, z. B. http://127.0.0.1:35002 */
    guint port;
    gboolean alle_schnittstellen;
    gint tage_zurueck;
    gint tage_vor;
    gint cache_sekunden;
    guint max_termine;
} Konfig;

typedef struct {
    gint64 id;
    gchar *etag;            /* in Anführungszeichen */
    gchar *ics;             /* vollständiger Kalendereintrag */
    gchar **sb;
} CalEreignis;

typedef struct {
    gchar *id;              /* Kürzel oder "alle" */
    gchar *name;
    gchar *farbe;
    GPtrArray *ereignisse;  /* CalEreignis*, nicht Besitzer */
    gchar *ctag;
} Kalender;

typedef struct {
    gint64 geladen_um;
    GPtrArray *ereignisse;  /* CalEreignis*, Besitzer */
    GPtrArray *kalender;    /* Kalender* */
} Daten;

typedef struct {
    gchar *token;
    gint64 bis;
} Sitzung;

static Konfig cfg;
static SoupSession *upstream = NULL;
static GHashTable *sitzungen = NULL;    /* sha256(Benutzer, Passwort) -> Sitzung */
static Daten *daten_cache = NULL;
static gchar *client_id = NULL;

static void kalender_free(Kalender *k) {
    g_free(k->id);
    g_free(k->name);
    g_free(k->farbe);
    g_free(k->ctag);
    g_ptr_array_unref(k->ereignisse);
    g_free(k);
}

static void ereignis_free(CalEreignis *e) {
    g_free(e->etag);
    g_free(e->ics);
    g_strfreev(e->sb);
    g_free(e);
}

static void daten_free(Daten *d) {
    if (d == NULL)
        return;
    g_ptr_array_unref(d->kalender);
    g_ptr_array_unref(d->ereignisse);
    g_free(d);
}

static void sitzung_free(Sitzung *s) {
    g_free(s->token);
    g_free(s);
}

/* ========================================================================
 * Zugriff auf den SondServer
 * ======================================================================== */

static GBytes* graph_senden(const gchar *methode, const gchar *pfad, const gchar *body,
        const gchar *token, guint *status) {
    gchar *url = g_strdup_printf("%s%s", cfg.server_url, pfad);
    SoupMessage *msg = soup_message_new(methode, url);
    GError *error = NULL;

    g_free(url);
    if (msg == NULL) {
        *status = 0;
        return NULL;
    }
    soup_message_headers_append(soup_message_get_request_headers(msg), "X-Sond-Client-Id", client_id);
    if (token != NULL) {
        gchar *wert = g_strdup_printf("Bearer %s", token);

        soup_message_headers_append(soup_message_get_request_headers(msg), "Authorization", wert);
        g_free(wert);
    }
    if (body != NULL)
        soup_message_set_request_body_from_bytes(msg, "application/json", g_bytes_new(body, strlen(body)));

    GBytes *antwort = soup_session_send_and_read(upstream, msg, NULL, &error);

    *status = antwort ? soup_message_get_status(msg) : 0;
    if (error != NULL) {
        g_warning("Anfrage an den SondServer fehlgeschlagen (%s): %s", pfad, error->message);
        g_error_free(error);
    }
    g_object_unref(msg);

    return antwort;
}

/* Anmeldung am SondServer; liefert das Sitzungstoken oder NULL. Erfolgreiche Anmeldungen
 * werden kurz gemerkt, damit nicht jede Anfrage des Geräts neu anmeldet. */
static gchar* anmelden(const gchar *benutzer, const gchar *passwort, gboolean neu) {
    gchar *roh = g_strdup_printf("%s\n%s", benutzer, passwort);
    gchar *schluessel = g_compute_checksum_for_string(G_CHECKSUM_SHA256, roh, -1);
    Sitzung *s = g_hash_table_lookup(sitzungen, schluessel);
    gint64 jetzt = g_get_monotonic_time();

    g_free(roh);
    if (s != NULL && !neu && s->bis > jetzt) {
        gchar *token = g_strdup(s->token);

        g_free(schluessel);
        return token;
    }
    g_hash_table_remove(sitzungen, schluessel);

    JsonBuilder *b = json_builder_new();

    json_builder_begin_object(b);
    json_builder_set_member_name(b, "username");
    json_builder_add_string_value(b, benutzer);
    json_builder_set_member_name(b, "password");
    json_builder_add_string_value(b, passwort);
    json_builder_end_object(b);

    JsonGenerator *gen = json_generator_new();
    JsonNode *wurzel = json_builder_get_root(b);

    json_generator_set_root(gen, wurzel);

    gchar *body = json_generator_to_data(gen, NULL);
    guint status = 0;
    GBytes *antwort = graph_senden("POST", "/auth/login", body, NULL, &status);
    gchar *token = NULL;

    if (antwort != NULL && status == 200) {
        gsize groesse;
        const gchar *text = g_bytes_get_data(antwort, &groesse);
        JsonParser *parser = json_parser_new();

        if (json_parser_load_from_data(parser, text, groesse, NULL)) {
            JsonObject *obj = json_node_get_object(json_parser_get_root(parser));

            if (obj != NULL && json_object_has_member(obj, "data")) {
                JsonObject *daten = json_object_get_object_member(obj, "data");

                if (daten != NULL && json_object_has_member(daten, "session_token"))
                    token = g_strdup(json_object_get_string_member(daten, "session_token"));
            }
        }
        g_object_unref(parser);
    }
    if (antwort != NULL)
        g_bytes_unref(antwort);
    json_node_free(wurzel);
    g_object_unref(gen);
    g_object_unref(b);
    g_free(body);

    if (token != NULL) {
        Sitzung *neu_s = g_new0(Sitzung, 1);

        neu_s->token = g_strdup(token);
        neu_s->bis = jetzt + (gint64)SITZUNG_SEKUNDEN * G_USEC_PER_SEC;
        g_hash_table_insert(sitzungen, schluessel, neu_s);
    } else {
        g_free(schluessel);
    }

    return token;
}

static GPtrArray* knoten_aus_antwort(GBytes *antwort) {
    gsize groesse;
    const gchar *text = g_bytes_get_data(antwort, &groesse);
    JsonParser *parser = json_parser_new();
    GPtrArray *ergebnis = NULL;

    if (json_parser_load_from_data(parser, text, groesse, NULL)) {
        JsonNode *wurzel = json_parser_get_root(parser);
        JsonObject *obj = JSON_NODE_HOLDS_OBJECT(wurzel) ? json_node_get_object(wurzel) : NULL;

        if (obj != NULL && json_object_has_member(obj, "data")) {
            JsonArray *arr = json_object_get_array_member(obj, "data");

            ergebnis = g_ptr_array_new_with_free_func(g_object_unref);
            for (guint i = 0; arr != NULL && i < json_array_get_length(arr); i++) {
                JsonGenerator *gen = json_generator_new();

                json_generator_set_root(gen, json_array_get_element(arr, i));

                gchar *s = json_generator_to_data(gen, NULL);
                SondGraphNode *n = sond_graph_node_from_json(s, NULL);

                if (n != NULL)
                    g_ptr_array_add(ergebnis, n);
                g_free(s);
                g_object_unref(gen);
            }
        }
    }
    g_object_unref(parser);

    return ergebnis;
}

/* Knoten mit Label und optionalen Filtern suchen; NULL bei Fehler (status gesetzt) */
static GPtrArray* knoten_suchen(const gchar *token, SondGraphNodeSearchCriteria *criteria, guint *status) {
    gchar *json = sond_graph_node_search_criteria_to_json(criteria);
    GBytes *antwort = graph_senden("POST", "/node/search", json, token, status);
    GPtrArray *knoten = NULL;

    g_free(json);
    if (antwort != NULL && *status == 200)
        knoten = knoten_aus_antwort(antwort);
    if (antwort != NULL)
        g_bytes_unref(antwort);

    return knoten;
}

/* ========================================================================
 * iCalendar
 * ======================================================================== */

static void ics_zeile(GString *aus, const gchar *zeile) {
    gsize len = strlen(zeile);
    gsize pos = 0;
    gboolean erste = TRUE;

    while (pos < len) {
        gsize n = MIN((gsize)(erste ? 75 : 74), len - pos);

        while (pos + n < len && n > 0 && (((guchar)zeile[pos + n]) & 0xC0) == 0x80)
            n--;
        if (!erste)
            g_string_append_c(aus, ' ');
        g_string_append_len(aus, zeile + pos, (gssize)n);
        g_string_append(aus, "\r\n");
        pos += n;
        erste = FALSE;
    }
}

static gchar* ics_text(const gchar *s) {
    GString *r = g_string_new(NULL);

    for (; s != NULL && *s; s++) {
        switch (*s) {
            case '\\': g_string_append(r, "\\\\"); break;
            case ';': g_string_append(r, "\\;"); break;
            case ',': g_string_append(r, "\\,"); break;
            case '\n': g_string_append(r, "\\n"); break;
            case '\r': break;
            default: g_string_append_c(r, *s);
        }
    }

    return g_string_free(r, FALSE);
}

static void ics_feld(GString *aus, const gchar *name, const gchar *wert) {
    if (wert == NULL || wert[0] == '\0')
        return;

    gchar *t = ics_text(wert);
    gchar *zeile = g_strdup_printf("%s:%s", name, t);

    ics_zeile(aus, zeile);
    g_free(zeile);
    g_free(t);
}

/* "2026-07-20T09:30" -> "20260720T093000" */
static gchar* ics_zeit(const gchar *iso) {
    gint j, m, t, h = 0, mi = 0;

    if (iso == NULL || sscanf(iso, "%4d-%2d-%2d", &j, &m, &t) != 3)
        return NULL;
    if (strlen(iso) >= 16)
        sscanf(iso + 11, "%2d:%2d", &h, &mi);

    return g_strdup_printf("%04d%02d%02dT%02d%02d00", j, m, t, h, mi);
}

static gchar* ics_datum_plus(const gchar *iso, gint tage) {
    gint j, m, t;

    if (iso == NULL || sscanf(iso, "%4d-%2d-%2d", &j, &m, &t) != 3 ||
            !g_date_valid_dmy((GDateDay)t, (GDateMonth)m, (GDateYear)j))
        return NULL;

    GDate *d = g_date_new_dmy((GDateDay)t, (GDateMonth)m, (GDateYear)j);

    g_date_add_days(d, (guint)tage);

    gchar *s = g_strdup_printf("%04d%02d%02d", (gint)g_date_get_year(d), (gint)g_date_get_month(d),
            (gint)g_date_get_day(d));

    g_date_free(d);

    return s;
}

static const gchar *VTIMEZONE_BERLIN =
        "BEGIN:VTIMEZONE\r\nTZID:Europe/Berlin\r\n"
        "BEGIN:DAYLIGHT\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0200\r\nTZNAME:CEST\r\n"
        "DTSTART:19700329T020000\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\r\nEND:DAYLIGHT\r\n"
        "BEGIN:STANDARD\r\nTZOFFSETFROM:+0200\r\nTZOFFSETTO:+0100\r\nTZNAME:CET\r\n"
        "DTSTART:19701025T030000\r\nRRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\r\nEND:STANDARD\r\n"
        "END:VTIMEZONE\r\n";

static gchar* akte_text(SondGraphNode *akte) {
    GPtrArray *regnr = sond_graph_node_get_property(akte, "regnr");
    gchar *kurzb = sond_graph_node_get_property_string(akte, "kurzb");
    gchar *nr = NULL;
    gchar *ergebnis;

    if (regnr != NULL && regnr->len >= 2) {
        guint jahr = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
        guint lfd = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);

        nr = g_strdup_printf("%u/%02u", lfd, jahr % 100);
    }
    if (regnr != NULL)
        g_ptr_array_unref(regnr);
    ergebnis = g_strdup_printf("%s%s%s", nr ? nr : "", (nr && kurzb && kurzb[0]) ? " " : "", kurzb ? kurzb : "");
    g_free(nr);
    g_free(kurzb);

    return ergebnis;
}

/* Kürzel der Terminkategorie ("kat") ausgeschrieben */
static const gchar* kategorie_name(const gchar *kuerzel) {
    static const gchar *namen[][2] = { { "G", "Gerichtstermin" }, { "D", "Sonstiger dienstlicher Termin" },
            { "P", "Privat" }, { "S", "Sperrzeit" } };

    for (guint i = 0; i < G_N_ELEMENTS(namen); i++)
        if (g_strcmp0(kuerzel, namen[i][0]) == 0)
            return namen[i][1];

    return kuerzel;
}

/* Termin als Kalendereintrag (ohne DTSTAMP, damit der ETag nur vom Inhalt abhängt);
 * NULL, wenn der Termin nicht darstellbar ist */
static gchar* termin_zu_ics_koerper(SondGraphNode *termin, SondGraphNode *akte, GHashTable *arten,
        gchar ***sb_aus) {
    gchar *beginn = sond_graph_node_get_property_string(termin, "beginn");
    gchar *ende = sond_graph_node_get_property_string(termin, "ende");
    gchar *typ = sond_graph_node_get_property_string(termin, "typ");
    gchar *titel = sond_graph_node_get_property_string(termin, "titel");
    gchar *ort = sond_graph_node_get_property_string(termin, "ort");
    gchar *raum = sond_graph_node_get_property_string(termin, "raum");
    gchar *status = sond_graph_node_get_property_string(termin, "status");
    gchar *notiz = sond_graph_node_get_property_string(termin, "notiz");
    gchar *zugang = sond_graph_node_get_property_string(termin, "zugang");
    gchar *kategorie = sond_graph_node_get_property_string(termin, "kat");
    gchar *art = sond_graph_node_get_property_string(termin, "art");
    gchar *wichtig = sond_graph_node_get_property_string(termin, "wichtig");
    GPtrArray *sb_werte = sond_graph_node_get_property(termin, "sb");
    GString *aus = NULL;
    gchar *ergebnis = NULL;

    if (beginn == NULL || strlen(beginn) < 10)
        goto ende_funktion;
    if (ende == NULL || ende[0] == '\0') {
        g_free(ende);
        ende = g_strdup(beginn);
    }

    gint h1 = 0, m1 = 0, h2 = 23, m2 = 59;

    if (strlen(beginn) >= 16)
        sscanf(beginn + 11, "%2d:%2d", &h1, &m1);
    if (strlen(ende) >= 16)
        sscanf(ende + 11, "%2d:%2d", &h2, &m2);

    gboolean ganz = h1 == 0 && m1 == 0 && h2 == 23 && m2 == 59;
    GString *beschreibung = g_string_new(NULL);
    GString *kategorien = g_string_new(NULL);
    gchar *akte_t = akte ? akte_text(akte) : NULL;
    gchar *summary = NULL;
    gchar *ort_voll = NULL;

    if (typ != NULL && typ[0] != '\0' && g_strcmp0(typ, "Termin") != 0)
        summary = g_strdup_printf("[%s] %s", typ, titel ? titel : "");
    else
        summary = g_strdup(titel ? titel : "");

    if (ort != NULL && ort[0] != '\0')
        ort_voll = (raum != NULL && raum[0] != '\0') ? g_strdup_printf("%s, %s", ort, raum) : g_strdup(ort);
    else if (raum != NULL && raum[0] != '\0')
        ort_voll = g_strdup(raum);

    if (akte_t != NULL && akte_t[0] != '\0')
        g_string_append_printf(beschreibung, "Akte: %s", akte_t);
    if (sb_werte != NULL && sb_werte->len > 0) {
        GStrvBuilder *sbb = g_strv_builder_new();

        g_string_append_printf(beschreibung, "%sSachbearbeiter: ", beschreibung->len ? "\n" : "");
        for (guint k = 0; k < sb_werte->len; k++) {
            g_string_append_printf(beschreibung, "%s%s", k ? ", " : "", (gchar*)g_ptr_array_index(sb_werte, k));
            g_string_append_printf(kategorien, "%s%s", k ? "," : "", (gchar*)g_ptr_array_index(sb_werte, k));
            g_strv_builder_add(sbb, g_ptr_array_index(sb_werte, k));
        }
        *sb_aus = g_strv_builder_end(sbb);
        g_strv_builder_unref(sbb);
    }
    {
        gchar *video = sond_graph_node_get_property_string(termin, "video");

        if (g_strcmp0(video, "ja") == 0)
            g_string_append_printf(beschreibung, "%sTeilnahme per Video möglich", beschreibung->len ? "\n" : "");
        g_free(video);
    }
    if (zugang != NULL && zugang[0] != '\0')
        g_string_append_printf(beschreibung, "%sZugang: %s", beschreibung->len ? "\n" : "", zugang);
    if (notiz != NULL && notiz[0] != '\0')
        g_string_append_printf(beschreibung, "%s%s", beschreibung->len ? "\n" : "", notiz);

    aus = g_string_new(NULL);
    {
        gchar *uid = g_strdup_printf("UID:sond-%" G_GINT64_FORMAT "@sond", sond_graph_node_get_id(termin));

        ics_zeile(aus, "BEGIN:VEVENT");
        ics_zeile(aus, uid);
        g_free(uid);
    }
    if (ganz) {
        gchar *von = ics_datum_plus(beginn, 0);
        gchar *bis = ics_datum_plus(ende, 1);

        if (von == NULL || bis == NULL) {
            g_free(von);
            g_free(bis);
            g_string_free(aus, TRUE);
            aus = NULL;
        } else {
            gchar *z1 = g_strdup_printf("DTSTART;VALUE=DATE:%s", von);
            gchar *z2 = g_strdup_printf("DTEND;VALUE=DATE:%s", bis);

            ics_zeile(aus, z1);
            ics_zeile(aus, z2);
            g_free(z1);
            g_free(z2);
            g_free(von);
            g_free(bis);
        }
    } else {
        gchar *von = ics_zeit(beginn);
        gchar *bis = ics_zeit(ende);

        if (von == NULL || bis == NULL) {
            g_string_free(aus, TRUE);
            aus = NULL;
        } else {
            if (strcmp(bis, von) < 0) {
                g_free(bis);
                bis = g_strdup(von);
            }
            gchar *z1 = g_strdup_printf("DTSTART;TZID=Europe/Berlin:%s", von);
            gchar *z2 = g_strdup_printf("DTEND;TZID=Europe/Berlin:%s", bis);

            ics_zeile(aus, z1);
            ics_zeile(aus, z2);
            g_free(z1);
            g_free(z2);
        }
        g_free(von);
        g_free(bis);
    }

    if (aus != NULL) {
        ics_feld(aus, "SUMMARY", summary);
        ics_feld(aus, "LOCATION", ort_voll);
        ics_feld(aus, "DESCRIPTION", beschreibung->str);
        /* ein Link als Zugang ist im Kalenderprogramm anklickbar */
        if (zugang != NULL && (g_str_has_prefix(zugang, "https://") || g_str_has_prefix(zugang, "http://"))
                && strpbrk(zugang, " \r\n") == NULL) {
            gchar *z = g_strdup_printf("URL:%s", zugang);

            ics_zeile(aus, z);
            g_free(z);
        }
        if (kategorie != NULL && kategorie[0] != '\0') {
            if (kategorien->len > 0)
                g_string_append_c(kategorien, ',');
            g_string_append(kategorien, kategorie_name(kategorie));
        }
        if (art != NULL && art[0] != '\0') {
            if (kategorien->len > 0)
                g_string_append_c(kategorien, ',');
            const gchar *art_name = g_hash_table_lookup(arten, art);

            g_string_append(kategorien, art_name != NULL ? art_name : art);
        }
        if (g_strcmp0(wichtig, "ja") == 0)
            ics_zeile(aus, "PRIORITY:1");
        if (kategorien->len > 0) {
            gchar *z = g_strdup_printf("CATEGORIES:%s", kategorien->str);

            ics_zeile(aus, z);
            g_free(z);
        }
        ics_zeile(aus, g_strcmp0(status, "vorläufig") == 0 ? "STATUS:TENTATIVE" : "STATUS:CONFIRMED");
        ics_zeile(aus, "TRANSP:OPAQUE");
        ics_zeile(aus, "END:VEVENT");

        GString *voll = g_string_new("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//sond//caldav//DE\r\n");

        if (!ganz)
            g_string_append(voll, VTIMEZONE_BERLIN);
        g_string_append(voll, aus->str);
        g_string_append(voll, "END:VCALENDAR\r\n");
        ergebnis = g_string_free(voll, FALSE);
        g_string_free(aus, TRUE);
    }

    g_string_free(beschreibung, TRUE);
    g_string_free(kategorien, TRUE);
    g_free(akte_t);
    g_free(summary);
    g_free(ort_voll);

ende_funktion:
    if (sb_werte != NULL)
        g_ptr_array_unref(sb_werte);
    g_free(beginn);
    g_free(ende);
    g_free(typ);
    g_free(titel);
    g_free(ort);
    g_free(raum);
    g_free(status);
    g_free(zugang);
    g_free(notiz);
    g_free(kategorie);
    g_free(art);
    g_free(wichtig);

    return ergebnis;
}

/* ========================================================================
 * Daten laden
 * ======================================================================== */

static gint ereignis_vergleich(gconstpointer a, gconstpointer b) {
    const CalEreignis *x = *(CalEreignis* const*)a;
    const CalEreignis *y = *(CalEreignis* const*)b;

    return x->id < y->id ? -1 : (x->id > y->id ? 1 : 0);
}

static gchar* ctag_berechnen(GPtrArray *ereignisse) {
    GChecksum *sum = g_checksum_new(G_CHECKSUM_MD5);

    for (guint i = 0; i < ereignisse->len; i++) {
        CalEreignis *e = g_ptr_array_index(ereignisse, i);
        gchar *s = g_strdup_printf("%" G_GINT64_FORMAT "=%s;", e->id, e->etag);

        g_checksum_update(sum, (const guchar*)s, -1);
        g_free(s);
    }

    gchar *ergebnis = g_strdup(g_checksum_get_string(sum));

    g_checksum_free(sum);

    return ergebnis;
}

static Kalender* kalender_neu(const gchar *id, const gchar *name, const gchar *farbe) {
    Kalender *k = g_new0(Kalender, 1);

    k->id = g_strdup(id);
    k->name = g_strdup(name);
    k->farbe = g_strdup(farbe);
    k->ereignisse = g_ptr_array_new();

    return k;
}

/* Termine des Fensters, Akten und Sachbearbeiter vom SondServer holen und in Kalender
 * einsortieren; NULL bei Fehler (status = HTTP-Status, 401 = Anmeldung ungültig) */
static Daten* daten_laden(const gchar *token, guint *status) {
    GDate *heute = g_date_new();
    GDate *von = g_date_new();
    GDate *bis = g_date_new();

    g_date_set_time_t(heute, time(NULL));
    g_date_set_julian(von, g_date_get_julian(heute));
    g_date_set_julian(bis, g_date_get_julian(heute));
    g_date_subtract_days(von, (guint)cfg.tage_zurueck);
    g_date_add_days(bis, (guint)cfg.tage_vor);

    gchar *von_zeit = g_strdup_printf("%04d-%02d-%02dT00:00", (gint)g_date_get_year(von),
            (gint)g_date_get_month(von), (gint)g_date_get_day(von));
    gchar *bis_zeit = g_strdup_printf("%04d-%02d-%02dT23:59", (gint)g_date_get_year(bis),
            (gint)g_date_get_month(bis), (gint)g_date_get_day(bis));

    g_date_free(heute);
    g_date_free(von);
    g_date_free(bis);

    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();

    criteria->label = g_strdup("Termin");
    criteria->limit = cfg.max_termine;
    sond_graph_node_search_criteria_add_property_filter_op(criteria, "beginn", bis_zeit, SOND_FILTER_OP_LE);
    sond_graph_node_search_criteria_add_property_filter_op(criteria, "ende", von_zeit, SOND_FILTER_OP_GE);
    g_free(von_zeit);
    g_free(bis_zeit);

    GPtrArray *termine = knoten_suchen(token, criteria, status);

    sond_graph_node_search_criteria_free(criteria);
    if (termine == NULL)
        return NULL;

    /* Sachbearbeiter */
    SondGraphNodeSearchCriteria *sbc = sond_graph_node_search_criteria_new();

    sbc->label = g_strdup("Sachbearbeiter");
    sbc->limit = 0;

    GPtrArray *sb_knoten = knoten_suchen(token, sbc, status);

    sond_graph_node_search_criteria_free(sbc);

    Daten *d = g_new0(Daten, 1);

    d->geladen_um = g_get_monotonic_time();
    d->ereignisse = g_ptr_array_new_with_free_func((GDestroyNotify)ereignis_free);
    d->kalender = g_ptr_array_new_with_free_func((GDestroyNotify)kalender_free);

    Kalender *alle = kalender_neu("alle", "Alle Sachbearbeiter", "#808080");

    g_ptr_array_add(d->kalender, alle);
    for (guint i = 0; sb_knoten != NULL && i < sb_knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(sb_knoten, i);
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
        gchar *name = sond_graph_node_get_property_string(n, "name");
        gchar *farbe = sond_graph_node_get_property_string(n, "farbe");
        gchar *ende_sb = sond_graph_node_get_property_string(n, "bis");

        if (kuerzel != NULL && kuerzel[0] != '\0' && (ende_sb == NULL || ende_sb[0] == '\0')) {
            gchar *anzeige = g_strdup_printf("%s%s%s", kuerzel, (name && name[0]) ? " - " : "", name ? name : "");

            g_ptr_array_add(d->kalender, kalender_neu(kuerzel, anzeige, farbe ? farbe : "#808080"));
            g_free(anzeige);
        }
        g_free(kuerzel);
        g_free(name);
        g_free(farbe);
        g_free(ende_sb);
    }
    if (sb_knoten != NULL)
        g_ptr_array_unref(sb_knoten);

    /* Terminarten: im Termin steht nur das Kürzel */
    GHashTable *arten = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    SondGraphNodeSearchCriteria *ac = sond_graph_node_search_criteria_new();
    guint st_arten = 0;

    ac->label = g_strdup("Terminart");
    ac->limit = 0;

    GPtrArray *art_knoten = knoten_suchen(token, ac, &st_arten);

    sond_graph_node_search_criteria_free(ac);
    for (guint i = 0; art_knoten != NULL && i < art_knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(art_knoten, i);
        gchar *kuerzel = sond_graph_node_get_property_string(n, "kuerzel");
        gchar *name = sond_graph_node_get_property_string(n, "name");

        if (kuerzel != NULL && name != NULL) {
            g_hash_table_replace(arten, kuerzel, name);
        } else {
            g_free(kuerzel);
            g_free(name);
        }
    }
    if (art_knoten != NULL)
        g_ptr_array_unref(art_knoten);

    /* Akten zu den Terminen */
    GHashTable *akte_zu_termin = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);

    for (guint start = 0; start < termine->len; start += ID_STAPEL) {
        guint n = MIN(ID_STAPEL, termine->len - start);
        GString *pfad = g_string_new("/node/edges?direction=in&label=Termin&ids=");

        for (guint i = 0; i < n; i++)
            g_string_append_printf(pfad, "%s%" G_GINT64_FORMAT, i ? "," : "",
                    sond_graph_node_get_id(g_ptr_array_index(termine, start + i)));

        guint st = 0;
        GBytes *antwort = graph_senden("GET", pfad->str, NULL, token, &st);

        g_string_free(pfad, TRUE);
        if (antwort == NULL || st != 200) {
            if (antwort != NULL)
                g_bytes_unref(antwort);
            continue;   /* Termine ohne Akte sind besser als keine */
        }

        gsize groesse;
        const gchar *text = g_bytes_get_data(antwort, &groesse);
        JsonParser *parser = json_parser_new();

        if (json_parser_load_from_data(parser, text, groesse, NULL)) {
            JsonNode *wurzel = json_parser_get_root(parser);
            JsonObject *obj = JSON_NODE_HOLDS_OBJECT(wurzel) ? json_node_get_object(wurzel) : NULL;
            JsonArray *arr = (obj != NULL && json_object_has_member(obj, "data")) ?
                    json_object_get_array_member(obj, "data") : NULL;

            for (guint i = 0; arr != NULL && i < json_array_get_length(arr); i++) {
                JsonObject *eintrag = json_array_get_object_element(arr, i);

                if (eintrag == NULL || !json_object_has_member(eintrag, "edge") ||
                        !json_object_has_member(eintrag, "node"))
                    continue;

                JsonGenerator *gen = json_generator_new();

                json_generator_set_root(gen, json_object_get_member(eintrag, "edge"));

                gchar *edge_s = json_generator_to_data(gen, NULL);

                json_generator_set_root(gen, json_object_get_member(eintrag, "node"));

                gchar *node_s = json_generator_to_data(gen, NULL);
                SondGraphEdge *kante = sond_graph_edge_from_json(edge_s, NULL);
                SondGraphNode *akte = sond_graph_node_from_json(node_s, NULL);

                if (kante != NULL && akte != NULL) {
                    gint64 *schluessel = g_new(gint64, 1);

                    *schluessel = sond_graph_edge_get_target_id(kante);
                    g_hash_table_replace(akte_zu_termin, schluessel, g_object_ref(akte));
                }
                if (kante != NULL)
                    g_object_unref(kante);
                if (akte != NULL)
                    g_object_unref(akte);
                g_free(edge_s);
                g_free(node_s);
                g_object_unref(gen);
            }
        }
        g_object_unref(parser);
        g_bytes_unref(antwort);
    }

    for (guint i = 0; i < termine->len; i++) {
        SondGraphNode *termin = g_ptr_array_index(termine, i);
        gint64 tid = sond_graph_node_get_id(termin);
        gchar *status_p = sond_graph_node_get_property_string(termin, "status");
        gchar **sb = NULL;

        if (g_strcmp0(status_p, "aufgehoben") == 0) {
            g_free(status_p);
            continue;
        }
        g_free(status_p);

        gchar *koerper = termin_zu_ics_koerper(termin, g_hash_table_lookup(akte_zu_termin, &tid), arten, &sb);

        if (koerper == NULL) {
            g_strfreev(sb);
            continue;
        }

        CalEreignis *e = g_new0(CalEreignis, 1);
        gchar *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, koerper, -1);

        e->id = tid;
        e->etag = g_strdup_printf("\"%s\"", md5);
        e->sb = sb;

        /* DTSTAMP gehört in das VEVENT; stabil aus der Terminkennung statt aus der Uhrzeit */
        const gchar *marke = strstr(koerper, "BEGIN:VEVENT\r\n");

        if (marke != NULL) {
            gsize vor = (gsize)(marke - koerper) + strlen("BEGIN:VEVENT\r\n");

            e->ics = g_strdup_printf("%.*sDTSTAMP:20260101T000000Z\r\n%s", (gint)vor, koerper, koerper + vor);
        } else {
            e->ics = g_strdup(koerper);
        }
        g_free(md5);
        g_free(koerper);
        g_ptr_array_add(d->ereignisse, e);
    }
    g_ptr_array_sort(d->ereignisse, ereignis_vergleich);

    for (guint i = 0; i < d->ereignisse->len; i++) {
        CalEreignis *e = g_ptr_array_index(d->ereignisse, i);

        g_ptr_array_add(alle->ereignisse, e);
        for (guint k = 1; k < d->kalender->len; k++) {
            Kalender *kal = g_ptr_array_index(d->kalender, k);

            if (e->sb != NULL && g_strv_contains((const gchar* const*)e->sb, kal->id))
                g_ptr_array_add(kal->ereignisse, e);
        }
    }
    for (guint k = 0; k < d->kalender->len; k++) {
        Kalender *kal = g_ptr_array_index(d->kalender, k);

        kal->ctag = ctag_berechnen(kal->ereignisse);
    }

    g_hash_table_unref(arten);
    g_hash_table_unref(akte_zu_termin);
    g_ptr_array_unref(termine);

    return d;
}

/* Daten aus dem Zwischenspeicher oder neu laden; bei ungültiger Sitzung einmal neu anmelden */
static Daten* daten_holen(const gchar *benutzer, const gchar *passwort, guint *status) {
    gint64 jetzt = g_get_monotonic_time();

    if (daten_cache != NULL && jetzt - daten_cache->geladen_um < (gint64)cfg.cache_sekunden * G_USEC_PER_SEC)
        return daten_cache;

    gchar *token = anmelden(benutzer, passwort, FALSE);

    if (token == NULL) {
        *status = 401;
        return daten_cache;
    }

    Daten *neu = daten_laden(token, status);

    if (neu == NULL && *status == 401) {
        g_free(token);
        token = anmelden(benutzer, passwort, TRUE);
        if (token != NULL)
            neu = daten_laden(token, status);
    }
    g_free(token);

    if (neu != NULL) {
        daten_free(daten_cache);
        daten_cache = neu;
    }

    return daten_cache;
}

/* ========================================================================
 * WebDAV und CalDAV
 * ======================================================================== */

typedef enum {
    RES_WURZEL,
    RES_PRINZIPAL,
    RES_HEIM,
    RES_KALENDER,
    RES_EREIGNIS
} ResArt;

typedef struct {
    ResArt art;
    gchar *href;
    Kalender *kalender;
    CalEreignis *ereignis;
} Res;

typedef struct {
    gchar *benutzer;
    gchar *passwort;
} Anmeldung;

static void res_free(Res *r) {
    g_free(r->href);
    g_free(r);
}

static Res* res_neu(ResArt art, gchar *href, Kalender *k, CalEreignis *e) {
    Res *r = g_new0(Res, 1);

    r->art = art;
    r->href = href;
    r->kalender = k;
    r->ereignis = e;

    return r;
}

static gchar* href_prinzipal(const Anmeldung *a) {
    return g_strdup_printf("/principals/%s/", a->benutzer);
}

static gchar* href_heim(const Anmeldung *a) {
    return g_strdup_printf("/calendars/%s/", a->benutzer);
}

static gchar* href_kalender(const Anmeldung *a, const Kalender *k) {
    return g_strdup_printf("/calendars/%s/%s/", a->benutzer, k->id);
}

static gchar* href_ereignis(const Anmeldung *a, const Kalender *k, const CalEreignis *e) {
    return g_strdup_printf("/calendars/%s/%s/%" G_GINT64_FORMAT ".ics", a->benutzer, k->id, e->id);
}

/* Wert einer Eigenschaft als XML; FALSE, wenn die Eigenschaft nicht bekannt ist */
static gboolean eigenschaft(const Anmeldung *a, const Res *r, const gchar *ns, const gchar *name,
        GString *aus) {
    gboolean dav = g_strcmp0(ns, NS_DAV) == 0;
    gboolean caldav = g_strcmp0(ns, NS_CALDAV) == 0;

    if (dav && g_strcmp0(name, "resourcetype") == 0) {
        g_string_append(aus, "<d:resourcetype>");
        if (r->art == RES_PRINZIPAL)
            g_string_append(aus, "<d:principal/>");
        else if (r->art != RES_EREIGNIS)
            g_string_append(aus, "<d:collection/>");
        if (r->art == RES_KALENDER)
            g_string_append(aus, "<c:calendar/>");
        g_string_append(aus, "</d:resourcetype>");
        return TRUE;
    }
    if (dav && g_strcmp0(name, "displayname") == 0) {
        gchar *t = NULL;

        if (r->art == RES_KALENDER)
            t = g_markup_escape_text(r->kalender->name, -1);
        else if (r->art == RES_EREIGNIS)
            t = g_strdup_printf("%" G_GINT64_FORMAT, r->ereignis->id);
        else
            t = g_markup_escape_text(a->benutzer, -1);
        g_string_append_printf(aus, "<d:displayname>%s</d:displayname>", t);
        g_free(t);
        return TRUE;
    }
    if (dav && g_strcmp0(name, "getetag") == 0 && r->art == RES_EREIGNIS) {
        g_string_append_printf(aus, "<d:getetag>%s</d:getetag>", r->ereignis->etag);
        return TRUE;
    }
    if (dav && g_strcmp0(name, "getcontenttype") == 0 && r->art == RES_EREIGNIS) {
        g_string_append(aus, "<d:getcontenttype>text/calendar; charset=utf-8</d:getcontenttype>");
        return TRUE;
    }
    if (dav && g_strcmp0(name, "getcontentlength") == 0 && r->art == RES_EREIGNIS) {
        g_string_append_printf(aus, "<d:getcontentlength>%zu</d:getcontentlength>", strlen(r->ereignis->ics));
        return TRUE;
    }
    if (dav && g_strcmp0(name, "current-user-principal") == 0) {
        gchar *h = href_prinzipal(a);

        g_string_append_printf(aus, "<d:current-user-principal><d:href>%s</d:href></d:current-user-principal>", h);
        g_free(h);
        return TRUE;
    }
    if (dav && g_strcmp0(name, "principal-URL") == 0 && r->art == RES_PRINZIPAL) {
        g_string_append_printf(aus, "<d:principal-URL><d:href>%s</d:href></d:principal-URL>", r->href);
        return TRUE;
    }
    if (dav && g_strcmp0(name, "owner") == 0) {
        gchar *h = href_prinzipal(a);

        g_string_append_printf(aus, "<d:owner><d:href>%s</d:href></d:owner>", h);
        g_free(h);
        return TRUE;
    }
    if (dav && g_strcmp0(name, "current-user-privilege-set") == 0) {
        g_string_append(aus, "<d:current-user-privilege-set><d:privilege><d:read/></d:privilege>"
                "<d:privilege><d:read-current-user-privilege-set/></d:privilege></d:current-user-privilege-set>");
        return TRUE;
    }
    if (dav && g_strcmp0(name, "supported-report-set") == 0 && r->art == RES_KALENDER) {
        g_string_append(aus, "<d:supported-report-set><d:supported-report><d:report><c:calendar-query/></d:report>"
                "</d:supported-report><d:supported-report><d:report><c:calendar-multiget/></d:report>"
                "</d:supported-report></d:supported-report-set>");
        return TRUE;
    }
    if (caldav && g_strcmp0(name, "calendar-home-set") == 0 && (r->art == RES_PRINZIPAL || r->art == RES_WURZEL)) {
        gchar *h = href_heim(a);

        g_string_append_printf(aus, "<c:calendar-home-set><d:href>%s</d:href></c:calendar-home-set>", h);
        g_free(h);
        return TRUE;
    }
    if (caldav && g_strcmp0(name, "supported-calendar-component-set") == 0 && r->art == RES_KALENDER) {
        g_string_append(aus, "<c:supported-calendar-component-set><c:comp name=\"VEVENT\"/>"
                "</c:supported-calendar-component-set>");
        return TRUE;
    }
    if (caldav && g_strcmp0(name, "calendar-description") == 0 && r->art == RES_KALENDER) {
        gchar *t = g_markup_escape_text(r->kalender->name, -1);

        g_string_append_printf(aus, "<c:calendar-description>%s</c:calendar-description>", t);
        g_free(t);
        return TRUE;
    }
    if (g_strcmp0(ns, NS_CS) == 0 && g_strcmp0(name, "getctag") == 0 && r->art == RES_KALENDER) {
        g_string_append_printf(aus, "<cs:getctag>%s</cs:getctag>", r->kalender->ctag);
        return TRUE;
    }
    if (g_strcmp0(ns, NS_IC) == 0 && g_strcmp0(name, "calendar-color") == 0 && r->art == RES_KALENDER) {
        g_string_append_printf(aus, "<ic:calendar-color>%s</ic:calendar-color>", r->kalender->farbe);
        return TRUE;
    }

    return FALSE;
}

static const gchar *BEKANNTE[][2] = {
    { NS_DAV, "resourcetype" }, { NS_DAV, "displayname" }, { NS_DAV, "getetag" },
    { NS_DAV, "getcontenttype" }, { NS_DAV, "getcontentlength" }, { NS_DAV, "current-user-principal" },
    { NS_DAV, "principal-URL" }, { NS_DAV, "owner" }, { NS_DAV, "current-user-privilege-set" },
    { NS_DAV, "supported-report-set" }, { NS_CALDAV, "calendar-home-set" },
    { NS_CALDAV, "supported-calendar-component-set" }, { NS_CALDAV, "calendar-description" },
    { NS_CS, "getctag" }, { NS_IC, "calendar-color" }, { NULL, NULL }
};

/* Ein <response> für die Ressource: angefragte Eigenschaften (NULL = alle bekannten);
 * mit daten_ics wird zusätzlich calendar-data geliefert */
static void antwort_ressource(const Anmeldung *a, const Res *r, GPtrArray *angefragt, gboolean mit_ics,
        GString *aus) {
    GString *ok = g_string_new(NULL);
    GString *fehlt = g_string_new(NULL);

    if (angefragt == NULL) {
        for (guint i = 0; BEKANNTE[i][0] != NULL; i++)
            eigenschaft(a, r, BEKANNTE[i][0], BEKANNTE[i][1], ok);
    } else {
        for (guint i = 0; i < angefragt->len; i++) {
            const gchar *paar = g_ptr_array_index(angefragt, i);
            const gchar *ns = paar;
            const gchar *name = paar + strlen(paar) + 1;

            if (g_strcmp0(ns, NS_CALDAV) == 0 && g_strcmp0(name, "calendar-data") == 0 && r->art == RES_EREIGNIS) {
                gchar *t = g_markup_escape_text(r->ereignis->ics, -1);

                g_string_append_printf(ok, "<c:calendar-data>%s</c:calendar-data>", t);
                g_free(t);
            } else if (!eigenschaft(a, r, ns, name, ok)) {
                g_string_append_printf(fehlt, "<x:%s xmlns:x=\"%s\"/>", name, ns);
            }
        }
    }
    if (mit_ics && r->art == RES_EREIGNIS && strstr(ok->str, "calendar-data") == NULL) {
        gchar *t = g_markup_escape_text(r->ereignis->ics, -1);

        g_string_append_printf(ok, "<c:calendar-data>%s</c:calendar-data>", t);
        g_free(t);
    }

    g_string_append_printf(aus, "<d:response><d:href>%s</d:href>", r->href);
    if (ok->len > 0)
        g_string_append_printf(aus, "<d:propstat><d:prop>%s</d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat>",
                ok->str);
    if (fehlt->len > 0)
        g_string_append_printf(aus, "<d:propstat><d:prop>%s</d:prop><d:status>HTTP/1.1 404 Not Found</d:status>"
                "</d:propstat>", fehlt->str);
    g_string_append(aus, "</d:response>");
    g_string_free(ok, TRUE);
    g_string_free(fehlt, TRUE);
}

/* Eigenschaftsnamen aus <prop> der Anfrage: "ns\0name" je Eintrag; NULL = alle (allprop oder leer) */
static GPtrArray* angefragte_eigenschaften(xmlNodePtr wurzel) {
    GPtrArray *liste = NULL;

    for (xmlNodePtr n = wurzel ? wurzel->children : NULL; n != NULL; n = n->next) {
        if (n->type != XML_ELEMENT_NODE || g_strcmp0((const gchar*)n->name, "prop") != 0)
            continue;
        liste = g_ptr_array_new_with_free_func(g_free);
        for (xmlNodePtr p = n->children; p != NULL; p = p->next) {
            if (p->type != XML_ELEMENT_NODE)
                continue;

            const gchar *ns = p->ns && p->ns->href ? (const gchar*)p->ns->href : "";
            gsize ln = strlen(ns);
            gsize lm = strlen((const gchar*)p->name);
            gchar *paar = g_malloc(ln + 1 + lm + 1);

            memcpy(paar, ns, ln + 1);
            memcpy(paar + ln + 1, p->name, lm + 1);
            g_ptr_array_add(liste, paar);
        }
    }

    return liste;
}

static void multistatus_beginn(GString *aus) {
    g_string_append(aus, "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<d:multistatus xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\" "
            "xmlns:cs=\"http://calendarserver.org/ns/\" xmlns:ic=\"http://apple.com/ns/ical/\">");
}

static void antworten(SoupServerMessage *msg, guint status, const gchar *typ, const gchar *text) {
    soup_server_message_set_status(msg, status, NULL);
    if (text != NULL)
        soup_server_message_set_response(msg, typ, SOUP_MEMORY_COPY, text, (gssize)strlen(text));
}

static void multistatus_senden(SoupServerMessage *msg, GString *aus) {
    g_string_append(aus, "</d:multistatus>");
    antworten(msg, SOUP_STATUS_MULTI_STATUS, "application/xml; charset=utf-8", aus->str);
}

static Kalender* kalender_finden(Daten *d, const gchar *id) {
    for (guint i = 0; d != NULL && i < d->kalender->len; i++) {
        Kalender *k = g_ptr_array_index(d->kalender, i);

        if (g_strcmp0(k->id, id) == 0)
            return k;
    }

    return NULL;
}

static CalEreignis* ereignis_finden(Kalender *k, gint64 id) {
    for (guint i = 0; i < k->ereignisse->len; i++) {
        CalEreignis *e = g_ptr_array_index(k->ereignisse, i);

        if (e->id == id)
            return e;
    }

    return NULL;
}

/* Pfad zerlegen: /calendars/<benutzer>/<kalender>/<id>.ics usw. */
typedef struct {
    gchar **teile;
    guint n;
} Pfad;

static Pfad pfad_zerlegen(const gchar *pfad) {
    Pfad p;
    gchar **roh = g_strsplit(pfad, "/", -1);
    GPtrArray *teile = g_ptr_array_new();

    for (guint i = 0; roh[i] != NULL; i++) {
        if (roh[i][0] != '\0')
            g_ptr_array_add(teile, g_strdup(roh[i]));
    }
    g_strfreev(roh);
    p.n = teile->len;
    g_ptr_array_add(teile, NULL);
    p.teile = (gchar**)g_ptr_array_free(teile, FALSE);

    return p;
}

static gint64 id_aus_ics_name(const gchar *name) {
    gsize len = strlen(name);

    if (len < 5 || g_strcmp0(name + len - 4, ".ics") != 0)
        return 0;

    gchar *kurz = g_strndup(name, len - 4);
    gint64 id = g_ascii_strtoll(kurz, NULL, 10);

    g_free(kurz);

    return id;
}

/* Ressource zum Pfad bestimmen; NULL = gibt es nicht */
static Res* ressource_finden(const Anmeldung *a, Daten *d, const Pfad *p) {
    if (p->n == 0)
        return res_neu(RES_WURZEL, g_strdup("/"), NULL, NULL);
    if (g_strcmp0(p->teile[0], "principals") == 0) {
        if (p->n == 2 && g_strcmp0(p->teile[1], a->benutzer) == 0)
            return res_neu(RES_PRINZIPAL, href_prinzipal(a), NULL, NULL);
        return NULL;
    }
    if (g_strcmp0(p->teile[0], "calendars") != 0 || p->n < 2 || g_strcmp0(p->teile[1], a->benutzer) != 0)
        return NULL;
    if (p->n == 2)
        return res_neu(RES_HEIM, href_heim(a), NULL, NULL);

    Kalender *k = kalender_finden(d, p->teile[2]);

    if (k == NULL)
        return NULL;
    if (p->n == 3)
        return res_neu(RES_KALENDER, href_kalender(a, k), k, NULL);
    if (p->n == 4) {
        gint64 id = id_aus_ics_name(p->teile[3]);
        CalEreignis *e = id > 0 ? ereignis_finden(k, id) : NULL;

        if (e != NULL)
            return res_neu(RES_EREIGNIS, href_ereignis(a, k, e), k, e);
    }

    return NULL;
}

static void propfind(SoupServerMessage *msg, const Anmeldung *a, Daten *d, const Pfad *p) {
    SoupMessageHeaders *kopf = soup_server_message_get_request_headers(msg);
    const gchar *tiefe = soup_message_headers_get_one(kopf, "Depth");
    SoupMessageBody *koerper = soup_server_message_get_request_body(msg);
    GPtrArray *angefragt = NULL;
    xmlDocPtr doc = NULL;
    Res *r = ressource_finden(a, d, p);
    GString *aus = g_string_new(NULL);

    if (r == NULL) {
        g_string_free(aus, TRUE);
        antworten(msg, SOUP_STATUS_NOT_FOUND, "text/plain", "nicht gefunden");
        return;
    }
    if (koerper != NULL && koerper->data != NULL && koerper->length > 0) {
        doc = xmlReadMemory(koerper->data, (int)koerper->length, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR);
        if (doc != NULL)
            angefragt = angefragte_eigenschaften(xmlDocGetRootElement(doc));
    }

    multistatus_beginn(aus);
    antwort_ressource(a, r, angefragt, FALSE, aus);

    gboolean kinder = tiefe != NULL && g_strcmp0(tiefe, "0") != 0;

    if (kinder && r->art == RES_WURZEL) {
        Res *pr = res_neu(RES_PRINZIPAL, href_prinzipal(a), NULL, NULL);

        antwort_ressource(a, pr, angefragt, FALSE, aus);
        res_free(pr);
    } else if (kinder && r->art == RES_HEIM) {
        for (guint i = 0; d != NULL && i < d->kalender->len; i++) {
            Kalender *k = g_ptr_array_index(d->kalender, i);
            Res *kr = res_neu(RES_KALENDER, href_kalender(a, k), k, NULL);

            antwort_ressource(a, kr, angefragt, FALSE, aus);
            res_free(kr);
        }
    } else if (kinder && r->art == RES_KALENDER) {
        for (guint i = 0; i < r->kalender->ereignisse->len; i++) {
            CalEreignis *e = g_ptr_array_index(r->kalender->ereignisse, i);
            Res *er = res_neu(RES_EREIGNIS, href_ereignis(a, r->kalender, e), r->kalender, e);

            antwort_ressource(a, er, angefragt, FALSE, aus);
            res_free(er);
        }
    }
    multistatus_senden(msg, aus);

    if (angefragt != NULL)
        g_ptr_array_unref(angefragt);
    if (doc != NULL)
        xmlFreeDoc(doc);
    res_free(r);
    g_string_free(aus, TRUE);
}

/* REPORT calendar-query (liefert alle Ereignisse des Kalenders) und calendar-multiget */
static void report(SoupServerMessage *msg, const Anmeldung *a, Daten *d, const Pfad *p) {
    SoupMessageBody *koerper = soup_server_message_get_request_body(msg);
    Res *r = ressource_finden(a, d, p);

    if (r == NULL || r->art != RES_KALENDER || koerper == NULL || koerper->data == NULL || koerper->length == 0) {
        if (r != NULL)
            res_free(r);
        antworten(msg, SOUP_STATUS_BAD_REQUEST, "text/plain", "REPORT nur auf einem Kalender");
        return;
    }

    xmlDocPtr doc = xmlReadMemory(koerper->data, (int)koerper->length, NULL, NULL, XML_PARSE_NONET | XML_PARSE_NOERROR);
    xmlNodePtr wurzel = doc ? xmlDocGetRootElement(doc) : NULL;

    if (wurzel == NULL) {
        if (doc != NULL)
            xmlFreeDoc(doc);
        res_free(r);
        antworten(msg, SOUP_STATUS_BAD_REQUEST, "text/plain", "keine gültige Anfrage");
        return;
    }

    const gchar *art = (const gchar*)wurzel->name;
    GPtrArray *angefragt = angefragte_eigenschaften(wurzel);
    GString *aus = g_string_new(NULL);

    multistatus_beginn(aus);
    if (g_strcmp0(art, "calendar-multiget") == 0) {
        for (xmlNodePtr n = wurzel->children; n != NULL; n = n->next) {
            if (n->type != XML_ELEMENT_NODE || g_strcmp0((const gchar*)n->name, "href") != 0)
                continue;

            xmlChar *inhalt = xmlNodeGetContent(n);
            gchar *roh = inhalt ? g_uri_unescape_string((const gchar*)inhalt, NULL) : NULL;
            Pfad hp = pfad_zerlegen(roh ? roh : "");
            Res *er = ressource_finden(a, d, &hp);

            if (er != NULL && er->art == RES_EREIGNIS) {
                antwort_ressource(a, er, angefragt, TRUE, aus);
            } else if (inhalt != NULL) {
                gchar *t = g_markup_escape_text((const gchar*)inhalt, -1);

                g_string_append_printf(aus, "<d:response><d:href>%s</d:href><d:status>HTTP/1.1 404 Not Found"
                        "</d:status></d:response>", t);
                g_free(t);
            }
            if (er != NULL)
                res_free(er);
            g_strfreev(hp.teile);
            g_free(roh);
            if (inhalt != NULL)
                xmlFree(inhalt);
        }
    } else {
        for (guint i = 0; i < r->kalender->ereignisse->len; i++) {
            CalEreignis *e = g_ptr_array_index(r->kalender->ereignisse, i);
            Res *er = res_neu(RES_EREIGNIS, href_ereignis(a, r->kalender, e), r->kalender, e);

            antwort_ressource(a, er, angefragt, TRUE, aus);
            res_free(er);
        }
    }
    multistatus_senden(msg, aus);

    if (angefragt != NULL)
        g_ptr_array_unref(angefragt);
    xmlFreeDoc(doc);
    res_free(r);
    g_string_free(aus, TRUE);
}

static void ereignis_holen(SoupServerMessage *msg, const Anmeldung *a, Daten *d, const Pfad *p, gboolean mit_inhalt) {
    Res *r = ressource_finden(a, d, p);

    if (r == NULL || r->art != RES_EREIGNIS) {
        if (r != NULL)
            res_free(r);
        antworten(msg, SOUP_STATUS_NOT_FOUND, "text/plain", "nicht gefunden");
        return;
    }
    soup_message_headers_replace(soup_server_message_get_response_headers(msg), "ETag", r->ereignis->etag);
    soup_server_message_set_status(msg, SOUP_STATUS_OK, NULL);
    if (mit_inhalt)
        soup_server_message_set_response(msg, "text/calendar; charset=utf-8", SOUP_MEMORY_COPY, r->ereignis->ics,
                (gssize)strlen(r->ereignis->ics));
    res_free(r);
}

/* Basic-Anmeldung aus dem Kopf lesen */
static gboolean anmeldung_lesen(SoupServerMessage *msg, Anmeldung *a) {
    const gchar *kopf = soup_message_headers_get_one(soup_server_message_get_request_headers(msg), "Authorization");

    a->benutzer = NULL;
    a->passwort = NULL;
    if (kopf == NULL || g_ascii_strncasecmp(kopf, "Basic ", 6) != 0)
        return FALSE;

    gsize len;
    guchar *roh = g_base64_decode(kopf + 6, &len);
    gchar *text = g_strndup((const gchar*)roh, len);
    gchar *doppelpunkt = strchr(text, ':');

    g_free(roh);
    if (doppelpunkt == NULL) {
        g_free(text);
        return FALSE;
    }
    *doppelpunkt = '\0';
    a->benutzer = g_strdup(text);
    a->passwort = g_strdup(doppelpunkt + 1);
    g_free(text);

    return a->benutzer[0] != '\0' && a->passwort[0] != '\0';
}

static void anmeldung_free(Anmeldung *a) {
    g_free(a->benutzer);
    if (a->passwort != NULL) {
        memset(a->passwort, 0, strlen(a->passwort));
        g_free(a->passwort);
    }
}

static void handler(SoupServer *server, SoupServerMessage *msg, const char *path, GHashTable *query,
        gpointer user_data) {
    const gchar *methode = soup_server_message_get_method(msg);
    SoupMessageHeaders *aus_kopf = soup_server_message_get_response_headers(msg);
    Anmeldung a;

    if (g_strcmp0(path, "/.well-known/caldav") == 0) {
        soup_message_headers_replace(aus_kopf, "Location", "/");
        soup_server_message_set_status(msg, SOUP_STATUS_MOVED_PERMANENTLY, NULL);
        return;
    }
    if (!anmeldung_lesen(msg, &a)) {
        soup_message_headers_replace(aus_kopf, "WWW-Authenticate", "Basic realm=\"sond\", charset=\"UTF-8\"");
        antworten(msg, SOUP_STATUS_UNAUTHORIZED, "text/plain", "Anmeldung erforderlich");
        anmeldung_free(&a);
        return;
    }

    soup_message_headers_replace(aus_kopf, "DAV", "1, calendar-access");
    if (g_strcmp0(methode, "OPTIONS") == 0) {
        soup_message_headers_replace(aus_kopf, "Allow", "OPTIONS, GET, HEAD, PROPFIND, REPORT");
        soup_server_message_set_status(msg, SOUP_STATUS_OK, NULL);
        anmeldung_free(&a);
        return;
    }

    guint status = 0;
    Daten *d = daten_holen(a.benutzer, a.passwort, &status);

    if (d == NULL) {
        if (status == 401) {
            soup_message_headers_replace(aus_kopf, "WWW-Authenticate", "Basic realm=\"sond\", charset=\"UTF-8\"");
            antworten(msg, SOUP_STATUS_UNAUTHORIZED, "text/plain", "Anmeldung abgelehnt");
        } else {
            antworten(msg, SOUP_STATUS_BAD_GATEWAY, "text/plain", "SondServer nicht erreichbar");
        }
        anmeldung_free(&a);
        return;
    }

    Pfad p = pfad_zerlegen(path);

    if (g_strcmp0(methode, "PROPFIND") == 0)
        propfind(msg, &a, d, &p);
    else if (g_strcmp0(methode, "REPORT") == 0)
        report(msg, &a, d, &p);
    else if (g_strcmp0(methode, "GET") == 0)
        ereignis_holen(msg, &a, d, &p, TRUE);
    else if (g_strcmp0(methode, "HEAD") == 0)
        ereignis_holen(msg, &a, d, &p, FALSE);
    else
        antworten(msg, SOUP_STATUS_FORBIDDEN, "text/plain", "Der Kalender ist nur lesbar.");

    g_strfreev(p.teile);
    anmeldung_free(&a);
}

/* ========================================================================
 * Start
 * ======================================================================== */

int main(int argc, char **argv) {
    GKeyFile *kf = g_key_file_new();
    GError *error = NULL;

    if (argc < 2) {
        g_printerr("Aufruf: %s <SondCaldav.conf>\n", argv[0]);
        return 1;
    }
    if (!g_key_file_load_from_file(kf, argv[1], G_KEY_FILE_NONE, &error)) {
        g_printerr("Conf nicht lesbar: %s\n", error->message);
        return 1;
    }

    cfg.server_url = g_key_file_get_string(kf, "server", "url", NULL);
    cfg.port = (guint)g_key_file_get_integer(kf, "caldav", "port", NULL);
    cfg.alle_schnittstellen = g_key_file_get_boolean(kf, "caldav", "alle_schnittstellen", NULL);
    cfg.tage_zurueck = g_key_file_has_key(kf, "caldav", "tage_zurueck", NULL) ?
            g_key_file_get_integer(kf, "caldav", "tage_zurueck", NULL) : 60;
    cfg.tage_vor = g_key_file_has_key(kf, "caldav", "tage_vor", NULL) ?
            g_key_file_get_integer(kf, "caldav", "tage_vor", NULL) : 400;
    cfg.cache_sekunden = g_key_file_has_key(kf, "caldav", "cache_sekunden", NULL) ?
            g_key_file_get_integer(kf, "caldav", "cache_sekunden", NULL) : 30;
    cfg.max_termine = g_key_file_has_key(kf, "caldav", "max_termine", NULL) ?
            (guint)g_key_file_get_integer(kf, "caldav", "max_termine", NULL) : 5000;
    g_key_file_free(kf);

    if (cfg.server_url == NULL || cfg.server_url[0] == '\0' || cfg.port == 0) {
        g_printerr("Conf unvollständig: [server] url und [caldav] port sind nötig.\n");
        return 1;
    }

    client_id = g_uuid_string_random();
    upstream = g_object_new(SOUP_TYPE_SESSION, "timeout", 30, NULL);
    sitzungen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)sitzung_free);

    SoupServer *server = soup_server_new("server-header", "sond-caldav", NULL);

    soup_server_add_handler(server, NULL, handler, NULL, NULL);
    if (cfg.alle_schnittstellen)
        soup_server_listen_all(server, cfg.port, 0, &error);
    else
        soup_server_listen_local(server, cfg.port, 0, &error);
    if (error != NULL) {
        g_printerr("Port %u nicht verfügbar: %s\n", cfg.port, error->message);
        return 1;
    }
    g_message("sond_caldav: Port %u, SondServer %s", cfg.port, cfg.server_url);

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);

    g_main_loop_run(loop);

    return 0;
}
