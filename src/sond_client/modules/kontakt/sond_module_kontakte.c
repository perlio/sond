/*
 sond (sond_module_kontakte.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_kontakte.h"
#include "sond_kontakt_daten.h"
#include "sond_kontakt_fenster.h"
#include "sond_kontakt_nummer.h"
#include "sond_kontakt_bearbeiten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_db.h"

#include <string.h>

#define MAX_TREFFER 100
/* So viele Ziffern bleiben beim Kürzen einer Nummer mindestens stehen ("+49" und Vorwahl) */
#define MIN_STAMM 8

typedef struct {
    SondClient *client;
    GtkWidget *e_suche;
    GtkWidget *ueberschrift;
    GtkWidget *liste;
    GtkWidget *hinweis;
    GtkWidget *ansicht;
    guint warten;               /* Zeitschaltung bis zur Suche nach der letzten Eingabe */
} Kontakte;

typedef struct {
    SondGraphNode *node;
    gint64 id;
    guint rang;         /* 0 passt genau, 1 Zentrale/Anschluss, 2 gleicher Stamm */
    gchar *nummer;      /* (nullable) die gefundene Rufnummer */
} Treffer;

static void treffer_free(gpointer data) {
    Treffer *t = data;

    g_object_unref(t->node);
    g_free(t->nummer);
    g_free(t);
}

static void kontakte_free(gpointer data) {
    Kontakte *k = data;

    g_clear_handle_id(&k->warten, g_source_remove);
    g_object_unref(k->client);
    g_free(k);
}

/* Treffer aufnehmen; je Kontakt zählt der beste Rang */
static void treffer_merken(GPtrArray *treffer, SondGraphNode *node, guint rang, const gchar *nummer) {
    gint64 id = sond_graph_node_get_id(node);

    for (guint i = 0; i < treffer->len; i++) {
        Treffer *t = g_ptr_array_index(treffer, i);

        if (t->id != id)
            continue;
        if (rang < t->rang) {
            t->rang = rang;
            g_free(t->nummer);
            t->nummer = g_strdup(nummer);
        }

        return;
    }

    Treffer *t = g_new0(Treffer, 1);

    t->node = g_object_ref(node);
    t->id = id;
    t->rang = rang;
    t->nummer = g_strdup(nummer);
    g_ptr_array_add(treffer, t);
}

static GPtrArray* knoten_suchen(Kontakte *k, SondGraphNodeSearchCriteria *c, GError **error) {
    GPtrArray *nodes = sond_client_search_nodes(k->client, c, error);

    sond_graph_node_search_criteria_free(c);

    return nodes;
}

static SondGraphNodeSearchCriteria* kriterien(const gchar *label) {
    SondGraphNodeSearchCriteria *c = sond_graph_node_search_criteria_new();

    c->label = g_strdup(label);
    c->limit = MAX_TREFFER;

    return c;
}

static gboolean feld_passt(SondGraphNode *node, const gchar *key, const gchar *eingabe) {
    if (eingabe[0] == '\0')
        return TRUE;

    g_autofree gchar *wert = kontakt_wert(node, key);

    return kontakt_wortanfang(wert, eingabe);
}

/* Alle Knoten @label, deren @key die Eingabe irgendwo enthält */
static GPtrArray* enthaltende_suchen(Kontakte *k, const gchar *label, const gchar *key, const gchar *eingabe,
        GError **error) {
    g_autofree gchar *muster = g_strconcat("*", eingabe, "*", NULL);
    SondGraphNodeSearchCriteria *c = kriterien(label);

    c->limit = 0;       /* ausgesiebt wird erst hier */
    sond_graph_node_search_criteria_add_property_filter(c, key, muster);

    return knoten_suchen(k, c, error);
}

/* Kontakte mit einer Anschrift, deren Ort ein Wort mit diesem Anfang enthält */
static GPtrArray* kontakte_am_ort(Kontakte *k, const gchar *ort, GError **error) {
    g_autoptr(GPtrArray) anschriften = enthaltende_suchen(k, "Anschrift", "ort", ort, error);
    g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    if (anschriften == NULL)
        return NULL;
    for (guint i = 0; i < anschriften->len; i++) {
        SondGraphNode *a = g_ptr_array_index(anschriften, i);

        if (feld_passt(a, "ort", ort)) {
            gint64 id = sond_graph_node_get_id(a);

            g_array_append_val(ids, id);
        }
    }

    GPtrArray *kontakte = g_ptr_array_new_with_free_func(g_object_unref);

    for (guint ab = 0; ab < ids->len; ab += 1000) {
        g_autoptr(GPtrArray) kanten = sond_client_load_edges_multi(k->client,
                (const gint64*)ids->data + ab, MIN(ids->len - ab, 1000), "Anschrift", TRUE, error);

        if (kanten == NULL) {
            g_ptr_array_unref(kontakte);

            return NULL;
        }
        for (guint i = 0; i < kanten->len; i++) {
            const SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

            g_ptr_array_add(kontakte, g_object_ref(en->node));
        }
    }

    return kontakte;
}

/* Name, Vorname und Ort der Anschrift, soweit angegeben, müssen alle passen (je am Anfang eines Worts) */
static gboolean text_suchen(Kontakte *k, const gchar *name, const gchar *vorname, const gchar *ort,
        GPtrArray *treffer, GError **error) {
    g_autoptr(GPtrArray) nodes = NULL;

    if (ort[0] != '\0')
        nodes = kontakte_am_ort(k, ort, error);
    else if (name[0] != '\0')
        nodes = enthaltende_suchen(k, "Kontakt", "name", name, error);
    else
        nodes = enthaltende_suchen(k, "Kontakt", "vorname", vorname, error);
    if (nodes == NULL)
        return FALSE;

    for (guint i = 0; i < nodes->len; i++) {
        SondGraphNode *n = g_ptr_array_index(nodes, i);

        if (feld_passt(n, "name", name) && feld_passt(n, "vorname", vorname))
            treffer_merken(treffer, n, 0, NULL);
    }

    return TRUE;
}

/* Rufnummer-Knoten, deren Nummer @muster entspricht, ohne Dubletten anhängen */
static gboolean nummern_suchen(Kontakte *k, const gchar *muster, GPtrArray *nummern, GError **error) {
    SondGraphNodeSearchCriteria *c = kriterien("Rufnummer");

    sond_graph_node_search_criteria_add_property_filter(c, "nummer", muster);

    GPtrArray *nodes = knoten_suchen(k, c, error);

    if (nodes == NULL)
        return FALSE;
    for (guint i = 0; i < nodes->len; i++)
        g_ptr_array_add(nummern, g_object_ref(g_ptr_array_index(nodes, i)));
    g_ptr_array_unref(nodes);

    return TRUE;
}

/* Kontakte an den Rufnummern; @voll ist die gesuchte Nummer oder NULL (nur ein Teil eingegeben).
 * Mit @dw_anfang zählen nur Anschlüsse mit Durchwahl, die so beginnt ("" = jede). */
static gboolean anschluesse_aufnehmen(Kontakte *k, GPtrArray *nummern, const gchar *voll, const gchar *dw_anfang,
        GPtrArray *treffer, GError **error) {
    static const gchar *verwendungen[] = { "telefon", "fax", "mobil" };
    g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < nummern->len && i < MAX_TREFFER; i++) {
        gint64 id = sond_graph_node_get_id(g_ptr_array_index(nummern, i));

        g_array_append_val(ids, id);
    }
    if (ids->len == 0)
        return TRUE;

    g_autoptr(GPtrArray) kanten = sond_client_load_edges_multi(k->client, (const gint64*)ids->data, ids->len,
            "Rufnummer", TRUE, error);

    if (kanten == NULL)
        return FALSE;

    for (guint i = 0; i < kanten->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
        gint64 ziel = sond_graph_edge_get_target_id(en->edge);
        g_autofree gchar *stamm = NULL;

        for (guint n = 0; n < nummern->len; n++) {
            SondGraphNode *nummer = g_ptr_array_index(nummern, n);

            if (sond_graph_node_get_id(nummer) == ziel)
                stamm = kontakt_wert(nummer, "nummer");
        }
        if (stamm == NULL || stamm[0] == '\0')
            continue;

        for (guint v = 0; v < G_N_ELEMENTS(verwendungen); v++) {
            GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, verwendungen[v]);

            if (durchwahlen == NULL)
                continue;
            for (guint d = 0; d < durchwahlen->len; d++) {
                const gchar *dw = g_ptr_array_index(durchwahlen, d);

                if (dw_anfang != NULL && (dw[0] == '\0' || !g_str_has_prefix(dw, dw_anfang)))
                    continue;

                g_autofree gchar *ganz = g_strconcat(stamm, dw, NULL);
                g_autofree gchar *anzeige = kontakt_nummer_text(stamm, dw);
                guint rang = 2;

                if (voll == NULL || strcmp(ganz, voll) == 0)
                    rang = 0;
                else if (dw[0] == '\0' || strcmp(dw, "0") == 0)
                    rang = 1;
                treffer_merken(treffer, en->node, rang, anzeige);
            }
            g_ptr_array_unref(durchwahlen);
        }
    }

    return TRUE;
}

/* Personen, deren Durchwahl beim Arbeitgeber (Kante "erreichbar über") zur Nummer passt */
static gboolean durchwahlen_aufnehmen(Kontakte *k, GPtrArray *nummern, const gchar *voll, const gchar *dw_anfang,
        GPtrArray *treffer, GError **error) {
    static const gchar *verwendungen[] = { "telefon", "fax" };

    for (guint n = 0; n < nummern->len; n++) {
        SondGraphNode *nummer = g_ptr_array_index(nummern, n);
        g_autofree gchar *stamm = kontakt_wert(nummer, "nummer");
        gint64 id = sond_graph_node_get_id(nummer);

        if (stamm[0] == '\0' || (voll != NULL && (!g_str_has_prefix(voll, stamm) || voll[strlen(stamm)] == '\0')))
            continue;

        const gchar *rest = voll != NULL ? voll + strlen(stamm) : dw_anfang;
        g_autoptr(GPtrArray) inhaber = sond_client_load_edges(k->client, id, "Rufnummer", TRUE, error);

        if (inhaber == NULL)
            return FALSE;

        g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));

        for (guint i = 0; i < inhaber->len && i < MAX_TREFFER; i++) {
            const SondClientEdgeNode *en = g_ptr_array_index(inhaber, i);
            gint64 kontakt = sond_graph_node_get_id(en->node);

            g_array_append_val(ids, kontakt);
        }
        if (ids->len == 0)
            continue;

        g_autoptr(GPtrArray) taetig = sond_client_load_edges_multi(k->client, (const gint64*)ids->data,
                ids->len, "erreichbar über", TRUE, error);

        if (taetig == NULL)
            return FALSE;
        for (guint i = 0; i < taetig->len; i++) {
            const SondClientEdgeNode *en = g_ptr_array_index(taetig, i);

            if (!kontakt_kante_aktiv(en->edge))
                continue;
            for (guint v = 0; v < G_N_ELEMENTS(verwendungen); v++) {
                GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, verwendungen[v]);

                if (durchwahlen == NULL)
                    continue;
                for (guint d = 0; d < durchwahlen->len; d++) {
                    const gchar *dw = g_ptr_array_index(durchwahlen, d);

                    if (voll != NULL ? strcmp(dw, rest) != 0 : !g_str_has_prefix(dw, rest))
                        continue;

                    g_autofree gchar *anzeige = kontakt_nummer_text(stamm, dw);

                    treffer_merken(treffer, en->node, 0, anzeige);
                }
                g_ptr_array_unref(durchwahlen);
            }
        }
    }

    return TRUE;
}

static gchar* ziffern_aus(const gchar *text, gssize len) {
    GString *s = g_string_new(NULL);

    for (const gchar *p = text; *p != '\0' && (len < 0 || p - text < len); p++)
        if (g_ascii_isdigit(*p))
            g_string_append_c(s, *p);

    return g_string_free(s, FALSE);
}

/* Rückwärtssuche. Mit Vorwahl wird die Nummer auch hinten gekürzt, weil am Knoten nur der Stamm der
 * Nebenstellenanlage steht. Ohne Vorwahl heißt "702-" bzw. "702-12": Stamm endet auf 702 (Durchwahl
 * beginnt mit 12); ohne Strich genügt ein Teil der Nummer. */
static gboolean nummer_suchen(Kontakte *k, const gchar *text, GPtrArray *treffer, GError **error) {
    g_autoptr(GPtrArray) nummern = g_ptr_array_new_with_free_func(g_object_unref);
    g_autofree gchar *stamm = NULL;
    g_autofree gchar *dw = NULL;
    g_autofree gchar *voll = NULL;
    g_autofree gchar *dw_anfang = NULL;
    const gchar *strich = strrchr(text, '-');

    if (kontakt_nummer_zerlegen(text, &stamm, &dw)) {
        voll = g_strconcat(stamm, dw, NULL);

        g_autofree gchar *anfang = g_strconcat(voll, "*", NULL);

        if (!nummern_suchen(k, anfang, nummern, error))
            return FALSE;
        for (gsize len = strlen(voll) - 1; len >= MIN_STAMM; len--) {
            g_autofree gchar *kurz = g_strndup(voll, len);

            if (!nummern_suchen(k, kurz, nummern, error))
                return FALSE;
        }
    } else if (strich != NULL && text[0] != '0' && text[0] != '+') {
        g_autofree gchar *ende = ziffern_aus(text, strich - text);
        g_autofree gchar *muster = g_strconcat("*", ende, NULL);

        dw_anfang = ziffern_aus(strich + 1, -1);
        if (strlen(ende) < 2)
            return TRUE;
        if (!nummern_suchen(k, muster, nummern, error))
            return FALSE;
    } else {
        g_autofree gchar *ziffern = ziffern_aus(text, -1);
        g_autofree gchar *muster = g_strconcat("*", ziffern, "*", NULL);

        if (strlen(ziffern) < 3)
            return TRUE;
        if (!nummern_suchen(k, muster, nummern, error))
            return FALSE;
    }

    if (!anschluesse_aufnehmen(k, nummern, voll, dw_anfang, treffer, error))
        return FALSE;
    if (voll == NULL && (dw_anfang == NULL || dw_anfang[0] == '\0'))
        return TRUE;

    return durchwahlen_aufnehmen(k, nummern, voll, dw_anfang, treffer, error);
}

static gint treffer_vergleichen(gconstpointer a, gconstpointer b) {
    const Treffer *x = *(Treffer* const*)a;
    const Treffer *y = *(Treffer* const*)b;

    return (gint)x->rang - (gint)y->rang;
}

static GtkWidget* zeile_label(const gchar *text, gboolean blass) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    if (blass)
        gtk_widget_add_css_class(label, "dim-label");

    return label;
}

/* Je Treffer: Name mit Behörde, darunter Anschrift und Rufnummer */
static gboolean treffer_zeigen(Kontakte *k, GPtrArray *treffer, GError **error) {
    KontaktUmfeld *u = kontakt_umfeld_new();
    g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));
    guint anzahl = MIN(treffer->len, MAX_TREFFER);

    for (guint i = 0; i < anzahl; i++) {
        const Treffer *t = g_ptr_array_index(treffer, i);

        g_array_append_val(ids, t->id);
        kontakt_umfeld_merken(u, t->node);
    }
    if (ids->len > 0 && !kontakt_umfeld_laden(u, k->client, ids, error)) {
        kontakt_umfeld_free(u);

        return FALSE;
    }

    for (guint i = 0; i < anzahl; i++) {
        const Treffer *t = g_ptr_array_index(treffer, i);
        g_autoptr(GArray) kette = kontakt_kette(u, t->id);
        g_autofree gchar *name = kontakt_name(u, kette);
        g_autoptr(GPtrArray) anschriften = kontakt_anschriften(u, kette, 0);
        g_autofree gchar *nummer = g_strdup(t->nummer);
        g_autoptr(GString) unten = g_string_new(NULL);
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

        if (nummer == NULL) {
            g_autoptr(GPtrArray) telefon = kontakt_nummern(u, kette, "telefon");

            if (telefon->len > 0)
                nummer = g_strdup(g_ptr_array_index(telefon, 0));
        }
        /* je Erreichbarkeit eine Zeile, die Rufnummer hinter der ersten */
        for (guint z = 0; z < anschriften->len; z++) {
            kontakt_teil_anhaengen(unten, "\n", g_ptr_array_index(anschriften, z));
            if (z == 0 && nummer != NULL)
                kontakt_teil_anhaengen(unten, " · ", nummer);
        }
        if (anschriften->len == 0 && nummer != NULL)
            g_string_append(unten, nummer);
        gtk_box_append(GTK_BOX(box), zeile_label(name, FALSE));
        gtk_box_append(GTK_BOX(box), zeile_label(unten->str, TRUE));
        gtk_widget_set_margin_start(box, 6);
        gtk_widget_set_margin_end(box, 6);
        g_object_set_data(G_OBJECT(box), "kontakt", GSIZE_TO_POINTER((gsize)t->id));
        gtk_list_box_append(GTK_LIST_BOX(k->liste), box);
    }
    kontakt_umfeld_free(u);

    return TRUE;
}

/* Nur die Treffer behalten, die auch in @erlaubt stehen */
static void schnitt(GPtrArray *treffer, GPtrArray *erlaubt) {
    for (guint i = treffer->len; i > 0; i--) {
        const Treffer *t = g_ptr_array_index(treffer, i - 1);
        gboolean da = FALSE;

        for (guint j = 0; j < erlaubt->len && !da; j++)
            da = ((const Treffer*)g_ptr_array_index(erlaubt, j))->id == t->id;
        if (!da)
            g_ptr_array_remove_index(treffer, i - 1);
    }
}

/* nur Ziffern und Trennzeichen: eine Rufnummer */
static gboolean ist_nummer(const gchar *text) {
    guint ziffern = 0;

    for (const gchar *p = text; *p != '\0'; p++) {
        if (g_ascii_isdigit(*p))
            ziffern++;
        else if (strchr("+-/() ", *p) == NULL)
            return FALSE;
    }

    return ziffern >= 3;
}

/* jedes Wort muss zu Name, Vorname oder Ort passen (je am Anfang eines Worts) */
static gboolean worte_suchen(Kontakte *k, const gchar *text, GPtrArray *treffer, GError **error) {
    g_auto(GStrv) worte = g_strsplit_set(text, " ,", -1);
    gboolean erstes = TRUE;

    for (guint i = 0; worte[i] != NULL; i++) {
        if (worte[i][0] == '\0')
            continue;

        g_autoptr(GPtrArray) passend = g_ptr_array_new_with_free_func(treffer_free);

        if (!text_suchen(k, worte[i], "", "", passend, error)
                || !text_suchen(k, "", worte[i], "", passend, error)
                || !text_suchen(k, "", "", worte[i], passend, error))
            return FALSE;
        if (erstes)
            for (guint j = 0; j < passend->len; j++) {
                const Treffer *t = g_ptr_array_index(passend, j);

                treffer_merken(treffer, t->node, t->rang, NULL);
            }
        else
            schnitt(treffer, passend);
        erstes = FALSE;
    }

    return TRUE;
}

/* ohne Eingabe: die zuletzt gezeigten; gelöschte fallen heraus */
static gboolean zuletzt_suchen(Kontakte *k, GPtrArray *treffer) {
    g_autoptr(GArray) ids = sond_kontakt_zuletzt();

    for (guint i = 0; i < ids->len; i++) {
        SondGraphNode *n = sond_client_load_node(k->client, g_array_index(ids, gint64, i), NULL);

        if (n == NULL)
            continue;
        if (g_strcmp0(sond_graph_node_get_label(n), "Kontakt") == 0)
            treffer_merken(treffer, n, 0, NULL);
        g_object_unref(n);
    }

    return TRUE;
}

static void liste_fuellen(Kontakte *k) {
    g_autofree gchar *text = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(k->e_suche))));
    g_autoptr(GPtrArray) treffer = g_ptr_array_new_with_free_func(treffer_free);
    gboolean suche = g_utf8_strlen(text, -1) >= 2;
    GError *error = NULL;
    gboolean ok = TRUE;

    g_clear_handle_id(&k->warten, g_source_remove);
    gtk_list_box_remove_all(GTK_LIST_BOX(k->liste));
    gtk_label_set_text(GTK_LABEL(k->hinweis), "");
    gtk_label_set_text(GTK_LABEL(k->ueberschrift), suche ? "Treffer" : "Zuletzt geöffnet");
    if (!sond_client_login(k->client, NULL))
        return;

    if (!suche)
        ok = zuletzt_suchen(k, treffer);
    else if (ist_nummer(text))
        ok = nummer_suchen(k, text, treffer, &error);
    else
        ok = worte_suchen(k, text, treffer, &error);

    if (ok) {
        if (suche)
            g_ptr_array_sort(treffer, treffer_vergleichen);
        ok = treffer_zeigen(k, treffer, &error);
    }

    if (!ok) {
        g_autofree gchar *grund = kal_fehlertext(error);

        gtk_label_set_text(GTK_LABEL(k->hinweis), grund);
        g_clear_error(&error);
    } else if (suche && treffer->len == 0)
        gtk_label_set_text(GTK_LABEL(k->hinweis), "Kein Treffer");
    else if (treffer->len >= MAX_TREFFER)
        gtk_label_set_text(GTK_LABEL(k->hinweis), "Nur die ersten Treffer – bitte genauer suchen");
}

static gboolean on_gewartet(gpointer user_data) {
    Kontakte *k = user_data;

    k->warten = 0;
    liste_fuellen(k);

    return G_SOURCE_REMOVE;
}

static void on_eingabe(GtkEditable *editable, gpointer user_data) {
    Kontakte *k = user_data;

    g_clear_handle_id(&k->warten, g_source_remove);
    k->warten = g_timeout_add(300, on_gewartet, k);
}

static void on_enter(GtkWidget *widget, gpointer user_data) {
    liste_fuellen(user_data);
}

static void kontakt_zeigen(gint64 id, gpointer user_data) {
    Kontakte *k = user_data;

    sond_kontakt_ansicht_zeigen(k->ansicht, id);
}

static void on_treffer(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
    GtkWidget *box = gtk_list_box_row_get_child(row);

    kontakt_zeigen((gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(box), "kontakt")), user_data);
}

static void on_geaendert(gpointer user_data) {
    liste_fuellen(user_data);
}

static void on_angelegt(gint64 kontakt_id, const gchar *name, gpointer user_data) {
    kontakt_zeigen(kontakt_id, user_data);
    liste_fuellen(user_data);
}

/* die Eingabe ist vorbelegt als "Name" oder "Name, Vorname", eine Rufnummer nicht */
static void on_neu_clicked(GtkButton *button, gpointer user_data) {
    Kontakte *k = user_data;
    GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(button));
    g_autofree gchar *text = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(k->e_suche))));
    g_auto(GStrv) teile = g_strsplit(ist_nummer(text) ? "" : text, ",", 2);
    const gchar *name = teile[0] != NULL ? g_strstrip(teile[0]) : "";
    const gchar *vorname = teile[0] != NULL && teile[1] != NULL ? g_strstrip(teile[1]) : "";

    sond_kontakt_anlegen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, k->client, "", FALSE, "",
            vorname, name, on_angelegt, k);
}

/* beim Anzeigen der Seite: inzwischen kann anderswo ein Kontakt geöffnet worden sein */
static void on_sichtbar(GtkWidget *box, gpointer user_data) {
    liste_fuellen(user_data);
}

void sond_module_kontakte_focus_entry(GtkWidget *modul) {
    Kontakte *k = g_object_get_data(G_OBJECT(modul), "kontakte");

    gtk_widget_grab_focus(k->e_suche);
}

GtkWidget* sond_module_kontakte_new(SondClient *client) {
    Kontakte *k = g_new0(Kontakte, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *teilung = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    GtkWidget *links = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *rahmen = gtk_frame_new(NULL);
    GtkWidget *neu = gtk_button_new_with_label("Neuer Kontakt …");
    GtkWidget *scroll = gtk_scrolled_window_new();

    k->client = g_object_ref(client);
    g_object_set_data_full(G_OBJECT(box), "kontakte", k, kontakte_free);

    k->e_suche = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(k->e_suche), "Name, Vorname, Ort oder Rufnummer");
    gtk_widget_set_hexpand(k->e_suche, TRUE);
    gtk_box_append(GTK_BOX(zeile), k->e_suche);
    gtk_box_append(GTK_BOX(zeile), neu);
    gtk_box_append(GTK_BOX(box), zeile);

    k->ueberschrift = gtk_label_new("Zuletzt geöffnet");
    gtk_label_set_xalign(GTK_LABEL(k->ueberschrift), 0.0f);
    gtk_widget_add_css_class(k->ueberschrift, "heading");
    gtk_box_append(GTK_BOX(links), k->ueberschrift);
    k->liste = gtk_list_box_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), k->liste);
    gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(links), scroll);
    k->hinweis = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(k->hinweis), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(k->hinweis), TRUE);
    gtk_box_append(GTK_BOX(links), k->hinweis);

    k->ansicht = sond_kontakt_ansicht_new(client, kontakt_zeigen, on_geaendert, k);
    gtk_frame_set_child(GTK_FRAME(rahmen), k->ansicht);
    gtk_paned_set_start_child(GTK_PANED(teilung), links);
    gtk_paned_set_end_child(GTK_PANED(teilung), rahmen);
    gtk_paned_set_position(GTK_PANED(teilung), 360);
    gtk_paned_set_resize_start_child(GTK_PANED(teilung), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(teilung), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(teilung), FALSE);
    gtk_widget_set_vexpand(teilung, TRUE);
    gtk_box_append(GTK_BOX(box), teilung);

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);

    g_signal_connect(k->e_suche, "changed", G_CALLBACK(on_eingabe), k);
    g_signal_connect(k->e_suche, "activate", G_CALLBACK(on_enter), k);
    g_signal_connect(k->liste, "row-activated", G_CALLBACK(on_treffer), k);
    g_signal_connect(neu, "clicked", G_CALLBACK(on_neu_clicked), k);
    g_signal_connect(box, "map", G_CALLBACK(on_sichtbar), k);

    return box;
}
