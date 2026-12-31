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
#include "../kontakt/sond_kontakt_daten.h"
#include "../kontakt/sond_kontakt_fenster.h"
#include "../kontakt/sond_kontakt_suche.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_akte_beteiligte_fenster.h"

#include <string.h>

#define BREITE_ROLLE 24
#define BREITE_NAME 40
#define BREITE_TELEFON 18

/* Zustand an der Liste */
typedef struct {
    GtkWidget *liste;
    SondClient *client;
    gint64 akte_id;
    GPtrArray *beteiligte;      /* geladene SondClientEdgeNode, NULL ohne */
    gboolean aenderbar;
    gint64 neu_akte_id;         /* Akte, für die gerade ein Kontakt gewählt wird */
    GtkWidget *btn_neu, *btn_bearbeiten, *btn_entfernen;
} Stand;

static void stand_free(gpointer data) {
    Stand *s = data;

    g_clear_object(&s->client);
    g_clear_pointer(&s->beteiligte, g_ptr_array_unref);
    g_free(s);
}

static Stand* stand(GtkWidget *liste) {
    return g_object_get_data(G_OBJECT(liste), "stand");
}

/* ========================================================================
 * Anzeige
 * ======================================================================== */

typedef struct {
    gint rang;
    gchar *rolle;
    gchar *name;
    gchar *anschrift;
    gchar *partner;            /* NULL ohne */
    gchar *telefon;
    gchar *tooltip;
    gint64 kontakt_id;
    SondClientEdgeNode *beteiligt;
} Zeile;

static void zeile_free(gpointer data) {
    Zeile *z = data;

    g_free(z->rolle);
    g_free(z->name);
    g_free(z->anschrift);
    g_free(z->partner);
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

static Zeile* zeile_neu(const KontaktUmfeld *u, const SondClientEdgeNode *beteiligt) {
    Zeile *z = g_new0(Zeile, 1);
    GArray *ids = kontakt_kette(u, sond_graph_node_get_id(beteiligt->node));
    gchar *rolle = kontakt_kante_wert(beteiligt->edge, "rolle");
    gchar *wunsch = kontakt_kante_wert(beteiligt->edge, "anschrift");
    GString *tip = g_string_new(NULL);
    static const gchar *kanten_felder[][2] = { { "betreff1", NULL }, { "betreff2", NULL }, { "betreff3", NULL },
            { "vermerk", "Vermerk" }, { "zusatzzeile", "Zusatz" } };
    static const gchar *verwendungen[][2] = { { "telefon", "Telefon" }, { "mobil", "Mobil" }, { "fax", "Fax" } };

    z->kontakt_id = sond_graph_node_get_id(beteiligt->node);
    z->beteiligt = (SondClientEdgeNode*)beteiligt;
    z->rang = rang(rolle);
    z->rolle = g_strdup(rolle);
    z->name = kontakt_name(u, ids);
    z->anschrift = kontakt_anschriften_text(u, ids, g_ascii_strtoll(wunsch, NULL, 10), "\n");

    tooltip_zeile(tip, NULL, z->name);
    for (guint i = 0; i < G_N_ELEMENTS(kanten_felder); i++) {
        gchar *wert = kontakt_kante_wert(beteiligt->edge, kanten_felder[i][0]);

        tooltip_zeile(tip, kanten_felder[i][1], wert);
        g_free(wert);
    }
    for (guint i = 0; i < G_N_ELEMENTS(verwendungen); i++) {
        GPtrArray *liste = kontakt_nummern(u, ids, verwendungen[i][0]);
        GString *alle = g_string_new(NULL);

        for (guint k = 0; k < liste->len; k++)
            kontakt_teil_anhaengen(alle, ", ", g_ptr_array_index(liste, k));
        tooltip_zeile(tip, verwendungen[i][1], alle->str);
        /* in der Spalte: die erste Telefonnummer, ohne eine solche die erste Mobilnummer */
        if (z->telefon == NULL && i < 2 && liste->len > 0)
            z->telefon = g_strdup(g_ptr_array_index(liste, 0));
        g_string_free(alle, TRUE);
        g_ptr_array_unref(liste);
    }

    g_autofree gchar *ap_name = kontakt_kante_wert(beteiligt->edge, "ansprechpartner");
    g_autofree gchar *ap_anrede = kontakt_kante_wert(beteiligt->edge, "ansprechpartner_anrede");

    if (ap_name[0] != '\0') {
        z->partner = g_strdup_printf("z. Hd. %s%s%s", strcmp(ap_anrede, "Herr") == 0 ? "Herrn" : ap_anrede,
                ap_anrede[0] != '\0' ? " " : "", ap_name);
        tooltip_zeile(tip, NULL, z->partner);
    }

    gchar *email = kontakt_email(u, ids);
    gchar *notiz = kontakt_wert(beteiligt->node, "notiz");

    tooltip_zeile(tip, "E-Mail", email);
    tooltip_zeile(tip, "Notiz", notiz);
    z->tooltip = g_string_free(tip, FALSE);
    if (z->telefon == NULL)
        z->telefon = g_strdup("");

    g_free(email);
    g_free(notiz);
    g_free(rolle);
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

/* Doppelklick: Kontaktfenster */
static void on_zeile_pressed(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y, gpointer user_data) {
    GtkWidget *box = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    GtkWidget *liste = user_data;
    SondClient *client = stand(liste)->client;
    GtkRoot *root = gtk_widget_get_root(liste);
    gint64 id = (gint64)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(box), "kontakt"));

    if (n_press == 2 && client != NULL && id > 0)
        sond_kontakt_fenster_zeigen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, client, id);
}

static void zeile_anhaengen(GtkWidget *liste, const Zeile *z, SondClientEdgeNode *beteiligt) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *mitte = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *anschrift = feld(z->anschrift, BREITE_NAME, TRUE);

    gtk_box_append(GTK_BOX(box), feld(z->rolle, BREITE_ROLLE, FALSE));
    gtk_box_append(GTK_BOX(mitte), feld(z->name, BREITE_NAME, TRUE));
    if (z->partner != NULL)
        gtk_box_append(GTK_BOX(mitte), feld(z->partner, BREITE_NAME, TRUE));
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

    GtkGesture *klick = gtk_gesture_click_new();

    g_object_set_data(G_OBJECT(box), "kontakt", GSIZE_TO_POINTER((gsize)z->kontakt_id));
    g_signal_connect(klick, "pressed", G_CALLBACK(on_zeile_pressed), liste);
    gtk_widget_add_controller(box, GTK_EVENT_CONTROLLER(klick));
    g_object_set_data(G_OBJECT(box), "beteiligt", beteiligt);
    gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

/* Die gewählten Beteiligten (ohne Eigentum) */
static GPtrArray* gewaehlte(Stand *s) {
    GPtrArray *liste = g_ptr_array_new();
    GList *zeilen = gtk_list_box_get_selected_rows(GTK_LIST_BOX(s->liste));

    for (GList *l = zeilen; l != NULL; l = l->next) {
        GtkWidget *box = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(l->data));
        gpointer beteiligt = g_object_get_data(G_OBJECT(box), "beteiligt");

        if (beteiligt != NULL)
            g_ptr_array_add(liste, beteiligt);
    }
    g_list_free(zeilen);

    return liste;
}

static void knoepfe_aktualisieren(Stand *s) {
    if (s->btn_neu == NULL)
        return;

    g_autoptr(GPtrArray) wahl = gewaehlte(s);

    gtk_widget_set_sensitive(s->btn_neu, s->aenderbar && s->akte_id > 0);
    gtk_widget_set_sensitive(s->btn_bearbeiten, s->aenderbar && wahl->len == 1);
    gtk_widget_set_sensitive(s->btn_entfernen, s->aenderbar && wahl->len == 1);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
    /* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
    if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
        return;
    knoepfe_aktualisieren(user_data);
}

static GtkWindow* fenster_von(Stand *s) {
    GtkRoot *root = gtk_widget_get_root(s->liste);

    return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

/* Nach dem Speichern: die Liste neu laden, wenn noch dieselbe Akte gezeigt wird */
typedef struct {
    GtkWidget *liste;
    gint64 akte_id;
} Nachladen;

static void nachladen_free(gpointer data) {
    Nachladen *n = data;

    g_object_unref(n->liste);
    g_free(n);
}

static void nachladen(gpointer data) {
    Nachladen *n = data;
    Stand *s = stand(n->liste);

    if (s->akte_id == n->akte_id)
        sond_akte_beteiligte_laden(n->liste, s->client, n->akte_id);
}

static void bearbeiten_oeffnen(Stand *s, gint64 akte_id, gint64 kontakt_id, SondGraphEdge *edge,
        const gchar *rolle, const gchar *betreff) {
    Nachladen *n = g_new0(Nachladen, 1);

    n->liste = g_object_ref(s->liste);
    n->akte_id = akte_id;
    sond_akte_beteiligte_bearbeiten(fenster_von(s), s->client, akte_id, kontakt_id, edge, rolle, betreff,
            nachladen, n, nachladen_free);
}

static void kontakt_gewaehlt(gint64 kontakt_id, const gchar *name, gpointer user_data) {
    Stand *s = stand(user_data);     /* die Liste überlebt das modale Suchfenster */

    /* die Akte kann inzwischen gewechselt haben */
    if (s->akte_id == s->neu_akte_id) {
        gboolean mandant = FALSE;
        g_autofree gchar *betreff = NULL;

        /* Vorgaben: Mandant, solange keiner da ist; Betreff eines anderen Beteiligten, möglichst des Mandanten */
        for (guint i = 0; s->beteiligte != NULL && i < s->beteiligte->len; i++) {
            SondClientEdgeNode *en = g_ptr_array_index(s->beteiligte, i);
            g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
            g_autofree gchar *b = kontakt_kante_wert(en->edge, "betreff1");
            gboolean ist_mandant = strcmp(rolle, "Mandant") == 0;

            mandant = mandant || ist_mandant;
            if (b[0] != '\0' && (betreff == NULL || ist_mandant)) {
                g_free(betreff);
                betreff = g_strdup(b);
            }
        }
        bearbeiten_oeffnen(s, s->neu_akte_id, kontakt_id, NULL, mandant ? "" : "Mandant", betreff);
    }
}

static void on_neu(GtkButton *button, gpointer user_data) {
    Stand *s = user_data;
    s->neu_akte_id = s->akte_id;
    sond_kontakt_suche(fenster_von(s), s->client, "Beteiligten hinzufügen", NULL, kontakt_gewaehlt, s->liste);
}

static void on_bearbeiten(GtkButton *button, gpointer user_data) {
    Stand *s = user_data;
    g_autoptr(GPtrArray) wahl = gewaehlte(s);

    if (wahl->len != 1)
        return;

    SondClientEdgeNode *en = g_ptr_array_index(wahl, 0);

    bearbeiten_oeffnen(s, s->akte_id, sond_graph_node_get_id(en->node), en->edge, NULL, NULL);
}

typedef struct {
    GtkWidget *liste;
    gint64 akte_id;
    gint64 edge_id;
} Loeschen;

static void on_entfernen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
    Loeschen *l = user_data;
    Stand *s = stand(l->liste);
    int antwort = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL);
    GError *error = NULL;

    if (antwort == 1) {
        if (!sond_client_delete_edge(s->client, l->edge_id, &error)) {
            g_autofree gchar *grund = kal_fehlertext(error);
            GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht entfernt: %s", grund);

            gtk_alert_dialog_show(dialog, fenster_von(s));
            g_object_unref(dialog);
            g_clear_error(&error);
        } else if (s->akte_id == l->akte_id)
            sond_akte_beteiligte_laden(l->liste, s->client, l->akte_id);
    }
    g_object_unref(l->liste);
    g_free(l);
}

static void on_entfernen(GtkButton *button, gpointer user_data) {
    Stand *s = user_data;
    g_autoptr(GPtrArray) wahl = gewaehlte(s);
    static const char *antworten[] = { "Abbrechen", "Entfernen", NULL };

    if (wahl->len != 1)
        return;

    SondClientEdgeNode *en = g_ptr_array_index(wahl, 0);
    g_autofree gchar *name = kontakt_wert(en->node, "name");
    g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
    GtkAlertDialog *dialog = gtk_alert_dialog_new("\"%s\"%s%s aus der Akte entfernen?", name,
            rolle[0] != '\0' ? " als " : "", rolle);
    Loeschen *l = g_new0(Loeschen, 1);

    l->liste = g_object_ref(s->liste);
    l->akte_id = s->akte_id;
    l->edge_id = sond_graph_edge_get_id(en->edge);
    gtk_alert_dialog_set_detail(dialog, "Der Kontakt selbst bleibt erhalten.");
    gtk_alert_dialog_set_buttons(dialog, antworten);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_choose(dialog, fenster_von(s), NULL, on_entfernen_antwort, l);
    g_object_unref(dialog);
}

GtkWidget* sond_akte_beteiligte_new(void) {
    GtkWidget *liste = gtk_list_box_new();
    Stand *s = g_new0(Stand, 1);

    s->liste = liste;
    g_object_set_data_full(G_OBJECT(liste), "stand", s, stand_free);
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_SINGLE);
    g_signal_connect(liste, "selected-rows-changed", G_CALLBACK(on_auswahl), s);

    return liste;
}

static GtkWidget* leisten_knopf(GtkWidget *leiste, const gchar *text, GCallback cb, Stand *s) {
    GtkWidget *button = gtk_button_new_with_label(text);

    g_signal_connect(button, "clicked", cb, s);
    gtk_box_append(GTK_BOX(leiste), button);

    return button;
}

GtkWidget* sond_akte_beteiligte_oben(GtkWidget *liste) {
    Stand *s = stand(liste);
    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    s->btn_neu = leisten_knopf(leiste, "Hinzufügen", G_CALLBACK(on_neu), s);

    return leiste;
}

GtkWidget* sond_akte_beteiligte_leiste(GtkWidget *liste) {
    Stand *s = stand(liste);
    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    gtk_box_append(GTK_BOX(leiste), gtk_label_new("Markiert:"));
    s->btn_bearbeiten = leisten_knopf(leiste, "Bearbeiten", G_CALLBACK(on_bearbeiten), s);
    s->btn_entfernen = leisten_knopf(leiste, "Entfernen", G_CALLBACK(on_entfernen), s);
    knoepfe_aktualisieren(s);

    return leiste;
}

void sond_akte_beteiligte_set_aenderbar(GtkWidget *liste, gboolean aenderbar) {
    Stand *s = stand(liste);

    s->aenderbar = aenderbar;
    knoepfe_aktualisieren(s);
}

void sond_akte_beteiligte_laden(GtkWidget *liste, SondClient *client, gint64 akte_id) {
    Stand *s = stand(liste);
    GError *error = NULL;
    KontaktUmfeld *u;

    gtk_list_box_remove_all(GTK_LIST_BOX(liste));
    g_set_object(&s->client, client);
    s->akte_id = 0;
    g_clear_pointer(&s->beteiligte, g_ptr_array_unref);
    knoepfe_aktualisieren(s);
    if (akte_id <= 0)
        return;

    GPtrArray *beteiligte = sond_client_load_edges(client, akte_id, "Beteiligter", FALSE, &error);

    if (beteiligte == NULL) {
        hinweis(liste, sond_client_ist_verbunden(client) ?
                "Beteiligte konnten nicht geladen werden." : "Keine Verbindung zum Server.");
        g_clear_error(&error);

        return;
    }
    s->akte_id = akte_id;
    s->beteiligte = beteiligte;
    knoepfe_aktualisieren(s);
    if (beteiligte->len == 0) {
        hinweis(liste, "Keine Beteiligten");

        return;
    }

    u = kontakt_umfeld_new();

    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < beteiligte->len; i++) {
        SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
        gint64 id = sond_graph_node_get_id(en->node);

        if (kontakt_knoten(u, id) == NULL)
            g_array_append_val(ids, id);
        kontakt_umfeld_merken(u, en->node);
    }

    if (!kontakt_umfeld_laden(u, client, ids, &error)) {
        /* Namen stehen trotzdem in der Liste, nur ohne Anschrift und Nummern */
        hinweis(liste, sond_client_ist_verbunden(client) ?
                "Anschriften und Nummern konnten nicht geladen werden." :
                "Keine Verbindung zum Server.");
        g_clear_error(&error);
    }

    GPtrArray *zeilen = g_ptr_array_new_with_free_func(zeile_free);

    for (guint i = 0; i < beteiligte->len; i++)
        g_ptr_array_add(zeilen, zeile_neu(u, g_ptr_array_index(beteiligte, i)));
    g_ptr_array_sort(zeilen, zeile_vergleich);
    for (guint i = 0; i < zeilen->len; i++)
        zeile_anhaengen(liste, g_ptr_array_index(zeilen, i),
                ((Zeile*)g_ptr_array_index(zeilen, i))->beteiligt);

    g_ptr_array_unref(zeilen);
    g_array_unref(ids);
    kontakt_umfeld_free(u);
}
