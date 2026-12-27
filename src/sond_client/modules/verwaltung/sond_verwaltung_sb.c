/*
 sond (sond_verwaltung_sb.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_verwaltung_sb.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_db.h"

#include <string.h>

#define LOCK_GRUND "Bearbeitung"
#define STANDARD_FARBE "#2a6fb0"

#define BREITE_KUERZEL 8
#define BREITE_NAME 28
#define BREITE_DATUM 11
#define BREITE_ROLLE 12
#define BREITE_KONTO 12

typedef struct {
    SondClient *client;
    GtkWidget *wurzel;
    GtkWidget *liste;
    GtkWidget *chk_ehemalige;
    GtkWidget *l_status;
    GtkWidget *btn_bearbeiten;
    GtkWidget *btn_ausscheiden;
    GtkWidget *btn_zuordnen;
    GtkWidget *btn_loesen;
    GPtrArray *knoten;          /* SondGraphNode*, nach Kürzel sortiert */
} SbSeite;

typedef void (*SbAenderung)(SondGraphNode *node, gpointer data);

/* ========================================================================
 * Hilfen
 * ======================================================================== */

static gchar* eigenschaft(SondGraphNode *node, const gchar *key) {
    return sond_graph_node_get_property_string(node, key);
}

static gboolean ist_ehemalig(SondGraphNode *node, const gchar *heute) {
    gchar *bis = eigenschaft(node, "bis");
    gboolean ehemalig = bis != NULL && bis[0] != '\0' && strcmp(bis, heute) <= 0;

    g_free(bis);

    return ehemalig;
}

static gint kuerzel_vergleich(gconstpointer a, gconstpointer b) {
    gchar *ka = eigenschaft(*(SondGraphNode* const*)a, "kuerzel");
    gchar *kb = eigenschaft(*(SondGraphNode* const*)b, "kuerzel");
    gint cmp = g_ascii_strcasecmp(ka ? ka : "", kb ? kb : "");

    g_free(ka);
    g_free(kb);

    return cmp;
}

static GPtrArray* knoten_suchen(SondClient *client, GError **error) {
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();

    criteria->label = g_strdup("Sachbearbeiter");
    criteria->limit = 0;

    GPtrArray *knoten = sond_client_search_nodes(client, criteria, error);

    sond_graph_node_search_criteria_free(criteria);
    if (knoten != NULL)
        g_ptr_array_sort(knoten, kuerzel_vergleich);

    return knoten;
}

static GtkWindow* haupt_fenster(SbSeite *s) {
    GtkRoot *root = gtk_widget_get_root(s->wurzel);

    return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void hinweis_zeigen(GtkWindow *parent, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

static gchar* farbe_text(const GdkRGBA *c) {
    return g_strdup_printf("#%02X%02X%02X", (guint)(c->red * 255.0f + 0.5f), (guint)(c->green * 255.0f + 0.5f),
            (guint)(c->blue * 255.0f + 0.5f));
}

static GtkWidget* feld_label(const gchar *text, gint zeichen, gboolean dehnen) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(label, dehnen);

    return label;
}

/* ========================================================================
 * Schreiben auf einen Sachbearbeiter-Knoten: sperren, frisch laden, ändern, speichern, entsperren
 * ======================================================================== */

static gboolean knoten_aendern(SondClient *client, gint64 id, SbAenderung aendern, gpointer data, gchar **fehler) {
    GError *error = NULL;
    gchar *von = NULL;
    gboolean ok = FALSE;

    if (!sond_client_lock_node_ex(client, id, LOCK_GRUND, &von, NULL, NULL, &error)) {
        *fehler = (von != NULL && von[0] != '\0') ? g_strdup_printf("Wird gerade von %s bearbeitet.", von)
                : kal_fehlertext(error);
        g_free(von);
        g_clear_error(&error);

        return FALSE;
    }
    g_free(von);

    SondGraphNode *node = sond_client_load_node(client, id, &error);

    if (node == NULL) {
        *fehler = kal_fehlertext(error);
        g_clear_error(&error);
    } else {
        aendern(node, data);
        ok = sond_client_save_node(client, node, &error);
        if (!ok) {
            *fehler = kal_fehlertext(error);
            g_clear_error(&error);
        }
        g_object_unref(node);
    }

    if (!sond_client_unlock_node(client, id, &error))
        g_warning("Sachbearbeiter %" G_GINT64_FORMAT " nicht entsperrt: %s", id, error ? error->message : "?");
    g_clear_error(&error);

    return ok;
}

static void aend_konto_setzen(SondGraphNode *node, gpointer data) {
    kal_eigenschaft_setzen(node, "konto", data);
}

static void aend_bis_setzen(SondGraphNode *node, gpointer data) {
    kal_eigenschaft_setzen(node, "bis", data);
}

/* Das Konto des angemeldeten Nutzers gehört danach genau diesem Sachbearbeiter: eine
 * bisherige Zuordnung bei einem anderen wird weggenommen */
static gboolean konto_zuordnen(SbSeite *s, gint64 ziel_id, gchar **fehler) {
    const gchar *ich = sond_client_get_user_id(s->client);
    GError *error = NULL;
    gboolean ok = TRUE;

    if (ich == NULL || ich[0] == '\0') {
        *fehler = g_strdup("Es ist niemand angemeldet.");

        return FALSE;
    }

    GPtrArray *alle = knoten_suchen(s->client, &error);

    if (alle == NULL) {
        *fehler = kal_fehlertext(error);
        g_clear_error(&error);

        return FALSE;
    }
    for (guint i = 0; ok && i < alle->len; i++) {
        SondGraphNode *n = g_ptr_array_index(alle, i);
        gint64 id = sond_graph_node_get_id(n);
        gchar *konto = eigenschaft(n, "konto");

        if (id != ziel_id && g_strcmp0(konto, ich) == 0)
            ok = knoten_aendern(s->client, id, aend_konto_setzen, "", fehler);
        g_free(konto);
    }
    g_ptr_array_unref(alle);

    return ok && knoten_aendern(s->client, ziel_id, aend_konto_setzen, (gpointer)ich, fehler);
}

/* ========================================================================
 * Liste
 * ======================================================================== */

static SondGraphNode* gewaehlter_knoten(SbSeite *s) {
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));
    guint idx = row ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(row), "idx")) : 0;

    return (idx > 0 && s->knoten != NULL && idx <= s->knoten->len) ? g_ptr_array_index(s->knoten, idx - 1) : NULL;
}

static void knoepfe_pruefen(SbSeite *s) {
    SondGraphNode *n = gewaehlter_knoten(s);
    const gchar *ich = sond_client_get_user_id(s->client);
    gchar *heute = kal_heute_iso();
    gchar *konto = n ? eigenschaft(n, "konto") : NULL;
    gboolean ehemalig = n != NULL && ist_ehemalig(n, heute);
    gboolean meins = konto != NULL && konto[0] != '\0' && g_strcmp0(konto, ich) == 0;

    gtk_widget_set_sensitive(s->btn_bearbeiten, n != NULL);
    gtk_widget_set_sensitive(s->btn_ausscheiden, n != NULL && !ehemalig);
    gtk_widget_set_sensitive(s->btn_zuordnen, n != NULL && !ehemalig && !meins);
    gtk_widget_set_sensitive(s->btn_loesen, n != NULL && konto != NULL && konto[0] != '\0' && (meins || ehemalig));

    g_free(konto);
    g_free(heute);
}

static void liste_aufbauen(SbSeite *s, gint64 gewaehlt) {
    const gchar *ich = sond_client_get_user_id(s->client);
    gchar *heute = kal_heute_iso();
    gboolean ehemalige = gtk_check_button_get_active(GTK_CHECK_BUTTON(s->chk_ehemalige));
    GtkListBoxRow *auswahl = NULL;
    guint sichtbar = 0;

    gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
    for (guint i = 0; i < s->knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(s->knoten, i);
        gboolean ehemalig = ist_ehemalig(n, heute);

        if (ehemalig && !ehemalige)
            continue;

        gchar *kuerzel = eigenschaft(n, "kuerzel");
        gchar *name = eigenschaft(n, "name");
        gchar *farbe = eigenschaft(n, "farbe");
        gchar *von = eigenschaft(n, "von");
        gchar *bis = eigenschaft(n, "bis");
        gchar *konto = eigenschaft(n, "konto");
        gchar *von_text = kal_datum_anzeige(von);
        gchar *bis_text = kal_datum_anzeige(bis);
        const gchar *konto_text = (konto == NULL || konto[0] == '\0') ? "" : (g_strcmp0(konto, ich) == 0 ? "Sie" : "zugeordnet");
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *l_kuerzel = feld_label(NULL, BREITE_KUERZEL, FALSE);
        gchar *markup = g_markup_printf_escaped("<span foreground=\"%s\" weight=\"bold\">%s</span>",
                (farbe && farbe[0]) ? farbe : "#444444", kuerzel ? kuerzel : "");
        GtkWidget *row = gtk_list_box_row_new();

        gtk_label_set_markup(GTK_LABEL(l_kuerzel), markup);
        g_free(markup);
        gtk_box_append(GTK_BOX(box), l_kuerzel);
        gtk_box_append(GTK_BOX(box), feld_label(name ? name : "", BREITE_NAME, TRUE));
        gchar *rolle = eigenschaft(n, "rolle");

        gtk_box_append(GTK_BOX(box), feld_label(rolle ? rolle : KAL_ROLLE_ANWALT, BREITE_ROLLE, FALSE));
        g_free(rolle);
        gtk_box_append(GTK_BOX(box), feld_label(von_text, BREITE_DATUM, FALSE));
        gtk_box_append(GTK_BOX(box), feld_label(bis_text, BREITE_DATUM, FALSE));
        gtk_box_append(GTK_BOX(box), feld_label(konto_text, BREITE_KONTO, FALSE));
        gtk_widget_set_margin_start(box, 4);
        gtk_widget_set_margin_end(box, 4);
        gtk_widget_set_margin_top(box, 3);
        gtk_widget_set_margin_bottom(box, 3);
        if (ehemalig)
            gtk_widget_add_css_class(box, "dim-label");
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        g_object_set_data(G_OBJECT(row), "idx", GUINT_TO_POINTER(i + 1));
        gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
        sichtbar++;
        if (gewaehlt > 0 && sond_graph_node_get_id(n) == gewaehlt)
            auswahl = GTK_LIST_BOX_ROW(row);

        g_free(kuerzel);
        g_free(name);
        g_free(farbe);
        g_free(von);
        g_free(bis);
        g_free(konto);
        g_free(von_text);
        g_free(bis_text);
    }
    g_free(heute);
    if (auswahl != NULL)
        gtk_list_box_select_row(GTK_LIST_BOX(s->liste), auswahl);

    gchar *status = g_strdup_printf("%u Mitarbeiter", sichtbar);

    gtk_label_set_text(GTK_LABEL(s->l_status), status);
    g_free(status);
    knoepfe_pruefen(s);
}

static void laden(SbSeite *s) {
    GError *error = NULL;
    SondGraphNode *alt = gewaehlter_knoten(s);
    gint64 gewaehlt = alt ? sond_graph_node_get_id(alt) : 0;
    GPtrArray *neu = knoten_suchen(s->client, &error);

    if (neu == NULL) {
        gchar *text = g_strdup_printf("Die Mitarbeiter konnten nicht geladen werden: %s",
                error ? error->message : "unbekannter Fehler");

        gtk_label_set_text(GTK_LABEL(s->l_status), text);
        g_free(text);
        g_clear_error(&error);

        return;
    }
    if (s->knoten != NULL)
        g_ptr_array_unref(s->knoten);
    s->knoten = neu;
    liste_aufbauen(s, gewaehlt);
}

/* ========================================================================
 * Dialog Neu / Bearbeiten
 * ======================================================================== */

typedef struct {
    SbSeite *s;
    SondClient *client;
    gint64 id;                  /* 0 = neu */
    SondGraphNode *node;
    gboolean gesperrt;
    GtkWidget *fenster;
    GtkWidget *e_kuerzel;
    GtkWidget *e_name;
    GtkWidget *dd_rolle;
    GtkWidget *b_farbe;
    GtkWidget *e_von;
    GtkWidget *e_bis;
    GtkWidget *chk_zuordnen;
    GtkWidget *l_meldung;
} Dlg;

static void dlg_meldung(Dlg *d, const gchar *text) {
    gtk_label_set_text(GTK_LABEL(d->l_meldung), text ? text : "");
}

static void dlg_entsperren(Dlg *d) {
    if (d->gesperrt && d->id > 0) {
        GError *error = NULL;

        if (!sond_client_unlock_node(d->client, d->id, &error))
            g_warning("Sachbearbeiter %" G_GINT64_FORMAT " nicht entsperrt: %s", d->id, error ? error->message : "?");
        g_clear_error(&error);
        d->gesperrt = FALSE;
    }
}

static void on_dlg_destroy(GtkWidget *w, gpointer user_data) {
    Dlg *d = user_data;

    dlg_entsperren(d);
    if (d->node)
        g_object_unref(d->node);
    g_free(d);
}

static void dlg_schliessen(Dlg *d, gboolean aenderung) {
    SbSeite *s = d->s;

    gtk_window_destroy(GTK_WINDOW(d->fenster));
    if (aenderung)
        laden(s);
}

static void on_dlg_abbrechen(GtkButton *button, gpointer user_data) {
    dlg_schliessen(user_data, FALSE);
}

static void dlg_felder_setzen(Dlg *d, SondGraphNode *node, const gchar *von, const gchar *bis) {
    GdkRGBA farbe;
    gchar *farbe_str;
    gchar *name = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_name))));

    farbe = *gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(d->b_farbe));
    farbe_str = farbe_text(&farbe);
    kal_eigenschaft_setzen(node, "name", name);
    kal_eigenschaft_setzen(node, "rolle",
            gtk_drop_down_get_selected(GTK_DROP_DOWN(d->dd_rolle)) == 1 ?
                    KAL_ROLLE_SEKRETARIAT : KAL_ROLLE_ANWALT);
    kal_eigenschaft_setzen(node, "farbe", farbe_str);
    kal_eigenschaft_setzen(node, "von", von);
    kal_eigenschaft_setzen(node, "bis", bis);
    g_free(farbe_str);
    g_free(name);
}

static void on_dlg_ok(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    gchar *von = NULL, *bis = NULL, *kuerzel = NULL;
    const gchar *von_text = gtk_editable_get_text(GTK_EDITABLE(d->e_von));
    const gchar *bis_text = gtk_editable_get_text(GTK_EDITABLE(d->e_bis));

    dlg_meldung(d, "");

    if (von_text[0] != '\0') {
        von = kal_datum_zu_iso(von_text);
        if (von == NULL) {
            dlg_meldung(d, "Von: Das Datum ist nicht lesbar (TT.MM.JJJJ).");
            goto ende;
        }
    }
    if (bis_text[0] != '\0') {
        bis = kal_datum_zu_iso(bis_text);
        if (bis == NULL) {
            dlg_meldung(d, "Bis: Das Datum ist nicht lesbar (TT.MM.JJJJ).");
            goto ende;
        }
    }
    if (von != NULL && bis != NULL && strcmp(bis, von) < 0) {
        dlg_meldung(d, "Bis liegt vor von.");
        goto ende;
    }

    if (d->id > 0) {
        dlg_felder_setzen(d, d->node, von, bis);
        if (!sond_client_save_node(d->client, d->node, &error)) {
            gchar *m = kal_fehlertext(error);

            dlg_meldung(d, m);
            g_free(m);
            g_clear_error(&error);
            goto ende;
        }
        dlg_schliessen(d, TRUE);
        goto ende;
    }

    /* Neu: Kürzel prüfen, es ist danach fest */
    kuerzel = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_kuerzel))));
    if (kuerzel[0] == '\0') {
        dlg_meldung(d, "Bitte ein Kürzel eintragen.");
        goto ende;
    }

    GPtrArray *alle = knoten_suchen(d->client, &error);

    if (alle == NULL) {
        gchar *m = kal_fehlertext(error);

        dlg_meldung(d, m);
        g_free(m);
        g_clear_error(&error);
        goto ende;
    }
    for (guint i = 0; i < alle->len; i++) {
        gchar *k = eigenschaft(g_ptr_array_index(alle, i), "kuerzel");
        gboolean gleich = k != NULL && g_ascii_strcasecmp(k, kuerzel) == 0;

        g_free(k);
        if (gleich) {
            dlg_meldung(d, "Dieses Kürzel gibt es schon.");
            g_ptr_array_unref(alle);
            goto ende;
        }
    }
    g_ptr_array_unref(alle);

    SondGraphNode *node = sond_graph_node_new();

    sond_graph_node_set_label(node, "Sachbearbeiter");
    kal_eigenschaft_setzen(node, "kuerzel", kuerzel);
    dlg_felder_setzen(d, node, von, bis);
    if (!sond_client_create_and_lock_node(d->client, node, LOCK_GRUND, &error)) {
        gchar *m = kal_fehlertext(error);

        dlg_meldung(d, m);
        g_free(m);
        g_clear_error(&error);
        g_object_unref(node);
        goto ende;
    }

    gint64 neu_id = sond_graph_node_get_id(node);

    if (!sond_client_unlock_node(d->client, neu_id, &error))
        g_warning("Sachbearbeiter %" G_GINT64_FORMAT " nicht entsperrt: %s", neu_id, error ? error->message : "?");
    g_clear_error(&error);
    g_object_unref(node);

    gboolean zuordnen = gtk_check_button_get_active(GTK_CHECK_BUTTON(d->chk_zuordnen));
    SbSeite *s = d->s;
    GtkWindow *haupt = haupt_fenster(s);
    gchar *fehler = NULL;
    gboolean zugeordnet = !zuordnen || konto_zuordnen(s, neu_id, &fehler);

    dlg_schliessen(d, TRUE);
    if (!zugeordnet) {
        gchar *text = g_strdup_printf("Der Mitarbeiter wurde angelegt, die Zuordnung Ihres Kontos ist aber "
                "fehlgeschlagen: %s", fehler ? fehler : "unbekannter Fehler");

        hinweis_zeigen(haupt, text);
        g_free(text);
    }
    g_free(fehler);

ende:
    g_free(von);
    g_free(bis);
    g_free(kuerzel);
}

static GtkWidget* dlg_zeile(GtkWidget *grid, gint reihe, const gchar *beschriftung, GtkWidget *feld) {
    GtkWidget *label = gtk_label_new(beschriftung);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_grid_attach(GTK_GRID(grid), label, 0, reihe, 1, 1);
    gtk_widget_set_hexpand(feld, TRUE);
    gtk_grid_attach(GTK_GRID(grid), feld, 1, reihe, 1, 1);

    return feld;
}

/* id > 0: vorhandenen Sachbearbeiter bearbeiten, sonst neu anlegen */
static void dialog_oeffnen(SbSeite *s, gint64 id) {
    Dlg *d = g_new0(Dlg, 1);
    GError *error = NULL;
    GtkWindow *parent = haupt_fenster(s);
    gchar *heute = kal_heute_iso();

    d->s = s;
    d->client = s->client;
    d->id = id;

    if (id > 0) {
        gchar *von = NULL;

        if (!sond_client_lock_node_ex(s->client, id, LOCK_GRUND, &von, NULL, NULL, &error)) {
            gchar *text = (von != NULL && von[0] != '\0') ? g_strdup_printf("Wird gerade von %s bearbeitet.", von)
                    : kal_fehlertext(error);

            hinweis_zeigen(parent, text);
            g_free(text);
            g_free(von);
            g_clear_error(&error);
            g_free(heute);
            g_free(d);

            return;
        }
        g_free(von);
        d->gesperrt = TRUE;
        d->node = sond_client_load_node(s->client, id, &error);
        if (d->node == NULL) {
            gchar *text = kal_fehlertext(error);

            hinweis_zeigen(parent, text);
            g_free(text);
            g_clear_error(&error);
            dlg_entsperren(d);
            g_free(heute);
            g_free(d);

            return;
        }
    }

    d->fenster = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(d->fenster), id > 0 ? "Mitarbeiter bearbeiten" : "Neuer Mitarbeiter");
    gtk_window_set_modal(GTK_WINDOW(d->fenster), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(d->fenster), parent);
    gtk_window_set_default_size(GTK_WINDOW(d->fenster), 420, -1);
    g_signal_connect(d->fenster, "destroy", G_CALLBACK(on_dlg_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *grid = gtk_grid_new();
    gint r = 0;

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);

    d->e_kuerzel = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(d->e_kuerzel), 8);
    gtk_widget_set_tooltip_text(d->e_kuerzel, "Das Kürzel steht in Akten und Terminen und lässt sich später nicht ändern");
    dlg_zeile(grid, r++, "Kürzel", d->e_kuerzel);

    d->e_name = gtk_entry_new();
    dlg_zeile(grid, r++, "Name", d->e_name);

    const char *rollen[] = { KAL_ROLLE_ANWALT, KAL_ROLLE_SEKRETARIAT, NULL };

    d->dd_rolle = gtk_drop_down_new_from_strings(rollen);
    gtk_widget_set_tooltip_text(d->dd_rolle, "Eine Akte kann nur auf einen Anwalt laufen");
    dlg_zeile(grid, r++, "Rolle", d->dd_rolle);

    GdkRGBA farbe;

    d->b_farbe = gtk_color_dialog_button_new(gtk_color_dialog_new());
    gdk_rgba_parse(&farbe, STANDARD_FARBE);
    gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(d->b_farbe), &farbe);
    gtk_widget_set_halign(d->b_farbe, GTK_ALIGN_START);
    dlg_zeile(grid, r++, "Farbe", d->b_farbe);
    gtk_widget_set_hexpand(d->b_farbe, FALSE);

    d->e_von = sond_datum_feld_new();
    gtk_widget_set_tooltip_text(d->e_von, "Erster Tag der Tätigkeit");
    dlg_zeile(grid, r++, "Von", d->e_von);

    d->e_bis = sond_datum_feld_new();
    gtk_widget_set_tooltip_text(d->e_bis, "Ab diesem Tag steht der Mitarbeiter nicht mehr in den Auswahllisten");
    dlg_zeile(grid, r++, "Bis", d->e_bis);

    d->chk_zuordnen = gtk_check_button_new_with_label("Mein Konto diesem Mitarbeiter zuordnen");
    gtk_grid_attach(GTK_GRID(grid), d->chk_zuordnen, 1, r++, 1, 1);
    gtk_box_append(GTK_BOX(box), grid);

    d->l_meldung = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(d->l_meldung), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->l_meldung), TRUE);
    gtk_widget_add_css_class(d->l_meldung, "error");
    gtk_box_append(GTK_BOX(box), d->l_meldung);

    GtkWidget *knoepfe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *abstand = gtk_label_new("");
    GtkWidget *btn_abbrechen = gtk_button_new_with_label("Abbrechen");
    GtkWidget *btn_ok = gtk_button_new_with_label("Speichern");

    gtk_widget_set_hexpand(abstand, TRUE);
    gtk_box_append(GTK_BOX(knoepfe), abstand);
    g_signal_connect(btn_abbrechen, "clicked", G_CALLBACK(on_dlg_abbrechen), d);
    gtk_box_append(GTK_BOX(knoepfe), btn_abbrechen);
    gtk_widget_add_css_class(btn_ok, "suggested-action");
    g_signal_connect(btn_ok, "clicked", G_CALLBACK(on_dlg_ok), d);
    gtk_box_append(GTK_BOX(knoepfe), btn_ok);
    gtk_box_append(GTK_BOX(box), knoepfe);
    gtk_window_set_child(GTK_WINDOW(d->fenster), box);
    gtk_window_set_default_widget(GTK_WINDOW(d->fenster), btn_ok);

    if (id > 0) {
        gchar *kuerzel = eigenschaft(d->node, "kuerzel");
        gchar *name = eigenschaft(d->node, "name");
        gchar *farbe_alt = eigenschaft(d->node, "farbe");
        gchar *von = eigenschaft(d->node, "von");
        gchar *rolle = eigenschaft(d->node, "rolle");

        if (g_strcmp0(rolle, KAL_ROLLE_SEKRETARIAT) == 0)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_rolle), 1);
        g_free(rolle);
        gchar *bis = eigenschaft(d->node, "bis");
        gchar *von_text = kal_datum_anzeige(von);
        gchar *bis_text = kal_datum_anzeige(bis);

        gtk_editable_set_text(GTK_EDITABLE(d->e_kuerzel), kuerzel ? kuerzel : "");
        gtk_widget_set_sensitive(d->e_kuerzel, FALSE);
        gtk_editable_set_text(GTK_EDITABLE(d->e_name), name ? name : "");
        if (farbe_alt != NULL && gdk_rgba_parse(&farbe, farbe_alt))
            gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(d->b_farbe), &farbe);
        gtk_editable_set_text(GTK_EDITABLE(d->e_von), von_text);
        gtk_editable_set_text(GTK_EDITABLE(d->e_bis), bis_text);
        gtk_widget_set_visible(d->chk_zuordnen, FALSE);

        g_free(kuerzel);
        g_free(name);
        g_free(farbe_alt);
        g_free(von);
        g_free(bis);
        g_free(von_text);
        g_free(bis_text);
    } else {
        /* Wer noch keinem Sachbearbeiter zugeordnet ist, legt meist sich selbst an */
        const gchar *ich = sond_client_get_user_id(s->client);
        gboolean vergeben = FALSE;
        gchar *von_text = kal_datum_anzeige(heute);

        for (guint i = 0; s->knoten != NULL && i < s->knoten->len; i++) {
            gchar *konto = eigenschaft(g_ptr_array_index(s->knoten, i), "konto");

            vergeben = vergeben || (konto != NULL && g_strcmp0(konto, ich) == 0);
            g_free(konto);
        }
        gtk_editable_set_text(GTK_EDITABLE(d->e_von), von_text);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(d->chk_zuordnen), !vergeben);
        g_free(von_text);
    }
    g_free(heute);

    gtk_window_present(GTK_WINDOW(d->fenster));
}

/* ========================================================================
 * Knöpfe
 * ======================================================================== */

static void on_neu_clicked(GtkButton *button, gpointer user_data) {
    dialog_oeffnen(user_data, 0);
}

static void on_bearbeiten_clicked(GtkButton *button, gpointer user_data) {
    SbSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    if (n != NULL)
        dialog_oeffnen(s, sond_graph_node_get_id(n));
}

static void on_zeile_aktiviert(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    SbSeite *s = user_data;

    gtk_list_box_select_row(box, row);
    on_bearbeiten_clicked(NULL, s);
}

static void on_auswahl(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    /* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
    if (gtk_widget_get_root(GTK_WIDGET(box)) == NULL)
        return;
    knoepfe_pruefen(user_data);
}

static void on_ehemalige_toggled(GtkCheckButton *button, gpointer user_data) {
    SbSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    if (s->knoten != NULL)
        liste_aufbauen(s, n ? sond_graph_node_get_id(n) : 0);
}

typedef struct {
    SbSeite *s;
    gint64 id;
} Auftrag;

static void aenderung_melden(SbSeite *s, gboolean ok, gchar *fehler) {
    if (!ok)
        hinweis_zeigen(haupt_fenster(s), fehler ? fehler : "Die Änderung ist fehlgeschlagen.");
    g_free(fehler);
    laden(s);
}

static void zuordnen_ausfuehren(SbSeite *s, gint64 id) {
    gchar *fehler = NULL;
    gboolean ok = konto_zuordnen(s, id, &fehler);

    aenderung_melden(s, ok, fehler);
}

static void on_ueberschreiben_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Auftrag *a = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl == 0)
        zuordnen_ausfuehren(a->s, a->id);
    g_free(a);
}

static void on_zuordnen_clicked(GtkButton *button, gpointer user_data) {
    SbSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    if (n == NULL)
        return;

    gint64 id = sond_graph_node_get_id(n);
    gchar *konto = eigenschaft(n, "konto");
    gchar *kuerzel = eigenschaft(n, "kuerzel");

    if (konto != NULL && konto[0] != '\0' && g_strcmp0(konto, sond_client_get_user_id(s->client)) != 0) {
        /* Gehört bereits einem anderen Konto: nur nach Rückfrage überschreiben */
        Auftrag *a = g_new0(Auftrag, 1);
        GtkAlertDialog *dialog = gtk_alert_dialog_new("%s ist schon einem anderen Konto zugeordnet. "
                "Die Zuordnung ersetzen?", kuerzel ? kuerzel : "");
        const gchar *knoepfe[] = { "Ersetzen", "Abbrechen", NULL };

        a->s = s;
        a->id = id;
        gtk_alert_dialog_set_buttons(dialog, knoepfe);
        gtk_alert_dialog_set_default_button(dialog, 1);
        gtk_alert_dialog_set_cancel_button(dialog, 1);
        gtk_alert_dialog_choose(dialog, haupt_fenster(s), NULL, on_ueberschreiben_antwort, a);
        g_object_unref(dialog);
    } else {
        zuordnen_ausfuehren(s, id);
    }
    g_free(konto);
    g_free(kuerzel);
}

static void on_loesen_clicked(GtkButton *button, gpointer user_data) {
    SbSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);
    gchar *fehler = NULL;
    gboolean ok;

    if (n == NULL)
        return;
    ok = knoten_aendern(s->client, sond_graph_node_get_id(n), aend_konto_setzen, "", &fehler);
    aenderung_melden(s, ok, fehler);
}

static void on_ausscheiden_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Auftrag *a = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl == 0) {
        gchar *fehler = NULL;
        gchar *heute = kal_heute_iso();
        gboolean ok = knoten_aendern(a->s->client, a->id, aend_bis_setzen, heute, &fehler);

        g_free(heute);
        aenderung_melden(a->s, ok, fehler);
    }
    g_free(a);
}

static void on_ausscheiden_clicked(GtkButton *button, gpointer user_data) {
    SbSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    if (n == NULL)
        return;

    Auftrag *a = g_new0(Auftrag, 1);
    gchar *kuerzel = eigenschaft(n, "kuerzel");
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s ausscheiden lassen? Der Mitarbeiter steht dann nicht mehr "
            "in den Auswahllisten, seine Termine bleiben erhalten.", kuerzel ? kuerzel : "");
    const gchar *knoepfe[] = { "Ausscheiden lassen", "Abbrechen", NULL };

    a->s = s;
    a->id = sond_graph_node_get_id(n);
    gtk_alert_dialog_set_buttons(dialog, knoepfe);
    gtk_alert_dialog_set_default_button(dialog, 1);
    gtk_alert_dialog_set_cancel_button(dialog, 1);
    gtk_alert_dialog_choose(dialog, haupt_fenster(s), NULL, on_ausscheiden_antwort, a);
    g_object_unref(dialog);
    g_free(kuerzel);
}

/* ========================================================================
 * Aufbau
 * ======================================================================== */

static void on_wurzel_map(GtkWidget *widget, gpointer user_data) {
    laden(user_data);
}

static void on_wurzel_destroy(GtkWidget *widget, gpointer user_data) {
    SbSeite *s = user_data;

    if (s->knoten != NULL)
        g_ptr_array_unref(s->knoten);
    g_object_unref(s->client);
    g_free(s);
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, const gchar *tipp, GCallback cb, SbSeite *s) {
    GtkWidget *button = gtk_button_new_with_label(text);

    gtk_widget_set_tooltip_text(button, tipp);
    g_signal_connect(button, "clicked", cb, s);
    gtk_box_append(GTK_BOX(leiste), button);

    return button;
}

static GtkWidget* kopfzeile_neu(void) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    gtk_box_append(GTK_BOX(box), feld_label("Kürzel", BREITE_KUERZEL, FALSE));
    gtk_box_append(GTK_BOX(box), feld_label("Name", BREITE_NAME, TRUE));
    gtk_box_append(GTK_BOX(box), feld_label("Rolle", BREITE_ROLLE, FALSE));
    gtk_box_append(GTK_BOX(box), feld_label("Von", BREITE_DATUM, FALSE));
    gtk_box_append(GTK_BOX(box), feld_label("Bis", BREITE_DATUM, FALSE));
    gtk_box_append(GTK_BOX(box), feld_label("Konto", BREITE_KONTO, FALSE));
    gtk_widget_set_margin_start(box, 4);
    gtk_widget_set_margin_end(box, 4);
    gtk_widget_add_css_class(box, "heading");

    return box;
}

GtkWidget* sond_verwaltung_sb_seite_new(SondClient *client) {
    SbSeite *s = g_new0(SbSeite, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget *titel = gtk_label_new("Mitarbeiter");
    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *scroll = gtk_scrolled_window_new();

    s->client = g_object_ref(client);
    s->wurzel = box;

    gtk_widget_set_margin_start(box, 20);
    gtk_widget_set_margin_end(box, 20);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 20);

    gtk_widget_add_css_class(titel, "heading");
    gtk_widget_set_halign(titel, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), titel);

    knopf(leiste, "Neu", "Legt einen Mitarbeiter an", G_CALLBACK(on_neu_clicked), s);
    s->btn_bearbeiten = knopf(leiste, "Bearbeiten", "Ändert Name, Farbe, von und bis (Doppelklick)",
            G_CALLBACK(on_bearbeiten_clicked), s);
    s->btn_ausscheiden = knopf(leiste, "Ausscheiden lassen",
            "Setzt bis auf heute: der Mitarbeiter steht nicht mehr in den Auswahllisten",
            G_CALLBACK(on_ausscheiden_clicked), s);
    gtk_box_append(GTK_BOX(leiste), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    s->btn_zuordnen = knopf(leiste, "Mir zuordnen",
            "Ordnet Ihr Konto diesem Mitarbeiter zu (eine bisherige Zuordnung entfällt)",
            G_CALLBACK(on_zuordnen_clicked), s);
    s->btn_loesen = knopf(leiste, "Zuordnung lösen",
            "Löst die Zuordnung des Kontos (bei Ausgeschiedenen auch die eines anderen Kontos)",
            G_CALLBACK(on_loesen_clicked), s);

    GtkWidget *abstand = gtk_label_new("");

    gtk_widget_set_hexpand(abstand, TRUE);
    gtk_box_append(GTK_BOX(leiste), abstand);
    s->chk_ehemalige = gtk_check_button_new_with_label("Ehemalige anzeigen");
    g_signal_connect(s->chk_ehemalige, "toggled", G_CALLBACK(on_ehemalige_toggled), s);
    gtk_box_append(GTK_BOX(leiste), s->chk_ehemalige);
    gtk_box_append(GTK_BOX(box), leiste);

    s->l_status = gtk_label_new("");
    gtk_widget_set_halign(s->l_status, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), s->l_status);

    gtk_box_append(GTK_BOX(box), kopfzeile_neu());

    s->liste = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->liste), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
    g_signal_connect(s->liste, "row-selected", G_CALLBACK(on_auswahl), s);
    g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_zeile_aktiviert), s);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    gtk_widget_set_sensitive(s->btn_bearbeiten, FALSE);
    gtk_widget_set_sensitive(s->btn_ausscheiden, FALSE);
    gtk_widget_set_sensitive(s->btn_zuordnen, FALSE);
    gtk_widget_set_sensitive(s->btn_loesen, FALSE);

    g_signal_connect(box, "map", G_CALLBACK(on_wurzel_map), s);
    g_signal_connect(box, "destroy", G_CALLBACK(on_wurzel_destroy), s);

    return box;
}
