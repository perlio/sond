/*
 sond (sond_akte_beteiligte_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_akte_beteiligte_fenster.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kontakt/sond_kontakt_suche.h"
#include "../kontakt/sond_kontakt_bearbeiten.h"
#include "../kontakt/sond_kontakt_adresse.h"
#include "../kalender/sond_kalender_hilfen.h"

#include <string.h>

static const gchar *ROLLEN[] = { "Vorschlag …", "Mandant", "Gegner", "gegnerischer Bevollmächtigter",
        "Rechtsschutzversicherung", "Amtsgericht", "Landgericht", "Oberlandesgericht", "Staatsanwaltschaft",
        "Polizei", "Finanzamt", "Zeuge", "Sachverständiger", NULL };

static const gchar *AP_ANREDEN[] = { "–", "Herr", "Frau", NULL };
static const gchar *AP_GESCHLECHT[] = { "", "m", "w" };

/* ========================================================================
 * Gemeinsames
 * ======================================================================== */

/* Kontakt samt übergeordneten und den Kontakten, über die er erreichbar ist */
static KontaktUmfeld* umfeld_laden(SondClient *client, const gint64 *ids, guint n, GError **error) {
    KontaktUmfeld *u = kontakt_umfeld_new();
    GArray *liste = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < n; i++) {
        SondGraphNode *node = sond_client_load_node(client, ids[i], error);

        if (node == NULL) {
            g_array_unref(liste);
            kontakt_umfeld_free(u);

            return NULL;
        }
        kontakt_umfeld_merken(u, node);
        g_object_unref(node);
        g_array_append_val(liste, ids[i]);
    }

    gboolean ok = kontakt_umfeld_laden(u, client, liste, error);

    g_array_unref(liste);
    if (!ok) {
        kontakt_umfeld_free(u);

        return NULL;
    }

    return u;
}

static void meldung(GtkWindow *parent, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

static void fehler_melden(GtkWindow *parent, const gchar *was, GError **error) {
    g_autofree gchar *grund = kal_fehlertext(*error);
    g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

    meldung(parent, text);
    g_clear_error(error);
}

static GtkWidget* fenster_neu(GtkWindow *parent, const gchar *titel, gint breite, GtkWidget **box) {
    GtkWidget *fenster = gtk_window_new();

    gtk_window_set_title(GTK_WINDOW(fenster), titel);
    gtk_window_set_default_size(GTK_WINDOW(fenster), breite, -1);
    gtk_window_set_transient_for(GTK_WINDOW(fenster), parent);
    gtk_window_set_modal(GTK_WINDOW(fenster), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(fenster), TRUE);
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(*box, 12);
    gtk_widget_set_margin_end(*box, 12);
    gtk_widget_set_margin_top(*box, 12);
    gtk_widget_set_margin_bottom(*box, 12);
    gtk_window_set_child(GTK_WINDOW(fenster), *box);

    return fenster;
}

static GtkWidget* knopfleiste(GtkWidget *box) {
    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    gtk_widget_set_halign(leiste, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(box), leiste);

    return leiste;
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, GCallback cb, gpointer daten) {
    GtkWidget *button = gtk_button_new_with_label(text);

    g_signal_connect(button, "clicked", cb, daten);
    gtk_box_append(GTK_BOX(leiste), button);

    return button;
}

static void schliessen(GtkButton *button, gpointer user_data) {
    gtk_window_destroy(GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(button))));
}

/* "Name, c/o …: Straße, PLZ Ort" für die Auswahl */
static gchar* erreichbarkeit_text(const KontaktErreichbarkeit *e) {
    g_autofree gchar *text = kontakt_anschrift_text(e->anschrift);

    return g_strconcat(e->bei, e->bei[0] != '\0' ? ", " : "", text, NULL);
}

/* Wert des Knotens, der in @texte lebt */
static const gchar* halten(SondGraphNode *node, const gchar *key, GPtrArray *texte) {
    gchar *wert = kontakt_wert(node, key);

    g_ptr_array_add(texte, wert);

    return wert;
}

static KontaktEmpfaenger empfaenger(const KontaktUmfeld *u, gint64 id, GPtrArray *texte) {
    KontaktEmpfaenger e = { 0 };
    SondGraphNode *node = kontakt_knoten(u, id);

    e.person = strcmp(halten(node, "art", texte), "O") != 0;
    if (e.person) {
        e.geschlecht = halten(node, "geschlecht", texte);
        e.titel = halten(node, "titel", texte);
        e.vorname = halten(node, "vorname", texte);
        e.adel = halten(node, "adelspraedikat", texte);
        e.name = halten(node, "name", texte);
        e.beruf = halten(node, "beruf", texte);
    } else {
        GArray *kette = kontakt_kette(u, id);
        GString *s = g_string_new(NULL);

        for (gint i = (gint)kette->len - 1; i >= 0; i--)
            kontakt_teil_anhaengen(s, "\n",
                    halten(kontakt_knoten(u, g_array_index(kette, gint64, i)), "name", texte));
        g_array_unref(kette);
        e.organisation = s->str;
        g_ptr_array_add(texte, g_string_free(s, FALSE));
    }

    return e;
}

/* ========================================================================
 * Bearbeiten
 * ======================================================================== */

typedef struct {
    SondClient *client;
    gint64 akte_id;
    gint64 kontakt_id;
    gint64 kontakt_alt;         /* laut gespeicherter Kante */
    gboolean orga;
    GtkWidget *f_kontakt, *btn_kontakt, *btn_speichern, *box_partner;
    SondGraphEdge *edge;        /* NULL: neu */
    BeteiligterFertig fertig;
    gpointer user_data;
    GDestroyNotify frei;
    GtkWidget *fenster;
    GtkWidget *e_rolle, *e_betreff[3], *e_vermerk, *e_zusatz, *tv_adressat, *tv_anrede;
    GtkWidget *dd_anschrift;    /* sichtbar nur bei mehreren Anschriften */
    GArray *anschrift_ids;      /* zur Auswahl, Index 0 = keine Festlegung */
    gchar *anschrift_alt;
    gchar *anrede_standard;
    KontaktUmfeld *u;
    GPtrArray *wege;            /* KontaktErreichbarkeit* */
    GtkWidget *cb_postfach, *l_block;
    GtkWidget *dd_partner, *e_partner;  /* nur bei Organisationen: Anrede und Name des Ansprechpartners */
} Bearbeiten;

static void bearbeiten_free(gpointer data) {
    Bearbeiten *b = data;

    if (b->frei != NULL)
        b->frei(b->user_data);
    g_clear_object(&b->edge);
    g_clear_object(&b->client);
    g_array_unref(b->anschrift_ids);
    g_clear_pointer(&b->wege, g_ptr_array_unref);
    kontakt_umfeld_free(b->u);
    g_free(b->anschrift_alt);
    g_free(b->anrede_standard);
    g_free(b);
}

static void setzen(SondGraphEdge *edge, const gchar *key, const gchar *wert) {
    g_autofree gchar *t = g_strstrip(g_strdup(wert));

    if (t[0] == '\0')
        sond_graph_edge_remove_property(edge, key);
    else
        sond_graph_edge_set_property_string(edge, key, t);
}

static const gchar* text_von(GtkWidget *entry) {
    return gtk_editable_get_text(GTK_EDITABLE(entry));
}

static void on_rolle_vorschlag(GObject *dd, GParamSpec *pspec, gpointer user_data) {
    Bearbeiten *b = user_data;
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));

    if (i > 0 && i != GTK_INVALID_LIST_POSITION)
        gtk_editable_set_text(GTK_EDITABLE(b->e_rolle), ROLLEN[i]);
}

static gchar* view_text(GtkWidget *view) {
    GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    GtkTextIter von, bis;

    gtk_text_buffer_get_bounds(puffer, &von, &bis);

    return g_strstrip(gtk_text_buffer_get_text(puffer, &von, &bis, FALSE));
}

static void view_setzen(GtkWidget *view, const gchar *text) {
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), text, -1);
}

/* Angaben der Kante, aus denen Anschriftfeld und Anrede entstehen */
typedef struct {
    const gchar *vermerk, *adressat, *zusatz;
    const gchar *ap_geschlecht, *ap_name;   /* NULL ohne Ansprechpartner */
    gboolean postfach;                      /* Postfach vor Straße */
} Angaben;

/* @weg NULL: ohne Anschrift. @fach: es gibt Postfach und Straße. @block, @anrede: g_free */
static void anschreiben(const KontaktUmfeld *u, gint64 kontakt_id, const KontaktErreichbarkeit *weg,
        const Angaben *an, gchar **block, gchar **anrede, gboolean *fach) {
    g_autoptr(GPtrArray) texte = g_ptr_array_new_with_free_func(g_free);
    KontaktEmpfaenger wer = empfaenger(u, kontakt_id, texte);
    KontaktEmpfaenger vertreter = { 0 };
    KontaktPost post = { 0 };
    gboolean mit_partner = an->ap_name != NULL && an->ap_name[0] != '\0';

    vertreter.person = TRUE;
    vertreter.geschlecht = an->ap_geschlecht;
    vertreter.name = an->ap_name;
    if (fach != NULL)
        *fach = FALSE;
    if (weg != NULL) {
        GPtrArray *postfach = sond_graph_node_get_property(weg->anschrift, "postfach");
        const gchar **ziele[] = { &post.pf_nr, &post.pf_plz, &post.pf_ort };

        post.strasse = halten(weg->anschrift, "strasse", texte);
        post.plz = halten(weg->anschrift, "plz", texte);
        post.ort = halten(weg->anschrift, "ort", texte);
        post.land = halten(weg->anschrift, "land", texte);
        for (guint k = 0; postfach != NULL && k < postfach->len && k < 3; k++) {
            gchar *wert = g_strdup(g_ptr_array_index(postfach, k));

            g_ptr_array_add(texte, wert);
            *ziele[k] = wert;
        }
        if (postfach != NULL)
            g_ptr_array_unref(postfach);
        if (fach != NULL)
            *fach = post.pf_nr != NULL && post.pf_nr[0] != '\0' && post.strasse[0] != '\0';
    }

    *block = kontakt_adressblock(&wer, 1, an->vermerk, an->adressat, an->zusatz,
            weg != NULL ? weg->bei : NULL, weg != NULL ? &post : NULL, an->postfach,
            mit_partner ? &vertreter : NULL);
    *anrede = kontakt_briefanrede(&wer, 1);
    if (mit_partner) {
        g_autofree gchar *zweite = kontakt_anrede_ansprechpartner(an->ap_geschlecht, an->ap_name);

        if (zweite != NULL) {
            gchar *beide = g_strconcat(*anrede, "\n", zweite, NULL);

            g_free(*anrede);
            *anrede = beide;
        }
    }
}

gboolean sond_akte_beteiligte_anschreiben(SondClient *client, gint64 kontakt_id, SondGraphEdge *edge,
        gchar **name, gchar **block, gchar **anrede, GError **error) {
    KontaktUmfeld *u = umfeld_laden(client, &kontakt_id, 1, error);

    if (u == NULL)
        return FALSE;

    GArray *kette = kontakt_kette(u, kontakt_id);
    GPtrArray *wege = kontakt_erreichbarkeiten(u, kette, 0);
    g_autofree gchar *vermerk = kontakt_kante_wert(edge, "vermerk");
    g_autofree gchar *adressat = kontakt_kante_wert(edge, "adressat");
    g_autofree gchar *zusatz = kontakt_kante_wert(edge, "zusatzzeile");
    g_autofree gchar *ap_name = kontakt_kante_wert(edge, "ansprechpartner");
    g_autofree gchar *ap_anrede = kontakt_kante_wert(edge, "ansprechpartner_anrede");
    g_autofree gchar *postfach = kontakt_kante_wert(edge, "postfach");
    g_autofree gchar *wunsch = kontakt_kante_wert(edge, "anschrift");
    g_autofree gchar *eigene = kontakt_kante_wert(edge, "briefanrede");
    g_autofree gchar *art = kontakt_wert(kontakt_knoten(u, kontakt_id), "art");
    gboolean orga = strcmp(art, "O") == 0;
    Angaben an = { vermerk, adressat, zusatz, NULL, NULL, strcmp(postfach, "nein") != 0 };
    const KontaktErreichbarkeit *weg = wege->len > 0 ? g_ptr_array_index(wege, 0) : NULL;

    for (guint i = 1; AP_ANREDEN[i] != NULL; i++)
        if (strcmp(ap_anrede, AP_ANREDEN[i]) == 0)
            an.ap_geschlecht = AP_GESCHLECHT[i];
    if (orga)
        an.ap_name = ap_name;
    for (guint i = 0; i < wege->len; i++) {
        const KontaktErreichbarkeit *e = g_ptr_array_index(wege, i);

        if (sond_graph_node_get_id(e->anschrift) == g_ascii_strtoll(wunsch, NULL, 10))
            weg = e;
    }

    anschreiben(u, kontakt_id, weg, &an, block, anrede, NULL);
    if (eigene[0] != '\0') {
        g_free(*anrede);
        *anrede = g_strdup(eigene);
    }
    *name = kontakt_name(u, kette);

    g_ptr_array_unref(wege);
    g_array_unref(kette);
    kontakt_umfeld_free(u);

    return TRUE;
}

/* Anschriftenblock und vorgeschlagene Briefanrede nach den Eingaben */
static void vorschau_fuellen(Bearbeiten *b) {
    const KontaktErreichbarkeit *weg = NULL;

    if (b->kontakt_id == 0)
        return;

    g_autofree gchar *name = b->orga ? g_strstrip(g_strdup(text_von(b->e_partner))) : NULL;
    g_autofree gchar *adressat = view_text(b->tv_adressat);
    g_autofree gchar *block = NULL;
    gchar *standard = NULL;
    gboolean fach = FALSE;
    Angaben an = { text_von(b->e_vermerk), adressat, text_von(b->e_zusatz), NULL, name,
            gtk_check_button_get_active(GTK_CHECK_BUTTON(b->cb_postfach)) };

    if (b->orga) {
        guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_partner));

        an.ap_geschlecht = i < G_N_ELEMENTS(AP_GESCHLECHT) ? AP_GESCHLECHT[i] : "";
    }
    if (b->wege->len > 0) {
        guint i = b->wege->len > 1 ? gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_anschrift)) : 0;

        /* "nicht festgelegt": die erste */
        weg = g_ptr_array_index(b->wege, i > 0 && i <= b->wege->len ? i - 1 : 0);
    }

    anschreiben(b->u, b->kontakt_id, weg, &an, &block, &standard, &fach);
    gtk_widget_set_visible(b->cb_postfach, fach);
    gtk_label_set_text(GTK_LABEL(b->l_block), block);

    /* eine selbst geschriebene Anrede bleibt */
    g_autofree gchar *anrede = view_text(b->tv_anrede);

    if (b->anrede_standard != NULL && strcmp(anrede, b->anrede_standard) == 0)
        view_setzen(b->tv_anrede, standard);
    g_free(b->anrede_standard);
    b->anrede_standard = standard;
}

static void on_geaendert(Bearbeiten *b) {
    vorschau_fuellen(b);
}

static void on_speichern(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;
    static const gchar *betreff_keys[] = { "betreff1", "betreff2", "betreff3" };
    /* ein anderer Kontakt braucht eine neue Kante, die bisherige fällt weg */
    gboolean umhaengen = b->edge != NULL && b->kontakt_id != b->kontakt_alt;
    gboolean neu_kante = b->edge == NULL || umhaengen;
    SondGraphEdge *edge = neu_kante ? sond_graph_edge_new() : g_object_ref(b->edge);
    GError *error = NULL;

    if (neu_kante) {
        sond_graph_edge_set_label(edge, "Beteiligter");
        sond_graph_edge_set_source_id(edge, b->akte_id);
        sond_graph_edge_set_target_id(edge, b->kontakt_id);
    }
    setzen(edge, "rolle", text_von(b->e_rolle));
    for (guint i = 0; i < 3; i++)
        setzen(edge, betreff_keys[i], text_von(b->e_betreff[i]));
    setzen(edge, "vermerk", text_von(b->e_vermerk));
    setzen(edge, "zusatzzeile", text_von(b->e_zusatz));
    g_autofree gchar *adressat = view_text(b->tv_adressat);
    g_autofree gchar *anrede = view_text(b->tv_anrede);

    setzen(edge, "adressat", adressat);
    if (b->orga) {
        guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_partner));

        setzen(edge, "ansprechpartner", text_von(b->e_partner));
        setzen(edge, "ansprechpartner_anrede", i > 0 && i < G_N_ELEMENTS(AP_GESCHLECHT) ? AP_ANREDEN[i] : "");
    }
    /* gespeichert wird nur die Abwahl, sonst geht das Postfach vor */
    setzen(edge, "postfach", gtk_check_button_get_active(GTK_CHECK_BUTTON(b->cb_postfach)) ? "" : "nein");
    /* die erzeugte Anrede wird nicht gespeichert */
    setzen(edge, "briefanrede", g_strcmp0(anrede, b->anrede_standard) == 0 ? "" : anrede);
    if (b->wege->len > 1) {
        guint wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_anschrift));
        gint64 id = wahl < b->anschrift_ids->len ? g_array_index(b->anschrift_ids, gint64, wahl) : 0;
        g_autofree gchar *neu = id > 0 ? g_strdup_printf("%" G_GINT64_FORMAT, id) : g_strdup("");

        setzen(edge, "anschrift", neu);
    }

    gboolean ok = sond_client_save_edge(b->client, edge, &error);

    g_object_unref(edge);

    if (!ok) {
        fehler_melden(GTK_WINDOW(b->fenster), "Nicht gespeichert", &error);

        return;
    }
    if (umhaengen && !sond_client_delete_edge(b->client, sond_graph_edge_get_id(b->edge), &error))
        fehler_melden(gtk_window_get_transient_for(GTK_WINDOW(b->fenster)),
                "Gespeichert, aber der bisherige Beteiligte ließ sich nicht entfernen", &error);
    if (b->fertig != NULL)
        b->fertig(b->user_data);
    gtk_window_destroy(GTK_WINDOW(b->fenster));
}

static GtkWidget* eingabezeile(GtkWidget *grid, gint zeile, const gchar *name, GtkWidget *widget) {
    GtkWidget *label = gtk_label_new(name);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_yalign(GTK_LABEL(label), 0.0f);
    gtk_grid_attach(GTK_GRID(grid), label, 0, zeile, 1, 1);
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, zeile, 1, 1);
    g_object_set_data(G_OBJECT(widget), "beschriftung", label);

    return widget;
}

static GtkWidget* entry_mit(const gchar *text) {
    GtkWidget *entry = gtk_entry_new();

    gtk_editable_set_text(GTK_EDITABLE(entry), text);

    return entry;
}

static gchar* wert_oder(SondGraphEdge *edge, const gchar *key, const gchar *sonst) {
    return edge != NULL ? kontakt_kante_wert(edge, key) : g_strdup(sonst != NULL ? sonst : "");
}

static void zeile_sichtbar(GtkWidget *widget, gboolean sichtbar) {
    gtk_widget_set_visible(widget, sichtbar);
    gtk_widget_set_visible(g_object_get_data(G_OBJECT(widget), "beschriftung"), sichtbar);
}

/* alles, was vom Kontakt abhängt: Feld, Anschriftenwahl, Ansprechpartner; b->u steht */
static void kontakt_anzeigen(Bearbeiten *b) {
    GtkStringList *namen = gtk_string_list_new(NULL);
    gint64 keine = 0;
    guint gewaehlt = 0;
    g_autofree gchar *name = NULL;
    GArray *kette = NULL;

    g_clear_pointer(&b->wege, g_ptr_array_unref);
    b->orga = FALSE;
    if (b->kontakt_id > 0) {
        g_autofree gchar *art = kontakt_wert(kontakt_knoten(b->u, b->kontakt_id), "art");

        kette = kontakt_kette(b->u, b->kontakt_id);
        name = kontakt_name(b->u, kette);
        b->wege = kontakt_erreichbarkeiten(b->u, kette, 0);
        b->orga = strcmp(art, "O") == 0;
    }
    sond_kontakt_feld_setzen(b->f_kontakt, b->kontakt_id, name);
    gtk_widget_set_sensitive(b->btn_kontakt, b->kontakt_id > 0);
    gtk_widget_set_sensitive(b->btn_speichern, b->kontakt_id > 0);

    g_array_set_size(b->anschrift_ids, 0);
    gtk_string_list_append(namen, "nicht festgelegt");
    g_array_append_val(b->anschrift_ids, keine);
    for (guint i = 0; b->wege != NULL && i < b->wege->len; i++) {
        const KontaktErreichbarkeit *e = g_ptr_array_index(b->wege, i);
        gint64 id = sond_graph_node_get_id(e->anschrift);
        g_autofree gchar *text = erreichbarkeit_text(e);
        g_autofree gchar *id_text = g_strdup_printf("%" G_GINT64_FORMAT, id);

        gtk_string_list_append(namen, text);
        g_array_append_val(b->anschrift_ids, id);
        if (strcmp(id_text, b->anschrift_alt) == 0)
            gewaehlt = b->anschrift_ids->len - 1;
    }
    gtk_drop_down_set_model(GTK_DROP_DOWN(b->dd_anschrift), G_LIST_MODEL(namen));
    gtk_drop_down_set_selected(GTK_DROP_DOWN(b->dd_anschrift), gewaehlt);
    g_object_unref(namen);
    zeile_sichtbar(b->dd_anschrift, b->wege != NULL && b->wege->len > 1);

    zeile_sichtbar(b->box_partner, b->orga);
    gtk_widget_set_size_request(b->tv_anrede, -1, b->orga ? 40 : 22);
    if (kette != NULL)
        g_array_unref(kette);
}

/* den gewählten bzw. eben geänderten Kontakt neu laden */
static void kontakt_wechseln(Bearbeiten *b, gint64 id) {
    GError *error = NULL;
    KontaktUmfeld *u = umfeld_laden(b->client, &id, 1, &error);

    if (u == NULL) {
        fehler_melden(GTK_WINDOW(b->fenster), "Kontakt nicht geladen", &error);

        return;
    }
    if (id != b->kontakt_id) {
        /* Anschrift und eigene Anrede galten dem bisherigen */
        g_free(b->anschrift_alt);
        b->anschrift_alt = g_strdup("");
        view_setzen(b->tv_anrede, b->anrede_standard);
    } else {
        /* die noch nicht gespeicherte Wahl behalten */
        guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(b->dd_anschrift));

        g_free(b->anschrift_alt);
        b->anschrift_alt = i > 0 && i < b->anschrift_ids->len ?
                g_strdup_printf("%" G_GINT64_FORMAT, g_array_index(b->anschrift_ids, gint64, i)) : g_strdup("");
    }
    g_clear_pointer(&b->wege, g_ptr_array_unref);    /* zeigt in das alte Umfeld */
    kontakt_umfeld_free(b->u);
    b->u = u;
    b->kontakt_id = id;
    kontakt_anzeigen(b);
    vorschau_fuellen(b);
}

static void on_kontakt_gespeichert(gpointer user_data) {
    Bearbeiten *b = user_data;

    kontakt_wechseln(b, b->kontakt_id);
    if (b->fertig != NULL)
        b->fertig(b->user_data);    /* die Liste der Akte zeigt den Namen */
}

static void on_kontakt_bearbeiten(GtkButton *button, gpointer user_data) {
    Bearbeiten *b = user_data;

    sond_kontakt_bearbeiten(GTK_WINDOW(b->fenster), b->client, b->kontakt_id, on_kontakt_gespeichert, b);
}

static void on_kontakt_gewaehlt(gint64 kontakt_id, const gchar *name, gpointer user_data) {
    Bearbeiten *b = user_data;

    /* während der Suche nicht speichern; die Angaben zum bisherigen bleiben stehen */
    if (kontakt_id == 0) {
        gtk_widget_set_sensitive(b->btn_kontakt, FALSE);
        gtk_widget_set_sensitive(b->btn_speichern, FALSE);

        return;
    }
    kontakt_wechseln(b, kontakt_id);
}

void sond_akte_beteiligte_bearbeiten(GtkWindow *parent, SondClient *client, gint64 akte_id, gint64 kontakt_id,
        SondGraphEdge *edge, const gchar *rolle, const gchar *betreff, BeteiligterFertig fertig,
        gpointer user_data, GDestroyNotify frei) {
    GError *error = NULL;
    KontaktUmfeld *u = kontakt_id > 0 ? umfeld_laden(client, &kontakt_id, 1, &error)
            : kontakt_umfeld_new();

    if (u == NULL) {
        fehler_melden(parent, "Kontakt nicht geladen", &error);
        if (frei != NULL)
            frei(user_data);

        return;
    }

    Bearbeiten *b = g_new0(Bearbeiten, 1);
    GtkWidget *box = NULL;
    GtkWidget *grid = gtk_grid_new();
    gint zeile = 0;

    b->client = g_object_ref(client);
    b->akte_id = akte_id;
    b->kontakt_id = kontakt_id;
    b->kontakt_alt = kontakt_id;
    b->edge = edge != NULL ? g_object_ref(edge) : NULL;
    b->fertig = fertig;
    b->user_data = user_data;
    b->frei = frei;
    b->anschrift_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
    b->u = u;
    b->fenster = fenster_neu(parent, edge != NULL ? "Beteiligten bearbeiten" : "Beteiligten hinzufügen", 560, &box);
    g_object_set_data_full(G_OBJECT(b->fenster), "daten", b, bearbeiten_free);

    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    /* scrollt, wenn der Bildschirm nicht reicht; die Knöpfe bleiben sichtbar */
    GtkWidget *scroll = gtk_scrolled_window_new();

    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    GtkWidget *kontakt_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    b->f_kontakt = sond_kontakt_feld_new(client, on_kontakt_gewaehlt, b);
    gtk_widget_set_hexpand(b->f_kontakt, TRUE);
    b->btn_kontakt = gtk_button_new_with_label("Kontakt bearbeiten …");
    gtk_widget_set_valign(b->btn_kontakt, GTK_ALIGN_START);
    g_signal_connect(b->btn_kontakt, "clicked", G_CALLBACK(on_kontakt_bearbeiten), b);
    gtk_box_append(GTK_BOX(kontakt_box), b->f_kontakt);
    gtk_box_append(GTK_BOX(kontakt_box), b->btn_kontakt);
    eingabezeile(grid, zeile++, "Kontakt", kontakt_box);

    /* Rolle: frei, mit Vorschlägen */
    GtkWidget *rolle_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *dd_rolle = gtk_drop_down_new_from_strings(ROLLEN);
    g_autofree gchar *w_rolle = wert_oder(edge, "rolle", rolle);

    b->e_rolle = entry_mit(w_rolle);
    gtk_widget_set_hexpand(b->e_rolle, TRUE);
    gtk_box_append(GTK_BOX(rolle_box), b->e_rolle);
    gtk_box_append(GTK_BOX(rolle_box), dd_rolle);
    g_signal_connect(dd_rolle, "notify::selected", G_CALLBACK(on_rolle_vorschlag), b);
    eingabezeile(grid, zeile++, "Rolle", rolle_box);

    g_autofree gchar *w_vermerk = wert_oder(edge, "vermerk", "");

    b->e_vermerk = eingabezeile(grid, zeile++, "Vermerk", entry_mit(w_vermerk));
    gtk_entry_set_placeholder_text(GTK_ENTRY(b->e_vermerk), "z. B. Einschreiben");

    static const gchar *betreff_keys[] = { "betreff1", "betreff2", "betreff3" };

    for (guint i = 0; i < 3; i++) {
        g_autofree gchar *w = wert_oder(edge, betreff_keys[i], i == 0 ? betreff : "");

        b->e_betreff[i] = entry_mit(w);
        eingabezeile(grid, zeile++, i == 0 ? "Betreff" : "", b->e_betreff[i]);
    }

    g_autofree gchar *w_zusatz = wert_oder(edge, "zusatzzeile", "");

    b->e_zusatz = eingabezeile(grid, zeile++, "Zusatzzeile", entry_mit(w_zusatz));

    b->anschrift_alt = wert_oder(edge, "anschrift", "");
    b->dd_anschrift = gtk_drop_down_new(NULL, NULL);
    eingabezeile(grid, zeile++, "Anschrift", b->dd_anschrift);

    g_autofree gchar *w_adressat = wert_oder(edge, "adressat", "");
    GtkWidget *rahmen = gtk_frame_new(NULL);

    b->tv_adressat = gtk_text_view_new();
    gtk_widget_set_size_request(b->tv_adressat, -1, 54);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(b->tv_adressat)), w_adressat, -1);
    gtk_widget_set_tooltip_text(b->tv_adressat, "Nur abweichend: ersetzt Anrede und Namen im Anschriftenblock");
    gtk_frame_set_child(GTK_FRAME(rahmen), b->tv_adressat);
    eingabezeile(grid, zeile++, "Adressat", rahmen);

    GtkWidget *partner_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_autofree gchar *w_name = wert_oder(edge, "ansprechpartner", "");
    g_autofree gchar *w_ap = wert_oder(edge, "ansprechpartner_anrede", "");

    b->dd_partner = gtk_drop_down_new_from_strings(AP_ANREDEN);
    for (guint i = 1; AP_ANREDEN[i] != NULL; i++)
        if (strcmp(w_ap, AP_ANREDEN[i]) == 0)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(b->dd_partner), i);
    b->e_partner = entry_mit(w_name);
    gtk_entry_set_placeholder_text(GTK_ENTRY(b->e_partner), "Name");
    gtk_widget_set_hexpand(b->e_partner, TRUE);
    gtk_box_append(GTK_BOX(partner_box), b->dd_partner);
    gtk_box_append(GTK_BOX(partner_box), b->e_partner);
    b->box_partner = partner_box;
    eingabezeile(grid, zeile++, "Ansprechpartner", partner_box);

    g_autofree gchar *w_anrede = wert_oder(edge, "briefanrede", "");
    g_autofree gchar *w_postfach = wert_oder(edge, "postfach", "");
    GtkWidget *anrede_rahmen = gtk_frame_new(NULL);

    b->tv_anrede = gtk_text_view_new();
    gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(b->tv_anrede), FALSE);
    view_setzen(b->tv_anrede, w_anrede);
    gtk_frame_set_child(GTK_FRAME(anrede_rahmen), b->tv_anrede);
    eingabezeile(grid, zeile++, "Briefanrede", anrede_rahmen);
    b->cb_postfach = gtk_check_button_new_with_label("Postfach statt Straße");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(b->cb_postfach), strcmp(w_postfach, "nein") != 0);
    eingabezeile(grid, zeile++, "", b->cb_postfach);

    GtkWidget *block_rahmen = gtk_frame_new(NULL);

    b->l_block = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(b->l_block), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(b->l_block), TRUE);
    gtk_widget_set_margin_start(b->l_block, 8);
    gtk_widget_set_margin_end(b->l_block, 8);
    gtk_widget_set_margin_top(b->l_block, 6);
    gtk_widget_set_margin_bottom(b->l_block, 6);
    gtk_frame_set_child(GTK_FRAME(block_rahmen), b->l_block);
    eingabezeile(grid, zeile++, "Anschriftfeld", block_rahmen);

    GtkWidget *leiste = knopfleiste(box);

    knopf(leiste, "Abbrechen", G_CALLBACK(schliessen), NULL);
    b->btn_speichern = knopf(leiste, "Speichern", G_CALLBACK(on_speichern), b);
    gtk_widget_add_css_class(b->btn_speichern, "suggested-action");

    b->anrede_standard = g_strdup("");
    kontakt_anzeigen(b);
    vorschau_fuellen(b);
    g_signal_connect_swapped(b->e_vermerk, "changed", G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(b->e_zusatz, "changed", G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(gtk_text_view_get_buffer(GTK_TEXT_VIEW(b->tv_adressat)), "changed",
            G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(b->cb_postfach, "toggled", G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(b->dd_anschrift, "notify::selected", G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(b->dd_partner, "notify::selected", G_CALLBACK(on_geaendert), b);
    g_signal_connect_swapped(b->e_partner, "changed", G_CALLBACK(on_geaendert), b);

    gtk_window_present(GTK_WINDOW(b->fenster));
    if (kontakt_id == 0)
        sond_kontakt_feld_fokus(b->f_kontakt);
}
