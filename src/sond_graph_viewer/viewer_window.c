/*
 sond (viewer_window.c) - Akten, Beweisstücke, Unterlagen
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

#include "viewer_window.h"
#include "viewer_kurztext.h"

#include "../sond_graph/sond_graph_db.h"
#include "../sond_graph/sond_graph_edge.h"
#include "../sond_graph/sond_graph_node.h"
#include "../sond_graph/sond_graph_property.h"
#include "../sond_log_and_error.h"

#define EINGEHEND_SEITE 200
#define SUCHE_MAX 200

/* Spalten der Kantenlisten */
enum {
    COL_EDGE_TEXT,
    COL_LABEL,
    COL_OTHER,
    COL_PROPS,
    COL_EDGE_ID,
    COL_OTHER_ID,
    N_COLS
};

typedef struct {
    GtkWidget *scroll;
    GtkWidget *view;
    GtkTreeStore *store;
} PropsView;

typedef struct {
    gboolean edge;
    gint64 id;
} HistEntry;

struct _GraphViewer {
    GtkWidget *window;
    MYSQL *conn;
    GtkWidget *id_entry;
    GtkWidget *btn_back;
    GtkWidget *btn_fwd;
    GtkWidget *stack;
    GtkWidget *status;
    GArray *hist;
    gint pos;

    /* Knotenseite */
    GtkWidget *n_head;
    GtkWidget *n_times;
    PropsView n_props;
    GtkListStore *out_store;
    GtkWidget *out_title;
    GtkListStore *in_store;
    GtkWidget *in_title;
    GtkWidget *in_more;
    gint64 cur_node;
    guint in_loaded;
    guint in_total;

    /* Kantenseite */
    GtkWidget *e_head;
    GtkWidget *e_times;
    PropsView e_props;
    GtkWidget *src_head;
    GtkWidget *dst_head;
    PropsView src_props;
    PropsView dst_props;
    gint64 src_id;
    gint64 dst_id;

    /* Suche */
    GtkWidget *search_win;
    GtkWidget *search_label;
    GtkWidget *search_key;
    GtkWidget *search_value;
    GtkWidget *search_info;
    GtkListStore *search_store;
};

static void show_node(GraphViewer *v, gint64 id, gboolean push);
static void show_edge(GraphViewer *v, gint64 id, gboolean push);

/* ========================================================================
 * Hilfen
 * ======================================================================== */

static void set_status(GraphViewer *v, const gchar *text) {
    gtk_label_set_text(GTK_LABEL(v->status), text ? text : "");
}

static void set_error(GraphViewer *v, const gchar *what, GError *error) {
    gchar *msg = g_strdup_printf("%s: %s", what, error ? error->message : "unbekannter Fehler");

    set_status(v, msg);
    g_free(msg);
}

static gchar* times_text(GDateTime *created, GDateTime *updated) {
    gchar *c = created ? g_date_time_format(created, "%Y-%m-%d %H:%M:%S") : g_strdup("?");
    gchar *u = updated ? g_date_time_format(updated, "%Y-%m-%d %H:%M:%S") : g_strdup("?");
    gchar *text = g_strdup_printf("angelegt %s, geändert %s", c, u);

    g_free(c);
    g_free(u);

    return text;
}

static GtkWidget* make_title(const gchar *text) {
    GtkWidget *label = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);
    gtk_widget_set_margin_top(label, 4);
    gtk_widget_set_margin_start(label, 6);

    return label;
}

/* ========================================================================
 * Property-Baum
 * ======================================================================== */

static void props_view_init(PropsView *pv) {
    pv->store = gtk_tree_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    pv->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(pv->store));

    GtkCellRenderer *r1 = gtk_cell_renderer_text_new();
    GtkCellRenderer *r2 = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c1 = gtk_tree_view_column_new_with_attributes("Property", r1, "text", 0, NULL);
    GtkTreeViewColumn *c2 = gtk_tree_view_column_new_with_attributes("Werte", r2, "text", 1, NULL);

    gtk_tree_view_column_set_resizable(c1, TRUE);
    gtk_tree_view_column_set_min_width(c1, 160);
    gtk_tree_view_append_column(GTK_TREE_VIEW(pv->view), c1);
    gtk_tree_view_append_column(GTK_TREE_VIEW(pv->view), c2);

    pv->scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(pv->scroll), pv->view);
    gtk_widget_set_vexpand(pv->scroll, TRUE);
    gtk_widget_set_hexpand(pv->scroll, TRUE);
}

static void props_store_fill(GtkTreeStore *store, GtkTreeIter *parent, GPtrArray *props) {
    for (guint i = 0; props != NULL && i < props->len; i++) {
        SondGraphProperty *p = g_ptr_array_index(props, i);
        GPtrArray *values = sond_graph_property_get_values(p);
        GString *text = g_string_new(NULL);
        GtkTreeIter iter;

        for (guint k = 0; values != NULL && k < values->len; k++)
            g_string_append_printf(text, "%s%s", k ? " | " : "", (gchar*)g_ptr_array_index(values, k));

        gtk_tree_store_append(store, &iter, parent);
        gtk_tree_store_set(store, &iter, 0, sond_graph_property_get_key(p), 1, text->str, -1);
        g_string_free(text, TRUE);

        props_store_fill(store, &iter, sond_graph_property_get_properties(p));
    }
}

static void props_view_set(PropsView *pv, GPtrArray *props) {
    gtk_tree_store_clear(pv->store);
    props_store_fill(pv->store, NULL, props);
    gtk_tree_view_expand_all(GTK_TREE_VIEW(pv->view));
}

/* ========================================================================
 * Kantenlisten
 * ======================================================================== */

static GtkWidget* edge_list_new(GraphViewer *v, GtkListStore **store_out,
        GCallback on_activated, const gchar *other_title) {
    GtkListStore *store = gtk_list_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
            G_TYPE_STRING, G_TYPE_INT64, G_TYPE_INT64);
    GtkWidget *view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    const gchar *titles[] = {"Kante", "Label", other_title, "Properties"};
    gint cols[] = {COL_EDGE_TEXT, COL_LABEL, COL_OTHER, COL_PROPS};

    for (guint i = 0; i < 4; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(titles[i], r, "text",
                cols[i], NULL);

        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    }
    gtk_tree_view_set_activate_on_single_click(GTK_TREE_VIEW(view), FALSE);
    g_signal_connect(view, "row-activated", on_activated, v);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_hexpand(scroll, TRUE);

    *store_out = store;

    return scroll;
}

/* Zeilen für Kanten; other ist bei ausgehenden das Ziel, bei eingehenden die Quelle */
static void edge_store_add(GraphViewer *v, GtkListStore *store, GPtrArray *edges, gboolean incoming) {
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < edges->len; i++) {
        SondGraphEdge *e = g_ptr_array_index(edges, i);
        gint64 other = incoming ? sond_graph_edge_get_source_id(e) : sond_graph_edge_get_target_id(e);

        g_array_append_val(ids, other);
    }

    GHashTable *texts = viewer_kurztexte(v->conn, (gint64*)ids->data, ids->len);

    for (guint i = 0; i < edges->len; i++) {
        SondGraphEdge *e = g_ptr_array_index(edges, i);
        gint64 other = incoming ? sond_graph_edge_get_source_id(e) : sond_graph_edge_get_target_id(e);
        const gchar *kurz = g_hash_table_lookup(texts, &other);
        gchar *edge_text = g_strdup_printf("%" G_GINT64_FORMAT, sond_graph_edge_get_id(e));
        gchar *other_text = g_strdup_printf("#%" G_GINT64_FORMAT " %s", other, kurz ? kurz : "(fehlt)");
        gchar *props = viewer_props_text(sond_graph_edge_get_properties(e));
        GtkTreeIter iter;

        gtk_list_store_append(store, &iter);
        gtk_list_store_set(store, &iter, COL_EDGE_TEXT, edge_text, COL_LABEL,
                sond_graph_edge_get_label(e), COL_OTHER, other_text, COL_PROPS, props,
                COL_EDGE_ID, sond_graph_edge_get_id(e), COL_OTHER_ID, other, -1);
        g_free(edge_text);
        g_free(other_text);
        g_free(props);
    }

    g_hash_table_unref(texts);
    g_array_unref(ids);
}

/* Doppelklick auf eine Zeile: in der Spalte "Gegenknoten" zum Knoten, sonst zur Kante */
static void on_edge_row_activated(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column,
        gpointer data) {
    GraphViewer *v = data;
    GtkTreeModel *model = gtk_tree_view_get_model(view);
    GtkTreeIter iter;
    gint64 edge_id = 0;
    gint64 other_id = 0;

    if (!gtk_tree_model_get_iter(model, &iter, path))
        return;
    gtk_tree_model_get(model, &iter, COL_EDGE_ID, &edge_id, COL_OTHER_ID, &other_id, -1);

    if (column == gtk_tree_view_get_column(view, 2))
        show_node(v, other_id, TRUE);
    else
        show_edge(v, edge_id, TRUE);
}

/* ========================================================================
 * Verlauf
 * ======================================================================== */

static void hist_update_buttons(GraphViewer *v) {
    gtk_widget_set_sensitive(v->btn_back, v->pos > 0);
    gtk_widget_set_sensitive(v->btn_fwd, v->pos + 1 < (gint)v->hist->len);
}

static void hist_push(GraphViewer *v, gboolean edge, gint64 id) {
    HistEntry e = {edge, id};

    if (v->pos >= 0 && v->pos < (gint)v->hist->len) {
        HistEntry *cur = &g_array_index(v->hist, HistEntry, v->pos);

        if (cur->edge == edge && cur->id == id) {
            hist_update_buttons(v);
            return;
        }
    }
    if (v->pos + 1 < (gint)v->hist->len)
        g_array_set_size(v->hist, v->pos + 1);
    g_array_append_val(v->hist, e);
    v->pos = (gint)v->hist->len - 1;
    hist_update_buttons(v);
}

static void hist_goto(GraphViewer *v, gint pos) {
    if (pos < 0 || pos >= (gint)v->hist->len)
        return;
    v->pos = pos;

    HistEntry e = g_array_index(v->hist, HistEntry, pos);

    if (e.edge)
        show_edge(v, e.id, FALSE);
    else
        show_node(v, e.id, FALSE);
    hist_update_buttons(v);
}

static void on_back(GtkButton *button, gpointer data) {
    GraphViewer *v = data;

    hist_goto(v, v->pos - 1);
}

static void on_forward(GtkButton *button, gpointer data) {
    GraphViewer *v = data;

    hist_goto(v, v->pos + 1);
}

/* ========================================================================
 * Knotenseite
 * ======================================================================== */

static void in_title_update(GraphViewer *v) {
    gchar *text = g_strdup_printf("◀ Eingehende Kanten (%u von %u)", v->in_loaded, v->in_total);

    gtk_label_set_text(GTK_LABEL(v->in_title), text);
    g_free(text);
    gtk_widget_set_visible(v->in_more, v->in_loaded < v->in_total);
}

static gboolean in_load_page(GraphViewer *v) {
    GError *error = NULL;
    GPtrArray *edges = sond_graph_db_load_incoming_edges(v->conn, v->cur_node, EINGEHEND_SEITE,
            v->in_loaded, &v->in_total, &error);

    if (edges == NULL) {
        set_error(v, "Eingehende Kanten", error);
        g_clear_error(&error);
        return FALSE;
    }

    edge_store_add(v, v->in_store, edges, TRUE);
    v->in_loaded += edges->len;
    g_ptr_array_unref(edges);
    in_title_update(v);

    return TRUE;
}

static void on_in_more(GtkButton *button, gpointer data) {
    in_load_page(data);
}

static void show_node(GraphViewer *v, gint64 id, gboolean push) {
    GError *error = NULL;
    SondGraphNode *node = sond_graph_db_load_node(v->conn, id, &error);

    if (node == NULL) {
        set_error(v, "Knoten laden", error);
        g_clear_error(&error);
        return;
    }
    set_status(v, NULL);

    v->cur_node = id;

    gchar *kurz = viewer_kurztext_node(node);
    gchar *head = g_strdup_printf("Knoten %" G_GINT64_FORMAT " · %s", id, kurz);
    gchar *times = times_text(sond_graph_node_get_created_at(node), sond_graph_node_get_updated_at(node));

    gtk_label_set_markup(GTK_LABEL(v->n_head), "");
    gtk_label_set_text(GTK_LABEL(v->n_head), head);
    gtk_label_set_text(GTK_LABEL(v->n_times), times);
    g_free(kurz);
    g_free(head);
    g_free(times);

    props_view_set(&v->n_props, sond_graph_node_get_properties(node));

    GPtrArray *out = sond_graph_node_get_outgoing_edges(node);
    gchar *out_title = g_strdup_printf("Ausgehende Kanten (%u) ▶", out ? out->len : 0);

    gtk_list_store_clear(v->out_store);
    if (out != NULL && out->len > 0)
        edge_store_add(v, v->out_store, out, FALSE);
    gtk_label_set_text(GTK_LABEL(v->out_title), out_title);
    g_free(out_title);

    gtk_list_store_clear(v->in_store);
    v->in_loaded = 0;
    v->in_total = 0;
    in_load_page(v);

    g_object_unref(node);

    gchar *id_text = g_strdup_printf("%" G_GINT64_FORMAT, id);

    gtk_editable_set_text(GTK_EDITABLE(v->id_entry), id_text);
    g_free(id_text);
    gtk_stack_set_visible_child_name(GTK_STACK(v->stack), "node");

    if (push)
        hist_push(v, FALSE, id);
}

/* ========================================================================
 * Kantenseite
 * ======================================================================== */

static void fill_end(GraphViewer *v, GtkWidget *head, PropsView *pv, const gchar *role, gint64 id) {
    GError *error = NULL;
    SondGraphNode *node = sond_graph_db_load_node_plain(v->conn, id, &error);

    if (node == NULL) {
        gchar *text = g_strdup_printf("%s: Knoten %" G_GINT64_FORMAT " fehlt", role, id);

        gtk_label_set_text(GTK_LABEL(head), text);
        g_free(text);
        gtk_tree_store_clear(pv->store);
        g_clear_error(&error);
        return;
    }

    gchar *kurz = viewer_kurztext_node(node);
    gchar *text = g_strdup_printf("%s: Knoten %" G_GINT64_FORMAT " · %s", role, id, kurz);

    gtk_label_set_text(GTK_LABEL(head), text);
    props_view_set(pv, sond_graph_node_get_properties(node));
    g_free(kurz);
    g_free(text);
    g_object_unref(node);
}

static void show_edge(GraphViewer *v, gint64 id, gboolean push) {
    GError *error = NULL;
    SondGraphEdge *edge = sond_graph_db_load_edge(v->conn, id, &error);

    if (edge == NULL) {
        set_error(v, "Kante laden", error);
        g_clear_error(&error);
        return;
    }
    set_status(v, NULL);

    v->src_id = sond_graph_edge_get_source_id(edge);
    v->dst_id = sond_graph_edge_get_target_id(edge);

    gchar *head = g_strdup_printf("Kante %" G_GINT64_FORMAT " · %s", id, sond_graph_edge_get_label(edge));
    gchar *times = times_text(sond_graph_edge_get_created_at(edge), sond_graph_edge_get_updated_at(edge));

    gtk_label_set_text(GTK_LABEL(v->e_head), head);
    gtk_label_set_text(GTK_LABEL(v->e_times), times);
    g_free(head);
    g_free(times);

    props_view_set(&v->e_props, sond_graph_edge_get_properties(edge));
    fill_end(v, v->src_head, &v->src_props, "Quelle", v->src_id);
    fill_end(v, v->dst_head, &v->dst_props, "Ziel", v->dst_id);
    g_object_unref(edge);

    gchar *id_text = g_strdup_printf("e%" G_GINT64_FORMAT, id);

    gtk_editable_set_text(GTK_EDITABLE(v->id_entry), id_text);
    g_free(id_text);
    gtk_stack_set_visible_child_name(GTK_STACK(v->stack), "edge");

    if (push)
        hist_push(v, TRUE, id);
}

static void on_open_src(GtkButton *button, gpointer data) {
    GraphViewer *v = data;

    show_node(v, v->src_id, TRUE);
}

static void on_open_dst(GtkButton *button, gpointer data) {
    GraphViewer *v = data;

    show_node(v, v->dst_id, TRUE);
}

/* ========================================================================
 * Eingabefeld und Suche
 * ======================================================================== */

/* "123" öffnet den Knoten, "e123" oder "k123" die Kante */
static void on_id_activate(GtkEntry *entry, gpointer data) {
    GraphViewer *v = data;
    const gchar *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    gboolean edge = FALSE;

    while (*text == ' ')
        text++;
    if (*text == 'e' || *text == 'E' || *text == 'k' || *text == 'K') {
        edge = TRUE;
        text++;
    }

    gchar *end = NULL;
    gint64 id = g_ascii_strtoll(text, &end, 10);

    if (end == text || id <= 0) {
        set_status(v, "Bitte eine Knoten-ID (123) oder Kanten-ID (e123) eingeben");
        return;
    }
    if (edge)
        show_edge(v, id, TRUE);
    else
        show_node(v, id, TRUE);
}

static void on_search_row_activated(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *column,
        gpointer data) {
    GraphViewer *v = data;
    GtkTreeModel *model = gtk_tree_view_get_model(view);
    GtkTreeIter iter;
    gint64 id = 0;

    if (gtk_tree_model_get_iter(model, &iter, path)) {
        gtk_tree_model_get(model, &iter, 0, &id, -1);
        show_node(v, id, TRUE);
    }
}

static void on_search_run(GtkWidget *widget, gpointer data) {
    GraphViewer *v = data;
    const gchar *label = gtk_editable_get_text(GTK_EDITABLE(v->search_label));
    const gchar *key = gtk_editable_get_text(GTK_EDITABLE(v->search_key));
    const gchar *value = gtk_editable_get_text(GTK_EDITABLE(v->search_value));
    SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
    GError *error = NULL;

    if (label[0] != '\0')
        criteria->label = g_strdup(label);
    if (key[0] != '\0' && value[0] != '\0')
        sond_graph_node_search_criteria_add_property_filter(criteria, key, value);
    criteria->limit = SUCHE_MAX;

    GPtrArray *nodes = sond_graph_db_search_nodes(v->conn, criteria, &error);

    sond_graph_node_search_criteria_free(criteria);
    gtk_list_store_clear(v->search_store);

    if (nodes == NULL) {
        gchar *msg = g_strdup_printf("Suche: %s", error ? error->message : "Fehler");

        gtk_label_set_text(GTK_LABEL(v->search_info), msg);
        g_free(msg);
        g_clear_error(&error);
        return;
    }

    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

    for (guint i = 0; i < nodes->len; i++) {
        gint64 id = sond_graph_node_get_id(g_ptr_array_index(nodes, i));

        g_array_append_val(ids, id);
    }

    GHashTable *texts = viewer_kurztexte(v->conn, (gint64*)ids->data, ids->len);

    for (guint i = 0; i < ids->len; i++) {
        gint64 id = g_array_index(ids, gint64, i);
        const gchar *kurz = g_hash_table_lookup(texts, &id);
        GtkTreeIter iter;

        gtk_list_store_append(v->search_store, &iter);
        gtk_list_store_set(v->search_store, &iter, 0, id, 1, kurz ? kurz : "", -1);
    }

    gchar *msg = g_strdup_printf("%u Treffer%s", nodes->len,
            nodes->len >= SUCHE_MAX ? " (Grenze erreicht, Suche eingrenzen)" : "");

    gtk_label_set_text(GTK_LABEL(v->search_info), msg);
    g_free(msg);
    g_hash_table_unref(texts);
    g_array_unref(ids);
    g_ptr_array_unref(nodes);
}

static void on_search_open(GtkButton *button, gpointer data) {
    GraphViewer *v = data;

    if (v->search_win != NULL) {
        gtk_window_present(GTK_WINDOW(v->search_win));
        return;
    }

    v->search_win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(v->search_win), "Knoten suchen");
    gtk_window_set_transient_for(GTK_WINDOW(v->search_win), GTK_WINDOW(v->window));
    gtk_window_set_default_size(GTK_WINDOW(v->search_win), 560, 420);
    g_signal_connect(v->search_win, "destroy", G_CALLBACK(gtk_widget_unparent), NULL);
    g_object_add_weak_pointer(G_OBJECT(v->search_win), (gpointer*)&v->search_win);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *form = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);

    v->search_label = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(v->search_label), "Label (z. B. Akte)");
    v->search_key = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(v->search_key), "Property (z. B. kurzb)");
    v->search_value = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(v->search_value), "Wert (Platzhalter * und ?)");
    gtk_widget_set_hexpand(v->search_value, TRUE);

    GtkWidget *run = gtk_button_new_with_label("Suchen");

    gtk_box_append(GTK_BOX(form), v->search_label);
    gtk_box_append(GTK_BOX(form), v->search_key);
    gtk_box_append(GTK_BOX(form), v->search_value);
    gtk_box_append(GTK_BOX(form), run);
    gtk_box_append(GTK_BOX(box), form);

    v->search_store = gtk_list_store_new(2, G_TYPE_INT64, G_TYPE_STRING);

    GtkWidget *view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(v->search_store));
    GtkTreeViewColumn *c1 = gtk_tree_view_column_new_with_attributes("ID", gtk_cell_renderer_text_new(),
            "text", 0, NULL);
    GtkTreeViewColumn *c2 = gtk_tree_view_column_new_with_attributes("Knoten", gtk_cell_renderer_text_new(),
            "text", 1, NULL);

    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c1);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c2);
    gtk_tree_view_set_activate_on_single_click(GTK_TREE_VIEW(view), FALSE);
    g_signal_connect(view, "row-activated", G_CALLBACK(on_search_row_activated), v);

    GtkWidget *scroll = gtk_scrolled_window_new();

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);

    v->search_info = gtk_label_new("Doppelklick öffnet den Knoten");
    gtk_label_set_xalign(GTK_LABEL(v->search_info), 0.0f);
    gtk_box_append(GTK_BOX(box), v->search_info);

    g_signal_connect(run, "clicked", G_CALLBACK(on_search_run), v);
    g_signal_connect(v->search_value, "activate", G_CALLBACK(on_search_run), v);
    g_signal_connect(v->search_key, "activate", G_CALLBACK(on_search_run), v);
    g_signal_connect(v->search_label, "activate", G_CALLBACK(on_search_run), v);

    gtk_window_set_child(GTK_WINDOW(v->search_win), box);
    gtk_window_present(GTK_WINDOW(v->search_win));
}

/* ========================================================================
 * Aufbau
 * ======================================================================== */

/* Drei Spalten gleicher Breite: links, Mitte, rechts */
static GtkWidget* three_columns(GtkWidget *left, GtkWidget *middle, GtkWidget *right) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
    gtk_box_append(GTK_BOX(row), left);
    gtk_box_append(GTK_BOX(row), middle);
    gtk_box_append(GTK_BOX(row), right);
    gtk_widget_set_vexpand(row, TRUE);
    gtk_widget_set_margin_start(row, 6);
    gtk_widget_set_margin_end(row, 6);

    return row;
}

/* Links die eingehenden Kanten, in der Mitte der Knoten, rechts die ausgehenden */
static GtkWidget* build_node_page(GraphViewer *v) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    v->n_head = make_title("");
    v->n_times = make_title("");
    gtk_widget_add_css_class(v->n_head, "title-3");

    props_view_init(&v->n_props);

    GtkWidget *out_scroll = edge_list_new(v, &v->out_store, G_CALLBACK(on_edge_row_activated), "Ziel");
    GtkWidget *in_scroll = edge_list_new(v, &v->in_store, G_CALLBACK(on_edge_row_activated), "Quelle");
    GtkWidget *in_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *in_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    v->out_title = make_title("Ausgehende Kanten ▶");
    v->in_title = make_title("◀ Eingehende Kanten");
    v->in_more = gtk_button_new_with_label("weitere laden");
    gtk_widget_set_visible(v->in_more, FALSE);
    g_signal_connect(v->in_more, "clicked", G_CALLBACK(on_in_more), v);

    gtk_box_append(GTK_BOX(in_head), v->in_title);
    gtk_box_append(GTK_BOX(in_head), v->in_more);
    gtk_box_append(GTK_BOX(in_box), in_head);
    gtk_box_append(GTK_BOX(in_box), in_scroll);

    GtkWidget *out_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

    gtk_box_append(GTK_BOX(out_box), v->out_title);
    gtk_box_append(GTK_BOX(out_box), out_scroll);

    GtkWidget *props_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

    gtk_box_append(GTK_BOX(props_box), v->n_head);
    gtk_box_append(GTK_BOX(props_box), v->n_times);
    gtk_box_append(GTK_BOX(props_box), make_title("Properties"));
    gtk_box_append(GTK_BOX(props_box), v->n_props.scroll);

    gtk_box_append(GTK_BOX(page), three_columns(in_box, props_box, out_box));

    return page;
}

static GtkWidget* build_end_box(GraphViewer *v, GtkWidget **head, PropsView *pv, GCallback on_open) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *open = gtk_button_new_with_label("Knoten öffnen");

    *head = make_title("");
    gtk_widget_set_hexpand(*head, TRUE);
    props_view_init(pv);
    g_signal_connect(open, "clicked", on_open, v);

    gtk_box_append(GTK_BOX(top), *head);
    gtk_box_append(GTK_BOX(top), open);
    gtk_box_append(GTK_BOX(box), top);
    gtk_box_append(GTK_BOX(box), pv->scroll);
    gtk_widget_set_hexpand(box, TRUE);

    return box;
}

/* Links der Quellknoten, in der Mitte die Kante, rechts der Zielknoten */
static GtkWidget* build_edge_page(GraphViewer *v) {
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *middle = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    v->e_head = make_title("");
    v->e_times = make_title("");
    gtk_widget_add_css_class(v->e_head, "title-3");

    props_view_init(&v->e_props);
    gtk_box_append(GTK_BOX(middle), v->e_head);
    gtk_box_append(GTK_BOX(middle), v->e_times);
    gtk_box_append(GTK_BOX(middle), make_title("Properties der Kante"));
    gtk_box_append(GTK_BOX(middle), v->e_props.scroll);

    GtkWidget *left = build_end_box(v, &v->src_head, &v->src_props, G_CALLBACK(on_open_src));
    GtkWidget *right = build_end_box(v, &v->dst_head, &v->dst_props, G_CALLBACK(on_open_dst));

    gtk_box_append(GTK_BOX(page), three_columns(left, middle, right));

    return page;
}

static void on_window_destroy(GtkWidget *widget, gpointer data) {
    GraphViewer *v = data;

    if (v->search_win != NULL)
        gtk_window_destroy(GTK_WINDOW(v->search_win));
    mysql_close(v->conn);
    g_array_unref(v->hist);
    g_free(v);
}

GraphViewer* graph_viewer_new(GtkApplication *app, MYSQL *conn, const gchar *info) {
    GraphViewer *v = g_new0(GraphViewer, 1);

    v->conn = conn;
    v->hist = g_array_new(FALSE, FALSE, sizeof(HistEntry));
    v->pos = -1;

    v->window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(v->window), "Graph-Viewer");
    gtk_window_set_default_size(GTK_WINDOW(v->window), 1600, 800);

    GtkWidget *header = gtk_header_bar_new();

    v->btn_back = gtk_button_new_from_icon_name("go-previous-symbolic");
    v->btn_fwd = gtk_button_new_from_icon_name("go-next-symbolic");
    gtk_widget_set_tooltip_text(v->btn_back, "Zurück");
    gtk_widget_set_tooltip_text(v->btn_fwd, "Vor");
    gtk_widget_set_sensitive(v->btn_back, FALSE);
    gtk_widget_set_sensitive(v->btn_fwd, FALSE);
    g_signal_connect(v->btn_back, "clicked", G_CALLBACK(on_back), v);
    g_signal_connect(v->btn_fwd, "clicked", G_CALLBACK(on_forward), v);

    v->id_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(v->id_entry), "Knoten-ID, e + ID für Kante");
    gtk_widget_set_size_request(v->id_entry, 240, -1);
    g_signal_connect(v->id_entry, "activate", G_CALLBACK(on_id_activate), v);

    GtkWidget *search = gtk_button_new_with_label("Suchen");

    g_signal_connect(search, "clicked", G_CALLBACK(on_search_open), v);

    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), v->btn_back);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), v->btn_fwd);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), v->id_entry);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), search);
    gtk_window_set_titlebar(GTK_WINDOW(v->window), header);

    v->stack = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(v->stack), build_node_page(v), "node");
    gtk_stack_add_named(GTK_STACK(v->stack), build_edge_page(v), "edge");

    v->status = gtk_label_new(info ? info : "");
    gtk_label_set_xalign(GTK_LABEL(v->status), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(v->status), TRUE);
    gtk_widget_set_margin_start(v->status, 6);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    gtk_widget_set_vexpand(v->stack, TRUE);
    gtk_box_append(GTK_BOX(root), v->stack);
    gtk_box_append(GTK_BOX(root), v->status);
    gtk_window_set_child(GTK_WINDOW(v->window), root);

    g_signal_connect(v->window, "destroy", G_CALLBACK(on_window_destroy), v);
    gtk_window_present(GTK_WINDOW(v->window));

    return v;
}

void graph_viewer_show_node(GraphViewer *viewer, gint64 node_id) {
    show_node(viewer, node_id, TRUE);
}
