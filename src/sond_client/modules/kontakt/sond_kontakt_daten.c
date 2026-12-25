/*
 sond (sond_kontakt_daten.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"

#include <string.h>

struct _KontaktUmfeld {
    GHashTable *kontakte;       /* ID -> SondGraphNode* */
    GHashTable *kanten;         /* Quell-ID -> GPtrArray von SondClientEdgeNode* */
    GPtrArray *antworten;       /* hält die SondClientEdgeNode am Leben */
};

/* ========================================================================
 * Laden
 * ======================================================================== */

static void hash_merken(GHashTable *kontakte, SondGraphNode *node) {
    gint64 id = sond_graph_node_get_id(node);

    if (!g_hash_table_contains(kontakte, &id)) {
        gint64 *schluessel = g_new(gint64, 1);

        *schluessel = id;
        g_hash_table_insert(kontakte, schluessel, g_object_ref(node));
    }
}

gboolean kontakt_wortanfang(const gchar *wert, const gchar *eingabe) {
    g_autofree gchar *text = g_utf8_casefold(wert != NULL ? wert : "", -1);
    g_autofree gchar *such = g_utf8_casefold(eingabe, -1);

    if (strchr(such, '*') != NULL) {
        g_autofree gchar *muster = g_strconcat(such, "*", NULL);

        return g_pattern_match_simple(muster, text);
    }

    for (const gchar *p = strstr(text, such); p != NULL; p = strstr(g_utf8_next_char(p), such)) {
        if (p == text || !g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(p))))
            return TRUE;
        if (*p == '\0')
            break;
    }

    return FALSE;
}

KontaktUmfeld* kontakt_umfeld_new(void) {
    KontaktUmfeld *u = g_new0(KontaktUmfeld, 1);

    u->kontakte = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
    u->kanten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
    u->antworten = g_ptr_array_new_with_free_func((GDestroyNotify)g_ptr_array_unref);

    return u;
}

void kontakt_umfeld_free(KontaktUmfeld *u) {
    if (u == NULL)
        return;
    g_hash_table_unref(u->kanten);
    g_hash_table_unref(u->kontakte);
    g_ptr_array_unref(u->antworten);
    g_free(u);
}

void kontakt_umfeld_merken(KontaktUmfeld *u, SondGraphNode *node) {
    hash_merken(u->kontakte, node);
}

SondGraphNode* kontakt_knoten(const KontaktUmfeld *u, gint64 id) {
    return g_hash_table_lookup(u->kontakte, &id);
}

GPtrArray* kontakt_kanten(const KontaktUmfeld *u, gint64 id) {
    return g_hash_table_lookup(u->kanten, &id);
}

/* Ausgehende Kanten der Kontakte @ids laden, dann die der übergeordneten */
gboolean kontakt_umfeld_laden(KontaktUmfeld *u, SondClient *client, GArray *ids, GError **error) {
    GHashTable *geladen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);

    for (guint stufe = 0; stufe <= KONTAKT_STUFEN && ids->len > 0; stufe++) {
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
            GPtrArray *liste = kontakt_kanten(u, quelle);

            if (liste == NULL) {
                gint64 *schluessel = g_new(gint64, 1);

                *schluessel = quelle;
                liste = g_ptr_array_new();
                g_hash_table_insert(u->kanten, schluessel, liste);
            }
            g_ptr_array_add(liste, en);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Teil von") == 0 ||
                    g_strcmp0(sond_graph_edge_get_label(en->edge), "erreichbar über") == 0) {
                gint64 ziel = sond_graph_node_get_id(en->node);

                hash_merken(u->kontakte, en->node);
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
GArray* kontakt_kette(const KontaktUmfeld *u, gint64 id) {
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    while (id > 0 && ids->len < KONTAKT_STUFEN) {
        GPtrArray *kanten = kontakt_kanten(u, id);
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

gchar* kontakt_wert(SondGraphNode *node, const gchar *key) {
    gchar *wert = node != NULL ? sond_graph_node_get_property_string(node, key) : NULL;

    return wert != NULL ? wert : g_strdup("");
}

gchar* kontakt_kante_wert(SondGraphEdge *edge, const gchar *key) {
    gchar *wert = sond_graph_edge_get_property_string(edge, key);

    return wert != NULL ? wert : g_strdup("");
}

void kontakt_teil_anhaengen(GString *s, const gchar *trenner, const gchar *teil) {
    if (teil == NULL || teil[0] == '\0')
        return;
    if (s->len > 0)
        g_string_append(s, trenner);
    g_string_append(s, teil);
}

/* Einheiten mit dem übergeordneten Kontakt voran ("Amtsgericht Köln, Grundbuchamt"), Personen mit
 * Titel, Vorname und Name */
gchar* kontakt_name(const KontaktUmfeld *u, GArray *ids) {
    GString *s = g_string_new(NULL);

    for (gint i = (gint)ids->len - 1; i >= 0; i--) {
        SondGraphNode *n = kontakt_knoten(u, g_array_index(ids, gint64, i));
        const gchar *keys[] = { "titel", "vorname", "adelspraedikat", "name" };
        GString *einer = g_string_new(NULL);

        for (guint k = 0; k < G_N_ELEMENTS(keys); k++) {
            gchar *wert = kontakt_wert(n, keys[k]);

            kontakt_teil_anhaengen(einer, " ", wert);
            g_free(wert);
        }
        kontakt_teil_anhaengen(s, ", ", einer->str);
        g_string_free(einer, TRUE);
    }

    return g_string_free(s, FALSE);
}

gchar* kontakt_anschrift_text(SondGraphNode *anschrift) {
    gchar *strasse = kontakt_wert(anschrift, "strasse");
    gchar *plz = kontakt_wert(anschrift, "plz");
    gchar *ort = kontakt_wert(anschrift, "ort");
    gchar *land = kontakt_wert(anschrift, "land");
    GPtrArray *postfach = anschrift != NULL ? sond_graph_node_get_property(anschrift, "postfach") : NULL;
    GString *s = g_string_new(strasse);
    GString *stadt = g_string_new(plz);

    kontakt_teil_anhaengen(stadt, " ", ort);
    if (strasse[0] == '\0' && postfach != NULL && postfach->len >= 1) {
        g_string_printf(s, "Postfach %s", (gchar*)g_ptr_array_index(postfach, 0));
        if (postfach->len >= 3) {
            g_string_printf(stadt, "%s %s", (gchar*)g_ptr_array_index(postfach, 1),
                    (gchar*)g_ptr_array_index(postfach, 2));
            g_strstrip(stadt->str);
            stadt->len = strlen(stadt->str);
        }
    }
    kontakt_teil_anhaengen(s, ", ", stadt->str);
    kontakt_teil_anhaengen(s, ", ", land);

    if (postfach != NULL)
        g_ptr_array_unref(postfach);
    g_string_free(stadt, TRUE);
    g_free(strasse);
    g_free(plz);
    g_free(ort);
    g_free(land);

    return g_string_free(s, FALSE);
}

gboolean kontakt_kante_aktiv(SondGraphEdge *edge) {
    gchar *bis = kontakt_kante_wert(edge, "bis");
    gchar *heute = kal_heute_iso();
    gboolean aktiv = bis[0] == '\0' || strcmp(bis, heute) > 0;

    g_free(bis);
    g_free(heute);

    return aktiv;
}

GPtrArray* kontakt_taetigkeiten(const KontaktUmfeld *u, gint64 id) {
    GPtrArray *liste = g_ptr_array_new();
    GPtrArray *kanten = kontakt_kanten(u, id);

    for (guint i = 0; kanten != NULL && i < kanten->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "erreichbar über") == 0 && kontakt_kante_aktiv(en->edge))
            g_ptr_array_add(liste, en);
    }

    return liste;
}

gchar* kontakt_stamm(const KontaktUmfeld *u, GArray *ids, const gchar *verwendung) {
    for (guint i = 0; i < ids->len; i++) {
        GPtrArray *kanten = kontakt_kanten(u, g_array_index(ids, gint64, i));

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0 ||
                    !sond_graph_edge_has_property(en->edge, verwendung))
                continue;

            gchar *stamm = kontakt_wert(en->node, "nummer");

            if (stamm[0] != '\0')
                return stamm;
            g_free(stamm);
        }
    }

    return NULL;
}

GPtrArray* kontakt_durchwahlen(const KontaktUmfeld *u, const SondClientEdgeNode *taetig, const gchar *verwendung) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *durchwahlen = sond_graph_edge_get_property(taetig->edge, verwendung);

    if (durchwahlen == NULL)
        return liste;

    GArray *ids = kontakt_kette(u, sond_graph_node_get_id(taetig->node));
    gchar *stamm = kontakt_stamm(u, ids, verwendung);

    for (guint i = 0; i < durchwahlen->len; i++) {
        const gchar *dw = g_ptr_array_index(durchwahlen, i);

        /* ohne Stamm beim Arbeitgeber bleibt nur die Durchwahl */
        g_ptr_array_add(liste, stamm != NULL ? kontakt_nummer_text(stamm, dw)
                : g_strdup_printf("Durchwahl %s", dw));
    }
    g_free(stamm);
    g_array_unref(ids);
    g_ptr_array_unref(durchwahlen);

    return liste;
}

/* Erste gültige Anschrift in der Kette oder die ausdrücklich gewünschte */
static SondGraphNode* anschrift_in_kette(const KontaktUmfeld *u, GArray *ids, gint64 wunsch) {
    gchar *heute = kal_heute_iso();
    SondGraphNode *erste = NULL;
    SondGraphNode *gewuenscht = NULL;

    for (guint i = 0; i < ids->len && gewuenscht == NULL; i++) {
        GPtrArray *kanten = kontakt_kanten(u, g_array_index(ids, gint64, i));

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Anschrift") != 0)
                continue;
            if (sond_graph_node_get_id(en->node) == wunsch) {
                gewuenscht = en->node;
                break;
            }

            gchar *bis = kontakt_kante_wert(en->edge, "bis");

            if (erste == NULL && (bis[0] == '\0' || strcmp(bis, heute) > 0))
                erste = en->node;
            g_free(bis);
        }
    }
    g_free(heute);

    return gewuenscht != NULL ? gewuenscht : erste;
}

SondGraphNode* kontakt_anschrift_suchen(const KontaktUmfeld *u, GArray *ids, gint64 wunsch) {
    SondGraphNode *anschrift = anschrift_in_kette(u, ids, wunsch);

    if (anschrift != NULL || ids->len == 0)
        return anschrift;

    /* ohne eigene: die des Kontakts, über den er erreichbar ist */
    GPtrArray *taetig = kontakt_taetigkeiten(u, g_array_index(ids, gint64, 0));

    for (guint i = 0; i < taetig->len && anschrift == NULL; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(taetig, i);
        GArray *kette = kontakt_kette(u, sond_graph_node_get_id(en->node));

        anschrift = anschrift_in_kette(u, kette, 0);
        g_array_unref(kette);
    }
    g_ptr_array_unref(taetig);

    return anschrift;
}

static void erreichbarkeit_free(gpointer data) {
    KontaktErreichbarkeit *e = data;

    g_free(e->bei);
    g_free(e);
}

/* Die gültigen Anschriften des ersten Kontakts der Kette, der welche hat, an @liste anhängen */
static void anschriften_anhaengen(const KontaktUmfeld *u, GArray *ids, const gchar *bei, gint64 wunsch,
        GPtrArray *liste) {
    g_autofree gchar *heute = kal_heute_iso();
    gboolean gefunden = FALSE;

    for (guint i = 0; i < ids->len && !gefunden; i++) {
        GPtrArray *kanten = kontakt_kanten(u, g_array_index(ids, gint64, i));

        for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

            if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Anschrift") != 0)
                continue;

            g_autofree gchar *bis = kontakt_kante_wert(en->edge, "bis");
            gboolean gewuenscht = sond_graph_node_get_id(en->node) == wunsch;

            if (!gewuenscht && bis[0] != '\0' && strcmp(bis, heute) <= 0)
                continue;

            KontaktErreichbarkeit *e = g_new0(KontaktErreichbarkeit, 1);

            e->bei = g_strdup(bei);
            e->anschrift = en->node;
            gefunden = TRUE;
            g_ptr_array_insert(liste, gewuenscht ? 0 : -1, e);
        }
    }
}

GPtrArray* kontakt_erreichbarkeiten(const KontaktUmfeld *u, GArray *ids, gint64 wunsch) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(erreichbarkeit_free);

    if (ids->len == 0)
        return liste;
    anschriften_anhaengen(u, ids, "", wunsch, liste);

    GPtrArray *wege = kontakt_taetigkeiten(u, g_array_index(ids, gint64, 0));

    for (guint i = 0; i < wege->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(wege, i);
        GArray *kette = kontakt_kette(u, sond_graph_node_get_id(en->node));
        g_autofree gchar *art = kontakt_wert(en->node, "art");
        g_autofree gchar *name = kontakt_name(u, kette);
        g_autofree gchar *bei = g_strconcat(strcmp(art, "P") == 0 ? "c/o " : "", name, NULL);

        anschriften_anhaengen(u, kette, bei, wunsch, liste);
        g_array_unref(kette);
    }
    g_ptr_array_unref(wege);

    return liste;
}

GPtrArray* kontakt_anschriften(const KontaktUmfeld *u, GArray *ids, gint64 wunsch) {
    g_autoptr(GPtrArray) liste = kontakt_erreichbarkeiten(u, ids, wunsch);
    GPtrArray *zeilen = g_ptr_array_new_with_free_func(g_free);

    for (guint i = 0; i < liste->len; i++) {
        const KontaktErreichbarkeit *e = g_ptr_array_index(liste, i);
        g_autofree gchar *text = kontakt_anschrift_text(e->anschrift);

        g_ptr_array_add(zeilen, g_strconcat(e->bei, e->bei[0] != '\0' ? ", " : "", text, NULL));
    }

    return zeilen;
}

gchar* kontakt_anschriften_text(const KontaktUmfeld *u, GArray *ids, gint64 wunsch, const gchar *trenner) {
    g_autoptr(GPtrArray) zeilen = kontakt_anschriften(u, ids, wunsch);

    g_ptr_array_add(zeilen, NULL);

    return g_strjoinv(trenner, (gchar**)zeilen->pdata);
}

/* "+49228702" und Durchwahl "0" -> "0228702-0" */
gchar* kontakt_nummer_text(const gchar *stamm, const gchar *durchwahl) {
    gboolean inland = g_str_has_prefix(stamm, "+49");

    return g_strdup_printf("%s%s%s%s", inland ? "0" : "", inland ? stamm + 3 : stamm,
            durchwahl[0] != '\0' ? "-" : "", durchwahl);
}

static void nummern_anhaengen(const KontaktUmfeld *u, gint64 id, const gchar *verwendung, GPtrArray *liste) {
    GPtrArray *kanten = kontakt_kanten(u, id);

    for (guint k = 0; kanten != NULL && k < kanten->len; k++) {
        SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

        if (g_strcmp0(sond_graph_edge_get_label(en->edge), "Rufnummer") != 0)
            continue;

        GPtrArray *durchwahlen = sond_graph_edge_get_property(en->edge, verwendung);

        if (durchwahlen == NULL)
            continue;

        gchar *stamm = kontakt_wert(en->node, "nummer");

        for (guint d = 0; stamm[0] != '\0' && d < durchwahlen->len; d++)
            g_ptr_array_add(liste, kontakt_nummer_text(stamm, g_ptr_array_index(durchwahlen, d)));
        g_free(stamm);
        g_ptr_array_unref(durchwahlen);
    }
}

/* Alle Nummern einer Verwendung: die des Kontakts, sonst seine Durchwahlen an "erreichbar über", sonst die
 * des ersten übergeordneten, sonst die eines Kontakts, über den er erreichbar ist (dann als "über ...") */
GPtrArray* kontakt_nummern(const KontaktUmfeld *u, GArray *ids, const gchar *verwendung) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *taetig = NULL;

    if (ids->len == 0)
        return liste;

    nummern_anhaengen(u, g_array_index(ids, gint64, 0), verwendung, liste);
    taetig = kontakt_taetigkeiten(u, g_array_index(ids, gint64, 0));
    for (guint i = 0; liste->len == 0 && i < taetig->len; i++) {
        GPtrArray *dw = kontakt_durchwahlen(u, g_ptr_array_index(taetig, i), verwendung);

        for (guint k = 0; k < dw->len; k++)
            g_ptr_array_add(liste, g_strdup(g_ptr_array_index(dw, k)));
        g_ptr_array_unref(dw);
    }
    for (guint i = 1; i < ids->len && liste->len == 0; i++)
        nummern_anhaengen(u, g_array_index(ids, gint64, i), verwendung, liste);
    for (guint i = 0; liste->len == 0 && i < taetig->len; i++) {
        const SondClientEdgeNode *en = g_ptr_array_index(taetig, i);
        GArray *kette = kontakt_kette(u, sond_graph_node_get_id(en->node));

        for (guint k = 0; k < kette->len && liste->len == 0; k++)
            nummern_anhaengen(u, g_array_index(kette, gint64, k), verwendung, liste);
        /* sonst sähe sie wie die eigene aus */
        for (guint k = 0; k < liste->len; k++) {
            g_autofree gchar *name = kontakt_name(u, kette);
            gchar *alt = g_ptr_array_index(liste, k);

            g_ptr_array_index(liste, k) = g_strdup_printf("%s (über %s)", alt, name);
            g_free(alt);
        }
        g_array_unref(kette);
    }
    g_ptr_array_unref(taetig);

    return liste;
}

gchar* kontakt_email(const KontaktUmfeld *u, GArray *ids) {
    for (guint i = 0; i < ids->len; i++) {
        SondGraphNode *n = kontakt_knoten(u, g_array_index(ids, gint64, i));
        GPtrArray *werte = n != NULL ? sond_graph_node_get_property(n, "email") : NULL;

        if (werte == NULL)
            continue;

        GString *s = g_string_new(NULL);

        for (guint k = 0; k < werte->len; k++)
            kontakt_teil_anhaengen(s, ", ", g_ptr_array_index(werte, k));
        g_ptr_array_unref(werte);
        if (s->len > 0)
            return g_string_free(s, FALSE);
        g_string_free(s, TRUE);
    }

    return g_strdup("");
}
