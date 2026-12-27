/*
 sond (sond_verwaltung_termine.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_verwaltung_termine.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_db.h"

#include <string.h>
#include <stdlib.h>

#define LOCK_GRUND "Bearbeitung"

#define BREITE_KUERZEL 8
#define BREITE_NAME 30
#define BREITE_DATUM 13

/* Grundstock für eine neue Datenbank: Kategorie, Kürzel, Name, in der Reihenfolge der Auswahl */
static const struct {
    const gchar *kat;
    const gchar *kuerzel;
    const gchar *name;
} GRUNDSTOCK[] = {
    { "G", "HV", "Hauptverhandlung" },
    { "G", "MV", "mündliche Verhandlung" },
    { "G", "GÜ", "Gütetermin" },
    { "G", "FeT", "früher erster Termin" },
    { "G", "KT", "Kammertermin" },
    { "G", "BEW", "Beweisaufnahme" },
    { "G", "SBV", "selbstständiges Beweisverfahren" },
    { "G", "ANH", "Anhörung" },
    { "G", "EÖ", "Erörterungstermin" },
    { "G", "VKD", "Verkündungstermin" },
    { "G", "HP", "Haftprüfung" },
    { "G", "HB-V", "Haftbefehlsverkündung" },
    { "G", "VERN", "richterliche Vernehmung" },
    { "D", "B", "Besprechung" },
    { "D", "T", "Telefontermin" },
    { "D", "V", "Videokonferenz" }
};

typedef struct {
    SondClient *client;
    GtkWidget *wurzel;
    GtkWidget *kategorien;      /* GtkListBox */
    GtkWidget *liste;
    GtkWidget *chk_ausgelaufene;
    GtkWidget *l_status;
    GtkWidget *btn_neu;
    GtkWidget *btn_umbenennen;
    GtkWidget *btn_auslaufen;
    GtkWidget *btn_hoch;
    GtkWidget *btn_runter;
    GtkWidget *btn_grundstock;  /* nur solange es gar keine Terminart gibt */
    GPtrArray *knoten;          /* SondGraphNode*, in Auswahlreihenfolge */
} TaSeite;

/* ========================================================================
 * Hilfen
 * ======================================================================== */

static gchar* eigenschaft(SondGraphNode *node, const gchar *key) {
    gchar *wert = sond_graph_node_get_property_string(node, key);

    return wert != NULL ? wert : g_strdup("");
}

static gboolean hat_wert(SondGraphNode *node, const gchar *key, const gchar *wert) {
    gchar *ist = eigenschaft(node, key);
    gboolean gleich = strcmp(ist, wert) == 0;

    g_free(ist);

    return gleich;
}

static gboolean ist_ausgelaufen(SondGraphNode *node) {
    gchar *bis = eigenschaft(node, "bis");
    gchar *heute = kal_heute_iso();
    gboolean ja = bis[0] != '\0' && strcmp(bis, heute) <= 0;

    g_free(bis);
    g_free(heute);

    return ja;
}

static gint art_vergleich(gconstpointer a, gconstpointer b) {
    SondGraphNode *x = *(SondGraphNode* const*)a;
    SondGraphNode *y = *(SondGraphNode* const*)b;
    gchar *sx = eigenschaft(x, "sort"), *sy = eigenschaft(y, "sort");
    gchar *nx = eigenschaft(x, "name"), *ny = eigenschaft(y, "name");
    gint cmp = atoi(sx) - atoi(sy);

    if (cmp == 0)
        cmp = g_utf8_collate(nx, ny);
    g_free(sx);
    g_free(sy);
    g_free(nx);
    g_free(ny);

    return cmp;
}

static GPtrArray* knoten_suchen(SondClient *client, GError **error) {
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();

    criteria->label = g_strdup("Terminart");
    criteria->limit = 0;

    GPtrArray *knoten = sond_client_search_nodes(client, criteria, error);

    sond_graph_node_search_criteria_free(criteria);
    if (knoten != NULL)
        g_ptr_array_sort(knoten, art_vergleich);

    return knoten;
}

static GtkWindow* haupt_fenster(TaSeite *s) {
    GtkRoot *root = gtk_widget_get_root(s->wurzel);

    return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void hinweis_zeigen(GtkWindow *parent, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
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

/* Eine Eigenschaft eines Knotens setzen: sperren, frisch laden, speichern, entsperren. @wert "" entfernt. */
static gboolean knoten_aendern(SondClient *client, gint64 id, const gchar *key, const gchar *wert, gchar **fehler) {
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

    if (node != NULL) {
        kal_eigenschaft_setzen(node, key, wert);
        ok = sond_client_save_node(client, node, &error);
        g_object_unref(node);
    }
    if (!ok)
        *fehler = kal_fehlertext(error);
    g_clear_error(&error);

    if (!sond_client_unlock_node(client, id, &error))
        g_warning("Terminart %" G_GINT64_FORMAT " nicht entsperrt: %s", id, error ? error->message : "?");
    g_clear_error(&error);

    return ok;
}

/* ========================================================================
 * Liste
 * ======================================================================== */

/* Kürzel der links gewählten Kategorie */
static const gchar* kategorie(TaSeite *s) {
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->kategorien));
    const gchar *k = row ? g_object_get_data(G_OBJECT(row), "kat") : NULL;

    return k != NULL ? k : "G";
}

static SondGraphNode* gewaehlter_knoten(TaSeite *s) {
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));
    guint idx = row ? GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(row), "idx")) : 0;

    return (idx > 0 && s->knoten != NULL && idx <= s->knoten->len) ? g_ptr_array_index(s->knoten, idx - 1) : NULL;
}

static gboolean sichtbar(TaSeite *s, SondGraphNode *n) {
    return hat_wert(n, "kat", kategorie(s))
            && (gtk_check_button_get_active(GTK_CHECK_BUTTON(s->chk_ausgelaufene)) || !ist_ausgelaufen(n));
}

/* Position der nächsten sichtbaren Art vor (-1) oder nach (+1) @n in s->knoten; -1, wenn es keine gibt */
static gint nachbar(TaSeite *s, SondGraphNode *n, gint richtung) {
    guint pos = 0;

    if (n == NULL || !g_ptr_array_find(s->knoten, n, &pos))
        return -1;
    for (gint i = (gint)pos + richtung; i >= 0 && i < (gint)s->knoten->len; i += richtung) {
        if (sichtbar(s, g_ptr_array_index(s->knoten, i)))
            return i;
    }

    return -1;
}

static void knoepfe_pruefen(TaSeite *s) {
    SondGraphNode *n = gewaehlter_knoten(s);

    gtk_widget_set_sensitive(s->btn_neu, TRUE);
    gtk_widget_set_sensitive(s->btn_umbenennen, n != NULL);
    gtk_widget_set_sensitive(s->btn_auslaufen, n != NULL);
    gtk_button_set_label(GTK_BUTTON(s->btn_auslaufen),
            n != NULL && ist_ausgelaufen(n) ? "Wieder einsetzen" : "Auslaufen lassen");
    gtk_widget_set_sensitive(s->btn_hoch, nachbar(s, n, -1) >= 0);
    gtk_widget_set_sensitive(s->btn_runter, nachbar(s, n, 1) >= 0);
}

static void liste_aufbauen(TaSeite *s, gint64 gewaehlt) {
    GtkListBoxRow *auswahl = NULL;
    guint anzahl = 0;

    if (s->knoten == NULL)
        return;
    gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
    for (guint i = 0; i < s->knoten->len; i++) {
        SondGraphNode *n = g_ptr_array_index(s->knoten, i);

        if (!sichtbar(s, n))
            continue;

        gchar *kuerzel = eigenschaft(n, "kuerzel");
        gchar *name = eigenschaft(n, "name");
        gchar *bis = eigenschaft(n, "bis");
        gchar *bis_text = kal_datum_anzeige(bis);
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *row = gtk_list_box_row_new();

        gtk_box_append(GTK_BOX(box), feld_label(kuerzel, BREITE_KUERZEL, FALSE));
        gtk_box_append(GTK_BOX(box), feld_label(name, BREITE_NAME, TRUE));
        gtk_box_append(GTK_BOX(box), feld_label(bis_text, BREITE_DATUM, FALSE));
        gtk_widget_set_margin_start(box, 4);
        gtk_widget_set_margin_end(box, 4);
        gtk_widget_set_margin_top(box, 3);
        gtk_widget_set_margin_bottom(box, 3);
        if (ist_ausgelaufen(n))
            gtk_widget_add_css_class(box, "dim-label");
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        g_object_set_data(G_OBJECT(row), "idx", GUINT_TO_POINTER(i + 1));
        gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
        anzahl++;
        if (gewaehlt > 0 && sond_graph_node_get_id(n) == gewaehlt)
            auswahl = GTK_LIST_BOX_ROW(row);

        g_free(kuerzel);
        g_free(name);
        g_free(bis);
        g_free(bis_text);
    }
    if (auswahl != NULL)
        gtk_list_box_select_row(GTK_LIST_BOX(s->liste), auswahl);

    gchar *status = g_strdup_printf("%u %s", anzahl, anzahl == 1 ? "Art" : "Arten");

    gtk_label_set_text(GTK_LABEL(s->l_status), status);
    g_free(status);
    knoepfe_pruefen(s);
}

static void laden(TaSeite *s, gint64 gewaehlt) {
    GError *error = NULL;
    SondGraphNode *alt = gewaehlter_knoten(s);

    if (gewaehlt == 0 && alt != NULL)
        gewaehlt = sond_graph_node_get_id(alt);

    GPtrArray *neu = knoten_suchen(s->client, &error);

    if (neu == NULL) {
        gchar *text = g_strdup_printf("Die Terminarten konnten nicht geladen werden: %s",
                error ? error->message : "unbekannter Fehler");

        gtk_label_set_text(GTK_LABEL(s->l_status), text);
        g_free(text);
        g_clear_error(&error);

        return;
    }
    /* Erst die Zeilen entfernen, ihre Positionen zeigen in das alte Feld */
    gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
    if (s->knoten != NULL)
        g_ptr_array_unref(s->knoten);
    s->knoten = neu;
    gtk_widget_set_visible(s->btn_grundstock, neu->len == 0);
    liste_aufbauen(s, gewaehlt);
}

/* Neue Terminart anlegen und gleich wieder freigeben; ID oder 0 */
static gint64 art_anlegen(SondClient *client, const gchar *kat, const gchar *kuerzel, const gchar *name,
        gint sort, gchar **fehler) {
    SondGraphNode *node = sond_graph_node_new();
    gchar *sort_text = g_strdup_printf("%d", sort);
    GError *error = NULL;
    gint64 id = 0;

    sond_graph_node_set_label(node, "Terminart");
    kal_eigenschaft_setzen(node, "name", name);
    kal_eigenschaft_setzen(node, "kuerzel", kuerzel);
    kal_eigenschaft_setzen(node, "kat", kat);
    kal_eigenschaft_setzen(node, "sort", sort_text);
    g_free(sort_text);
    if (!sond_client_create_and_lock_node(client, node, LOCK_GRUND, &error)) {
        *fehler = kal_fehlertext(error);
    } else {
        id = sond_graph_node_get_id(node);
        g_clear_error(&error);
        if (!sond_client_unlock_node(client, id, &error))
            g_warning("Terminart %" G_GINT64_FORMAT " nicht entsperrt: %s", id, error ? error->message : "?");
    }
    g_clear_error(&error);
    g_object_unref(node);

    return id;
}

/* ========================================================================
 * Dialog Neu / Umbenennen
 * ======================================================================== */

typedef struct {
    TaSeite *s;
    gint64 id;                  /* 0 = neu */
    gchar *kat;
    GtkWidget *fenster;
    GtkWidget *e_kuerzel;
    GtkWidget *e_name;
    GtkWidget *l_meldung;
} Dlg;

static void dlg_free(gpointer data) {
    Dlg *d = data;

    g_free(d->kat);
    g_free(d);
}

/* Das Kürzel ist über alle Arten eindeutig, der Name innerhalb der Kategorie. NULL = in Ordnung. */
static const gchar* pruefen(GPtrArray *alle, gint64 id, const gchar *kat, const gchar *kuerzel,
        const gchar *name) {
    gchar *k_neu = g_utf8_casefold(kuerzel, -1);
    gchar *n_neu = g_utf8_casefold(name, -1);
    const gchar *fehler = NULL;

    for (guint i = 0; fehler == NULL && i < alle->len; i++) {
        SondGraphNode *n = g_ptr_array_index(alle, i);

        if (sond_graph_node_get_id(n) == id)
            continue;

        gchar *k = eigenschaft(n, "kuerzel");
        gchar *nm = eigenschaft(n, "name");
        gchar *k_alt = g_utf8_casefold(k, -1);
        gchar *n_alt = g_utf8_casefold(nm, -1);

        if (id == 0 && strcmp(k_alt, k_neu) == 0)
            fehler = "Dieses Kürzel gibt es schon (vielleicht ausgelaufen oder in der anderen Kategorie).";
        else if (hat_wert(n, "kat", kat) && strcmp(n_alt, n_neu) == 0)
            fehler = "Diesen Namen gibt es in der Kategorie schon.";
        g_free(k);
        g_free(nm);
        g_free(k_alt);
        g_free(n_alt);
    }
    g_free(k_neu);
    g_free(n_neu);

    return fehler;
}

static void on_dlg_ok(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    TaSeite *s = d->s;
    gchar *kuerzel = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_kuerzel))));
    gchar *name = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_name))));
    GError *error = NULL;
    GPtrArray *alle = NULL;
    gchar *fehler = NULL;
    gint64 id = d->id;

    if (kuerzel[0] == '\0' || name[0] == '\0') {
        fehler = g_strdup("Bitte Kürzel und Name eintragen.");
        goto ende;
    }
    alle = knoten_suchen(s->client, &error);
    if (alle == NULL) {
        fehler = kal_fehlertext(error);
        goto ende;
    }
    fehler = g_strdup(pruefen(alle, d->id, d->kat, kuerzel, name));
    if (fehler != NULL)
        goto ende;

    if (d->id > 0) {
        knoten_aendern(s->client, d->id, "name", name, &fehler);
    } else {
        gint sort = 0;

        for (guint i = 0; i < alle->len; i++) {
            gchar *wert = eigenschaft(g_ptr_array_index(alle, i), "sort");

            sort = MAX(sort, atoi(wert));
            g_free(wert);
        }
        id = art_anlegen(s->client, d->kat, kuerzel, name, sort + 10, &fehler);
    }

ende:
    g_clear_error(&error);
    if (alle != NULL)
        g_ptr_array_unref(alle);
    g_free(kuerzel);
    g_free(name);
    if (fehler != NULL) {
        gtk_label_set_text(GTK_LABEL(d->l_meldung), fehler);
        g_free(fehler);

        return;
    }
    gtk_window_destroy(GTK_WINDOW(d->fenster));
    laden(s, id);
}

static void on_dlg_abbrechen(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;

    gtk_window_destroy(GTK_WINDOW(d->fenster));
}

static GtkWidget* dlg_zeile(GtkWidget *grid, gint reihe, const gchar *beschriftung) {
    GtkWidget *label = gtk_label_new(beschriftung);
    GtkWidget *feld = gtk_entry_new();

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_grid_attach(GTK_GRID(grid), label, 0, reihe, 1, 1);
    gtk_widget_set_hexpand(feld, TRUE);
    gtk_entry_set_activates_default(GTK_ENTRY(feld), TRUE);
    gtk_grid_attach(GTK_GRID(grid), feld, 1, reihe, 1, 1);

    return feld;
}

/* @n NULL: neue Art in der gewählten Kategorie anlegen, sonst umbenennen */
static void dialog_oeffnen(TaSeite *s, SondGraphNode *n) {
    Dlg *d = g_new0(Dlg, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *grid = gtk_grid_new();

    d->s = s;
    d->id = n != NULL ? sond_graph_node_get_id(n) : 0;
    d->kat = g_strdup(kategorie(s));
    d->fenster = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(d->fenster), n != NULL ? "Terminart umbenennen" : "Neue Terminart");
    gtk_window_set_modal(GTK_WINDOW(d->fenster), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(d->fenster), haupt_fenster(s));
    gtk_window_set_default_size(GTK_WINDOW(d->fenster), 380, -1);
    g_object_set_data_full(G_OBJECT(d->fenster), "dlg", d, dlg_free);

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);

    d->e_kuerzel = dlg_zeile(grid, 0, "Kürzel");
    gtk_entry_set_max_length(GTK_ENTRY(d->e_kuerzel), 8);
    gtk_widget_set_tooltip_text(d->e_kuerzel, "Steht in den Terminen und in der Kalenderzeile, später nicht änderbar");
    d->e_name = dlg_zeile(grid, 1, "Name");
    gtk_box_append(GTK_BOX(box), grid);

    d->l_meldung = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(d->l_meldung), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->l_meldung), TRUE);
    gtk_widget_add_css_class(d->l_meldung, "error");
    gtk_box_append(GTK_BOX(box), d->l_meldung);

    GtkWidget *knoepfe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");
    GtkWidget *ok = gtk_button_new_with_label("Speichern");

    gtk_widget_set_halign(knoepfe, GTK_ALIGN_END);
    g_signal_connect(abbrechen, "clicked", G_CALLBACK(on_dlg_abbrechen), d);
    gtk_widget_add_css_class(ok, "suggested-action");
    g_signal_connect(ok, "clicked", G_CALLBACK(on_dlg_ok), d);
    gtk_box_append(GTK_BOX(knoepfe), abbrechen);
    gtk_box_append(GTK_BOX(knoepfe), ok);
    gtk_box_append(GTK_BOX(box), knoepfe);
    gtk_window_set_child(GTK_WINDOW(d->fenster), box);
    gtk_window_set_default_widget(GTK_WINDOW(d->fenster), ok);

    if (n != NULL) {
        gchar *kuerzel = eigenschaft(n, "kuerzel");
        gchar *name = eigenschaft(n, "name");

        gtk_editable_set_text(GTK_EDITABLE(d->e_kuerzel), kuerzel);
        gtk_widget_set_sensitive(d->e_kuerzel, FALSE);
        gtk_editable_set_text(GTK_EDITABLE(d->e_name), name);
        g_free(kuerzel);
        g_free(name);
    }
    gtk_window_present(GTK_WINDOW(d->fenster));
}

/* ========================================================================
 * Knöpfe
 * ======================================================================== */

static void on_neu_clicked(GtkButton *button, gpointer user_data) {
    dialog_oeffnen(user_data, NULL);
}

static void on_umbenennen_clicked(GtkButton *button, gpointer user_data) {
    TaSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    if (n != NULL)
        dialog_oeffnen(s, n);
}

static void aenderung_melden(TaSeite *s, gint64 id, gchar *fehler) {
    if (fehler != NULL)
        hinweis_zeigen(haupt_fenster(s), fehler);
    g_free(fehler);
    laden(s, id);
}

static void on_grundstock_clicked(GtkButton *button, gpointer user_data) {
    TaSeite *s = user_data;
    GError *error = NULL;
    GPtrArray *alle = knoten_suchen(s->client, &error);
    gchar *fehler = NULL;

    /* Inzwischen von anderer Seite angelegt? */
    if (alle == NULL) {
        fehler = kal_fehlertext(error);
        g_clear_error(&error);
    } else if (alle->len == 0) {
        for (guint i = 0; fehler == NULL && i < G_N_ELEMENTS(GRUNDSTOCK); i++)
            art_anlegen(s->client, GRUNDSTOCK[i].kat, GRUNDSTOCK[i].kuerzel, GRUNDSTOCK[i].name,
                    (gint)(i + 1) * 10, &fehler);
    }
    if (alle != NULL)
        g_ptr_array_unref(alle);
    aenderung_melden(s, 0, fehler);
}

static void on_auslaufen_clicked(GtkButton *button, gpointer user_data) {
    TaSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);
    gchar *fehler = NULL;

    if (n == NULL)
        return;

    gint64 id = sond_graph_node_get_id(n);

    gchar *heute = kal_heute_iso();

    knoten_aendern(s->client, id, "bis", ist_ausgelaufen(n) ? "" : heute, &fehler);
    g_free(heute);
    aenderung_melden(s, id, fehler);
}

/* Mit der sichtbaren Nachbarin tauschen und die Kategorie neu durchzählen */
static void verschieben(TaSeite *s, gint richtung) {
    SondGraphNode *n = gewaehlter_knoten(s);
    gint ziel = nachbar(s, n, richtung);
    guint pos = 0;
    gchar *fehler = NULL;

    if (ziel < 0 || !g_ptr_array_find(s->knoten, n, &pos))
        return;

    gint64 id = sond_graph_node_get_id(n);
    gint nr = 0;
    gboolean ok = TRUE;

    s->knoten->pdata[pos] = s->knoten->pdata[ziel];
    s->knoten->pdata[ziel] = n;
    for (guint i = 0; ok && i < s->knoten->len; i++) {
        SondGraphNode *k = g_ptr_array_index(s->knoten, i);

        if (!hat_wert(k, "kat", kategorie(s)))
            continue;

        gchar *sort = g_strdup_printf("%d", ++nr * 10);

        if (!hat_wert(k, "sort", sort))
            ok = knoten_aendern(s->client, sond_graph_node_get_id(k), "sort", sort, &fehler);
        g_free(sort);
    }
    aenderung_melden(s, id, fehler);
}

static void on_hoch_clicked(GtkButton *button, gpointer user_data) {
    verschieben(user_data, -1);
}

static void on_runter_clicked(GtkButton *button, gpointer user_data) {
    verschieben(user_data, 1);
}

static void on_auswahl(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    /* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
    if (gtk_widget_get_root(GTK_WIDGET(box)) == NULL)
        return;
    knoepfe_pruefen(user_data);
}

static void on_zeile_aktiviert(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    gtk_list_box_select_row(box, row);
    on_umbenennen_clicked(NULL, user_data);
}

static void on_kategorie_gewaehlt(GtkListBox *box, GtkListBoxRow *row, gpointer user_data) {
    if (gtk_widget_get_root(GTK_WIDGET(box)) == NULL)
        return;
    liste_aufbauen(user_data, 0);
}

static void on_ausgelaufene_toggled(GtkCheckButton *button, gpointer user_data) {
    TaSeite *s = user_data;
    SondGraphNode *n = gewaehlter_knoten(s);

    liste_aufbauen(s, n ? sond_graph_node_get_id(n) : 0);
}

/* ========================================================================
 * Aufbau
 * ======================================================================== */

static void on_wurzel_map(GtkWidget *widget, gpointer user_data) {
    laden(user_data, 0);
}

static void on_wurzel_destroy(GtkWidget *widget, gpointer user_data) {
    TaSeite *s = user_data;

    if (s->knoten != NULL)
        g_ptr_array_unref(s->knoten);
    g_object_unref(s->client);
    g_free(s);
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, const gchar *tipp, GCallback cb, TaSeite *s) {
    GtkWidget *button = gtk_button_new_with_label(text);

    gtk_widget_set_tooltip_text(button, tipp);
    gtk_widget_set_sensitive(button, FALSE);
    g_signal_connect(button, "clicked", cb, s);
    gtk_box_append(GTK_BOX(leiste), button);

    return button;
}

static void kategorie_anhaengen(GtkWidget *liste, const gchar *kat, const gchar *name) {
    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *label = gtk_label_new(name);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_widget_set_margin_start(label, 8);
    gtk_widget_set_margin_end(label, 8);
    gtk_widget_set_margin_top(label, 6);
    gtk_widget_set_margin_bottom(label, 6);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
    g_object_set_data(G_OBJECT(row), "kat", (gpointer)kat);
    gtk_list_box_append(GTK_LIST_BOX(liste), row);
}

GtkWidget* sond_verwaltung_termine_seite_new(SondClient *client) {
    TaSeite *s = g_new0(TaSeite, 1);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    GtkWidget *rechts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    guint n = 0;
    const KalKategorie *kategorien = kal_kategorien(&n);

    s->client = g_object_ref(client);
    s->wurzel = box;

    gtk_widget_set_margin_start(box, 20);
    gtk_widget_set_margin_end(box, 20);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 20);

    s->kategorien = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->kategorien), GTK_SELECTION_BROWSE);
    gtk_widget_set_valign(s->kategorien, GTK_ALIGN_START);
    for (guint i = 0; i < n; i++) {
        if (strcmp(kategorien[i].akte, "keine") != 0)
            kategorie_anhaengen(s->kategorien, kategorien[i].kuerzel, kategorien[i].name);
    }
    gtk_list_box_select_row(GTK_LIST_BOX(s->kategorien),
            gtk_list_box_get_row_at_index(GTK_LIST_BOX(s->kategorien), 0));
    gtk_box_append(GTK_BOX(box), s->kategorien);

    s->btn_neu = knopf(leiste, "Neu", "Legt eine Art in der gewählten Kategorie an", G_CALLBACK(on_neu_clicked), s);
    s->btn_umbenennen = knopf(leiste, "Umbenennen", "Ändert den Namen, das Kürzel bleibt (Doppelklick)",
            G_CALLBACK(on_umbenennen_clicked), s);
    s->btn_auslaufen = knopf(leiste, "Auslaufen lassen",
            "Die Art wird nicht mehr angeboten, vorhandene Termine behalten sie", G_CALLBACK(on_auslaufen_clicked), s);
    s->btn_hoch = knopf(leiste, "\xE2\x96\xB2", "In der Auswahl nach oben", G_CALLBACK(on_hoch_clicked), s);
    s->btn_runter = knopf(leiste, "\xE2\x96\xBC", "In der Auswahl nach unten", G_CALLBACK(on_runter_clicked), s);

    s->btn_grundstock = knopf(leiste, "Grundstock anlegen", "Legt die üblichen Terminarten an",
            G_CALLBACK(on_grundstock_clicked), s);
    gtk_widget_set_sensitive(s->btn_grundstock, TRUE);
    gtk_widget_set_visible(s->btn_grundstock, FALSE);

    GtkWidget *abstand = gtk_label_new("");

    gtk_widget_set_hexpand(abstand, TRUE);
    gtk_box_append(GTK_BOX(leiste), abstand);
    s->chk_ausgelaufene = gtk_check_button_new_with_label("Ausgelaufene anzeigen");
    g_signal_connect(s->chk_ausgelaufene, "toggled", G_CALLBACK(on_ausgelaufene_toggled), s);
    gtk_box_append(GTK_BOX(leiste), s->chk_ausgelaufene);
    gtk_box_append(GTK_BOX(rechts), leiste);

    s->l_status = gtk_label_new("");
    gtk_widget_set_halign(s->l_status, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(rechts), s->l_status);

    gtk_box_append(GTK_BOX(kopf), feld_label("Kürzel", BREITE_KUERZEL, FALSE));
    gtk_box_append(GTK_BOX(kopf), feld_label("Name", BREITE_NAME, TRUE));
    gtk_box_append(GTK_BOX(kopf), feld_label("Ausgelaufen", BREITE_DATUM, FALSE));
    gtk_widget_set_margin_start(kopf, 4);
    gtk_widget_set_margin_end(kopf, 4);
    gtk_widget_add_css_class(kopf, "heading");
    gtk_box_append(GTK_BOX(rechts), kopf);

    s->liste = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(s->liste), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
    g_signal_connect(s->liste, "row-selected", G_CALLBACK(on_auswahl), s);
    g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_zeile_aktiviert), s);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(rechts), scroll);
    gtk_widget_set_hexpand(rechts, TRUE);
    gtk_box_append(GTK_BOX(box), rechts);

    g_signal_connect(s->kategorien, "row-selected", G_CALLBACK(on_kategorie_gewaehlt), s);
    g_signal_connect(box, "map", G_CALLBACK(on_wurzel_map), s);
    g_signal_connect(box, "destroy", G_CALLBACK(on_wurzel_destroy), s);

    return box;
}
