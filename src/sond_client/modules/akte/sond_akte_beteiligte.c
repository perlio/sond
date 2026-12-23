/*
 sond (sond_akte_beteiligte.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akte_beteiligte.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"

#include <string.h>

/* So viele Stufen "Teil von" werden verfolgt (Einheit -> Behörde -> Träger) */
#define MAX_STUFEN 3

#define BREITE_ROLLE 24
#define BREITE_NAME 40
#define BREITE_TELEFON 18

/* Geladenes Umfeld der Kontakte einer Akte */
typedef struct {
    GHashTable *kontakte;       /* ID -> SondGraphNode* */
    GHashTable *kanten;         /* Quell-ID -> GPtrArray von SondClientEdgeNode* */
    GPtrArray *antworten;       /* hält die SondClientEdgeNode am Leben */
} Umfeld;

/* ========================================================================
 * Laden
 * ======================================================================== */

static void merken(GHashTable *kontakte, SondGraphNode *node) {
    gint64 id = sond_graph_node_get_id(node);

    if (!g_hash_table_contains(kontakte, &id)) {
        gint64 *schluessel = g_new(gint64, 1);

        *schluessel = id;
        g_hash_table_insert(kontakte, schluessel, g_object_ref(node));
    }
}

static GPtrArray* kanten_von(const Umfeld *u, gint64 id) {
    return g_hash_table_lookup(u->kanten, &id);
}

/* Ausgehende Kanten der Kontakte @ids laden, dann die der übergeordneten */
static gboolean umfeld_laden(Umfeld *u, SondClient *client, GArray *ids, GError **error) {
    GHashTable *geladen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);

    for (guint stufe = 0; stufe < MAX_STUFEN && ids->len > 0; stufe++) {
        GArray *eltern = g_array_new(FALSE, FALSE, sizeof(gint64));
        GPtrArray *antwort = sond_client_load_edges_multi(client, (const gint64*)ids->data,
                MIN(ids->len, 1000), NULL, FALSE, error);

        if (antwort == NULL) {
            g_array_unref(eltern);
            g_hash_table_unref(geladen);

            return FALSE;
        }
        g_ptr_array_add(u->antworten, antwort);
        for (guint i = 0; i < ids->len; i++) {
            gint64 *schluessel = g_new(gint64, 1);

            *schluessel = g_array_index(ids, gint64, i);
            g_hash_table_add(geladen, schluessel);
        }
        for (guint i = 0; i < antwort->len; i++) {
            SondClientEdgeNode *en = g_ptr_array_index(antwort, i);
            gint64 quelle = sond_graph_edge_get_source_id(en->edge);
            GPtrArray *liste = kanten_von(u, quelle);

            if (liste == NULL) {
                gint64 *schluessel = g_new(gint64, 1);

                *schluessel = quelle;
                liste = g_ptr_array_new();
                g_hash_table_insert(u->kanten, schluessel, liste);
            }
            g_ptr_array_add(liste, en);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Teil von") == 0) {
                gint64 ziel = sond_graph_node_get_id(en->node);

                merken(u->kontakte, en->node);
                if (!g_hash_table_contains(geladen, &ziel))
                    g_array_append_val(eltern, ziel);
            }
        }
        g_array_set_size(ids, 0);
        g_array_append_vals(ids, eltern->data, eltern->len);
        g_array_unref(eltern);
    }
    g_hash_table_unref(geladen);

    return TRUE;
}

/* Der Kontakt und seine übergeordneten Kontakte, er selbst zuerst */
static GArray* kette(const Umfeld *u, gint64 id) {
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    while (id > 0 && ids->len < MAX_STUFEN) {
        GPtrArray *kanten = kanten_von(u, id);
        gint64 oben = 0;

        g_array_append_val(ids, id);
        for (guint i = 0; kanten != NULL && i < kanten->len && oben == 0; i++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Teil von") == 0)
                oben = sond_graph_node_get_id(en->node);
        }
        id = oben;
    }

    return ids;
}

/* ========================================================================
 * Texte
 * ======================================================================== */

static gchar* knoten_wert(SondGraphNode *node, const gchar *key) {
    gchar *wert = node != NULL ? sond_graph_node_get_property_string(node, key) : NULL;

    return wert != NULL ? wert : g_strdup("");
}

static gchar* kante_wert(SondGraphEdge *edge, const gchar *key) {
    gchar *wert = sond_graph_edge_get_property_string(edge, key);

    return wert != NULL ? wert : g_strdup("");
}

static void teil_anhaengen(GString *s, const gchar *trenner, const gchar *teil) {
    if (teil == NULL || teil[0] == '\0')
        return;
    if (s->len > 0)
        g_string_append(s, trenner);
    g_string_append(s, teil);
}

/* Einheiten mit dem übergeordneten Kontakt voran ("Amtsgericht Köln, Grundbuchamt"), Personen mit
 * Titel, Vorname und Name */
static gchar* name_text(const Umfeld *u, GArray *ids) {
    GString *s = g_string_new(NULL);

    for (gint i = (gint)ids->len - 1; i >= 0; i--) {
        SondGraphNode *n = g_hash_table_lookup(u->kontakte, &g_array_index(ids, gint64, i));
        const gchar *keys[] = { "titel", "vorname", "adelspraedikat", "name" };
        GString *einer = g_string_new(NULL);

        for (guint k = 0; k < G_N_ELEMENTS(keys); k++) {
            gchar *wert = knoten_wert(n, keys[k]);

            teil_anhaengen(einer, " ", wert);
            g_free(wert);
        }
        teil_anhaengen(s, ", ", einer->str);
        g_string_free(einer, TRUE);
    }

    return g_string_free(s, FALSE);
}

static gchar* anschrift_text(SondGraphNode *anschrift) {
    gchar *strasse = knoten_wert(anschrift, "strasse");
    gchar *plz = knoten_wert(anschrift, "plz");
    gchar *ort = knoten_wert(anschrift, "ort");
    gchar *land = knoten_wert(anschrift, "land");
    GPtrArray *postfach = anschrift != NULL ? sond_graph_node_get_property(anschrift, "postfach") : NULL;
    GString *s = g_string_new(strasse);
    GString *stadt = g_string_new(plz);

    teil_anhaengen(stadt, " ", ort);
    if (strasse[0] == '\0' && postfach != NULL && postfach->len >= 1) {
        g_string_printf(s, "Postfach %s", (gchar*)g_ptr_array_index(postfach, 0));
        if (postfach->len >= 3) {
            g_string_printf(stadt, "%s %s", (gchar*)g_ptr_array_index(postfach, 1),
                    (gchar*)g_ptr_array_index(postfach, 2));
            g_strstrip(stadt->str);
            stadt->len = strlen(stadt->str);
        }
    }
    teil_anhaengen(s, ", ", stadt->str);
    teil_anhaengen(s, ", ", land);

    if (postfach != NULL)
        g_ptr_array_unref(postfach);
    g_string_free(stadt, TRUE);
    g_free(strasse);
    g_free(plz);
    g_free(ort);
    g_free(land);

    return g_string_free(s, FALSE);
}

/* Die an der Akte festgelegte Anschrift (@wunsch), sonst die erste gültige des Kontakts, sonst die
 * der übergeordneten */
static SondGraphNode* anschrift_suchen(const Umfeld *u, GArray *ids, gint64 wunsch) {
    gchar *heute = kal_heute_iso();
    SondGraphNode *erste = NULL;
    SondGraphNode *gewuenscht = NULL;

    for (guint i = 0; i < ids->len && gewuenscht == NULL; i++) {
        GPtrArray *kanten = kanten_von(u, g_array_index(ids, gint64, i));

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Anschrift") != 0)
                continue;
            if (sond_graph_node_get_id(en->node) == wunsch) {
                gewuenscht = en->node;
                break;
            }

            gchar *bis = kante_wert(en->edge, "bis");

            if (erste == NULL && (bis[0] == '\0' || strcmp(bis, heute) > 0))
                erste = en->node;
            g_free(bis);
        }
    }
    g_free(heute);

    return gewuenscht != NULL ? gewuenscht : erste;
}

/* "+49228702" und Durchwahl "0" -> "0228702-0" */
static gchar* nummer_text(const gchar *stamm, const gchar *durchwahl) {
    gboolean inland = g_str_has_prefix(stamm, "+49");

    return g_strdup_printf("%s%s%s%s", inland ? "0" : "", inland ? stamm + 3 : stamm,
            durchwahl[0] != '\0' ? "-" : "", durchwahl);
}

/* Alle Nummern einer Verwendung ("telefon", "fax", "mobil"): die des Kontakts, sonst die des ersten
 * übergeordneten, der welche hat */
static GPtrArray* nummern(const Umfeld *u, GArray *ids, const gchar *verwendung) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);

    for (guint i = 0; i < ids->len && liste->len == 0; i++) {
        GPtrArray *kanten = kanten_von(u, g_array_index(ids, gint64, i));

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0)
                continue;

            GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, verwendung);

            if (durchwahlen == NULL)
                continue;

            gchar *stamm = knoten_wert(en->node, "nummer");

            for (guint d = 0; stamm[0] != '\0' && d < durchwahlen->len; d++)
                g_ptr_array_add(liste, nummer_text(stamm, g_ptr_array_index(durchwahlen, d)));
            g_free(stamm);
            g_ptr_array_unref(durchwahlen);
        }
    }

    return liste;
}

static gchar* email_text(const Umfeld *u, GArray *ids) {
    for (guint i = 0; i < ids->len; i++) {
        SondGraphNode *n = g_hash_table_lookup(u->kontakte, &g_array_index(ids, gint64, i));
        GPtrArray *werte = n != NULL ? sond_graph_node_get_property(n, "email") : NULL;

        if (werte == NULL)
            continue;

        GString *s = g_string_new(NULL);

        for (guint k = 0; k < werte->len; k++)
            teil_anhaengen(s, ", ", g_ptr_array_index(werte, k));
        g_ptr_array_unref(werte);
        if (s->len > 0)
            return g_string_free(s, FALSE);
        g_string_free(s, TRUE);
    }

    return g_strdup("");
}

/* ========================================================================
 * Anzeige
 * ======================================================================== */

typedef struct {
    gint rang;
    gchar *rolle;
    gchar *name;
    gchar *anschrift;
    gchar *telefon;
    gchar *tooltip;
} Zeile;

static void zeile_free(gpointer data) {
    Zeile *z = data;

    g_free(z->rolle);
    g_free(z->name);
    g_free(z->anschrift);
    g_free(z->telefon);
    g_free(z->tooltip);
    g_free(z);
}

/* Mandanten, Gegner, deren Bevollmächtigte, Versicherung, Behörden und Gerichte, ohne Rolle */
static gint rang(const gchar *rolle) {
    static const gchar *vorne[] = { "Mandant", "Gegner", "gegnerischer Bevollmächtigter",
            "Rechtsschutzversicherung" };

    for (guint i = 0; i < G_N_ELEMENTS(vorne); i++) {
        if (strcmp(rolle, vorne[i]) == 0)
            return (gint)i;
    }

    return rolle[0] != '\0' ? G_N_ELEMENTS(vorne) : G_N_ELEMENTS(vorne) + 1;
}

static gint zeile_vergleich(gconstpointer a, gconstpointer b) {
    const Zeile *x = *(Zeile* const*)a;
    const Zeile *y = *(Zeile* const*)b;
    gint cmp = x->rang - y->rang;

    if (cmp == 0)
        cmp = g_utf8_collate(x->rolle, y->rolle);

    return cmp != 0 ? cmp : g_utf8_collate(x->name, y->name);
}

static void tooltip_zeile(GString *tip, const gchar *kopf, const gchar *text) {
    if (text == NULL || text[0] == '\0')
        return;
    if (tip->len > 0)
        g_string_append_c(tip, '\n');
    if (kopf != NULL)
        g_string_append_printf(tip, "%s: ", kopf);
    g_string_append(tip, text);
}

static Zeile* zeile_neu(const Umfeld *u, const SondClientEdgeNode *beteiligt) {
    Zeile *z = g_new0(Zeile, 1);
    GArray *ids = kette(u, sond_graph_node_get_id(beteiligt->node));
    gchar *rolle = kante_wert(beteiligt->edge, "rolle");
    gchar *instanz = kante_wert(beteiligt->edge, "instanz");
    gchar *wunsch = kante_wert(beteiligt->edge, "anschrift");
    GString *tip = g_string_new(NULL);
    static const gchar *kanten_felder[][2] = { { "betreff1", NULL }, { "betreff2", NULL }, { "betreff3", NULL },
            { "vermerk", "Vermerk" }, { "zusatzzeile", "Zusatz" } };
    static const gchar *verwendungen[][2] = { { "telefon", "Telefon" }, { "mobil", "Mobil" }, { "fax", "Fax" } };

    z->rang = rang(rolle);
    z->rolle = instanz[0] != '\0' ? g_strdup_printf("%s, %s. Instanz", rolle, instanz) : g_strdup(rolle);
    z->name = name_text(u, ids);
    z->anschrift = anschrift_text(anschrift_suchen(u, ids, g_ascii_strtoll(wunsch, NULL, 10)));

    tooltip_zeile(tip, NULL, z->name);
    for (guint i = 0; i < G_N_ELEMENTS(kanten_felder); i++) {
        gchar *wert = kante_wert(beteiligt->edge, kanten_felder[i][0]);

        tooltip_zeile(tip, kanten_felder[i][1], wert);
        g_free(wert);
    }
    for (guint i = 0; i < G_N_ELEMENTS(verwendungen); i++) {
        GPtrArray *liste = nummern(u, ids, verwendungen[i][0]);
        GString *alle = g_string_new(NULL);

        for (guint k = 0; k < liste->len; k++)
            teil_anhaengen(alle, ", ", g_ptr_array_index(liste, k));
        tooltip_zeile(tip, verwendungen[i][1], alle->str);
        /* in der Spalte: die erste Telefonnummer, ohne eine solche die erste Mobilnummer */
        if (z->telefon == NULL && i < 2 && liste->len > 0)
            z->telefon = g_strdup(g_ptr_array_index(liste, 0));
        g_string_free(alle, TRUE);
        g_ptr_array_unref(liste);
    }

    gchar *email = email_text(u, ids);
    gchar *notiz = knoten_wert(beteiligt->node, "notiz");

    tooltip_zeile(tip, "E-Mail", email);
    tooltip_zeile(tip, "Notiz", notiz);
    z->tooltip = g_string_free(tip, FALSE);
    if (z->telefon == NULL)
        z->telefon = g_strdup("");

    g_free(email);
    g_free(notiz);
    g_free(rolle);
    g_free(instanz);
    g_free(wunsch);
    g_array_unref(ids);

    return z;
}

static GtkWidget* feld(const gchar *text, gint zeichen, gboolean dehnen) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(label, dehnen);

    return label;
}

static void hinweis(GtkWidget *liste, const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_margin_start(label, 6);
    gtk_widget_add_css_class(label, "dim-label");
    gtk_list_box_append(GTK_LIST_BOX(liste), label);
}

static void zeile_anhaengen(GtkWidget *liste, const Zeile *z) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *mitte = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *anschrift = feld(z->anschrift, BREITE_NAME, TRUE);

    gtk_box_append(GTK_BOX(box), feld(z->rolle, BREITE_ROLLE, FALSE));
    gtk_box_append(GTK_BOX(mitte), feld(z->name, BREITE_NAME, TRUE));
    gtk_widget_add_css_class(anschrift, "dim-label");
    gtk_box_append(GTK_BOX(mitte), anschrift);
    gtk_widget_set_hexpand(mitte, TRUE);
    gtk_box_append(GTK_BOX(box), mitte);
    gtk_box_append(GTK_BOX(box), feld(z->telefon, BREITE_TELEFON, FALSE));
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_widget_set_margin_top(box, 3);
    gtk_widget_set_margin_bottom(box, 3);
    gtk_widget_set_tooltip_text(box, z->tooltip);
    gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

GtkWidget* sond_akte_beteiligte_new(void) {
    GtkWidget *liste = gtk_list_box_new();

    gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_NONE);

    return liste;
}

void sond_akte_beteiligte_laden(GtkWidget *liste, SondClient *client, gint64 akte_id) {
    GError *error = NULL;
    Umfeld u = { NULL, NULL, NULL };

    gtk_list_box_remove_all(GTK_LIST_BOX(liste));
    if (akte_id <= 0)
        return;

    GPtrArray *beteiligte = sond_client_load_edges(client, akte_id, "Beteiligter", FALSE, &error);

    if (beteiligte == NULL) {
        hinweis(liste, "Beteiligte konnten nicht geladen werden.");
        g_clear_error(&error);

        return;
    }
    if (beteiligte->len == 0) {
        hinweis(liste, "Keine Beteiligten");
        g_ptr_array_unref(beteiligte);

        return;
    }

    u.kontakte = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
    u.kanten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
    u.antworten = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);

    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < beteiligte->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
        gint64 id = sond_graph_node_get_id(en->node);

        if (!g_hash_table_contains(u.kontakte, &id))
            g_array_append_val(ids, id);
        merken(u.kontakte, en->node);
    }

    if (!umfeld_laden(&u, client, ids, &error)) {
        /* Namen stehen trotzdem in der Liste, nur ohne Anschrift und Nummern */
        hinweis(liste, "Anschriften und Nummern konnten nicht geladen werden.");
        g_clear_error(&error);
    }

    GPtrArray *zeilen = g_ptr_array_new_with_free_func(zeile_free);

    for (guint i = 0; i < beteiligte->len; i++)
        g_ptr_array_add(zeilen, zeile_neu(&u, g_ptr_array_index(beteiligte, i)));
    g_ptr_array_sort(zeilen, zeile_vergleich);
    for (guint i = 0; i < zeilen->len; i++)
        zeile_anhaengen(liste, g_ptr_array_index(zeilen, i));

    g_ptr_array_unref(zeilen);
    g_array_unref(ids);
    g_hash_table_unref(u.kanten);
    g_hash_table_unref(u.kontakte);
    g_ptr_array_unref(u.antworten);
    g_ptr_array_unref(beteiligte);
}
