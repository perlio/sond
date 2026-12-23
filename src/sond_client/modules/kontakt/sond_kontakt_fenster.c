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
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_property.h"

#include <string.h>

typedef struct {
    SondClient *client;
    GtkWindow *fenster;
    GtkWidget *grid;
    gint reihe;
} Fenster;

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

    sond_kontakt_fenster_zeigen(f->fenster, f->client, id);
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
    if (!da)
        zeile(f, "Anschrift", "keine");
}

static void kontakt_verweis(Fenster *f, const gchar *beschriftung, const SondClientEdgeNode *en) {
    gchar *titel = kontakt_wert(en->node, "titel");
    gchar *vorname = kontakt_wert(en->node, "vorname");
    gchar *name = kontakt_wert(en->node, "name");
    gchar *funktion = kontakt_kante_wert(en->edge, "funktion");
    GString *text = g_string_new(NULL);

    kontakt_teil_anhaengen(text, " ", titel);
    kontakt_teil_anhaengen(text, " ", vorname);
    kontakt_teil_anhaengen(text, " ", name);
    kontakt_teil_anhaengen(text, ", ", funktion);
    verweis(f, beschriftung, sond_graph_node_get_id(en->node), text->str);

    g_string_free(text, TRUE);
    g_free(titel);
    g_free(vorname);
    g_free(name);
    g_free(funktion);
}

/* Übergeordnet und tätig bei (ausgehend), Einheiten und Mitarbeiter (eingehend) */
static void abschnitt_zusammenhang(Fenster *f, const KontaktUmfeld *u, gint64 id, GPtrArray *eingehend) {
    static const struct {
        const gchar *label;
        const gchar *beschriftung;
        gboolean in;
    } arten[] = { { "Teil von", "gehört zu", FALSE }, { "Tätig bei", "tätig bei", FALSE },
            { "Teil von", "Einheit", TRUE }, { "Tätig bei", "Mitarbeiter", TRUE } };
    gboolean kopf = FALSE;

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
            kontakt_verweis(f, arten[a].beschriftung, en);
        }
    }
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

static void fenster_free(gpointer data) {
    Fenster *f = data;

    g_object_unref(f->client);
    g_free(f);
}

static void fehler_zeigen(GtkWindow *parent, const gchar *text, GError *error) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s %s", text, error != NULL ? error->message : "");

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

void sond_kontakt_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 kontakt_id) {
    GError *error = NULL;
    SondGraphNode *kontakt = sond_client_load_node(client, kontakt_id, &error);
    GPtrArray *eingehend = NULL;
    KontaktUmfeld *u = NULL;

    if (kontakt != NULL)
        eingehend = sond_client_load_edges(client, kontakt_id, NULL, TRUE, &error);
    if (eingehend != NULL) {
        GArray *start = g_array_new(FALSE, FALSE, sizeof(gint64));

        u = kontakt_umfeld_new();
        kontakt_umfeld_merken(u, kontakt);
        g_array_append_val(start, kontakt_id);
        if (!kontakt_umfeld_laden(u, client, start, &error)) {
            kontakt_umfeld_free(u);
            u = NULL;
        }
        g_array_unref(start);
    }
    if (u == NULL) {
        fehler_zeigen(parent, "Der Kontakt konnte nicht geladen werden.", error);
        g_clear_error(&error);
        if (eingehend != NULL)
            g_ptr_array_unref(eingehend);
        if (kontakt != NULL)
            g_object_unref(kontakt);

        return;
    }

    Fenster *f = g_new0(Fenster, 1);
    GArray *ids = kontakt_kette(u, kontakt_id);
    gchar *name = kontakt_name(u, ids);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *kopf = text_label(name);
    GtkWidget *scroll = gtk_scrolled_window_new();

    f->client = g_object_ref(client);
    f->fenster = GTK_WINDOW(gtk_window_new());
    f->grid = gtk_grid_new();
    gtk_window_set_title(f->fenster, name);
    gtk_window_set_default_size(f->fenster, 600, 680);
    gtk_window_set_transient_for(f->fenster, parent);
    gtk_window_set_destroy_with_parent(f->fenster, TRUE);
    g_object_set_data_full(G_OBJECT(f->fenster), "kontaktfenster", f, fenster_free);

    gtk_widget_add_css_class(kopf, "title-3");
    gtk_widget_set_margin_top(box, 14);
    gtk_widget_set_margin_bottom(box, 14);
    gtk_widget_set_margin_start(box, 14);
    gtk_widget_set_margin_end(box, 14);
    gtk_box_append(GTK_BOX(box), kopf);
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
    gtk_box_append(GTK_BOX(box), scroll);
    gtk_window_set_child(f->fenster, box);
    gtk_window_present(f->fenster);

    g_free(name);
    g_array_unref(ids);
    kontakt_umfeld_free(u);
    g_ptr_array_unref(eingehend);
    g_object_unref(kontakt);
}
