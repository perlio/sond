/*
 sond (sond_kalender_termin.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kalender_termin.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"
#include "../../../sond_graph/sond_graph_property.h"
#include "../sond_akten.h"
#include "../sond_akten_suche.h"
#include "sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"

#include <string.h>
#include <stdio.h>

#define LOCK_GRUND "Bearbeitung"

static const gchar *STATUS[] = { "fest", "vorläufig", "aufgehoben", NULL };

typedef struct {
    SondClient *client;
    GtkWidget *fenster;
    gint64 id;                  /* 0 = neuer Termin */
    SondGraphNode *node;        /* vorhandener Termin, Sperre gehalten */
    gboolean gesperrt;
    gint64 akte_id;             /* gewählte Akte, 0 = keine */
    gint64 edge_id;             /* Kante Akte -> Termin beim Öffnen, 0 = keine */
    gint64 akte_id_alt;
    gboolean akte_offen;        /* Eingabe noch nicht aufgelöst */
    gchar *status_alt;
    gchar *ende_alt;
    GPtrArray *sb_check;        /* GtkCheckButton* */
    GArray *andere;             /* IDs weiterer vorläufiger Termine der Akte */
    gchar *bestimmt_am;         /* Datum des bestimmten Termins, für die Bemerkung */

    GtkWidget *e_titel;
    GtkWidget *e_von_datum;
    GtkWidget *e_von_zeit;
    GtkWidget *e_bis_datum;
    GtkWidget *e_bis_zeit;
    GtkWidget *chk_ganz;
    GtkWidget *e_ort;
    GtkWidget *e_raum;
    GtkWidget *gericht_box;     /* Gericht mit Vorschlägen aus den Beteiligten der Akte */
    GtkWidget *e_gericht;
    GtkWidget *dd_gericht;
    GtkWidget *e_az;            /* Aktenzeichen des Gerichts */
    GPtrArray *gerichte;        /* KalGericht* der gewählten Akte */
    gboolean gericht_aufbau;    /* Vorschlagsliste wird gerade gefüllt */
    GtkWidget *dd_kategorie;
    GtkWidget *dd_art;
    GtkWidget *chk_wichtig;
    KalListen *listen;
    GPtrArray *kat_namen;       /* Namen der Auswahl von dd_kategorie (g_free) */
    GPtrArray *art_namen;       /* Namen der Auswahl von dd_art, Eintrag 0 = leer */
    gboolean aufbau;            /* Auswahl wird gerade gefüllt */
    GtkWidget *tv_notiz;
    GtkWidget *e_akte;
    GtkWidget *l_akte;
    GtkWidget *dd_status;
    GtkWidget *e_bemerkung;
    GtkWidget *l_meldung;
    GtkWidget *btn_loeschen;
    GtkWidget *btn_ok;

    KalenderTerminFertig fertig;
    gpointer fertig_data;
} Dlg;

/* ========================================================================
 * Hilfen
 * ======================================================================== */

static void meldung(Dlg *d, const gchar *text, gboolean fehler) {
    gtk_label_set_text(GTK_LABEL(d->l_meldung), text ? text : "");
    if (fehler)
        gtk_widget_add_css_class(d->l_meldung, "error");
    else
        gtk_widget_remove_css_class(d->l_meldung, "error");
}

static gint dropdown_index(const gchar **liste, const gchar *wert, gint vorgabe) {
    for (gint i = 0; liste[i] != NULL; i++) {
        if (g_strcmp0(liste[i], wert) == 0)
            return i;
    }

    return vorgabe;
}

static GtkWidget* dropdown_neu(const gchar **liste) {
    GtkWidget *dd = gtk_drop_down_new_from_strings(liste);

    return dd;
}

static const gchar* dropdown_wert(GtkWidget *dd, const gchar **liste) {
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));

    return i == GTK_INVALID_LIST_POSITION ? liste[0] : liste[i];
}

/* ========================================================================
 * Status: Wert = aktueller Zustand; Sub-Property von (Datum) darunter bemerkung; der frühere
 * Zustand wandert als Sub-Property vorher unter den neuen
 * ======================================================================== */

static void status_wechseln(SondGraphNode *node, const gchar *neu, const gchar *bemerkung) {
    GPtrArray *properties = sond_graph_node_get_properties(node);
    SondGraphProperty *alt = sond_graph_property_find(properties, "status");
    const gchar *alt_wert = alt ? sond_graph_property_get_first_value(alt) : NULL;
    gchar *heute = kal_heute_iso();
    SondGraphProperty *status = sond_graph_property_new_string("status", neu);
    SondGraphProperty *von = sond_graph_property_new_string("von", heute);

    if (bemerkung != NULL && bemerkung[0] != '\0')
        sond_graph_property_add_subproperty(von, sond_graph_property_new_string("bemerkung", bemerkung));
    sond_graph_property_add_subproperty(status, von);

    /* Der bisherige Zustand (auch der unausgesprochene "fest") steht darunter */
    SondGraphProperty *vorher = sond_graph_property_new_string("vorher",
            (alt_wert != NULL && alt_wert[0] != '\0') ? alt_wert : "fest");
    GPtrArray *alte_subs = alt ? sond_graph_property_get_properties(alt) : NULL;

    for (guint i = 0; alte_subs != NULL && i < alte_subs->len; i++)
        sond_graph_property_add_subproperty(vorher, sond_graph_property_copy(g_ptr_array_index(alte_subs, i)));
    sond_graph_property_add_subproperty(status, vorher);

    sond_graph_property_list_remove(properties, "status");
    g_ptr_array_add(properties, status);
    g_free(heute);
}

/* Erster Zustand eines neuen Termins, wenn er nicht "fest" ist */
static void status_neu(SondGraphNode *node, const gchar *wert, const gchar *bemerkung) {
    GPtrArray *properties = sond_graph_node_get_properties(node);
    gchar *heute = kal_heute_iso();
    SondGraphProperty *status = sond_graph_property_new_string("status", wert);
    SondGraphProperty *von = sond_graph_property_new_string("von", heute);

    if (bemerkung != NULL && bemerkung[0] != '\0')
        sond_graph_property_add_subproperty(von, sond_graph_property_new_string("bemerkung", bemerkung));
    sond_graph_property_add_subproperty(status, von);
    sond_graph_property_list_remove(properties, "status");
    g_ptr_array_add(properties, status);
    g_free(heute);
}

/* ========================================================================
 * Aufräumen
 * ======================================================================== */

static void entsperren(Dlg *d) {
    if (d->gesperrt && d->id > 0) {
        GError *error = NULL;

        if (!sond_client_unlock_node(d->client, d->id, &error))
            g_warning("Termin %" G_GINT64_FORMAT " nicht entsperrt: %s", d->id, error ? error->message : "?");
        g_clear_error(&error);
        d->gesperrt = FALSE;
    }
}

static void on_destroy(GtkWidget *w, gpointer user_data) {
    Dlg *d = user_data;

    entsperren(d);
    if (d->node)
        g_object_unref(d->node);
    g_free(d->status_alt);
    g_free(d->ende_alt);
    g_free(d->bestimmt_am);
    if (d->andere)
        g_array_unref(d->andere);
    g_ptr_array_unref(d->sb_check);
    kal_listen_free(d->listen);
    if (d->kat_namen)
        g_ptr_array_unref(d->kat_namen);
    if (d->art_namen)
        g_ptr_array_unref(d->art_namen);
    if (d->gerichte)
        g_ptr_array_unref(d->gerichte);
    g_free(d);
}

static void fertig_schliessen(Dlg *d, gboolean aenderung) {
    KalenderTerminFertig fertig = aenderung ? d->fertig : NULL;
    gpointer daten = d->fertig_data;

    entsperren(d);
    gtk_window_destroy(GTK_WINDOW(d->fenster));
    if (fertig)
        fertig(daten);
}

/* ========================================================================
 * Kategorie und Art
 * ======================================================================== */

static const KalKategorie* kategorie_gewaehlt(Dlg *d) {
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->dd_kategorie));

    if (i == GTK_INVALID_LIST_POSITION || i >= d->kat_namen->len)
        return NULL;

    return kal_listen_kategorie(d->listen, g_ptr_array_index(d->kat_namen, i));
}

static void zeile_zeigen(GtkWidget *widget, gboolean zeigen) {
    GtkWidget *label = gtk_widget_get_prev_sibling(widget);

    gtk_widget_set_visible(widget, zeigen);
    if (label != NULL && GTK_IS_LABEL(label))
        gtk_widget_set_visible(label, zeigen);
}

/* Art-Auswahl auf die Arten der Kategorie einstellen; @vorwahl (nullable) bleibt gewählt, auch wenn sie
 * nicht in der Liste steht */
static void arten_fuellen(Dlg *d, const gchar *kategorie, const gchar *vorwahl) {
    GtkStringList *namen = gtk_string_list_new(NULL);
    guint wahl = 0;

    g_ptr_array_set_size(d->art_namen, 0);
    gtk_string_list_append(namen, "");
    g_ptr_array_add(d->art_namen, g_strdup(""));
    for (guint i = 0; i < d->listen->arten->len; i++) {
        const KalArt *a = g_ptr_array_index(d->listen->arten, i);

        if (a->kategorie[0] != '\0' && g_strcmp0(a->kategorie, kategorie) != 0)
            continue;
        gtk_string_list_append(namen, a->name);
        g_ptr_array_add(d->art_namen, g_strdup(a->name));
        if (g_strcmp0(a->name, vorwahl) == 0)
            wahl = d->art_namen->len - 1;
    }
    if (vorwahl != NULL && vorwahl[0] != '\0' && wahl == 0) {
        gtk_string_list_append(namen, vorwahl);
        g_ptr_array_add(d->art_namen, g_strdup(vorwahl));
        wahl = d->art_namen->len - 1;
    }
    gtk_drop_down_set_model(GTK_DROP_DOWN(d->dd_art), G_LIST_MODEL(namen));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_art), wahl);
    g_object_unref(namen);
}

/* Vorschläge für das Gericht: die Gerichte unter den Beteiligten der gewählten Akte. Ist das Feld leer
 * und gibt es genau eines, wird es eingetragen. */
static void gerichte_aktualisieren(Dlg *d) {
    const KalKategorie *k = kategorie_gewaehlt(d);
    GtkStringList *namen = gtk_string_list_new(NULL);

    if (d->gerichte != NULL)
        g_ptr_array_unref(d->gerichte);
    d->gerichte = (k != NULL && k->gericht && d->akte_id > 0) ? kal_gerichte_der_akte(d->client, d->akte_id)
            : g_ptr_array_new_with_free_func(NULL);

    gtk_string_list_append(namen, "Vorschlag aus der Akte");
    for (guint i = 0; i < d->gerichte->len; i++) {
        KalGericht *g = g_ptr_array_index(d->gerichte, i);
        gchar *kurz = kal_gericht_kurz(g->name);
        gchar *text = g_strdup_printf("%s%s%s%s%s", kurz, g->aktenzeichen ? " \xE2\x80\x93 " : "",
                g->aktenzeichen ? g->aktenzeichen : "", (g->instanz && g->instanz[0]) ? ", Instanz " : "",
                (g->instanz && g->instanz[0]) ? g->instanz : "");

        gtk_string_list_append(namen, text);
        g_free(text);
        g_free(kurz);
    }
    d->gericht_aufbau = TRUE;
    gtk_drop_down_set_model(GTK_DROP_DOWN(d->dd_gericht), G_LIST_MODEL(namen));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_gericht), 0);
    d->gericht_aufbau = FALSE;
    g_object_unref(namen);
    gtk_widget_set_visible(d->dd_gericht, d->gerichte->len > 0);

    if (d->gerichte->len == 1 && gtk_editable_get_text(GTK_EDITABLE(d->e_gericht))[0] == '\0') {
        KalGericht *g = g_ptr_array_index(d->gerichte, 0);

        gtk_editable_set_text(GTK_EDITABLE(d->e_gericht), g->name);
        if (gtk_editable_get_text(GTK_EDITABLE(d->e_az))[0] == '\0')
            gtk_editable_set_text(GTK_EDITABLE(d->e_az), g->aktenzeichen ? g->aktenzeichen : "");
    }
}

static void on_gericht_vorschlag(GObject *object, GParamSpec *pspec, gpointer user_data) {
    Dlg *d = user_data;
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->dd_gericht));

    if (d->gericht_aufbau || i == GTK_INVALID_LIST_POSITION || i == 0 || d->gerichte == NULL
            || i > d->gerichte->len)
        return;

    KalGericht *g = g_ptr_array_index(d->gerichte, i - 1);

    gtk_editable_set_text(GTK_EDITABLE(d->e_gericht), g->name);
    gtk_editable_set_text(GTK_EDITABLE(d->e_az), g->aktenzeichen ? g->aktenzeichen : "");
    d->gericht_aufbau = TRUE;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_gericht), 0);
    d->gericht_aufbau = FALSE;
}

/* Regeln der Kategorie auf die Maske anwenden: Akte, Gericht */
static void kategorie_anwenden(Dlg *d) {
    const KalKategorie *k = kategorie_gewaehlt(d);
    gboolean akte_da = k == NULL || g_strcmp0(k->akte, "keine") != 0;
    gboolean gericht_da = k != NULL && k->gericht;

    zeile_zeigen(d->gericht_box, gericht_da);
    zeile_zeigen(d->e_az, gericht_da);
    gtk_entry_set_placeholder_text(GTK_ENTRY(d->e_ort), gericht_da ? "nur wenn nicht am Gericht" : NULL);

    zeile_zeigen(d->e_akte, akte_da);
    gtk_widget_set_visible(d->l_akte, akte_da);
    if (!akte_da) {
        d->akte_id = 0;
        d->akte_offen = FALSE;
        gtk_editable_set_text(GTK_EDITABLE(d->e_akte), "");
        gtk_label_set_text(GTK_LABEL(d->l_akte), "keine Akte");
        d->akte_offen = FALSE;
    }
    gerichte_aktualisieren(d);
}

static void on_kategorie_changed(GObject *object, GParamSpec *pspec, gpointer user_data) {
    Dlg *d = user_data;
    const KalKategorie *k;

    if (d->aufbau)
        return;
    k = kategorie_gewaehlt(d);
    arten_fuellen(d, k ? k->name : "", NULL);
    kategorie_anwenden(d);
}

/* ========================================================================
 * Akte
 * ======================================================================== */

static gboolean akte_aufloesen(Dlg *d) {
    const gchar *text = gtk_editable_get_text(GTK_EDITABLE(d->e_akte));
    gchar *t = g_strstrip(g_strdup(text));
    guint lfd, jahr;

    d->akte_offen = FALSE;
    if (t[0] == '\0') {
        d->akte_id = 0;
        gtk_label_set_text(GTK_LABEL(d->l_akte), "keine Akte");
        g_free(t);
        gerichte_aktualisieren(d);

        return TRUE;
    }
    if (!sond_akten_parse_regnr(t, &lfd, &jahr)) {
        meldung(d, "Das Aktenzeichen ist nicht lesbar (Beispiel: 69/26).", TRUE);
        g_free(t);
        d->akte_offen = TRUE;

        return FALSE;
    }
    g_free(t);

    GError *error = NULL;
    SondGraphNode *akte = sond_akten_suche_node_by_regnr(d->client, lfd, jahr, &error);

    if (akte == NULL) {
        gchar *m = g_strdup_printf("Akte nicht gefunden: %s", error ? error->message : "");

        meldung(d, m, TRUE);
        g_free(m);
        g_clear_error(&error);
        d->akte_offen = TRUE;

        return FALSE;
    }

    gchar *regnr = kal_akte_regnr(akte);
    gchar *kurzb = sond_graph_node_get_property_string(akte, "kurzb");
    gchar *anzeige = g_strdup_printf("%s %s", regnr, kurzb ? kurzb : "");

    d->akte_id = sond_graph_node_get_id(akte);
    gtk_label_set_text(GTK_LABEL(d->l_akte), anzeige);
    g_free(anzeige);
    g_free(regnr);
    g_free(kurzb);
    g_object_unref(akte);
    meldung(d, "", FALSE);
    gerichte_aktualisieren(d);

    return TRUE;
}

static void on_akte_activate(GtkEntry *entry, gpointer user_data) {
    akte_aufloesen(user_data);
}

static void on_akte_changed(GtkEditable *editable, gpointer user_data) {
    Dlg *d = user_data;

    d->akte_offen = TRUE;
}

/* ========================================================================
 * Speichern
 * ======================================================================== */

typedef struct {
    gchar *typ;
    gchar *titel;
    gchar *beginn;
    gchar *ende;
} Eingabe;

static void eingabe_leeren(Eingabe *e) {
    g_free(e->typ);
    g_free(e->titel);
    g_free(e->beginn);
    g_free(e->ende);
}

/* Datum und Zeit der Felder zu "JJJJ-MM-TTTHH:MM"; NULL und Meldung bei Fehler */
static gchar* zeitpunkt_lesen(Dlg *d, GtkWidget *datum, GtkWidget *zeit, gboolean ganz, gboolean ende,
        const gchar *name) {
    gchar *iso = kal_datum_zu_iso(gtk_editable_get_text(GTK_EDITABLE(datum)));
    gchar *z = NULL;
    gchar *ergebnis = NULL;

    if (iso == NULL) {
        gchar *m = g_strdup_printf("%s: Das Datum ist nicht lesbar (TT.MM.JJJJ).", name);

        meldung(d, m, TRUE);
        g_free(m);

        return NULL;
    }
    if (ganz) {
        z = g_strdup(ende ? "23:59" : "00:00");
    } else {
        z = kal_zeit_zu_text(gtk_editable_get_text(GTK_EDITABLE(zeit)));
        if (z == NULL) {
            gchar *m = g_strdup_printf("%s: Die Uhrzeit ist nicht lesbar (HH:MM).", name);

            meldung(d, m, TRUE);
            g_free(m);
            g_free(iso);

            return NULL;
        }
    }
    ergebnis = g_strdup_printf("%sT%s", iso, z);
    g_free(iso);
    g_free(z);

    return ergebnis;
}

static GPtrArray* sb_gewaehlt(Dlg *d) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);

    for (guint i = 0; i < d->sb_check->len; i++) {
        GtkWidget *b = g_ptr_array_index(d->sb_check, i);

        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(b)))
            g_ptr_array_add(liste, g_strdup(gtk_check_button_get_label(GTK_CHECK_BUTTON(b))));
    }

    return liste;
}

/* Kante Akte -> Termin an die Eingabe anpassen (Sperre auf dem Termin gehalten) */
static gboolean kante_abgleichen(Dlg *d, gint64 termin_id, GError **error) {
    if (d->akte_id == d->akte_id_alt)
        return TRUE;
    if (d->akte_id == 0) {
        return d->edge_id == 0 || sond_client_delete_edge(d->client, d->edge_id, error);
    }

    SondGraphEdge *kante = sond_graph_edge_new();
    gboolean ok;

    sond_graph_edge_set_label(kante, "Termin");
    sond_graph_edge_set_source_id(kante, d->akte_id);
    sond_graph_edge_set_target_id(kante, termin_id);
    sond_graph_edge_set_id(kante, d->edge_id);
    ok = sond_client_save_edge(d->client, kante, error);
    if (ok)
        d->edge_id = sond_graph_edge_get_id(kante);
    g_object_unref(kante);

    return ok;
}

static void bestimmung_anbieten(Dlg *d);

static void on_ok_clicked(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    Eingabe e = { NULL, NULL, NULL, NULL };
    GError *error = NULL;
    GPtrArray *sb = NULL;

    meldung(d, "", FALSE);
    if (d->akte_offen && !akte_aufloesen(d))
        return;

    e.typ = g_strdup("Termin");
    e.titel = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_titel))));

    gboolean ganz = gtk_check_button_get_active(GTK_CHECK_BUTTON(d->chk_ganz));

    e.beginn = zeitpunkt_lesen(d, d->e_von_datum, d->e_von_zeit, ganz, FALSE, "Beginn");
    if (e.beginn == NULL)
        goto ende;
    e.ende = zeitpunkt_lesen(d, d->e_bis_datum, d->e_bis_zeit, ganz, TRUE, "Ende");
    if (e.ende == NULL)
        goto ende;
    if (strcmp(e.ende, e.beginn) < 0) {
        meldung(d, "Das Ende liegt vor dem Beginn.", TRUE);
        goto ende;
    }

    sb = sb_gewaehlt(d);

    const KalKategorie *kat = kategorie_gewaehlt(d);

    if (kat != NULL && g_strcmp0(kat->akte, "pflicht") == 0 && d->akte_id == 0) {
        gchar *m = g_strdup_printf("%s: Eine Akte ist erforderlich.", kat->name);

        meldung(d, m, TRUE);
        g_free(m);
        goto ende;
    }
    if (d->akte_id == 0 && sb->len == 0) {
        meldung(d, "Ein Termin braucht eine Akte oder mindestens einen Sachbearbeiter.", TRUE);
        goto ende;
    }

    SondGraphNode *node = d->node ? d->node : sond_graph_node_new();
    const gchar *status_neu_wert = dropdown_wert(d->dd_status, STATUS);
    const gchar *bemerkung = gtk_editable_get_text(GTK_EDITABLE(d->e_bemerkung));
    GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->tv_notiz));
    GtkTextIter von, bis;

    gtk_text_buffer_get_bounds(puffer, &von, &bis);

    gchar *notiz = gtk_text_buffer_get_text(puffer, &von, &bis, FALSE);

    sond_graph_node_set_label(node, "Termin");
    kal_eigenschaft_setzen(node, "typ", e.typ);
    kal_eigenschaft_setzen(node, "titel", e.titel);
    kal_eigenschaft_setzen(node, "beginn", e.beginn);
    kal_eigenschaft_setzen(node, "ende", e.ende);
    kal_eigenschaft_setzen(node, "ort", gtk_editable_get_text(GTK_EDITABLE(d->e_ort)));
    kal_eigenschaft_setzen(node, "raum", gtk_editable_get_text(GTK_EDITABLE(d->e_raum)));
    {
        gchar *gericht = (kat != NULL && kat->gericht)
                ? g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_gericht)))) : NULL;
        gchar *az = (kat != NULL && kat->gericht)
                ? g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_az)))) : NULL;

        kal_eigenschaft_setzen(node, "gericht", gericht);
        kal_eigenschaft_setzen(node, "aktenzeichen", az);
        g_free(gericht);
        g_free(az);
    }
    kal_eigenschaft_setzen(node, "kategorie", kat ? kat->name : NULL);
    {
        guint ai = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->dd_art));

        kal_eigenschaft_setzen(node, "art", ai != GTK_INVALID_LIST_POSITION && ai < d->art_namen->len
                ? g_ptr_array_index(d->art_namen, ai) : NULL);
    }
    sond_graph_node_remove_property(node, "ortsart");
    kal_eigenschaft_setzen(node, "wichtig", gtk_check_button_get_active(GTK_CHECK_BUTTON(d->chk_wichtig))
            ? "ja" : NULL);
    kal_eigenschaft_setzen(node, "notiz", g_strstrip(notiz));
    if (sb->len > 0)
        sond_graph_node_set_property(node, "sb", (const gchar**)sb->pdata, sb->len);
    else
        sond_graph_node_remove_property(node, "sb");
    g_free(notiz);

    if (d->node == NULL) {
        if (g_strcmp0(status_neu_wert, "fest") != 0)
            status_neu(node, status_neu_wert, bemerkung);
    } else if (g_strcmp0(status_neu_wert, d->status_alt) != 0) {
        status_wechseln(node, status_neu_wert, bemerkung);
    }

    gboolean ok;

    if (d->node == NULL) {
        ok = sond_client_create_and_lock_node(d->client, node, LOCK_GRUND, &error);
        if (ok) {
            d->node = node;
            d->id = sond_graph_node_get_id(node);
            d->gesperrt = TRUE;
            ok = kante_abgleichen(d, d->id, &error);
            if (!ok) {
                /* Ohne Kante bliebe ein Termin ohne Akte zurück: wieder entfernen */
                GError *e2 = NULL;

                sond_client_delete_node(d->client, node, &e2);
                g_clear_error(&e2);
                d->gesperrt = FALSE;
                g_object_unref(d->node);
                d->node = NULL;
                d->id = 0;
            }
        } else {
            g_object_unref(node);
        }
    } else {
        ok = sond_client_save_node(d->client, node, &error);
        if (ok)
            ok = kante_abgleichen(d, d->id, &error);
    }

    if (!ok) {
        gchar *m = kal_fehlertext(error);

        meldung(d, m, TRUE);
        g_free(m);
        g_clear_error(&error);
        goto ende;
    }

    /* "Termin bestimmen": die übrigen vorläufigen Termine der Akte zum Aufheben anbieten */
    if (g_strcmp0(d->status_alt, "vorläufig") == 0 && g_strcmp0(status_neu_wert, "fest") == 0 && d->akte_id > 0) {
        g_free(d->bestimmt_am);
        d->bestimmt_am = kal_datum_anzeige(e.beginn);
        bestimmung_anbieten(d);
    } else {
        fertig_schliessen(d, TRUE);
    }

ende:
    if (sb)
        g_ptr_array_unref(sb);
    eingabe_leeren(&e);
}

/* ========================================================================
 * Termin bestimmen: übrige vorläufige Termine der Akte aufheben
 * ======================================================================== */

static void andere_aufheben(Dlg *d) {
    guint fehler = 0;
    gchar *bemerkung = g_strdup_printf("Termin am %s bestimmt", d->bestimmt_am ? d->bestimmt_am : "");

    for (guint i = 0; d->andere != NULL && i < d->andere->len; i++) {
        gint64 id = g_array_index(d->andere, gint64, i);
        GError *error = NULL;
        gboolean gesperrt = sond_client_lock_node(d->client, id, LOCK_GRUND, &error);
        SondGraphNode *node = NULL;

        g_clear_error(&error);
        if (gesperrt)
            node = sond_client_load_node(d->client, id, &error);
        g_clear_error(&error);
        if (node != NULL) {
            status_wechseln(node, "aufgehoben", bemerkung);
            if (!sond_client_save_node(d->client, node, &error))
                fehler++;
            g_clear_error(&error);
            g_object_unref(node);
        } else {
            fehler++;
        }
        if (gesperrt)
            sond_client_unlock_node(d->client, id, NULL);
    }
    g_free(bemerkung);

    if (fehler > 0) {
        gchar *text = g_strdup_printf("%u der übrigen vorläufigen Termine konnten nicht aufgehoben werden "
                "(gesperrt oder nicht lesbar).", fehler);
        GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

        gtk_alert_dialog_show(dialog, GTK_WINDOW(d->fenster));
        g_object_unref(dialog);
        g_free(text);
    }
}

static void on_bestimmung_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl == 0)
        andere_aufheben(d);
    fertig_schliessen(d, TRUE);
}

static void bestimmung_anbieten(Dlg *d) {
    GError *error = NULL;
    GPtrArray *kanten = sond_client_load_edges(d->client, d->akte_id, "Termin", FALSE, &error);

    g_clear_error(&error);
    if (d->andere)
        g_array_unref(d->andere);
    d->andere = g_array_new(FALSE, FALSE, sizeof(gint64));
    for (guint i = 0; kanten != NULL && i < kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
        gint64 id = sond_graph_node_get_id(en->node);
        gchar *status = sond_graph_node_get_property_string(en->node, "status");

        if (id != d->id && g_strcmp0(status, "vorläufig") == 0)
            g_array_append_val(d->andere, id);
        g_free(status);
    }
    if (kanten != NULL)
        g_ptr_array_unref(kanten);

    if (d->andere->len == 0) {
        fertig_schliessen(d, TRUE);
        return;
    }

    gchar *text = g_strdup_printf("Diese Akte hat noch %u weitere vorläufige Termine.", d->andere->len);
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);
    const gchar *knoepfe[] = { "Aufheben", "Beibehalten", NULL };

    gtk_alert_dialog_set_detail(dialog, "Sollen sie aufgehoben werden, nachdem dieser Termin bestimmt ist?");
    gtk_alert_dialog_set_buttons(dialog, knoepfe);
    gtk_alert_dialog_set_default_button(dialog, 0);
    gtk_alert_dialog_set_cancel_button(dialog, 1);
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(d->fenster), NULL, on_bestimmung_antwort, d);
    g_object_unref(dialog);
    g_free(text);
}

/* ========================================================================
 * Löschen, Abbrechen
 * ======================================================================== */

static void on_loeschen_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl != 0)
        return;
    if (!sond_client_delete_node(d->client, d->node, &error)) {
        gchar *m = kal_fehlertext(error);

        meldung(d, m, TRUE);
        g_free(m);
        g_clear_error(&error);

        return;
    }
    d->gesperrt = FALSE;
    fertig_schliessen(d, TRUE);
}

static void on_loeschen_clicked(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    GtkAlertDialog *dialog = gtk_alert_dialog_new("Diesen Eintrag endgültig löschen?");
    const gchar *knoepfe[] = { "Löschen", "Abbrechen", NULL };

    gtk_alert_dialog_set_detail(dialog, "Das lässt sich nicht rückgängig machen. Ein Termin, der nur nicht "
            "mehr stattfindet, wird besser aufgehoben (Status).");
    gtk_alert_dialog_set_buttons(dialog, knoepfe);
    gtk_alert_dialog_set_default_button(dialog, 1);
    gtk_alert_dialog_set_cancel_button(dialog, 1);
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(d->fenster), NULL, on_loeschen_antwort, d);
    g_object_unref(dialog);
}

static void on_abbrechen_clicked(GtkButton *button, gpointer user_data) {
    fertig_schliessen(user_data, FALSE);
}

static gboolean on_close_request(GtkWindow *fenster, gpointer user_data) {
    return FALSE;
}

/* ========================================================================
 * Maske
 * ======================================================================== */

static void on_ganz_toggled(GtkCheckButton *button, gpointer user_data) {
    Dlg *d = user_data;
    gboolean ganz = gtk_check_button_get_active(button);

    gtk_widget_set_sensitive(d->e_von_zeit, !ganz);
    gtk_widget_set_sensitive(d->e_bis_zeit, !ganz);
}

static GtkWidget* zeile(GtkWidget *grid, gint reihe, const gchar *text, GtkWidget *widget) {
    GtkWidget *l = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(l), 1.0f);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    gtk_grid_attach(GTK_GRID(grid), l, 0, reihe, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, reihe, 1, 1);
    gtk_widget_set_hexpand(widget, TRUE);

    return l;
}

static GtkWidget* entry_neu(const gchar *platzhalter, gint breite) {
    GtkWidget *e = gtk_entry_new();

    if (platzhalter)
        gtk_entry_set_placeholder_text(GTK_ENTRY(e), platzhalter);
    if (breite > 0)
        gtk_editable_set_width_chars(GTK_EDITABLE(e), breite);

    return e;
}

static void maske_fuellen(Dlg *d, const gchar *beginn_vorgabe) {
    gchar *beginn = NULL, *ende = NULL, *typ = NULL, *titel = NULL, *ort = NULL, *raum = NULL;
    gchar *kategorie = NULL, *notiz = NULL, *status = NULL, *art = NULL, *wichtig = NULL;
    gchar *gericht = NULL, *az = NULL;
    GPtrArray *sb = NULL;
    gboolean ganz = FALSE;

    if (d->node != NULL) {
        SondGraphNode *n = d->node;

        beginn = sond_graph_node_get_property_string(n, "beginn");
        ende = sond_graph_node_get_property_string(n, "ende");
        typ = sond_graph_node_get_property_string(n, "typ");
        titel = sond_graph_node_get_property_string(n, "titel");
        ort = sond_graph_node_get_property_string(n, "ort");
        raum = sond_graph_node_get_property_string(n, "raum");
        gericht = sond_graph_node_get_property_string(n, "gericht");
        az = sond_graph_node_get_property_string(n, "aktenzeichen");
        kategorie = sond_graph_node_get_property_string(n, "kategorie");
        art = sond_graph_node_get_property_string(n, "art");
        wichtig = sond_graph_node_get_property_string(n, "wichtig");
        notiz = sond_graph_node_get_property_string(n, "notiz");
        status = sond_graph_node_get_property_string(n, "status");
        sb = sond_graph_node_get_property(n, "sb");
        if (ende == NULL || ende[0] == '\0')
            ende = g_strdup(beginn);
        d->ende_alt = g_strdup(ende);
        ganz = beginn != NULL && ende != NULL && g_str_has_suffix(beginn, "T00:00") && g_str_has_suffix(ende, "T23:59");
    } else {
        gchar *basis = g_strdup(beginn_vorgabe && strlen(beginn_vorgabe) >= 10 ? beginn_vorgabe : "");

        if (strlen(basis) == 10) {
            gchar *t = g_strdup_printf("%sT09:00", basis);

            g_free(basis);
            basis = t;
        }
        beginn = basis;

        gint h = 9, mi = 0;

        if (strlen(beginn) >= 16)
            sscanf(beginn + 11, "%2d:%2d", &h, &mi);
        ende = g_strdup_printf("%.10sT%02d:%02d", beginn, MIN(h + 1, 23), h + 1 > 23 ? 59 : mi);
        d->ende_alt = g_strdup("");
    }
    d->status_alt = g_strdup(status && status[0] ? status : "fest");

    gtk_editable_set_text(GTK_EDITABLE(d->e_titel), titel ? titel : "");

    gchar *s;

    s = kal_datum_anzeige(beginn);
    gtk_editable_set_text(GTK_EDITABLE(d->e_von_datum), s);
    g_free(s);
    s = kal_zeit_anzeige(beginn);
    gtk_editable_set_text(GTK_EDITABLE(d->e_von_zeit), s);
    g_free(s);
    s = kal_datum_anzeige(ende);
    gtk_editable_set_text(GTK_EDITABLE(d->e_bis_datum), s);
    g_free(s);
    s = kal_zeit_anzeige(ende);
    gtk_editable_set_text(GTK_EDITABLE(d->e_bis_zeit), s);
    g_free(s);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(d->chk_ganz), ganz);
    on_ganz_toggled(GTK_CHECK_BUTTON(d->chk_ganz), d);

    gtk_editable_set_text(GTK_EDITABLE(d->e_ort), ort ? ort : "");
    gtk_editable_set_text(GTK_EDITABLE(d->e_raum), raum ? raum : "");
    gtk_editable_set_text(GTK_EDITABLE(d->e_gericht), gericht ? gericht : "");
    gtk_editable_set_text(GTK_EDITABLE(d->e_az), az ? az : "");

    /* Kategorie wählen; ein unbekannter alter Wert bleibt als eigener Eintrag erhalten */
    {
        const gchar *wunsch = (kategorie != NULL && kategorie[0] != '\0') ? kategorie : NULL;
        guint wahl = 0;
        gboolean gefunden = FALSE;

        /* Neuer Termin: die erste Kategorie, bei der die Akte optional ist */
        for (guint i = 0; wunsch == NULL && i < d->listen->kategorien->len; i++) {
            const KalKategorie *k = g_ptr_array_index(d->listen->kategorien, i);

            if (g_strcmp0(k->akte, "optional") == 0)
                wunsch = k->name;
        }

        for (guint i = 0; i < d->kat_namen->len; i++) {
            if (g_strcmp0(g_ptr_array_index(d->kat_namen, i), wunsch) == 0) {
                wahl = i;
                gefunden = TRUE;
            }
        }
        d->aufbau = TRUE;
        if (!gefunden && d->kat_namen->len > 0 && kategorie != NULL && kategorie[0] != '\0') {
            GtkStringList *m = GTK_STRING_LIST(gtk_drop_down_get_model(GTK_DROP_DOWN(d->dd_kategorie)));

            gtk_string_list_append(m, kategorie);
            g_ptr_array_add(d->kat_namen, g_strdup(kategorie));
            wahl = d->kat_namen->len - 1;
        }
        gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_kategorie), wahl);
        arten_fuellen(d, wunsch ? wunsch : "", art);
        d->aufbau = FALSE;
    }
    gtk_check_button_set_active(GTK_CHECK_BUTTON(d->chk_wichtig), g_strcmp0(wichtig, "ja") == 0);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->tv_notiz)), notiz ? notiz : "", -1);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_status), (guint)dropdown_index(STATUS, d->status_alt, 0));

    GPtrArray *vorwahl = sb;
    GPtrArray *eigene = NULL;

    if (d->node == NULL) {
        gchar *eigenes = NULL;
        GPtrArray *alle = kal_sb_kuerzel_laden(d->client, &eigenes);

        eigene = g_ptr_array_new_with_free_func(g_free);
        if (eigenes != NULL)
            g_ptr_array_add(eigene, eigenes);
        g_ptr_array_unref(alle);
        vorwahl = eigene;
    }

    for (guint i = 0; i < d->sb_check->len; i++) {
        GtkWidget *b = g_ptr_array_index(d->sb_check, i);
        const gchar *k = gtk_check_button_get_label(GTK_CHECK_BUTTON(b));

        for (guint q = 0; vorwahl != NULL && q < vorwahl->len; q++) {
            if (g_strcmp0(k, g_ptr_array_index(vorwahl, q)) == 0)
                gtk_check_button_set_active(GTK_CHECK_BUTTON(b), TRUE);
        }
    }

    if (eigene)
        g_ptr_array_unref(eigene);
    g_free(beginn);
    g_free(ende);
    g_free(typ);
    g_free(titel);
    g_free(ort);
    g_free(raum);
    g_free(gericht);
    g_free(az);
    g_free(kategorie);
    g_free(art);
    g_free(wichtig);
    g_free(notiz);
    g_free(status);
    if (sb)
        g_ptr_array_unref(sb);
}

static void akte_laden(Dlg *d) {
    GError *error = NULL;
    GPtrArray *kanten = sond_client_load_edges(d->client, d->id, "Termin", TRUE, &error);

    g_clear_error(&error);
    if (kanten != NULL && kanten->len > 0) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, 0);
        gchar *regnr = kal_akte_regnr(en->node);
        gchar *kurzb = sond_graph_node_get_property_string(en->node, "kurzb");
        gchar *anzeige = g_strdup_printf("%s %s", regnr, kurzb ? kurzb : "");

        d->akte_id = d->akte_id_alt = sond_graph_node_get_id(en->node);
        d->edge_id = sond_graph_edge_get_id(en->edge);
        gtk_editable_set_text(GTK_EDITABLE(d->e_akte), regnr);
        gtk_label_set_text(GTK_LABEL(d->l_akte), anzeige);
        g_free(anzeige);
        g_free(regnr);
        g_free(kurzb);
    } else {
        gtk_label_set_text(GTK_LABEL(d->l_akte), "keine Akte");
    }
    d->akte_offen = FALSE;
    if (kanten != NULL)
        g_ptr_array_unref(kanten);
}

void kalender_termin_dialog(GtkWindow *parent, SondClient *client, gint64 termin_id,
        const gchar *beginn_vorgabe, GPtrArray *sb_alle,
        KalenderTerminFertig fertig, gpointer user_data) {
    Dlg *d = g_new0(Dlg, 1);
    GError *error = NULL;

    d->client = client;
    d->id = termin_id;
    d->fertig = fertig;
    d->fertig_data = user_data;
    d->sb_check = g_ptr_array_new();

    /* Vorhandenen Termin sperren und frisch laden; scheitert das, öffnet sich nichts */
    if (termin_id > 0) {
        gchar *von = NULL, *seit = NULL;

        if (!sond_client_lock_node_ex(client, termin_id, LOCK_GRUND, &von, &seit, NULL, &error)) {
            gchar *text = von != NULL && von[0] != '\0' ? g_strdup_printf("Der Termin wird gerade von %s bearbeitet.",
                    von) : g_strdup(error ? error->message : "Der Termin ist gesperrt.");
            GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

            gtk_alert_dialog_show(dialog, parent);
            g_object_unref(dialog);
            g_free(text);
            g_free(von);
            g_free(seit);
            g_clear_error(&error);
            g_ptr_array_unref(d->sb_check);
            g_free(d);

            return;
        }
        g_free(von);
        g_free(seit);
        d->gesperrt = TRUE;
        d->node = sond_client_load_node(client, termin_id, &error);
        if (d->node == NULL) {
            GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", error ? error->message : "Termin nicht lesbar.");

            gtk_alert_dialog_show(dialog, parent);
            g_object_unref(dialog);
            g_clear_error(&error);
            entsperren(d);
            g_ptr_array_unref(d->sb_check);
            g_free(d);

            return;
        }
    }

    d->fenster = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(d->fenster), termin_id > 0 ? "Termin bearbeiten" : "Neuer Termin");
    gtk_window_set_modal(GTK_WINDOW(d->fenster), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(d->fenster), parent);
    gtk_window_set_default_size(GTK_WINDOW(d->fenster), 560, -1);
    g_signal_connect(d->fenster, "close-request", G_CALLBACK(on_close_request), d);
    g_signal_connect(d->fenster, "destroy", G_CALLBACK(on_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *grid = gtk_grid_new();

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);

    gint r = 0;

    d->listen = kal_listen_laden(client);
    d->kat_namen = g_ptr_array_new_with_free_func(g_free);
    d->art_namen = g_ptr_array_new_with_free_func(g_free);

    GtkStringList *kat_modell = gtk_string_list_new(NULL);

    for (guint i = 0; i < d->listen->kategorien->len; i++) {
        const KalKategorie *k = g_ptr_array_index(d->listen->kategorien, i);

        gtk_string_list_append(kat_modell, k->name);
        g_ptr_array_add(d->kat_namen, g_strdup(k->name));
    }

    GtkWidget *kat_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    d->dd_kategorie = gtk_drop_down_new(G_LIST_MODEL(kat_modell), NULL);
    d->dd_art = gtk_drop_down_new(NULL, NULL);
    d->chk_wichtig = gtk_check_button_new_with_label("wichtig");
    gtk_box_append(GTK_BOX(kat_box), d->dd_kategorie);
    gtk_box_append(GTK_BOX(kat_box), d->dd_art);
    gtk_box_append(GTK_BOX(kat_box), d->chk_wichtig);
    zeile(grid, r++, "Kategorie / Art", kat_box);

    d->e_titel = entry_neu(NULL, 0);
    zeile(grid, r++, "Titel", d->e_titel);

    GtkWidget *von_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    d->e_von_datum = sond_datum_feld_new();
    d->e_von_zeit = entry_neu("HH:MM", 6);
    gtk_box_append(GTK_BOX(von_box), d->e_von_datum);
    gtk_box_append(GTK_BOX(von_box), d->e_von_zeit);
    d->chk_ganz = gtk_check_button_new_with_label("ganztägig");
    g_signal_connect(d->chk_ganz, "toggled", G_CALLBACK(on_ganz_toggled), d);
    gtk_box_append(GTK_BOX(von_box), d->chk_ganz);
    zeile(grid, r++, "Beginn", von_box);

    GtkWidget *bis_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    d->e_bis_datum = sond_datum_feld_new();
    d->e_bis_zeit = entry_neu("HH:MM", 6);
    gtk_box_append(GTK_BOX(bis_box), d->e_bis_datum);
    gtk_box_append(GTK_BOX(bis_box), d->e_bis_zeit);
    zeile(grid, r++, "Ende", bis_box);

    d->gericht_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d->e_gericht = entry_neu(NULL, 0);
    gtk_widget_set_hexpand(d->e_gericht, TRUE);
    d->dd_gericht = gtk_drop_down_new(NULL, NULL);
    gtk_widget_set_visible(d->dd_gericht, FALSE);
    g_signal_connect(d->dd_gericht, "notify::selected", G_CALLBACK(on_gericht_vorschlag), d);
    gtk_box_append(GTK_BOX(d->gericht_box), d->e_gericht);
    gtk_box_append(GTK_BOX(d->gericht_box), d->dd_gericht);
    zeile(grid, r++, "Gericht", d->gericht_box);
    d->e_az = entry_neu("z. B. 12 Ls 345/26", 0);
    zeile(grid, r++, "Az. des Gerichts", d->e_az);

    d->e_ort = entry_neu(NULL, 0);
    zeile(grid, r++, "Ort", d->e_ort);
    d->e_raum = entry_neu(NULL, 0);
    zeile(grid, r++, "Raum", d->e_raum);

    GtkWidget *sb_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

    for (guint i = 0; sb_alle != NULL && i < sb_alle->len; i++) {
        GtkWidget *b = gtk_check_button_new_with_label(g_ptr_array_index(sb_alle, i));

        gtk_box_append(GTK_BOX(sb_box), b);
        g_ptr_array_add(d->sb_check, b);
    }
    zeile(grid, r++, "Sachbearbeiter", sb_box);

    d->e_akte = entry_neu("Aktenzeichen, z. B. 69/26", 0);
    g_signal_connect(d->e_akte, "activate", G_CALLBACK(on_akte_activate), d);
    g_signal_connect(d->e_akte, "changed", G_CALLBACK(on_akte_changed), d);
    zeile(grid, r++, "Akte", d->e_akte);
    d->l_akte = gtk_label_new("keine Akte");
    gtk_label_set_xalign(GTK_LABEL(d->l_akte), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(d->l_akte), PANGO_ELLIPSIZE_END);
    gtk_grid_attach(GTK_GRID(grid), d->l_akte, 1, r++, 1, 1);

    d->dd_status = dropdown_neu(STATUS);
    zeile(grid, r++, "Status", d->dd_status);
    d->e_bemerkung = entry_neu("Bemerkung zum Statuswechsel (z. B. Ladung vom 23.1.26)", 0);
    zeile(grid, r++, "Bemerkung", d->e_bemerkung);

    d->tv_notiz = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(d->tv_notiz), GTK_WRAP_WORD_CHAR);

    GtkWidget *notiz_scroll = gtk_scrolled_window_new();

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(notiz_scroll), d->tv_notiz);
    gtk_widget_set_size_request(notiz_scroll, -1, 70);
    zeile(grid, r++, "Notiz", notiz_scroll);

    gtk_box_append(GTK_BOX(box), grid);

    d->l_meldung = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(d->l_meldung), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->l_meldung), TRUE);
    gtk_box_append(GTK_BOX(box), d->l_meldung);

    GtkWidget *knoepfe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    d->btn_loeschen = gtk_button_new_with_label("Löschen");
    gtk_widget_set_sensitive(d->btn_loeschen, termin_id > 0);
    g_signal_connect(d->btn_loeschen, "clicked", G_CALLBACK(on_loeschen_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), d->btn_loeschen);

    GtkWidget *abstand = gtk_label_new("");

    gtk_widget_set_hexpand(abstand, TRUE);
    gtk_box_append(GTK_BOX(knoepfe), abstand);

    GtkWidget *btn_abbrechen = gtk_button_new_with_label("Abbrechen");

    g_signal_connect(btn_abbrechen, "clicked", G_CALLBACK(on_abbrechen_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), btn_abbrechen);
    d->btn_ok = gtk_button_new_with_label("Speichern");
    gtk_widget_add_css_class(d->btn_ok, "suggested-action");
    g_signal_connect(d->btn_ok, "clicked", G_CALLBACK(on_ok_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), d->btn_ok);
    gtk_box_append(GTK_BOX(box), knoepfe);

    gtk_window_set_child(GTK_WINDOW(d->fenster), box);
    gtk_window_set_default_widget(GTK_WINDOW(d->fenster), d->btn_ok);

    maske_fuellen(d, beginn_vorgabe);
    if (termin_id > 0)
        akte_laden(d);
    d->akte_offen = FALSE;
    kategorie_anwenden(d);
    g_signal_connect(d->dd_kategorie, "notify::selected", G_CALLBACK(on_kategorie_changed), d);

    gtk_window_present(GTK_WINDOW(d->fenster));
}
