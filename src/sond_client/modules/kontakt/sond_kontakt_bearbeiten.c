/*
 sond (sond_kontakt_bearbeiten.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_bearbeiten.h"
#include "sond_kontakt_daten.h"
#include "sond_kontakt_nummer.h"
#include "sond_kontakt_suche.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_graph/sond_graph_property.h"
#include "../../../sond_graph/sond_graph_db.h"

#include <string.h>

#define LOCK_GRUND "Kontakt bearbeiten"

/* Angaben am Kontakt-Knoten; "art": bei Personen (P), Organisationen (O) oder beiden ("PO") */
static const struct {
    const gchar *key;
    const gchar *beschriftung;
    gboolean mehrfach;      /* mehrere Werte, mit Komma getrennt */
    gboolean datum;
    const gchar *art;
} FELDER[] = {
    { "titel", "Titel", FALSE, FALSE, "P" }, { "vorname", "Vorname", FALSE, FALSE, "P" },
    { "adelspraedikat", "Adelsprädikat", FALSE, FALSE, "P" }, { "name", "Name", FALSE, FALSE, "PO" },
    { "geburtsname", "Geburtsname", FALSE, FALSE, "P" }, { "geschlecht", "Geschlecht (m/w)", FALSE, FALSE, "P" },
    { "geburtsdatum", "Geburtsdatum", FALSE, TRUE, "P" }, { "geburtsort", "Geburtsort", FALSE, FALSE, "P" },
    { "staatsangehoerigkeit", "Staatsangehörigkeit", FALSE, FALSE, "P" }, { "beruf", "Beruf", FALSE, FALSE, "P" },
    { "rechtsform", "Rechtsform", FALSE, FALSE, "O" }, { "registergericht", "Registergericht", FALSE, FALSE, "O" },
    { "registernummer", "Registernummer", FALSE, FALSE, "O" }, { "ustid", "USt-IdNr.", FALSE, FALSE, "PO" },
    { "email", "E-Mail", TRUE, FALSE, "PO" }, { "bea", "beA", TRUE, FALSE, "PO" },
    { "homepage", "Internet", TRUE, FALSE, "PO" }
};

/* Auswahl "Art": Index 0 = noch nicht festgelegt */
static const gchar *ART_NAMEN[] = { "Bitte wählen", "Person", "Organisation", NULL };
static const gchar *ART_KUERZEL[] = { "", "P", "O" };

static const gchar *VERWENDUNGEN[] = { "telefon", "mobil", "fax" };
static const gchar *VERWENDUNG_NAMEN[] = { "Telefon", "Mobil", "Fax", NULL };

/* Felder einer Anschrift am Knoten ... */
enum { A_STRASSE, A_PLZ, A_ORT, A_LAND, A_PF_NR, A_PF_PLZ, A_PF_ORT, A_KNOTEN };
/* ... und an der Kante */
enum { K_ART, K_ZIMMER, K_VON, K_BIS, K_ANZAHL };

static const gchar *A_NAMEN[] = { "Straße", "PLZ", "Ort", "Land", "Postfach", "PLZ Postfach", "Ort Postfach" };
static const gchar *K_KEYS[] = { "art", "zimmer", "von", "bis" };
static const gchar *K_NAMEN[] = { "Art", "Zimmer", "ab", "bis" };

typedef struct _Bearbeiten Bearbeiten;

typedef struct {
    Bearbeiten *b;
    GtkWidget *box;
    GtkWidget *dd;
    GtkWidget *e_nummer;
    GtkWidget *e_bemerkung;
    GtkWidget *l_verstanden;
    gchar *anzeige;             /* ursprünglicher Text: unverändert bleibt die Zerlegung erhalten */
    gchar *stamm;
    gchar *durchwahl;
} NummerZeile;

typedef struct {
    Bearbeiten *b;
    GtkWidget *box;
    GtkWidget *e[A_KNOTEN];
    GtkWidget *k[K_ANZAHL];
    gchar *alt[A_KNOTEN];
    gchar *alt_k[K_ANZAHL];
    SondClientEdgeNode *en;     /* NULL: neue Anschrift */
    GtkWidget *aenderung_box;   /* Berichtigung oder Umzug, sobald sich die Anschrift ändert */
    GtkWidget *dd_aenderung;
    GtkWidget *e_umzug;
    GtkWidget *entfernen;       /* nur bei gespeicherter Anschrift */
} AnschriftZeile;

/* Felder an der Kante "erreichbar über" */
enum { T_FUNKTION, T_TELEFON, T_FAX, T_ZIMMER, T_VON, T_BIS, T_ANZAHL };

static const gchar *T_KEYS[] = { "funktion", "telefon", "fax", "zimmer", "von", "bis" };
static const gchar *T_NAMEN[] = { "Funktion", "Durchwahl Telefon", "Durchwahl Fax", "Zimmer", "ab", "bis" };

typedef struct {
    Bearbeiten *b;
    GtkWidget *box;
    GtkWidget *e[T_ANZAHL];
    gchar *alt[T_ANZAHL];
    SondClientEdgeNode *en;     /* NULL: neu */
    gint64 arbeitgeber;
    GtkWidget *entfernen;       /* falsch erfasste Kante löschen */
} TaetigZeile;

struct _Bearbeiten {
    SondClient *client;
    gint64 id;
    SondGraphNode *node;
    GPtrArray *kanten;          /* ausgehende SondClientEdgeNode */
    GtkWindow *fenster;
    GtkWidget *felder[G_N_ELEMENTS(FELDER)];
    gchar *felder_alt[G_N_ELEMENTS(FELDER)];
    GtkWidget *notiz;
    gchar *notiz_alt;
    GtkWidget *nummern_box;
    GPtrArray *nummern;         /* NummerZeile* */
    gchar *nummern_alt;         /* Signatur beim Öffnen */
    GtkWidget *anschriften_box;
    GPtrArray *anschriften;     /* AnschriftZeile* */
    GtkWidget *taetig_box;
    GPtrArray *taetig;          /* TaetigZeile* */
    GtkWidget *oben_label;      /* "gehört zu" */
    gint64 oben;                /* gewählter übergeordneter Kontakt, 0 = keiner */
    gint64 oben_alt;
    GtkWidget *dd_art;
    guint art_alt;
    GtkWidget *felder_label[G_N_ELEMENTS(FELDER)];
    GtkWidget *taetig_abschnitt;
    GtkWidget *neu_taetig;
    GtkWidget *oben_abschnitt;
    GtkWidget *oben_waehlen;
    GtkWidget *btn_speichern;
    void (*fertig)(gpointer);
    KontaktGewaehlt angelegt;   /* statt @fertig bei einem neuen Kontakt (id 0 bis zum Speichern) */
    gpointer user_data;
    gboolean art_fest;
};

static void nummer_zeile_free(gpointer data) {
    NummerZeile *z = data;

    g_free(z->anzeige);
    g_free(z->stamm);
    g_free(z->durchwahl);
    g_free(z);
}

static void anschrift_zeile_free(gpointer data) {
    AnschriftZeile *z = data;

    for (guint i = 0; i < A_KNOTEN; i++)
        g_free(z->alt[i]);
    for (guint i = 0; i < K_ANZAHL; i++)
        g_free(z->alt_k[i]);
    g_free(z);
}

static void meldung(GtkWindow *parent, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

/* Eingabe ohne Leerraum am Rand (g_free) */
static gchar* eingabe(GtkWidget *entry) {
    if (GTK_IS_DROP_DOWN(entry)) {      /* erster Eintrag: nichts gewählt */
        GtkStringObject *wahl = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(entry));

        return g_strdup(wahl == NULL || gtk_drop_down_get_selected(GTK_DROP_DOWN(entry)) == 0 ?
                "" : gtk_string_object_get_string(wahl));
    }

    return g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry))));
}

static GtkWidget* entry_neu(const gchar *text, gint zeichen) {
    GtkWidget *entry = gtk_entry_new();

    gtk_editable_set_text(GTK_EDITABLE(entry), text != NULL ? text : "");
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), zeichen);

    return entry;
}

static GtkWidget* datum_neu(const gchar *iso) {
    GtkWidget *entry = sond_datum_feld_new();
    gchar *text = kal_datum_anzeige(iso);

    /* nicht lesbare Werte unverändert zeigen */
    gtk_editable_set_text(GTK_EDITABLE(entry), text[0] != '\0' || iso == NULL ? text : iso);
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 11);
    g_free(text);

    return entry;
}

static GtkWidget* beschriftung(const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_add_css_class(label, "dim-label");

    return label;
}

static GtkWidget* ueberschrift(const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_add_css_class(label, "heading");
    gtk_widget_set_margin_top(label, 8);

    return label;
}

/* ========================================================================
 * Rufnummern
 * ======================================================================== */

static const gchar* verwendung_von(const NummerZeile *z) {
    return VERWENDUNGEN[MIN(gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dd)), G_N_ELEMENTS(VERWENDUNGEN) - 1)];
}

/* Stamm und Durchwahl der Zeile; FALSE, wenn die Eingabe keine Nummer ist */
static gboolean zeile_zerlegen(const NummerZeile *z, gchar **stamm, gchar **durchwahl) {
    gchar *text = eingabe(z->e_nummer);
    gboolean ok = TRUE;

    if (z->anzeige != NULL && strcmp(text, z->anzeige) == 0) {
        *stamm = g_strdup(z->stamm);
        *durchwahl = g_strdup(z->durchwahl);
    } else
        ok = kontakt_nummer_zerlegen(text, stamm, durchwahl);
    g_free(text);

    return ok;
}

static void on_nummer_changed(GtkEditable *editable, gpointer user_data) {
    NummerZeile *z = user_data;
    gchar *text = eingabe(z->e_nummer);
    gchar *stamm = NULL;
    gchar *dw = NULL;

    if (text[0] == '\0')
        gtk_label_set_text(GTK_LABEL(z->l_verstanden), "");
    else if (!zeile_zerlegen(z, &stamm, &dw))
        gtk_label_set_text(GTK_LABEL(z->l_verstanden), "Keine Nummer mit Vorwahl");
    else {
        gchar *s = kontakt_nummer_text(stamm, "");
        gchar *info = dw[0] != '\0' ? g_strdup_printf("Stamm %s, Durchwahl %s", s, dw)
                : g_strdup_printf("Stamm %s, ohne Durchwahl", s);

        gtk_label_set_text(GTK_LABEL(z->l_verstanden), info);
        g_free(info);
        g_free(s);
    }
    g_free(text);
    g_free(stamm);
    g_free(dw);
}

static void on_nummer_weg(GtkButton *button, gpointer user_data) {
    NummerZeile *z = user_data;
    Bearbeiten *b = z->b;

    gtk_box_remove(GTK_BOX(b->nummern_box), z->box);
    g_ptr_array_remove(b->nummern, z);
}

static void nummer_anhaengen(Bearbeiten *b, const gchar *verwendung, const gchar *stamm,
        const gchar *durchwahl, const gchar *bemerkung) {
    NummerZeile *z = g_new0(NummerZeile, 1);
    GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *weg = gtk_button_new_from_icon_name("list-remove-symbolic");

    z->b = b;
    z->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    z->dd = gtk_drop_down_new_from_strings(VERWENDUNG_NAMEN);
    if (stamm != NULL) {
        z->anzeige = kontakt_nummer_text(stamm, durchwahl);
        z->stamm = g_strdup(stamm);
        z->durchwahl = g_strdup(durchwahl);
    }
    for (guint i = 0; verwendung != NULL && i < G_N_ELEMENTS(VERWENDUNGEN); i++) {
        if (strcmp(verwendung, VERWENDUNGEN[i]) == 0)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(z->dd), i);
    }
    z->e_nummer = entry_neu(z->anzeige, 20);
    z->e_bemerkung = entry_neu(bemerkung, 16);
    gtk_entry_set_placeholder_text(GTK_ENTRY(z->e_bemerkung), "Bemerkung");
    gtk_widget_set_hexpand(z->e_bemerkung, TRUE);
    z->l_verstanden = beschriftung("");
    gtk_widget_add_css_class(z->l_verstanden, "caption");

    gtk_box_append(GTK_BOX(zeile), z->dd);
    gtk_box_append(GTK_BOX(zeile), z->e_nummer);
    gtk_box_append(GTK_BOX(zeile), z->e_bemerkung);
    gtk_box_append(GTK_BOX(zeile), weg);
    gtk_box_append(GTK_BOX(z->box), zeile);
    gtk_box_append(GTK_BOX(z->box), z->l_verstanden);
    gtk_box_append(GTK_BOX(b->nummern_box), z->box);
    g_signal_connect(z->e_nummer, "changed", G_CALLBACK(on_nummer_changed), z);
    g_signal_connect(weg, "clicked", G_CALLBACK(on_nummer_weg), z);
    g_ptr_array_add(b->nummern, z);
}

static void on_nummer_neu(GtkButton *button, gpointer user_data) {
    nummer_anhaengen(user_data, NULL, NULL, "", "");
}

/* Vorhandene Nummern als Zeilen; Bemerkungen mit "Durchwahl: " gehören zu dieser Durchwahl */
static void nummern_fuellen(Bearbeiten *b) {
    for (guint i = 0; i < b->kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(b->kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0)
            continue;

        gchar *stamm = kontakt_wert(en->node, "nummer");

        for (guint v = 0; v < G_N_ELEMENTS(VERWENDUNGEN); v++) {
            SondGraphProperty *p = sond_graph_property_find(sond_graph_edge_get_properties(en->edge),
                    VERWENDUNGEN[v]);
            GPtrArray *werte = p != NULL ? sond_graph_property_get_values(p) : NULL;
            GPtrArray *subs = p != NULL ? sond_graph_property_get_properties(p) : NULL;
            SondGraphProperty *bp = subs != NULL ? sond_graph_property_find(subs, "bemerkung") : NULL;
            GPtrArray *bem = bp != NULL ? sond_graph_property_get_values(bp) : NULL;
            gboolean *verbraucht = g_new0(gboolean, bem != NULL ? bem->len : 0);

            for (guint d = 0; werte != NULL && d < werte->len; d++) {
                const gchar *dw = g_ptr_array_index(werte, d);
                gchar *vorsatz = g_strdup_printf("%s: ", dw);
                GString *text = g_string_new(NULL);

                for (guint k = 0; bem != NULL && k < bem->len; k++) {
                    const gchar *t = g_ptr_array_index(bem, k);

                    if (verbraucht[k])
                        continue;
                    if (werte->len > 1 && dw[0] != '\0' && g_str_has_prefix(t, vorsatz)) {
                        kontakt_teil_anhaengen(text, ", ", t + strlen(vorsatz));
                        verbraucht[k] = TRUE;
                    } else if (werte->len == 1 || d == werte->len - 1) {
                        kontakt_teil_anhaengen(text, ", ", t);
                        verbraucht[k] = TRUE;
                    }
                }
                nummer_anhaengen(b, VERWENDUNGEN[v], stamm, dw, text->str);
                g_string_free(text, TRUE);
                g_free(vorsatz);
            }
            g_free(verbraucht);
        }
        g_free(stamm);
    }
}

/* Alle Zeilen als Text, zum Vergleich "geändert?" */
static gchar* nummern_signatur(const Bearbeiten *b) {
    GString *s = g_string_new(NULL);

    for (guint i = 0; i < b->nummern->len; i++) {
        const NummerZeile *z = g_ptr_array_index(b->nummern, i);
        gchar *n = eingabe(z->e_nummer);
        gchar *t = eingabe(z->e_bemerkung);

        g_string_append_printf(s, "%s|%s|%s\n", verwendung_von(z), n, t);
        g_free(n);
        g_free(t);
    }

    return g_string_free(s, FALSE);
}

/* ========================================================================
 * Anschriften
 * ======================================================================== */

static gboolean knoten_geaendert(const AnschriftZeile *z) {
    gboolean anders = FALSE;

    for (guint i = 0; i < A_KNOTEN && !anders; i++) {
        gchar *t = eingabe(z->e[i]);

        anders = strcmp(t, z->alt[i]) != 0;
        g_free(t);
    }

    return anders;
}

static gboolean kante_geaendert(const AnschriftZeile *z) {
    gboolean anders = FALSE;

    for (guint i = 0; i < K_ANZAHL && !anders; i++) {
        gchar *t = eingabe(z->k[i]);

        anders = strcmp(t, z->alt_k[i]) != 0;
        g_free(t);
    }

    return anders;
}

static gboolean wird_entfernt(const AnschriftZeile *z) {
    return z->entfernen != NULL && gtk_check_button_get_active(GTK_CHECK_BUTTON(z->entfernen));
}

static void on_anschrift_changed(GtkEditable *editable, gpointer user_data) {
    AnschriftZeile *z = user_data;

    if (z->aenderung_box != NULL)
        gtk_widget_set_visible(z->aenderung_box, knoten_geaendert(z));
}

static void on_aenderung_gewaehlt(GObject *dd, GParamSpec *pspec, gpointer user_data) {
    AnschriftZeile *z = user_data;

    gtk_widget_set_visible(z->e_umzug, gtk_drop_down_get_selected(GTK_DROP_DOWN(dd)) == 2);
}

static void on_anschrift_weg(GtkButton *button, gpointer user_data) {
    AnschriftZeile *z = user_data;
    Bearbeiten *b = z->b;

    gtk_box_remove(GTK_BOX(b->anschriften_box), z->box);
    g_ptr_array_remove(b->anschriften, z);
}

/* Zahl der Kontakte, die an der Anschrift hängen; 0, wenn nicht feststellbar */
static guint anschrift_nutzer(Bearbeiten *b, gint64 anschrift_id) {
    GPtrArray *kanten = sond_client_load_edges(b->client, anschrift_id, "Anschrift", TRUE, NULL);
    guint n = kanten != NULL ? kanten->len : 0;

    if (kanten != NULL)
        g_ptr_array_unref(kanten);

    return n;
}

/* Feste Auswahl der Art einer Anschrift; ein anderer vorhandener Wert bleibt wählbar */
static GtkWidget* art_wahl_neu(const gchar *kontaktart, const gchar *wert) {
    static const gchar *person[] = { "Wohnsitz", "Zweitwohnsitz" };
    static const gchar *organisation[] = { "Sitz", "Zweigstelle", "Postanschrift" };
    GtkStringList *liste = gtk_string_list_new(NULL);
    guint gewaehlt = 0;

    gtk_string_list_append(liste, "–");
    if (strcmp(kontaktart, "O") != 0)
        for (guint i = 0; i < G_N_ELEMENTS(person); i++)
            gtk_string_list_append(liste, person[i]);
    if (strcmp(kontaktart, "P") != 0)
        for (guint i = 0; i < G_N_ELEMENTS(organisation); i++)
            gtk_string_list_append(liste, organisation[i]);
    for (guint i = 1; i < g_list_model_get_n_items(G_LIST_MODEL(liste)); i++)
        if (strcmp(gtk_string_list_get_string(liste, i), wert) == 0)
            gewaehlt = i;
    if (gewaehlt == 0 && wert[0] != '\0') {
        gtk_string_list_append(liste, wert);
        gewaehlt = g_list_model_get_n_items(G_LIST_MODEL(liste)) - 1;
    }

    GtkWidget *dd = gtk_drop_down_new(G_LIST_MODEL(liste), NULL);

    gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), gewaehlt);

    return dd;
}

static void anschrift_anhaengen(Bearbeiten *b, SondClientEdgeNode *en) {
    AnschriftZeile *z = g_new0(AnschriftZeile, 1);
    GtkWidget *grid = gtk_grid_new();
    GPtrArray *postfach = en != NULL ? sond_graph_node_get_property(en->node, "postfach") : NULL;
    /* Spalte, Zeile im Raster */
    static const gint lage[A_KNOTEN][2] = { { 0, 0 }, { 0, 1 }, { 2, 1 }, { 0, 2 }, { 0, 3 }, { 2, 3 }, { 0, 4 } };
    static const gint lage_k[K_ANZAHL][2] = { { 0, 5 }, { 2, 5 }, { 0, 6 }, { 2, 6 } };

    z->b = b;
    z->en = en;
    z->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);

    for (guint i = 0; i < A_KNOTEN; i++) {
        if (i >= A_PF_NR)
            z->alt[i] = g_strdup(postfach != NULL && postfach->len > i - A_PF_NR ?
                    (const gchar*)g_ptr_array_index(postfach, i - A_PF_NR) : "");
        else {
            static const gchar *keys[] = { "strasse", "plz", "ort", "land" };

            z->alt[i] = kontakt_wert(en != NULL ? en->node : NULL, keys[i]);
        }
        g_strstrip(z->alt[i]);
        z->e[i] = entry_neu(z->alt[i], i == A_PLZ || i == A_PF_PLZ ? 8 : 24);
        gtk_grid_attach(GTK_GRID(grid), beschriftung(A_NAMEN[i]), lage[i][0], lage[i][1], 1, 1);
        gtk_grid_attach(GTK_GRID(grid), z->e[i], lage[i][0] + 1, lage[i][1], i == A_STRASSE ? 3 : 1, 1);
        g_signal_connect(z->e[i], "changed", G_CALLBACK(on_anschrift_changed), z);
    }
    for (guint i = 0; i < K_ANZAHL; i++) {
        gchar *wert = en != NULL ? kontakt_kante_wert(en->edge, K_KEYS[i]) : g_strdup("");

        if (i == K_ART) {
            g_autofree gchar *kontaktart = kontakt_wert(b->node, "art");

            z->k[i] = art_wahl_neu(kontaktart, wert);
        } else
            z->k[i] = i >= K_VON ? datum_neu(wert) : entry_neu(wert, 8);
        z->alt_k[i] = eingabe(z->k[i]);
        g_free(wert);
        gtk_grid_attach(GTK_GRID(grid), beschriftung(K_NAMEN[i]), lage_k[i][0], lage_k[i][1], 1, 1);
        gtk_grid_attach(GTK_GRID(grid), z->k[i], lage_k[i][0] + 1, lage_k[i][1], 1, 1);
    }
    gtk_box_append(GTK_BOX(z->box), grid);

    if (en != NULL) {
        static const gchar *arten[] = { "Bitte wählen", "Berichtigung", "Umzug", NULL };
        guint n = anschrift_nutzer(b, sond_graph_node_get_id(en->node));
        gchar *text = n > 1 ? g_strdup_printf("Änderung (Berichtigung gilt für alle %u Kontakte an dieser Anschrift):", n)
                : g_strdup("Änderung:");
        gchar *heute = kal_heute_iso();
        GtkWidget *wahl = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *label = gtk_label_new(text);

        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        z->aenderung_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        z->dd_aenderung = gtk_drop_down_new_from_strings(arten);
        z->e_umzug = datum_neu(heute);
        gtk_widget_set_visible(z->e_umzug, FALSE);
        gtk_box_append(GTK_BOX(wahl), z->dd_aenderung);
        gtk_box_append(GTK_BOX(wahl), z->e_umzug);
        gtk_box_append(GTK_BOX(z->aenderung_box), label);
        gtk_box_append(GTK_BOX(z->aenderung_box), wahl);
        gtk_widget_set_visible(z->aenderung_box, FALSE);
        gtk_box_append(GTK_BOX(z->box), z->aenderung_box);
        g_signal_connect(z->dd_aenderung, "notify::selected", G_CALLBACK(on_aenderung_gewaehlt), z);
        z->entfernen = gtk_check_button_new_with_label("Entfernen (falsch erfasst; ein Ende bitte mit \"bis\")");
        gtk_box_append(GTK_BOX(z->box), z->entfernen);
        g_free(heute);
        g_free(text);
    } else {
        GtkWidget *weg = gtk_button_new_with_label("Verwerfen");

        gtk_widget_set_halign(weg, GTK_ALIGN_START);
        g_signal_connect(weg, "clicked", G_CALLBACK(on_anschrift_weg), z);
        gtk_box_append(GTK_BOX(z->box), weg);
    }
    gtk_widget_set_margin_bottom(z->box, 8);
    gtk_box_append(GTK_BOX(b->anschriften_box), z->box);
    g_ptr_array_add(b->anschriften, z);
    if (postfach != NULL)
        g_ptr_array_unref(postfach);
}

static void on_anschrift_neu(GtkButton *button, gpointer user_data) {
    anschrift_anhaengen(user_data, NULL);
}

static gchar* datum_iso(GtkWidget *entry, const gchar *alt_iso);

/* ========================================================================
 * Erreichbar über, gehört zu
 * ======================================================================== */

static void taetig_zeile_free(gpointer data) {
    TaetigZeile *z = data;

    for (guint i = 0; i < T_ANZAHL; i++)
        g_free(z->alt[i]);
    g_free(z);
}

/* Name mit Behörde und die Stammnummern eines Arbeitgebers oder übergeordneten Kontakts */
static gchar* kontakt_beschreiben(Bearbeiten *b, gint64 id, gchar **stamm_telefon, gchar **stamm_fax,
        gboolean *enthaelt_selbst) {
    KontaktUmfeld *u = kontakt_umfeld_new();
    SondGraphNode *node = sond_client_load_node(b->client, id, NULL);
    gchar *name = NULL;

    if (node != NULL) {
        GArray *start = g_array_new(FALSE, FALSE, sizeof(gint64));

        kontakt_umfeld_merken(u, node);
        g_array_append_val(start, id);
        kontakt_umfeld_laden(u, b->client, start, NULL);
        g_array_unref(start);

        GArray *kette = kontakt_kette(u, id);

        name = kontakt_name(u, kette);
        if (stamm_telefon != NULL)
            *stamm_telefon = kontakt_stamm(u, kette, "telefon");
        if (stamm_fax != NULL)
            *stamm_fax = kontakt_stamm(u, kette, "fax");
        for (guint i = 0; enthaelt_selbst != NULL && i < kette->len; i++) {
            if (g_array_index(kette, gint64, i) == b->id)
                *enthaelt_selbst = TRUE;
        }
        g_array_unref(kette);
        g_object_unref(node);
    }
    kontakt_umfeld_free(u);

    return name != NULL ? name : g_strdup("(nicht lesbar)");
}

static void on_taetig_weg(GtkButton *button, gpointer user_data) {
    TaetigZeile *z = user_data;
    Bearbeiten *b = z->b;

    gtk_box_remove(GTK_BOX(b->taetig_box), z->box);
    g_ptr_array_remove(b->taetig, z);
}

/* Werte einer Kanteneigenschaft, mit Komma verbunden */
static gchar* kante_werte(SondGraphEdge *edge, const gchar *key) {
    GPtrArray *werte = edge != NULL ? sond_graph_edge_get_property(edge, key) : NULL;
    GString *s = g_string_new(NULL);

    for (guint i = 0; werte != NULL && i < werte->len; i++)
        kontakt_teil_anhaengen(s, ", ", g_ptr_array_index(werte, i));
    if (werte != NULL)
        g_ptr_array_unref(werte);

    return g_string_free(s, FALSE);
}

static void taetig_anhaengen(Bearbeiten *b, SondClientEdgeNode *en, gint64 arbeitgeber) {
    TaetigZeile *z = g_new0(TaetigZeile, 1);
    GtkWidget *grid = gtk_grid_new();
    gchar *stamm_tel = NULL;
    gchar *stamm_fax = NULL;
    gchar *name = kontakt_beschreiben(b, arbeitgeber, &stamm_tel, &stamm_fax, NULL);
    GtkWidget *kopf = gtk_label_new(name);
    /* Spalte, Zeile im Raster */
    static const gint lage[T_ANZAHL][2] = { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 }, { 0, 4 }, { 2, 4 } };

    z->b = b;
    z->en = en;
    z->arbeitgeber = arbeitgeber;
    z->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_label_set_xalign(GTK_LABEL(kopf), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(kopf), TRUE);
    gtk_box_append(GTK_BOX(z->box), kopf);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);

    for (guint i = 0; i < T_ANZAHL; i++) {
        gchar *wert = kante_werte(en != NULL ? en->edge : NULL, T_KEYS[i]);

        z->e[i] = i >= T_VON ? datum_neu(wert) : entry_neu(wert, i == T_FUNKTION ? 28 : 12);
        z->alt[i] = eingabe(z->e[i]);
        g_free(wert);
        gtk_grid_attach(GTK_GRID(grid), beschriftung(T_NAMEN[i]), lage[i][0], lage[i][1], 1, 1);
        gtk_grid_attach(GTK_GRID(grid), z->e[i], lage[i][0] + 1, lage[i][1], i == T_FUNKTION ? 3 : 1, 1);
    }
    /* neben der Durchwahl der Stamm, an den sie angehängt wird */
    for (guint i = 0; i < 2; i++) {
        const gchar *stamm = i == 0 ? stamm_tel : stamm_fax;
        gchar *nummer = stamm != NULL ? kontakt_nummer_text(stamm, "") : NULL;
        gchar *text = nummer != NULL ? g_strdup_printf("an %s", nummer)
                : g_strdup("dort keine Nummer");
        GtkWidget *label = beschriftung(text);

        gtk_grid_attach(GTK_GRID(grid), label, 2, lage[T_TELEFON + i][1], 2, 1);
        g_free(text);
        g_free(nummer);
    }
    gtk_box_append(GTK_BOX(z->box), grid);

    if (en == NULL) {
        GtkWidget *weg = gtk_button_new_with_label("Verwerfen");

        gtk_widget_set_halign(weg, GTK_ALIGN_START);
        g_signal_connect(weg, "clicked", G_CALLBACK(on_taetig_weg), z);
        gtk_box_append(GTK_BOX(z->box), weg);
    } else {
        z->entfernen = gtk_check_button_new_with_label("Entfernen (falsch erfasst; ein Ende bitte mit \"bis\")");
        gtk_box_append(GTK_BOX(z->box), z->entfernen);
    }
    gtk_widget_set_margin_bottom(z->box, 8);
    gtk_box_append(GTK_BOX(b->taetig_box), z->box);
    g_ptr_array_add(b->taetig, z);

    g_free(name);
    g_free(stamm_tel);
    g_free(stamm_fax);
}

static const gchar* art_von(const Bearbeiten *b) {
    return ART_KUERZEL[MIN(gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_art)), G_N_ELEMENTS(ART_KUERZEL) - 1)];
}

/* Nur zeigen, was zur Art passt; Ausgefülltes und vorhandene Kanten bleiben sichtbar */
static void art_anwenden(Bearbeiten *b) {
    const gchar *art = art_von(b);

    for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
        gboolean passt = art[0] == '\0' || strchr(FELDER[i].art, art[0]) != NULL || b->felder_alt[i][0] != '\0';

        gtk_widget_set_visible(b->felder_label[i], passt);
        gtk_widget_set_visible(b->felder[i], passt);
    }
    gtk_widget_set_visible(b->taetig_abschnitt, art[0] == 'P' || b->taetig->len > 0);
    gtk_widget_set_visible(b->neu_taetig, art[0] == 'P');
    gtk_widget_set_visible(b->oben_abschnitt, art[0] == 'O' || b->oben > 0);
    gtk_widget_set_visible(b->oben_waehlen, art[0] == 'O');
}

static void on_art_gewaehlt(GObject *dd, GParamSpec *pspec, gpointer user_data) {
    art_anwenden(user_data);
}

/* Spricht eine Kante gegen die gewählte Art? Fehlertext oder NULL */
static const gchar* art_pruefen(Bearbeiten *b) {
    const gchar *art = art_von(b);

    if (art[0] == '\0')
        return "Bitte die Art wählen: Person oder Organisation.";
    if (art[0] == 'O') {
        for (guint i = 0; i < b->taetig->len; i++) {
            const TaetigZeile *z = g_ptr_array_index(b->taetig, i);

            if (z->entfernen == NULL || !gtk_check_button_get_active(GTK_CHECK_BUTTON(z->entfernen)))
                return "Eine Organisation ist nirgends \"tätig\": bitte die Einträge entfernen.";
        }

        return NULL;
    }
    if (b->oben > 0)
        return "Eine Person gehört zu keiner Organisation als Teil: bitte \"gehört zu\" lösen.";
    if (b->art_alt != 0 || b->id == 0)
        return NULL;    /* Art steht fest bzw. noch nichts da, was dazugehören könnte */

    GPtrArray *einheiten = sond_client_load_edges(b->client, b->id, "Teil von", TRUE, NULL);
    gboolean hat = einheiten == NULL || einheiten->len > 0;

    if (einheiten != NULL)
        g_ptr_array_unref(einheiten);

    return hat ? "Zu diesem Kontakt gehören Einheiten; er kann keine Person sein." : NULL;
}

static void on_arbeitgeber_gewaehlt(gint64 id, const gchar *name, gpointer user_data) {
    Bearbeiten *b = user_data;

    if (id == b->id)
        meldung(b->fenster, "Ein Kontakt kann nicht bei sich selbst tätig sein.");
    else
        taetig_anhaengen(b, NULL, id);
}

static void on_taetig_neu(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;

    sond_kontakt_suche(b->fenster, b->client, "Erreichbar über", NULL, on_arbeitgeber_gewaehlt, b);
}

static void oben_zeigen(Bearbeiten *b) {
    gchar *name = b->oben > 0 ? kontakt_beschreiben(b, b->oben, NULL, NULL, NULL) : g_strdup("keinem Kontakt");

    gtk_label_set_text(GTK_LABEL(b->oben_label), name);
    g_free(name);
}

static void on_oben_gewaehlt(gint64 id, const gchar *name, gpointer user_data) {
    Bearbeiten *b = user_data;
    gboolean kreis = id == b->id;
    gchar *text = kontakt_beschreiben(b, id, NULL, NULL, &kreis);

    g_free(text);
    if (kreis) {
        meldung(b->fenster, "Das ergäbe einen Kreis: Der gewählte Kontakt gehört selbst zu diesem.");

        return;
    }
    SondGraphNode *node = sond_client_load_node(b->client, id, NULL);
    gchar *art = kontakt_wert(node, "art");
    gboolean organisation = strcmp(art, "O") == 0;

    g_free(art);
    if (node != NULL)
        g_object_unref(node);
    if (!organisation) {
        meldung(b->fenster, "Teil sein kann man nur von einer Organisation.");

        return;
    }
    b->oben = id;
    oben_zeigen(b);
    art_anwenden(b);
}

static void on_oben_waehlen(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;

    sond_kontakt_suche(b->fenster, b->client, "Gehört zu", "O", on_oben_gewaehlt, b);
}

static void on_oben_loesen(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;

    b->oben = 0;
    oben_zeigen(b);
    art_anwenden(b);
}

/* "12, 13" -> Durchwahlen; FALSE, wenn etwas anderes als Ziffern dabei ist */
static gboolean durchwahlen_lesen(const gchar *text, GPtrArray *liste) {
    gchar **teile = g_strsplit_set(text, ",;", -1);
    gboolean ok = TRUE;

    for (guint i = 0; ok && teile[i] != NULL; i++) {
        GString *dw = g_string_new(NULL);

        for (const gchar *p = teile[i]; ok && *p != '\0'; p++) {
            if (g_ascii_isdigit(*p))
                g_string_append_c(dw, *p);
            else if (*p != ' ' && !(*p == '-' && dw->len == 0))
                ok = FALSE;
        }
        if (ok && dw->len > 0 && liste != NULL)
            g_ptr_array_add(liste, g_strdup(dw->str));
        g_string_free(dw, TRUE);
    }
    g_strfreev(teile);

    return ok;
}

static void taetig_kante_fuellen(const TaetigZeile *z, SondGraphEdge *edge) {
    for (guint i = 0; i < T_ANZAHL; i++) {
        gchar *t = i >= T_VON ? datum_iso(z->e[i], z->alt[i]) : eingabe(z->e[i]);

        if (z->en != NULL) {
            gchar *jetzt = eingabe(z->e[i]);
            gboolean gleich = strcmp(jetzt, z->alt[i]) == 0;

            g_free(jetzt);
            if (gleich) {
                g_free(t);
                continue;
            }
        }
        if (i == T_TELEFON || i == T_FAX) {
            GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);

            durchwahlen_lesen(t, liste);
            if (liste->len == 0)
                sond_graph_edge_remove_property(edge, T_KEYS[i]);
            else
                sond_graph_edge_set_property(edge, T_KEYS[i], (const gchar**)liste->pdata, liste->len);
            g_ptr_array_unref(liste);
        } else if (t[0] == '\0')
            sond_graph_edge_remove_property(edge, T_KEYS[i]);
        else
            sond_graph_edge_set_property_string(edge, T_KEYS[i], t);
        g_free(t);
    }
}

static gboolean taetig_speichern(Bearbeiten *b, const TaetigZeile *z, GError **error) {
    if (z->entfernen != NULL && gtk_check_button_get_active(GTK_CHECK_BUTTON(z->entfernen)))
        return sond_client_delete_edge(b->client, sond_graph_edge_get_id(z->en->edge), error);

    if (z->en != NULL) {
        gboolean anders = FALSE;

        for (guint i = 0; i < T_ANZAHL && !anders; i++) {
            gchar *t = eingabe(z->e[i]);

            anders = strcmp(t, z->alt[i]) != 0;
            g_free(t);
        }
        if (!anders)
            return TRUE;
        taetig_kante_fuellen(z, z->en->edge);

        return sond_client_save_edge(b->client, z->en->edge, error);
    }

    SondGraphEdge *edge = sond_graph_edge_new();

    sond_graph_edge_set_label(edge, "erreichbar über");
    sond_graph_edge_set_source_id(edge, b->id);
    sond_graph_edge_set_target_id(edge, z->arbeitgeber);
    taetig_kante_fuellen(z, edge);

    gboolean ok = sond_client_save_edge(b->client, edge, error);

    g_object_unref(edge);

    return ok;
}

/* Kante "Teil von" ersetzen, wenn sich der übergeordnete Kontakt geändert hat */
static gboolean oben_speichern(Bearbeiten *b, GError **error) {
    gboolean ok = TRUE;

    if (b->oben == b->oben_alt)
        return TRUE;

    for (guint i = 0; ok && i < b->kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(b->kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Teil von") == 0)
            ok = sond_client_delete_edge(b->client, sond_graph_edge_get_id(en->edge), error);
    }
    if (ok && b->oben > 0) {
        SondGraphEdge *edge = sond_graph_edge_new();

        sond_graph_edge_set_label(edge, "Teil von");
        sond_graph_edge_set_source_id(edge, b->id);
        sond_graph_edge_set_target_id(edge, b->oben);
        ok = sond_client_save_edge(b->client, edge, error);
        g_object_unref(edge);
    }

    return ok;
}

/* ========================================================================
 * Speichern
 * ======================================================================== */

/* Datumsfeld -> ISO ("" = leer), NULL bei Fehler; unveränderte Werte bleiben, wie sie sind */
static gchar* datum_iso(GtkWidget *entry, const gchar *alt_iso) {
    gchar *t = eingabe(entry);

    if (t[0] == '\0')
        return t;

    gchar *iso = kal_datum_zu_iso(t);

    if (iso == NULL && alt_iso != NULL && strcmp(t, alt_iso) == 0)
        return t;
    g_free(t);

    return iso;
}

/* Alle Eingaben prüfen, bevor etwas geschrieben wird; Fehlertext oder NULL */
static const gchar* pruefen(Bearbeiten *b) {
    const gchar *gegen = art_pruefen(b);

    if (gegen != NULL)
        return gegen;
    for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
        if (FELDER[i].datum) {
            gchar *iso = datum_iso(b->felder[i], b->felder_alt[i]);

            if (iso == NULL)
                return "Das Geburtsdatum ist kein Datum.";
            g_free(iso);
        }
        if (strcmp(FELDER[i].key, "name") == 0) {
            gchar *t = eingabe(b->felder[i]);
            gboolean leer = t[0] == '\0';

            g_free(t);
            if (leer)
                return "Der Name fehlt.";
        }
    }
    for (guint i = 0; i < b->nummern->len; i++) {
        const NummerZeile *z = g_ptr_array_index(b->nummern, i);
        gchar *t = eingabe(z->e_nummer);
        gchar *stamm = NULL;
        gchar *dw = NULL;
        gboolean ok = t[0] == '\0' || zeile_zerlegen(z, &stamm, &dw);

        g_free(t);
        g_free(stamm);
        g_free(dw);
        if (!ok)
            return "Eine Rufnummer ist keine Nummer mit Vorwahl.";
    }
    for (guint i = 0; i < b->taetig->len; i++) {
        const TaetigZeile *z = g_ptr_array_index(b->taetig, i);

        for (guint k = T_TELEFON; k <= T_FAX; k++) {
            gchar *t = eingabe(z->e[k]);
            gboolean ok = durchwahlen_lesen(t, NULL);

            g_free(t);
            if (!ok)
                return "Eine Durchwahl besteht nur aus Ziffern (mehrere mit Komma).";
        }
        for (guint k = T_VON; k <= T_BIS; k++) {
            gchar *iso = datum_iso(z->e[k], z->alt[k]);

            if (iso == NULL)
                return "Ein Datum bei \"Erreichbar über\" ist kein Datum.";
            g_free(iso);
        }
    }
    for (guint i = 0; i < b->anschriften->len; i++) {
        const AnschriftZeile *z = g_ptr_array_index(b->anschriften, i);

        if (wird_entfernt(z))
            continue;

        for (guint k = K_VON; k <= K_BIS; k++) {
            gchar *iso = datum_iso(z->k[k], z->alt_k[k]);

            if (iso == NULL)
                return "Ein Datum bei den Anschriften ist kein Datum.";
            g_free(iso);
        }

        gchar *strasse = eingabe(z->e[A_STRASSE]);
        gchar *ort = eingabe(z->e[A_ORT]);
        gchar *pf = eingabe(z->e[A_PF_NR]);
        gboolean leer = strasse[0] == '\0' && ort[0] == '\0' && pf[0] == '\0';

        g_free(strasse);
        g_free(ort);
        g_free(pf);
        if (leer && (z->en == NULL || knoten_geaendert(z)))
            return "Eine Anschrift braucht mindestens Straße, Ort oder Postfach.";
        if (z->en == NULL || !knoten_geaendert(z))
            continue;

        guint wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dd_aenderung));

        if (wahl == 0)
            return "Bitte bei der geänderten Anschrift \"Berichtigung\" oder \"Umzug\" wählen.";
        if (wahl == 2) {
            gchar *ab = datum_iso(z->e_umzug, NULL);
            gchar *heute = kal_heute_iso();
            gboolean ok = ab != NULL && ab[0] != '\0' && strcmp(ab, heute) <= 0;

            g_free(ab);
            g_free(heute);
            if (!ok)
                return "Der Umzug braucht ein Datum, das nicht in der Zukunft liegt.";
        }
    }

    return NULL;
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
    if (wert[0] == '\0')
        sond_graph_node_remove_property(node, key);
    else
        sond_graph_node_set_property_string(node, key, wert);
}

/* Geänderte Angaben in den Knoten übernehmen; FALSE, wenn nichts geändert ist */
static gboolean angaben_uebernehmen(Bearbeiten *b) {
    gboolean geaendert = FALSE;

    for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
        gchar *t = eingabe(b->felder[i]);

        if (strcmp(t, b->felder_alt[i]) != 0) {
            geaendert = TRUE;
            if (FELDER[i].datum) {
                gchar *iso = datum_iso(b->felder[i], b->felder_alt[i]);

                setzen(b->node, FELDER[i].key, iso);
                g_free(iso);
            } else if (FELDER[i].mehrfach) {
                gchar **teile = g_strsplit_set(t, ",;", -1);
                GPtrArray *werte = g_ptr_array_new();

                for (guint k = 0; teile[k] != NULL; k++) {
                    if (g_strstrip(teile[k])[0] != '\0')
                        g_ptr_array_add(werte, teile[k]);
                }
                if (werte->len == 0)
                    sond_graph_node_remove_property(b->node, FELDER[i].key);
                else
                    sond_graph_node_set_property(b->node, FELDER[i].key, (const gchar**)werte->pdata, werte->len);
                g_ptr_array_unref(werte);
                g_strfreev(teile);
            } else
                setzen(b->node, FELDER[i].key, t);
        }
        g_free(t);
    }

    if (gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_art)) != b->art_alt) {
        geaendert = TRUE;
        setzen(b->node, "art", art_von(b));
    }

    GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(b->notiz));
    GtkTextIter anfang, ende;

    gtk_text_buffer_get_bounds(puffer, &anfang, &ende);

    gchar *notiz = gtk_text_buffer_get_text(puffer, &anfang, &ende, FALSE);

    if (strcmp(notiz, b->notiz_alt) != 0) {
        geaendert = TRUE;
        setzen(b->node, "notiz", notiz);
    }
    g_free(notiz);

    return geaendert;
}

/* ID des ersten Knotens @label mit genau diesem Wert, 0 wenn keiner, -1 bei Fehler */
static gint64 rufnummer_knoten(Bearbeiten *b, const gchar *stamm, GError **error) {
    SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();

    c->label = g_strdup("Rufnummer");
    c->limit = 5;
    sond_graph_node_search_criteria_add_property_filter(c, "nummer", stamm);

    GPtrArray *nodes = sond_client_search_nodes(b->client, c, error);

    sond_graph_node_search_criteria_free(c);
    if (nodes == NULL)
        return -1;

    gint64 id = nodes->len > 0 ? sond_graph_node_get_id(g_ptr_array_index(nodes, 0)) : 0;

    g_ptr_array_unref(nodes);
    if (id > 0)
        return id;

    SondGraphNode *neu = sond_graph_node_new();

    sond_graph_node_set_label(neu, "Rufnummer");
    sond_graph_node_set_property_string(neu, "nummer", stamm);
    id = sond_client_save_node(b->client, neu, error) ? sond_graph_node_get_id(neu) : -1;
    g_object_unref(neu);

    return id;
}

typedef struct {
    GPtrArray *durchwahlen[G_N_ELEMENTS(VERWENDUNGEN)];
    GPtrArray *bemerkungen[G_N_ELEMENTS(VERWENDUNGEN)];  /* parallel, "" = keine */
} Stamm;

static void stamm_free(gpointer data) {
    Stamm *s = data;

    for (guint v = 0; v < G_N_ELEMENTS(VERWENDUNGEN); v++) {
        g_ptr_array_unref(s->durchwahlen[v]);
        g_ptr_array_unref(s->bemerkungen[v]);
    }
    g_free(s);
}

/* Eigenschaften der Kante "Rufnummer" in der Form des Imports */
static void kante_fuellen(SondGraphEdge *edge, const Stamm *s) {
    GPtrArray *props = g_ptr_array_new_with_free_func((GDestroyNotify)sond_graph_property_free);

    for (guint v = 0; v < G_N_ELEMENTS(VERWENDUNGEN); v++) {
        GPtrArray *dw = s->durchwahlen[v];

        if (dw->len == 0)
            continue;

        SondGraphProperty *p = sond_graph_property_new(VERWENDUNGEN[v], (const gchar**)dw->pdata, dw->len);
        GPtrArray *bem = g_ptr_array_new_with_free_func(g_free);

        for (guint i = 0; i < dw->len; i++) {
            const gchar *t = g_ptr_array_index(s->bemerkungen[v], i);
            const gchar *d = g_ptr_array_index(dw, i);

            if (t[0] != '\0')
                g_ptr_array_add(bem, dw->len > 1 && d[0] != '\0' ? g_strdup_printf("%s: %s", d, t) : g_strdup(t));
        }
        if (bem->len > 0)
            sond_graph_property_add_subproperty(p,
                    sond_graph_property_new("bemerkung", (const gchar**)bem->pdata, bem->len));
        g_ptr_array_unref(bem);
        g_ptr_array_add(props, p);
    }
    sond_graph_edge_set_properties(edge, props);
    g_ptr_array_unref(props);
}

static gboolean nummern_speichern(Bearbeiten *b, GError **error) {
    gchar *signatur = nummern_signatur(b);
    gboolean gleich = strcmp(signatur, b->nummern_alt) == 0;

    g_free(signatur);
    if (gleich)
        return TRUE;

    GHashTable *staemme = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, stamm_free);
    gboolean ok = TRUE;

    for (guint i = 0; i < b->nummern->len; i++) {
        const NummerZeile *z = g_ptr_array_index(b->nummern, i);
        gchar *t = eingabe(z->e_nummer);
        gboolean leer = t[0] == '\0';
        gchar *stamm = NULL;
        gchar *dw = NULL;
        guint v = MIN(gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dd)), G_N_ELEMENTS(VERWENDUNGEN) - 1);

        g_free(t);
        if (leer || !zeile_zerlegen(z, &stamm, &dw))
            continue;

        Stamm *s = g_hash_table_lookup(staemme, stamm);

        if (s == NULL) {
            s = g_new0(Stamm, 1);
            for (guint k = 0; k < G_N_ELEMENTS(VERWENDUNGEN); k++) {
                s->durchwahlen[k] = g_ptr_array_new_with_free_func(g_free);
                s->bemerkungen[k] = g_ptr_array_new_with_free_func(g_free);
            }
            g_hash_table_insert(staemme, g_strdup(stamm), s);
        }
        g_ptr_array_add(s->durchwahlen[v], dw);
        g_ptr_array_add(s->bemerkungen[v], eingabe(z->e_bemerkung));
        g_free(stamm);
    }

    /* vorhandene Kanten ändern oder löschen */
    for (guint i = 0; ok && i < b->kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(b->kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0)
            continue;

        gchar *stamm = kontakt_wert(en->node, "nummer");
        Stamm *s = g_hash_table_lookup(staemme, stamm);

        if (s == NULL)
            ok = sond_client_delete_edge(b->client, sond_graph_edge_get_id(en->edge), error);
        else {
            kante_fuellen(en->edge, s);
            ok = sond_client_save_edge(b->client, en->edge, error);
            g_hash_table_remove(staemme, stamm);
        }
        g_free(stamm);
    }

    /* was übrig ist, sind neue Stämme */
    GHashTableIter iter;
    gpointer stamm, s;

    g_hash_table_iter_init(&iter, staemme);
    while (ok && g_hash_table_iter_next(&iter, &stamm, &s)) {
        gint64 knoten = rufnummer_knoten(b, stamm, error);

        if (knoten < 0) {
            ok = FALSE;
            break;
        }

        SondGraphEdge *edge = sond_graph_edge_new();

        sond_graph_edge_set_label(edge, "Rufnummer");
        sond_graph_edge_set_source_id(edge, b->id);
        sond_graph_edge_set_target_id(edge, knoten);
        kante_fuellen(edge, s);
        ok = sond_client_save_edge(b->client, edge, error);
        g_object_unref(edge);
    }
    g_hash_table_unref(staemme);

    return ok;
}

/* Eingaben der Anschrift in den Knoten */
static void anschrift_uebernehmen(const AnschriftZeile *z, SondGraphNode *node) {
    static const gchar *keys[] = { "strasse", "plz", "ort", "land" };
    gchar *t[A_KNOTEN];

    for (guint i = 0; i < A_KNOTEN; i++)
        t[i] = eingabe(z->e[i]);
    for (guint i = 0; i < G_N_ELEMENTS(keys); i++)
        setzen(node, keys[i], t[i]);
    if (t[A_PF_NR][0] == '\0')
        sond_graph_node_remove_property(node, "postfach");
    else {
        const gchar *pf[] = { t[A_PF_NR], t[A_PF_PLZ], t[A_PF_ORT] };

        sond_graph_node_set_property(node, "postfach", pf, 3);
    }
    for (guint i = 0; i < A_KNOTEN; i++)
        g_free(t[i]);
}

/* Zum Vergleichen: Groß/klein egal, bei der Straße auch "Str.", Leerzeichen und Bindestriche */
static gchar* vergleichsform(const gchar *text, gboolean strasse) {
    g_autofree gchar *klein = g_utf8_casefold(text, -1);
    GString *s = g_string_new(klein);

    if (strasse) {
        g_string_replace(s, "strasse", "str", 0);
        g_string_replace(s, ".", "", 0);
        g_string_replace(s, " ", "", 0);
        g_string_replace(s, "-", "", 0);
    }

    return g_string_free(s, FALSE);
}

static gboolean gleiche_anschrift(SondGraphNode *a, SondGraphNode *b) {
    static const gchar *keys[] = { "strasse", "plz", "ort", "land", "postfach" };
    gboolean gleich = TRUE;

    for (guint i = 0; i < G_N_ELEMENTS(keys) && gleich; i++) {
        GPtrArray *x = sond_graph_node_get_property(a, keys[i]);
        GPtrArray *y = sond_graph_node_get_property(b, keys[i]);
        guint nx = x != NULL ? x->len : 0;
        guint ny = y != NULL ? y->len : 0;

        gleich = nx == ny;
        for (guint k = 0; gleich && k < nx; k++) {
            gchar *u = vergleichsform(g_ptr_array_index(x, k), i == 0);
            gchar *v = vergleichsform(g_ptr_array_index(y, k), i == 0);

            gleich = strcmp(u, v) == 0;
            g_free(u);
            g_free(v);
        }
        if (x != NULL)
            g_ptr_array_unref(x);
        if (y != NULL)
            g_ptr_array_unref(y);
    }

    return gleich;
}

/* Die Anschrift der Zeile: vorhandene mitbenutzen, sonst anlegen; ID oder -1 */
static gint64 anschrift_knoten(Bearbeiten *b, const AnschriftZeile *z, GError **error) {
    SondGraphNode *neu = sond_graph_node_new();
    SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();
    gint64 id = 0;

    sond_graph_node_set_label(neu, "Anschrift");
    anschrift_uebernehmen(z, neu);

    g_autofree gchar *plz = sond_graph_node_get_property_string(neu, "plz");
    g_autofree gchar *ort = sond_graph_node_get_property_string(neu, "ort");
    g_autofree gchar *strasse = sond_graph_node_get_property_string(neu, "strasse");

    c->label = g_strdup("Anschrift");
    c->limit = 0;
    if (plz != NULL && strchr(plz, '*') == NULL)
        sond_graph_node_search_criteria_add_property_filter(c, "plz", plz);
    /* mit '*' sucht der Server ohne Rücksicht auf Groß/klein */
    if (ort != NULL) {
        g_autofree gchar *muster = g_strconcat(ort, "*", NULL);

        sond_graph_node_search_criteria_add_property_filter(c, "ort", muster);
    } else if (plz == NULL && strasse != NULL) {
        g_autofree gchar *muster = g_strdup_printf("%.*s*", (int)(g_utf8_offset_to_pointer(strasse,
                MIN(g_utf8_strlen(strasse, -1), 3)) - strasse), strasse);

        sond_graph_node_search_criteria_add_property_filter(c, "strasse", muster);
    }

    GPtrArray *nodes = sond_client_search_nodes(b->client, c, error);

    sond_graph_node_search_criteria_free(c);
    if (nodes == NULL) {
        g_object_unref(neu);

        return -1;
    }
    for (guint i = 0; i < nodes->len && id == 0; i++) {
        SondGraphNode *n = g_ptr_array_index(nodes, i);

        if (gleiche_anschrift(n, neu))
            id = sond_graph_node_get_id(n);
    }
    g_ptr_array_unref(nodes);
    if (id == 0)
        id = sond_client_save_node(b->client, neu, error) ? sond_graph_node_get_id(neu) : -1;
    g_object_unref(neu);

    return id;
}

/* Art, Zimmer, ab, bis an die Kante */
static void anschrift_kante(const AnschriftZeile *z, SondGraphEdge *edge) {
    for (guint i = 0; i < K_ANZAHL; i++) {
        gchar *wert = i >= K_VON ? datum_iso(z->k[i], z->alt_k[i]) : eingabe(z->k[i]);

        if (wert[0] == '\0')
            sond_graph_edge_remove_property(edge, K_KEYS[i]);
        else
            sond_graph_edge_set_property_string(edge, K_KEYS[i], wert);
        g_free(wert);
    }
}

static gboolean neue_anschrift_kante(Bearbeiten *b, const AnschriftZeile *z, gint64 anschrift_id,
        const gchar *ab, GError **error) {
    SondGraphEdge *edge = sond_graph_edge_new();

    sond_graph_edge_set_label(edge, "Anschrift");
    sond_graph_edge_set_source_id(edge, b->id);
    sond_graph_edge_set_target_id(edge, anschrift_id);
    anschrift_kante(z, edge);
    if (ab != NULL) {
        sond_graph_edge_set_property_string(edge, "von", ab);
        sond_graph_edge_remove_property(edge, "bis");
    }

    gboolean ok = sond_client_save_edge(b->client, edge, error);

    g_object_unref(edge);

    return ok;
}

/* Laufende Akten, in denen die alte Anschrift ausdrücklich gewählt ist, auf die neue umstellen */
static gboolean akten_umstellen(Bearbeiten *b, gint64 alt, gint64 neu, GError **error) {
    GPtrArray *kanten = sond_client_load_edges(b->client, b->id, "Beteiligter", TRUE, error);
    gchar *alt_text = g_strdup_printf("%" G_GINT64_FORMAT, alt);
    gchar *neu_text = g_strdup_printf("%" G_GINT64_FORMAT, neu);
    gboolean ok = kanten != NULL;

    for (guint i = 0; ok && i < kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
        gchar *gewaehlt = kontakt_kante_wert(en->edge, "anschrift");
        gchar *bis = kontakt_wert(en->node, "bis");

        if (strcmp(gewaehlt, alt_text) == 0 && bis[0] == '\0') {
            sond_graph_edge_set_property_string(en->edge, "anschrift", neu_text);
            ok = sond_client_save_edge(b->client, en->edge, error);
        }
        g_free(gewaehlt);
        g_free(bis);
    }
    if (kanten != NULL)
        g_ptr_array_unref(kanten);
    g_free(alt_text);
    g_free(neu_text);

    return ok;
}

static gboolean ist_berichtigung(const AnschriftZeile *z) {
    return z->en != NULL && !wird_entfernt(z) && knoten_geaendert(z) &&
            gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dd_aenderung)) == 1;
}

/* Verbindung zur Anschrift löschen, die Wahl in Akten aufheben und eine sonst unbenutzte Anschrift löschen */
static gboolean anschrift_entfernen(Bearbeiten *b, const AnschriftZeile *z, GError **error) {
    gint64 alt = sond_graph_node_get_id(z->en->node);
    gboolean noch_da = FALSE;       /* derselbe Kontakt hat die Anschrift ein zweites Mal */

    if (!sond_client_delete_edge(b->client, sond_graph_edge_get_id(z->en->edge), error))
        return FALSE;

    for (guint i = 0; i < b->anschriften->len; i++) {
        const AnschriftZeile *andere = g_ptr_array_index(b->anschriften, i);

        noch_da = noch_da || (andere != z && andere->en != NULL && !wird_entfernt(andere)
                && sond_graph_node_get_id(andere->en->node) == alt);
    }

    if (!noch_da) {
        GPtrArray *akten = sond_client_load_edges(b->client, b->id, "Beteiligter", TRUE, error);
        g_autofree gchar *alt_text = g_strdup_printf("%" G_GINT64_FORMAT, alt);
        gboolean ok = akten != NULL;

        for (guint i = 0; ok && i < akten->len; i++) {
            SondClientEdgeNode *en = g_ptr_array_index(akten, i);
            g_autofree gchar *gewaehlt = kontakt_kante_wert(en->edge, "anschrift");

            if (strcmp(gewaehlt, alt_text) != 0)
                continue;
            sond_graph_edge_remove_property(en->edge, "anschrift");
            ok = sond_client_save_edge(b->client, en->edge, error);
        }
        if (akten != NULL)
            g_ptr_array_unref(akten);
        if (!ok)
            return FALSE;
    }

    GPtrArray *nutzer = sond_client_load_edges(b->client, alt, "Anschrift", TRUE, error);

    if (nutzer == NULL)
        return FALSE;

    gboolean frei = nutzer->len == 0;

    g_ptr_array_unref(nutzer);
    if (!frei)
        return TRUE;

    /* bearbeitet sie gerade jemand, bleibt sie stehen */
    if (!sond_client_lock_node(b->client, alt, LOCK_GRUND, NULL))
        return TRUE;

    gboolean ok = sond_client_delete_node(b->client, z->en->node, error);

    sond_client_unlock_node(b->client, alt, NULL);

    return ok;
}

static gboolean anschrift_speichern(Bearbeiten *b, const AnschriftZeile *z, GError **error) {
    if (z->en == NULL) {
        gint64 id = anschrift_knoten(b, z, error);

        return id > 0 && neue_anschrift_kante(b, z, id, NULL, error);
    }

    if (wird_entfernt(z))
        return anschrift_entfernen(b, z, error);

    gint64 alt = sond_graph_node_get_id(z->en->node);

    if (knoten_geaendert(z) && gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dd_aenderung)) == 2) {
        gint64 neu = anschrift_knoten(b, z, error);

        if (neu <= 0)
            return FALSE;
        if (neu != alt) {
            gchar *ab = datum_iso(z->e_umzug, NULL);
            gboolean ok;

            /* alte Anschrift endet, ihre übrigen Angaben bleiben */
            sond_graph_edge_set_property_string(z->en->edge, "bis", ab);
            ok = sond_client_save_edge(b->client, z->en->edge, error) &&
                    neue_anschrift_kante(b, z, neu, ab, error) && akten_umstellen(b, alt, neu, error);
            g_free(ab);

            return ok;
        }
    }

    if (ist_berichtigung(z)) {
        /* die Sperre auf der Anschrift steht schon (speichern) */
        SondGraphNode *node = sond_client_load_node(b->client, alt, error);

        if (node == NULL)
            return FALSE;
        anschrift_uebernehmen(z, node);

        gboolean ok = sond_client_save_node(b->client, node, error);

        g_object_unref(node);
        if (!ok)
            return FALSE;
    }

    if (kante_geaendert(z)) {
        anschrift_kante(z, z->en->edge);

        return sond_client_save_edge(b->client, z->en->edge, error);
    }

    return TRUE;
}

static void on_speichern_clicked(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;
    const gchar *fehlt = pruefen(b);
    GError *error = NULL;
    gboolean ok = TRUE;

    if (fehlt != NULL) {
        meldung(b->fenster, fehlt);

        return;
    }

    /* erst alle zu berichtigenden Anschriften sperren, dann schreiben */
    GArray *gesperrt = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; ok && i < b->anschriften->len; i++) {
        const AnschriftZeile *z = g_ptr_array_index(b->anschriften, i);

        if (!ist_berichtigung(z))
            continue;

        gint64 id = sond_graph_node_get_id(z->en->node);

        ok = sond_client_lock_node(b->client, id, LOCK_GRUND, &error);
        if (ok)
            g_array_append_val(gesperrt, id);
    }

    gboolean geschrieben = FALSE;
    guint vorher = sond_client_get_aenderungen(b->client);

    if (ok) {
        if (b->id == 0) {
            angaben_uebernehmen(b);
            ok = sond_client_save_node(b->client, b->node, &error);
            if (ok) {
                b->id = sond_graph_node_get_id(b->node);
                /* wie beim Bearbeiten: scheitert gleich etwas, geht es unter Sperre weiter */
                ok = sond_client_lock_node(b->client, b->id, LOCK_GRUND, &error);
            }
        } else if (angaben_uebernehmen(b))
            ok = sond_client_save_node(b->client, b->node, &error);
        if (ok)
            ok = nummern_speichern(b, &error);
        for (guint i = 0; ok && i < b->anschriften->len; i++)
            ok = anschrift_speichern(b, g_ptr_array_index(b->anschriften, i), &error);
        for (guint i = 0; ok && i < b->taetig->len; i++)
            ok = taetig_speichern(b, g_ptr_array_index(b->taetig, i), &error);
        if (ok)
            ok = oben_speichern(b, &error);
    }

    geschrieben = sond_client_get_aenderungen(b->client) != vorher;
    for (guint i = 0; i < gesperrt->len; i++)
        sond_client_unlock_node(b->client, g_array_index(gesperrt, gint64, i), NULL);
    g_array_unref(gesperrt);

    if (!ok) {
        gchar *grund = kal_fehlertext(error);
        gchar *text = geschrieben ? g_strdup_printf("Es wurde nur ein Teil gespeichert: %s\n\nBitte das Fenster "
                "schließen und den Kontakt neu öffnen.", grund)
                : g_strdup_printf("Nicht gespeichert: %s", grund);

        meldung(b->fenster, text);
        if (geschrieben)
            gtk_widget_set_sensitive(b->btn_speichern, FALSE);
        g_free(text);
        g_free(grund);
        g_clear_error(&error);

        return;
    }

    void (*fertig)(gpointer) = b->fertig;
    KontaktGewaehlt angelegt = b->angelegt;
    gpointer daten = b->user_data;
    gint64 id = b->id;
    g_autofree gchar *voll = NULL;

    if (angelegt != NULL) {
        g_autofree gchar *titel = kontakt_wert(b->node, "titel");
        g_autofree gchar *vorname = kontakt_wert(b->node, "vorname");
        g_autofree gchar *name = kontakt_wert(b->node, "name");
        GString *s = g_string_new(NULL);

        kontakt_teil_anhaengen(s, " ", titel);
        kontakt_teil_anhaengen(s, " ", vorname);
        kontakt_teil_anhaengen(s, " ", name);
        voll = g_string_free(s, FALSE);
    }

    gtk_window_destroy(b->fenster);     /* gibt b frei und die Sperre zurück */
    if (angelegt != NULL)
        angelegt(id, voll, daten);
    else if (fertig != NULL)
        fertig(daten);
}

/* ========================================================================
 * Fenster
 * ======================================================================== */

static void on_abbrechen_clicked(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;

    gtk_window_destroy(b->fenster);
}

static void on_destroy(GtkWidget *widget, gpointer user_data) {
    Bearbeiten *b = user_data;

    if (b->id > 0)
        sond_client_unlock_node(b->client, b->id, NULL);
    if (b->art_alt != 0)
        g_object_unref(b->dd_art);
    for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
        g_free(b->felder_alt[i]);
    g_free(b->notiz_alt);
    g_free(b->nummern_alt);
    g_ptr_array_unref(b->nummern);
    g_ptr_array_unref(b->anschriften);
    g_ptr_array_unref(b->taetig);
    g_ptr_array_unref(b->kanten);
    g_object_unref(b->node);
    g_object_unref(b->client);
    g_free(b);
}

static void angaben_bauen(Bearbeiten *b, GtkWidget *box) {
    GtkWidget *grid = gtk_grid_new();

    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gchar *art = kontakt_wert(b->node, "art");

    b->dd_art = gtk_drop_down_new_from_strings(ART_NAMEN);
    guint wahl = 0;

    for (guint i = 1; i < G_N_ELEMENTS(ART_KUERZEL); i++) {
        if (strcmp(art, ART_KUERZEL[i]) == 0)
            wahl = i;
    }
    g_free(art);
    if (b->id > 0)
        b->art_alt = wahl;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(b->dd_art), wahl);
    gtk_widget_set_sensitive(b->dd_art, !b->art_fest);
    gtk_widget_set_halign(b->dd_art, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), beschriftung("Art"), 0, 0, 1, 1);
    if (b->art_alt == 0)
        gtk_grid_attach(GTK_GRID(grid), b->dd_art, 1, 0, 1, 1);
    else {
        /* einmal festgelegt, ändert sich die Art nicht mehr */
        GtkWidget *fest = gtk_label_new(ART_NAMEN[b->art_alt]);

        gtk_label_set_xalign(GTK_LABEL(fest), 0.0f);
        gtk_grid_attach(GTK_GRID(grid), fest, 1, 0, 1, 1);
        g_object_ref_sink(b->dd_art);   /* nicht sichtbar, trägt nur die Auswahl */
    }

    for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
        GPtrArray *werte = sond_graph_node_get_property(b->node, FELDER[i].key);
        GString *s = g_string_new(NULL);

        for (guint k = 0; werte != NULL && k < werte->len; k++) {
            kontakt_teil_anhaengen(s, ", ", g_ptr_array_index(werte, k));
            if (!FELDER[i].mehrfach)
                break;
        }
        b->felder[i] = FELDER[i].datum ? datum_neu(s->str) : entry_neu(s->str, 40);
        b->felder_alt[i] = eingabe(b->felder[i]);
        gtk_widget_set_hexpand(b->felder[i], !FELDER[i].datum);
        gtk_widget_set_halign(b->felder[i], FELDER[i].datum ? GTK_ALIGN_START : GTK_ALIGN_FILL);
        b->felder_label[i] = beschriftung(FELDER[i].beschriftung);
        gtk_grid_attach(GTK_GRID(grid), b->felder_label[i], 0, i + 1, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), b->felder[i], 1, i + 1, 1, 1);
        g_string_free(s, TRUE);
        if (werte != NULL)
            g_ptr_array_unref(werte);
    }
    gtk_box_append(GTK_BOX(box), ueberschrift("Angaben"));
    gtk_box_append(GTK_BOX(box), grid);
}

/* b->client, id, node und kanten stehen */
static void fenster_bauen(Bearbeiten *b, GtkWindow *parent) {
    GtkWidget *aussen = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *knoepfe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
    GtkWidget *neu_nummer = gtk_button_new_with_label("Nummer hinzufügen");
    GtkWidget *neu_anschrift = gtk_button_new_with_label("Anschrift hinzufügen");
    GtkWidget *notiz_scroll = gtk_scrolled_window_new();

    b->nummern = g_ptr_array_new_with_free_func(nummer_zeile_free);
    b->anschriften = g_ptr_array_new_with_free_func(anschrift_zeile_free);
    b->taetig = g_ptr_array_new_with_free_func(taetig_zeile_free);
    b->fenster = GTK_WINDOW(gtk_window_new());
    gtk_window_set_title(b->fenster, b->id > 0 ? "Kontakt bearbeiten" : "Neuer Kontakt");
    gtk_window_set_default_size(b->fenster, 680, 720);
    gtk_window_set_transient_for(b->fenster, parent);
    gtk_window_set_modal(b->fenster, TRUE);
    gtk_window_set_destroy_with_parent(b->fenster, TRUE);

    angaben_bauen(b, box);

    gtk_box_append(GTK_BOX(box), ueberschrift("Rufnummern"));
    b->nummern_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), b->nummern_box);
    gtk_widget_set_halign(neu_nummer, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), neu_nummer);
    nummern_fuellen(b);
    b->nummern_alt = nummern_signatur(b);

    gtk_box_append(GTK_BOX(box), ueberschrift("Anschriften"));
    b->anschriften_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), b->anschriften_box);
    for (guint i = 0; i < b->kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(b->kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Anschrift") == 0)
            anschrift_anhaengen(b, en);
    }
    gtk_widget_set_halign(neu_anschrift, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), neu_anschrift);

    GtkWidget *neu_taetig = gtk_button_new_with_label("Weg hinzufügen");
    GtkWidget *oben_zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *oben_waehlen = gtk_button_new_with_label("Wählen");
    GtkWidget *oben_loesen = gtk_button_new_with_label("Lösen");

    b->taetig_abschnitt = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), b->taetig_abschnitt);
    gtk_box_append(GTK_BOX(b->taetig_abschnitt), ueberschrift("Erreichbar über"));
    b->taetig_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(b->taetig_abschnitt), b->taetig_box);
    for (guint i = 0; i < b->kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(b->kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "erreichbar über") == 0)
            taetig_anhaengen(b, en, sond_graph_node_get_id(en->node));
        else if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Teil von") == 0)
            b->oben = b->oben_alt = sond_graph_node_get_id(en->node);
    }
    gtk_widget_set_halign(neu_taetig, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(b->taetig_abschnitt), neu_taetig);
    b->neu_taetig = neu_taetig;

    b->oben_abschnitt = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), b->oben_abschnitt);
    gtk_box_append(GTK_BOX(b->oben_abschnitt), ueberschrift("Gehört zu (Teil einer Behörde oder Firma)"));
    b->oben_label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(b->oben_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(b->oben_label), TRUE);
    gtk_widget_set_hexpand(b->oben_label, TRUE);
    gtk_box_append(GTK_BOX(oben_zeile), b->oben_label);
    gtk_box_append(GTK_BOX(oben_zeile), oben_waehlen);
    gtk_box_append(GTK_BOX(oben_zeile), oben_loesen);
    gtk_box_append(GTK_BOX(b->oben_abschnitt), oben_zeile);
    b->oben_waehlen = oben_waehlen;
    oben_zeigen(b);
    art_anwenden(b);
    g_signal_connect(b->dd_art, "notify::selected", G_CALLBACK(on_art_gewaehlt), b);

    gtk_box_append(GTK_BOX(box), ueberschrift("Notiz"));
    b->notiz = gtk_text_view_new();
    b->notiz_alt = kontakt_wert(b->node, "notiz");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(b->notiz), GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(b->notiz)), b->notiz_alt, -1);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(notiz_scroll), b->notiz);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(notiz_scroll), 100);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(notiz_scroll), TRUE);
    gtk_box_append(GTK_BOX(box), notiz_scroll);

    gtk_widget_set_margin_end(box, 8);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
    gtk_widget_set_vexpand(scroll, TRUE);

    b->btn_speichern = gtk_button_new_with_label("Speichern");
    gtk_widget_add_css_class(b->btn_speichern, "suggested-action");
    gtk_widget_set_halign(knoepfe, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(knoepfe), abbrechen);
    gtk_box_append(GTK_BOX(knoepfe), b->btn_speichern);

    gtk_widget_set_margin_top(aussen, 12);
    gtk_widget_set_margin_bottom(aussen, 12);
    gtk_widget_set_margin_start(aussen, 12);
    gtk_widget_set_margin_end(aussen, 12);
    gtk_box_append(GTK_BOX(aussen), scroll);
    gtk_box_append(GTK_BOX(aussen), knoepfe);
    gtk_window_set_child(b->fenster, aussen);

    g_signal_connect(neu_taetig, "clicked", G_CALLBACK(on_taetig_neu), b);
    g_signal_connect(oben_waehlen, "clicked", G_CALLBACK(on_oben_waehlen), b);
    g_signal_connect(oben_loesen, "clicked", G_CALLBACK(on_oben_loesen), b);
    g_signal_connect(neu_nummer, "clicked", G_CALLBACK(on_nummer_neu), b);
    g_signal_connect(neu_anschrift, "clicked", G_CALLBACK(on_anschrift_neu), b);
    g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_abbrechen_clicked), b);
    g_signal_connect(b->btn_speichern, "clicked", G_CALLBACK(on_speichern_clicked), b);
    g_signal_connect(b->fenster, "destroy", G_CALLBACK(on_destroy), b);
    gtk_window_present(b->fenster);
}

void sond_kontakt_bearbeiten(GtkWindow *parent, SondClient *client, gint64 kontakt_id,
        void (*fertig)(gpointer user_data), gpointer user_data) {
    GError *error = NULL;
    gchar *von = NULL;
    SondGraphNode *node = NULL;
    GPtrArray *kanten = NULL;

    if (!sond_client_lock_node_ex(client, kontakt_id, LOCK_GRUND, &von, NULL, NULL, &error)) {
        gchar *text = (von != NULL && von[0] != '\0') ? g_strdup_printf("Wird gerade von %s bearbeitet.", von)
                : kal_fehlertext(error);

        meldung(parent, text);
        g_free(text);
        g_free(von);
        g_clear_error(&error);

        return;
    }
    g_free(von);

    node = sond_client_load_node(client, kontakt_id, &error);
    if (node != NULL)
        kanten = sond_client_load_edges(client, kontakt_id, NULL, FALSE, &error);
    if (kanten == NULL) {
        gchar *text = kal_fehlertext(error);

        meldung(parent, text);
        g_free(text);
        g_clear_error(&error);
        if (node != NULL)
            g_object_unref(node);
        sond_client_unlock_node(client, kontakt_id, NULL);

        return;
    }

    Bearbeiten *b = g_new0(Bearbeiten, 1);

    b->client = g_object_ref(client);
    b->id = kontakt_id;
    b->node = node;
    b->kanten = kanten;
    b->fertig = fertig;
    b->user_data = user_data;
    fenster_bauen(b, parent);
}

void sond_kontakt_anlegen(GtkWindow *parent, SondClient *client, const gchar *art, gboolean art_fest,
        const gchar *titel, const gchar *vorname, const gchar *name, KontaktGewaehlt angelegt,
        gpointer user_data) {
    Bearbeiten *b = g_new0(Bearbeiten, 1);
    const struct { const gchar *key, *wert; } vorgaben[] = { { "art", art }, { "titel", titel },
            { "vorname", vorname }, { "name", name } };

    b->client = g_object_ref(client);
    b->node = sond_graph_node_new();
    sond_graph_node_set_label(b->node, "Kontakt");
    for (guint i = 0; i < G_N_ELEMENTS(vorgaben); i++)
        if (vorgaben[i].wert != NULL && vorgaben[i].wert[0] != '\0')
            sond_graph_node_set_property_string(b->node, vorgaben[i].key, vorgaben[i].wert);
    b->kanten = g_ptr_array_new_with_free_func((GDestroyNotify) sond_client_edge_node_free);
    b->angelegt = angelegt;
    b->user_data = user_data;
    b->art_fest = art_fest;
    fenster_bauen(b, parent);
}
