/*
 sond (sond_kontakt_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_fenster.h"
#include "sond_kontakt_daten.h"
#include "sond_kontakt_bearbeiten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_property.h"

#include <string.h>

#define MAX_ZULETZT 20

typedef struct {
    SondClient *client;
    GtkWidget *box;             /* die Ansicht selbst */
    GtkWidget *grid;
    gint reihe;
    gint64 id;                  /* 0: nichts gezeigt */
    gchar *name;
    KontaktOeffnen oeffnen;
    GDestroyNotify geaendert;
    gpointer user_data;
} Fenster;

static GtkWindow* fenster_von(const Fenster *f) {
    GtkRoot *root = gtk_widget_get_root(f->box);

    return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

/* ========================================================================
 * Aufbau des Rasters
 * ======================================================================== */

static void abschnitt(Fenster *f, const gchar *titel) {
    GtkWidget *label = gtk_label_new(titel);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_add_css_class(label, "heading");
    gtk_widget_set_margin_top(label, f->reihe > 0 ? 10 : 0);
    gtk_grid_attach(GTK_GRID(f->grid), label, 0, f->reihe++, 2, 1);
}

static void zeile_widget(Fenster *f, const gchar *beschriftung, GtkWidget *widget) {
    GtkWidget *label = gtk_label_new(beschriftung);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_grid_attach(GTK_GRID(f->grid), label, 0, f->reihe, 1, 1);
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_grid_attach(GTK_GRID(f->grid), widget, 1, f->reihe++, 1, 1);
}

static GtkWidget* text_label(const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);   /* zum Kopieren */

    return label;
}

static void zeile(Fenster *f, const gchar *beschriftung, const gchar *text) {
    if (text != NULL && text[0] != '\0')
        zeile_widget(f, beschriftung, text_label(text));
}

static void on_verweis_clicked(GtkButton *button, gpointer user_data) {
    Fenster *f = user_data;
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "kontakt"));

    if (f->oeffnen != NULL)
        f->oeffnen(id, f->user_data);
    else
        sond_kontakt_fenster_zeigen(fenster_von(f), f->client, id);
}

/* Anklickbarer Name eines verbundenen Kontakts */
static void verweis(Fenster *f, const gchar *beschriftung, gint64 id, const gchar *text) {
    GtkWidget *button = gtk_button_new_with_label(text);

    gtk_widget_add_css_class(button, "flat");
    gtk_widget_add_css_class(button, "link");
    gtk_widget_set_halign(button, GTK_ALIGN_START);
    g_object_set_data(G_OBJECT(button), "kontakt", GSIZE_TO_POINTER((gsize)id));
    g_signal_connect(button, "clicked", G_CALLBACK(on_verweis_clicked), f);
    zeile_widget(f, beschriftung, button);
}

/* ========================================================================
 * Abschnitte
 * ======================================================================== */

static void abschnitt_stammdaten(Fenster *f, SondGraphNode *kontakt) {
    static const gchar *felder[][2] = { { "titel", "Titel" }, { "vorname", "Vorname" },
            { "adelspraedikat", "Adelsprädikat" }, { "name", "Name" }, { "geburtsname", "Geburtsname" },
            { "geschlecht", "Geschlecht" }, { "geburtsdatum", "Geburtsdatum" }, { "geburtsort", "Geburtsort" },
            { "staatsangehoerigkeit", "Staatsangehörigkeit" }, { "beruf", "Beruf" },
            { "rechtsform", "Rechtsform" }, { "registergericht", "Registergericht" },
            { "registernummer", "Registernummer" }, { "ustid", "USt-IdNr." } };

    abschnitt(f, "Angaben");
    for (guint i = 0; i < G_N_ELEMENTS(felder); i++) {
        gchar *wert = kontakt_wert(kontakt, felder[i][0]);

        if (strcmp(felder[i][0], "geburtsdatum") == 0 && wert[0] != '\0') {
            gchar *datum = kal_datum_anzeige(wert);

            g_free(wert);
            wert = datum;
        }
        zeile(f, felder[i][1], wert);
        g_free(wert);
    }
}

/* Bemerkung zu einer Verwendung an der Kante "Rufnummer" */
static const gchar* nummer_bemerkung(SondGraphEdge *edge, const gchar *verwendung) {
    SondGraphProperty *p = sond_graph_property_find(sond_graph_edge_get_properties(edge), verwendung);
    GPtrArray *subs = p != NULL ? sond_graph_property_get_properties(p) : NULL;
    SondGraphProperty *b = subs != NULL ? sond_graph_property_find(subs, "bemerkung") : NULL;

    return b != NULL ? sond_graph_property_get_first_value(b) : NULL;
}

static gchar* geerbt_von(const KontaktUmfeld *u, gint64 id) {
    gchar *name = kontakt_wert(kontakt_knoten(u, id), "name");
    gchar *text = g_strdup_printf("  (von %s)", name);

    g_free(name);

    return text;
}

static void abschnitt_erreichbarkeit(Fenster *f, const KontaktUmfeld *u, GArray *ids) {
    static const gchar *verwendungen[][2] = { { "telefon", "Telefon" }, { "mobil", "Mobil" }, { "fax", "Fax" } };
    static const gchar *felder[][2] = { { "email", "E-Mail" }, { "bea", "beA" }, { "homepage", "Internet" } };

    abschnitt(f, "Erreichbarkeit");
    for (guint v = 0; v < G_N_ELEMENTS(verwendungen); v++) {
        gboolean da = FALSE;

        /* die Nummern des Kontakts, sonst die des ersten übergeordneten, der welche hat */
        for (guint i = 0; i < ids->len && !da; i++) {
            gint64 id = g_array_index(ids, gint64, i);
            GPtrArray *kanten = kontakt_kanten(u, id);

            for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
                SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

                if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0)
                    continue;

                GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, verwendungen[v][0]);

                if (durchwahlen == NULL)
                    continue;

                gchar *stamm = kontakt_wert(en->node, "nummer");
                const gchar *bemerkung = nummer_bemerkung(en->edge, verwendungen[v][0]);

                for (guint d = 0; stamm[0] != '\0' && d < durchwahlen->len; d++) {
                    gchar *nummer = kontakt_nummer_text(stamm, g_ptr_array_index(durchwahlen, d));
                    gchar *von = i > 0 ? geerbt_von(u, id) : g_strdup("");
                    gchar *text = g_strdup_printf("%s%s%s%s", nummer, bemerkung ? "  " : "",
                            bemerkung ? bemerkung : "", von);

                    zeile(f, verwendungen[v][1], text);
                    da = TRUE;
                    g_free(text);
                    g_free(von);
                    g_free(nummer);
                }
                g_free(stamm);
                g_ptr_array_unref(durchwahlen);
            }
        }
    }
    /* Durchwahlen beim Arbeitgeber */
    GPtrArray *taetig = kontakt_taetigkeiten(u, g_array_index(ids, gint64, 0));

    for (guint i = 0; i < taetig->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(taetig, i);
        gchar *bei = kontakt_wert(en->node, "name");

        for (guint v = 0; v < G_N_ELEMENTS(verwendungen); v++) {
            GPtrArray *nummern = kontakt_durchwahlen(u, en, verwendungen[v][0]);

            for (guint k = 0; k < nummern->len; k++) {
                gchar *text = g_strdup_printf("%s  (bei %s)", (const gchar*)g_ptr_array_index(nummern, k), bei);

                zeile(f, verwendungen[v][1], text);
                g_free(text);
            }
            g_ptr_array_unref(nummern);
        }
        g_free(bei);
    }
    g_ptr_array_unref(taetig);
    for (guint v = 0; v < G_N_ELEMENTS(felder); v++) {
        gboolean da = FALSE;

        for (guint i = 0; i < ids->len && !da; i++) {
            gint64 id = g_array_index(ids, gint64, i);
            SondGraphNode *n = kontakt_knoten(u, id);
            GPtrArray *werte = n != NULL ? sond_graph_node_get_property(n, felder[v][0]) : NULL;

            for (guint k = 0; werte != NULL && k < werte->len; k++) {
                const gchar *wert = g_ptr_array_index(werte, k);

                if (wert[0] == '\0')
                    continue;

                gchar *von = i > 0 ? geerbt_von(u, id) : g_strdup("");
                gchar *text = g_strconcat(wert, von, NULL);

                zeile(f, felder[v][1], text);
                da = TRUE;
                g_free(text);
                g_free(von);
            }
            if (werte != NULL)
                g_ptr_array_unref(werte);
        }
    }
}

/* Alle Anschriften des Kontakts, ohne eigene die des ersten übergeordneten mit Anschrift */
static void abschnitt_anschriften(Fenster *f, const KontaktUmfeld *u, GArray *ids) {
    gboolean da = FALSE;

    abschnitt(f, "Anschriften");
    for (guint i = 0; i < ids->len && !da; i++) {
        gint64 id = g_array_index(ids, gint64, i);
        GPtrArray *kanten = kontakt_kanten(u, id);

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Anschrift") != 0)
                continue;

            gchar *art = kontakt_kante_wert(en->edge, "art");
            gchar *von = kontakt_kante_wert(en->edge, "von");
            gchar *bis = kontakt_kante_wert(en->edge, "bis");
            gchar *zimmer = kontakt_kante_wert(en->edge, "zimmer");
            gchar *anschrift = kontakt_anschrift_text(en->node);
            GString *text = g_string_new(anschrift);

            if (zimmer[0] != '\0')
                g_string_append_printf(text, ", Zimmer %s", zimmer);
            if (von[0] != '\0') {
                gchar *datum = kal_datum_anzeige(von);

                g_string_append_printf(text, "  ab %s", datum);
                g_free(datum);
            }
            if (bis[0] != '\0') {
                gchar *datum = kal_datum_anzeige(bis);

                g_string_append_printf(text, "  bis %s", datum);
                g_free(datum);
            }
            if (i > 0) {
                gchar *geerbt = geerbt_von(u, id);

                g_string_append(text, geerbt);
                g_free(geerbt);
            }
            zeile(f, art[0] != '\0' ? art : "Anschrift", text->str);
            da = TRUE;

            g_string_free(text, TRUE);
            g_free(anschrift);
            g_free(art);
            g_free(von);
            g_free(bis);
            g_free(zimmer);
        }
    }
    /* die Anschriften der Kontakte, über die er erreichbar ist, mit dem Zimmer an der Kante */
    GPtrArray *taetig = kontakt_taetigkeiten(u, g_array_index(ids, gint64, 0));

    for (guint i = 0; i < taetig->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(taetig, i);
        GArray *kette = kontakt_kette(u, sond_graph_node_get_id(en->node));
        SondGraphNode *anschrift = kontakt_anschrift_suchen(u, kette, 0);

        if (anschrift != NULL) {
            gchar *zimmer = kontakt_kante_wert(en->edge, "zimmer");
            gchar *bei = kontakt_name(u, kette);
            g_autofree gchar *art = kontakt_wert(en->node, "art");
            gchar *a = kontakt_anschrift_text(anschrift);
            gchar *text = g_strdup_printf("%s%s, %s%s%s", strcmp(art, "P") == 0 ? "c/o " : "", bei, a,
                    zimmer[0] != '\0' ? ", Zimmer " : "", zimmer);

            zeile(f, "Erreichbar über", text);
            da = TRUE;
            g_free(text);
            g_free(a);
            g_free(bei);
            g_free(zimmer);
        }
        g_array_unref(kette);
    }
    g_ptr_array_unref(taetig);
    if (!da)
        zeile(f, "Anschrift", "keine");
}

static void kontakt_verweis(Fenster *f, const gchar *beschriftung, const SondClientEdgeNode *en,
        const gchar *stamm) {
    gchar *titel = kontakt_wert(en->node, "titel");
    gchar *vorname = kontakt_wert(en->node, "vorname");
    gchar *name = kontakt_wert(en->node, "name");
    gchar *funktion = kontakt_kante_wert(en->edge, "funktion");
    GString *text = g_string_new(NULL);

    kontakt_teil_anhaengen(text, " ", titel);
    kontakt_teil_anhaengen(text, " ", vorname);
    kontakt_teil_anhaengen(text, " ", name);
    kontakt_teil_anhaengen(text, ", ", funktion);
    /* bei darüber Erreichbaren die Durchwahlen am eigenen Stamm */
    if (stamm != NULL) {
        GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, "telefon");

        for (guint i = 0; durchwahlen != NULL && i < durchwahlen->len; i++) {
            gchar *nummer = kontakt_nummer_text(stamm, g_ptr_array_index(durchwahlen, i));

            kontakt_teil_anhaengen(text, ", ", nummer);
            g_free(nummer);
        }
        if (durchwahlen != NULL)
            g_ptr_array_unref(durchwahlen);
    }
    if (!kontakt_kante_aktiv(en->edge))
        kontakt_teil_anhaengen(text, " ", "(beendet)");
    verweis(f, beschriftung, sond_graph_node_get_id(en->node), text->str);

    g_string_free(text, TRUE);
    g_free(titel);
    g_free(vorname);
    g_free(name);
    g_free(funktion);
}

/* Übergeordnet und erreichbar über (ausgehend), Einheiten und darüber Erreichbare (eingehend) */
static void abschnitt_zusammenhang(Fenster *f, const KontaktUmfeld *u, gint64 id, GPtrArray *eingehend) {
    static const struct {
        const gchar *label;
        const gchar *beschriftung;
        gboolean in;
    } arten[] = { { "Teil von", "gehört zu", FALSE }, { "erreichbar über", "erreichbar über", FALSE },
            { "Teil von", "Einheit", TRUE }, { "erreichbar über", "darüber erreichbar", TRUE } };
    gboolean kopf = FALSE;
    GArray *kette = kontakt_kette(u, id);
    gchar *stamm = kontakt_stamm(u, kette, "telefon");

    for (guint a = 0; a < G_N_ELEMENTS(arten); a++) {
        GPtrArray *kanten = arten[a].in ? eingehend : kontakt_kanten(u, id);

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), arten[a].label) != 0)
                continue;
            if (!kopf) {
                abschnitt(f, "Zusammenhang");
                kopf = TRUE;
            }
            kontakt_verweis(f, arten[a].beschriftung, en,
                    arten[a].in && strcmp(arten[a].label, "erreichbar über") == 0 ? stamm : NULL);
        }
    }
    g_free(stamm);
    g_array_unref(kette);
}

typedef struct {
    gchar *regnr;
    gchar *text;
    guint jahr;
    guint lfd;
} AktenZeile;

static void akten_zeile_free(gpointer data) {
    AktenZeile *a = data;

    g_free(a->regnr);
    g_free(a->text);
    g_free(a);
}

/* neueste Akte zuerst */
static gint akten_vergleich(gconstpointer a, gconstpointer b) {
    const AktenZeile *x = *(AktenZeile* const*)a;
    const AktenZeile *y = *(AktenZeile* const*)b;

    return x->jahr != y->jahr ? (gint)y->jahr - (gint)x->jahr : (gint)y->lfd - (gint)x->lfd;
}

static void abschnitt_akten(Fenster *f, GPtrArray *eingehend) {
    GPtrArray *akten = g_ptr_array_new_with_free_func(akten_zeile_free);

    for (guint i = 0; i < eingehend->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(eingehend, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Beteiligter") != 0)
            continue;

        AktenZeile *a = g_new0(AktenZeile, 1);
        GPtrArray *regnr = sond_graph_node_get_property(en->node, "regnr");   /* [Jahr, lfd] */
        gchar *kurzb = kontakt_wert(en->node, "kurzb");
        gchar *rolle = kontakt_kante_wert(en->edge, "rolle");

        if (regnr != NULL && regnr->len == 2) {
            a->jahr = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
            a->lfd = (guint)g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
        }
        if (regnr != NULL)
            g_ptr_array_unref(regnr);
        a->regnr = kal_akte_regnr(en->node);
        a->text = g_strdup_printf("%s%s%s%s", kurzb, rolle[0] != '\0' ? "  (" : "", rolle,
                rolle[0] != '\0' ? ")" : "");
        g_ptr_array_add(akten, a);
        g_free(kurzb);
        g_free(rolle);
    }
    if (akten->len > 0) {
        gchar *titel = g_strdup_printf("Akten (%u)", akten->len);

        abschnitt(f, titel);
        g_free(titel);
        g_ptr_array_sort(akten, akten_vergleich);
        for (guint i = 0; i < akten->len; i++) {
            const AktenZeile *a = g_ptr_array_index(akten, i);

            zeile(f, a->regnr, a->text);
        }
    }
    g_ptr_array_unref(akten);
}

/* ========================================================================
 * Fenster
 * ======================================================================== */

static void ansicht_free(gpointer data) {
    Fenster *f = data;

    g_object_unref(f->client);
    g_free(f->name);
    g_free(f);
}

static void fehler_zeigen(GtkWindow *parent, const gchar *text, GError *error) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s %s", text, error != NULL ? error->message : "");

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

static void on_bearbeitet(gpointer user_data) {
    Fenster *f = user_data;

    sond_kontakt_ansicht_zeigen(f->box, f->id);
    if (f->geaendert != NULL)
        f->geaendert(f->user_data);
}

static void on_bearbeiten_clicked(GtkButton *button, gpointer user_data) {
    Fenster *f = user_data;

    sond_kontakt_bearbeiten(fenster_von(f), f->client, f->id, on_bearbeitet, f);
}

/* Wie ein Fremdschlüssel: Was auf den Kontakt zeigt, als Text; NULL, wenn nichts. FALSE bei Fehler */
static gboolean verweise(Fenster *f, gchar **text, GError **error) {
    GPtrArray *kanten = sond_client_load_edges(f->client, f->id, NULL, TRUE, error);
    GString *s = NULL;
    guint mehr = 0;

    *text = NULL;
    if (kanten == NULL)
        return FALSE;

    for (guint i = 0; i < kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
        const gchar *label = sond_graph_edge_get_label(en->edge);
        gchar *zeile = NULL;

        if (s == NULL)
            s = g_string_new(NULL);
        if (i >= 12) {
            mehr++;
            continue;
        }
        if (g_strcmp0(label, "Beteiligter") == 0) {
            gchar *regnr = kal_akte_regnr(en->node);
            gchar *kurzb = kontakt_wert(en->node, "kurzb");
            gchar *rolle = kontakt_kante_wert(en->edge, "rolle");

            zeile = g_strdup_printf("Akte %s %s%s%s", regnr, kurzb, rolle[0] != '\0' ? " – " : "", rolle);
            g_free(regnr);
            g_free(kurzb);
            g_free(rolle);
        } else {
            gchar *vorname = kontakt_wert(en->node, "vorname");
            gchar *name = kontakt_wert(en->node, "name");

            zeile = g_strdup_printf("%s: %s%s%s",
                    g_strcmp0(label, "Teil von") == 0 ? "Einheit" :
                            (g_strcmp0(label, "erreichbar über") == 0 ? "Darüber erreichbar" : label),
                    vorname, vorname[0] != '\0' ? " " : "", name);
            g_free(vorname);
            g_free(name);
        }
        g_string_append_printf(s, "%s\n", zeile);
        g_free(zeile);
    }
    if (mehr > 0)
        g_string_append_printf(s, "… und %u weitere\n", mehr);
    g_ptr_array_unref(kanten);
    *text = s != NULL ? g_string_free(s, FALSE) : NULL;

    return TRUE;
}

static void meldung_zeigen(Fenster *f, const gchar *kopf, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", kopf);

    gtk_alert_dialog_set_detail(dialog, text);
    gtk_alert_dialog_show(dialog, fenster_von(f));
    g_object_unref(dialog);
}

static void fehler_melden(Fenster *f, GError *error) {
    gchar *grund = kal_fehlertext(error);

    meldung_zeigen(f, "Nicht gelöscht", grund);
    g_free(grund);
    g_clear_error(&error);
}

/* TRUE, wenn gelöscht werden darf; sonst ist gemeldet, was im Weg steht */
static gboolean loeschbar(Fenster *f) {
    GError *error = NULL;
    gchar *text = NULL;

    if (!verweise(f, &text, &error)) {
        fehler_melden(f, error);

        return FALSE;
    }
    if (text != NULL) {
        meldung_zeigen(f, "Der Kontakt kann nicht gelöscht werden. Auf ihn verweisen:", text);
        g_free(text);

        return FALSE;
    }

    return TRUE;
}

/* Unter der Sperre noch einmal prüfen, dann löschen; eigene Anschrift- und Nummernkanten gehen mit */
static void loeschen(Fenster *f) {
    GError *error = NULL;
    gchar *von = NULL;

    if (!sond_client_lock_node_ex(f->client, f->id, "Kontakt löschen", &von, NULL, NULL, &error)) {
        if (von != NULL && von[0] != '\0') {
            gchar *text = g_strdup_printf("Wird gerade von %s bearbeitet.", von);

            meldung_zeigen(f, "Nicht gelöscht", text);
            g_free(text);
            g_clear_error(&error);
        } else
            fehler_melden(f, error);
        g_free(von);

        return;
    }
    g_free(von);

    if (loeschbar(f)) {
        SondGraphNode *node = sond_client_load_node(f->client, f->id, &error);
        gboolean ok = node != NULL && sond_client_delete_node(f->client, node, &error);

        if (node != NULL)
            g_object_unref(node);
        if (ok) {
            sond_kontakt_ansicht_zeigen(f->box, 0);
            if (f->geaendert != NULL)
                f->geaendert(f->user_data);   /* kann die Ansicht schließen */

            return;
        }
        fehler_melden(f, error);
    }
    sond_client_unlock_node(f->client, f->id, NULL);
}

static void on_loeschen_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    GtkWidget *ansicht = user_data;
    Fenster *f = g_object_get_data(G_OBJECT(ansicht), "kontaktansicht");
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl == 0 && gtk_widget_get_root(ansicht) != NULL)
        loeschen(f);
    g_object_unref(ansicht);
}

static void on_loeschen_clicked(GtkButton *button, gpointer user_data) {
    Fenster *f = user_data;
    const gchar *knoepfe[] = { "Löschen", "Abbrechen", NULL };

    if (!loeschbar(f))
        return;

    GtkAlertDialog *dialog = gtk_alert_dialog_new("Diesen Kontakt löschen?");

    gtk_alert_dialog_set_buttons(dialog, knoepfe);
    gtk_alert_dialog_set_default_button(dialog, 1);
    gtk_alert_dialog_set_cancel_button(dialog, 1);
    gtk_alert_dialog_choose(dialog, fenster_von(f), NULL, on_loeschen_antwort, g_object_ref(f->box));
    g_object_unref(dialog);
}

static gchar* zuletzt_pfad(void) {
    return g_build_filename(g_get_user_config_dir(), "sond", "kontakte_zuletzt", NULL);
}

GArray* sond_kontakt_zuletzt(void) {
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
    g_autofree gchar *pfad = zuletzt_pfad();
    g_autofree gchar *text = NULL;

    if (g_file_get_contents(pfad, &text, NULL, NULL)) {
        g_auto(GStrv) zeilen = g_strsplit(text, "\n", -1);

        for (guint i = 0; zeilen[i] != NULL && ids->len < MAX_ZULETZT; i++) {
            gint64 id = g_ascii_strtoll(zeilen[i], NULL, 10);

            if (id > 0)
                g_array_append_val(ids, id);
        }
    }

    return ids;
}

/* nur eine Bequemlichkeit: Fehler beim Schreiben bleiben ohne Meldung */
static void zuletzt_merken(gint64 kontakt_id) {
    g_autoptr(GArray) alt = sond_kontakt_zuletzt();
    g_autofree gchar *pfad = zuletzt_pfad();
    g_autofree gchar *ordner = g_path_get_dirname(pfad);
    GString *s = g_string_new(NULL);

    g_string_append_printf(s, "%" G_GINT64_FORMAT "\n", kontakt_id);
    for (guint i = 0, n = 1; i < alt->len && n < MAX_ZULETZT; i++) {
        gint64 id = g_array_index(alt, gint64, i);

        if (id == kontakt_id)
            continue;
        g_string_append_printf(s, "%" G_GINT64_FORMAT "\n", id);
        n++;
    }
    g_mkdir_with_parents(ordner, 0700);
    g_file_set_contents(pfad, s->str, -1, NULL);
    g_string_free(s, TRUE);
}

static void leeren(Fenster *f) {
    GtkWidget *kind = NULL;

    while ((kind = gtk_widget_get_first_child(f->box)) != NULL)
        gtk_box_remove(GTK_BOX(f->box), kind);
    f->grid = NULL;
    f->reihe = 0;
    f->id = 0;
    g_clear_pointer(&f->name, g_free);
}

gboolean sond_kontakt_ansicht_zeigen(GtkWidget *ansicht, gint64 kontakt_id) {
    Fenster *f = g_object_get_data(G_OBJECT(ansicht), "kontaktansicht");
    GError *error = NULL;
    SondGraphNode *kontakt = NULL;
    GPtrArray *eingehend = NULL;
    KontaktUmfeld *u = NULL;

    leeren(f);
    if (kontakt_id == 0)
        return TRUE;

    kontakt = sond_client_load_node(f->client, kontakt_id, &error);
    if (kontakt != NULL)
        eingehend = sond_client_load_edges(f->client, kontakt_id, NULL, TRUE, &error);
    if (eingehend != NULL) {
        GArray *start = g_array_new(FALSE, FALSE, sizeof(gint64));

        u = kontakt_umfeld_new();
        kontakt_umfeld_merken(u, kontakt);
        g_array_append_val(start, kontakt_id);
        if (!kontakt_umfeld_laden(u, f->client, start, &error)) {
            kontakt_umfeld_free(u);
            u = NULL;
        }
        g_array_unref(start);
    }
    if (u == NULL) {
        fehler_zeigen(fenster_von(f), "Der Kontakt konnte nicht geladen werden.", error);
        g_clear_error(&error);
        if (eingehend != NULL)
            g_ptr_array_unref(eingehend);
        if (kontakt != NULL)
            g_object_unref(kontakt);

        return FALSE;
    }

    GArray *ids = kontakt_kette(u, kontakt_id);
    GtkWidget *kopf = NULL;
    GtkWidget *scroll = gtk_scrolled_window_new();

    f->id = kontakt_id;
    f->name = kontakt_name(u, ids);
    kopf = text_label(f->name);
    f->grid = gtk_grid_new();

    gtk_widget_add_css_class(kopf, "title-3");
    gtk_widget_set_hexpand(kopf, TRUE);

    GtkWidget *kopfzeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *bearbeiten = gtk_button_new_with_label("Bearbeiten");

    gtk_widget_set_valign(bearbeiten, GTK_ALIGN_START);
    g_signal_connect(bearbeiten, "clicked", G_CALLBACK(on_bearbeiten_clicked), f);
    gtk_box_append(GTK_BOX(kopfzeile), kopf);
    gtk_box_append(GTK_BOX(kopfzeile), bearbeiten);

    GtkWidget *entfernen = gtk_button_new_with_label("Löschen");

    gtk_widget_set_valign(entfernen, GTK_ALIGN_START);
    g_signal_connect(entfernen, "clicked", G_CALLBACK(on_loeschen_clicked), f);
    gtk_box_append(GTK_BOX(kopfzeile), entfernen);
    gtk_box_append(GTK_BOX(f->box), kopfzeile);
    gtk_grid_set_row_spacing(GTK_GRID(f->grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(f->grid), 12);

    abschnitt_stammdaten(f, kontakt);
    abschnitt_erreichbarkeit(f, u, ids);
    abschnitt_anschriften(f, u, ids);
    abschnitt_zusammenhang(f, u, kontakt_id, eingehend);
    abschnitt_akten(f, eingehend);
    {
        gchar *notiz = kontakt_wert(kontakt, "notiz");

        if (notiz[0] != '\0') {
            abschnitt(f, "Notiz");
            gtk_grid_attach(GTK_GRID(f->grid), text_label(notiz), 0, f->reihe++, 2, 1);
        }
        g_free(notiz);
    }

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), f->grid);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(f->box), scroll);
    zuletzt_merken(kontakt_id);

    g_array_unref(ids);
    kontakt_umfeld_free(u);
    g_ptr_array_unref(eingehend);
    g_object_unref(kontakt);

    return TRUE;
}

GtkWidget* sond_kontakt_ansicht_new(SondClient *client, KontaktOeffnen oeffnen,
        GDestroyNotify geaendert, gpointer user_data) {
    Fenster *f = g_new0(Fenster, 1);

    f->client = g_object_ref(client);
    f->oeffnen = oeffnen;
    f->geaendert = geaendert;
    f->user_data = user_data;
    f->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(f->box, 14);
    gtk_widget_set_margin_bottom(f->box, 14);
    gtk_widget_set_margin_start(f->box, 14);
    gtk_widget_set_margin_end(f->box, 14);
    g_object_set_data_full(G_OBJECT(f->box), "kontaktansicht", f, ansicht_free);

    return f->box;
}

/* ---- als Fenster ---------------------------------------------------------------------------- */

static void fenster_titel(GtkWidget *ansicht) {
    Fenster *f = g_object_get_data(G_OBJECT(ansicht), "kontaktansicht");
    GtkWindow *fenster = fenster_von(f);

    if (f->id == 0)     /* gelöscht */
        gtk_window_destroy(fenster);
    else
        gtk_window_set_title(fenster, f->name);
}

static void on_fenster_geaendert(gpointer user_data) {
    fenster_titel(user_data);
}

void sond_kontakt_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 kontakt_id) {
    GtkWidget *fenster = gtk_window_new();
    GtkWidget *ansicht = sond_kontakt_ansicht_new(client, NULL, NULL, NULL);
    Fenster *f = g_object_get_data(G_OBJECT(ansicht), "kontaktansicht");

    f->geaendert = on_fenster_geaendert;
    f->user_data = ansicht;
    gtk_window_set_default_size(GTK_WINDOW(fenster), 600, 680);
    gtk_window_set_transient_for(GTK_WINDOW(fenster), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(fenster), TRUE);
    gtk_window_set_child(GTK_WINDOW(fenster), ansicht);

    if (!sond_kontakt_ansicht_zeigen(ansicht, kontakt_id)) {
        gtk_window_destroy(GTK_WINDOW(fenster));

        return;
    }
    fenster_titel(ansicht);
    gtk_window_present(GTK_WINDOW(fenster));
}
