/*
 sond (sond_module_eingang.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026  pelo america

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

#include "sond_verschieben_fenster.h"
#include "sond_module_eingang.h"

#include "sond_schriftverkehr_server.h"
#include "sond_verfuegen_fenster.h"
#include "sond_notiz_fenster.h"
#include "../../sond_client_auffrischen.h"
#include "../vorrat/sond_sb_haken.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_node.h"

typedef struct {
	SondClient *client;
	GtkWidget *seite;
	GtkWidget *liste;
	/* "Neu": Eingänge der Akten welchen Anwalts */
	GtkWidget *sb_box;      /* die Haken */
	GtkWidget *sb;           /* Auswahl der Anwälte */
	GtkWidget *btn_verfuegen, *btn_verschieben;
	GtkWidget *hinweis;
	gboolean laedt;
	SondAuffrischen *auffrischen;
} Eingang;

/* Angaben zur Akte eines Eintrags, an der Zeile */
typedef struct {
	gint64 id;              /* Dokument */
	gint64 akte_id;
	guint lfd_nr, year;
	gchar *akte_text;
	gboolean notiz;         /* Aktenvermerk: ansehen statt verfügen */
} Zeile;

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_free(z->akte_text);
	g_free(z);
}

static void eingang_free(gpointer data) {
	Eingang *e = data;

	sond_auffrischen_free(e->auffrischen);
	g_clear_object(&e->client);
	g_free(e);
}

static GtkWidget* spalte(const gchar *text, gint zeichen, gboolean dehnen) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_max_width_chars(GTK_LABEL(label), zeichen);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(label, dehnen);

	return label;
}

/* geht die Akte einen der ausgewählten Anwälte an? */
static gboolean angehakt(Eingang *e, SondGraphNode *akte) {
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	gboolean ja = sond_sb_haken_passt(e->sb, sb);

	if (sb)
		g_ptr_array_unref(sb);

	return ja;
}

static Zeile* zeile_neu(const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	Zeile *z = g_new0(Zeile, 1);
	GPtrArray *regnr = akte ? sond_graph_node_get_property(akte, "regnr") : NULL;

	z->id = d->id;
	if (akte) {
		z->akte_id = k->akte_id;
		z->akte_text = kal_akte_text(akte);
	}
	/* regnr: Jahr, laufende Nummer */
	if (regnr && regnr->len >= 2) {
		z->year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
		z->lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
	}
	if (regnr)
		g_ptr_array_unref(regnr);

	return z;
}

/* Spalten in die Zeile, die Zeile an die Liste; @z geht an die Zeile */
static void zeile_fertig(GtkWidget *liste, GtkWidget *box, Zeile *z) {
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	g_object_set_data_full(G_OBJECT(box), "zeile", z, zeile_free);
	g_object_set_data(G_OBJECT(box), SOND_AUFFRISCHEN_SCHLUESSEL, GSIZE_TO_POINTER((gsize) z->id));
	gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

static void eingang_anhaengen(Eingang *e, const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum);
	g_autofree gchar *von = d->von_name ? g_strconcat("von ", d->von_name, NULL) : NULL;
	Zeile *z = zeile_neu(k, akte);

	z->notiz = g_strcmp0(d->richtung, SOND_DOKUMENT_INTERN) == 0;

	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(z->notiz ? "Vermerk" : d->weg ? d->weg : "", 10, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(z->akte_text ? z->akte_text : "ohne Akte", 28, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(sond_dokument_titel(d), 30, TRUE));
	gtk_box_append(GTK_BOX(box), spalte(von ? von : "", 24, FALSE));
	GtkWidget *fristen = spalte(z->notiz || d->fristen_geprueft_am ? "" : "Fristen ungeprüft",
			17, FALSE);

	gtk_widget_add_css_class(fristen, "error");
	gtk_box_append(GTK_BOX(box), fristen);
	GtkWidget *eb = spalte(sond_dokument_eb_offen(d) ? "EB offen" : "", 8, FALSE);

	gtk_widget_add_css_class(eb, "error");
	gtk_box_append(GTK_BOX(box), eb);
	zeile_fertig(e->liste, box, z);
}

static void laden_jetzt(Eingang *e);

/* während des Anmeldedialogs kann erneut geladen werden sollen */
static void laden(Eingang *e) {
	if (e->laedt)
		return;
	e->laedt = TRUE;
	laden_jetzt(e);
	e->laedt = FALSE;
}

/* Akten der Einträge in @akten nachladen; eine nicht ladbare erscheint ohne Angaben */
static void akten_laden(Eingang *e, GPtrArray *eintraege, GHashTable *akten) {
	for (guint i = 0; i < eintraege->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(eintraege, i);
		SondGraphNode *n = NULL;
		gint64 *id = NULL;

		if (k->akte_id <= 0 || g_hash_table_contains(akten, &k->akte_id))
			continue;
		n = sond_client_load_node(e->client, k->akte_id, NULL);
		if (!n)
			continue;
		id = g_new(gint64, 1);
		*id = k->akte_id;
		g_hash_table_insert(akten, id, n);
	}
}

static void laden_jetzt(Eingang *e) {
	GError *error = NULL;
	GPtrArray *eintraege = NULL;
	GHashTable *akten = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(e->liste));
	gtk_widget_set_sensitive(e->btn_verfuegen, FALSE);
	gtk_label_set_text(GTK_LABEL(e->hinweis), "");
	/* öffnet bei Bedarf den Anmeldedialog */
	if (!sond_client_login(e->client, NULL)) {
		gtk_label_set_text(GTK_LABEL(e->hinweis), "Nicht angemeldet");

		return;
	}
	eintraege = sond_schriftverkehr_zu_verfuegen(e->client, &error);
	if (!eintraege) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Eingänge nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(e->hinweis), text);
		g_clear_error(&error);

		return;
	}

	akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	akten_laden(e, eintraege, akten);
	sond_sb_haken_fuellen(e->sb, e->client);
	for (guint i = 0; i < eintraege->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(eintraege, i);
		SondGraphNode *akte = g_hash_table_lookup(akten, &k->akte_id);

		if (angehakt(e, akte))
			eingang_anhaengen(e, k, akte);
	}
	if (!gtk_list_box_get_row_at_index(GTK_LIST_BOX(e->liste), 0))
		gtk_label_set_text(GTK_LABEL(e->hinweis), "Nichts Neues");

	g_hash_table_destroy(akten);
	g_ptr_array_unref(eintraege);
}

static void verfuegt(gpointer user_data) {
	laden(user_data);
}

static void auffrischen(gpointer user_data) {
	laden(user_data);
}

static void verfuegen(Eingang *e, GtkListBoxRow *row) {
	Zeile *z = NULL;
	SondGraphNode *node = NULL;
	GError *error = NULL;
	GtkRoot *root = gtk_widget_get_root(e->seite);

	if (!row)
		return;
	z = g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile");
	/* frisch laden; das Fenster übernimmt das Dokument */
	node = sond_client_load_node(e->client, z->id, &error);
	if (!node) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Eingang nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(e->hinweis), text);
		g_clear_error(&error);

		return;
	}
	if (z->notiz)
		sond_notiz_fenster_zeigen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, e->client,
				sond_dokument_aus_knoten(node), z->akte_text, verfuegt, e);
	else
		sond_verfuegen_fenster_zeigen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, e->client,
				sond_dokument_aus_knoten(node), z->akte_id, z->lfd_nr, z->year,
				verfuegt, e);
	g_object_unref(node);
}

static void on_verfuegen(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;

	verfuegen(e, gtk_list_box_get_selected_row(GTK_LIST_BOX(e->liste)));
}

/* den Eingang der markierten Zeile in eine andere Akte */
static void verschieben(Eingang *e, const Zeile *z) {
	GtkRoot *root = gtk_widget_get_root(e->seite);

	if (z && z->akte_id > 0 && !z->notiz)
		sond_verschieben_fenster(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, e->client,
				z->id, z->akte_id, z->lfd_nr, z->year, verfuegt, e, NULL);
}

static void on_verschieben(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(e->liste));

	verschieben(e, row ?
			g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL);
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	verfuegen(user_data, row);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	Eingang *e = user_data;

	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;

	GtkListBoxRow *row = gtk_list_box_get_selected_row(liste);
	const Zeile *z = row ?
			g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL;

	gtk_widget_set_sensitive(e->btn_verfuegen, z != NULL);
	gtk_button_set_label(GTK_BUTTON(e->btn_verfuegen),
			z && z->notiz ? "Ansehen …" : "Verfügen …");
	gtk_widget_set_sensitive(e->btn_verschieben, z != NULL && !z->notiz);
}

static void on_haken(gpointer user_data) {
	Eingang *e = user_data;

	if (gtk_widget_get_mapped(e->seite))
		laden(e);
}

static gboolean laden_im_leerlauf(gpointer seite) {
	Eingang *e = g_object_get_data(G_OBJECT(seite), "eingang");

	if (gtk_widget_get_mapped(seite))
		laden(e);

	return G_SOURCE_REMOVE;
}

/* nicht direkt aus "map": der Anmeldedialog läuft in einer eigenen Schleife */
static void on_map(GtkWidget *seite, gpointer user_data) {
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, laden_im_leerlauf, g_object_ref(seite),
			g_object_unref);
}

void sond_module_eingang_importiert(gpointer seite) {
	verfuegt(g_object_get_data(G_OBJECT(seite), "eingang"));
}

GtkWidget* sond_module_eingang_new(SondClient *client) {
	Eingang *e = g_new0(Eingang, 1);
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *titel = gtk_label_new("Neu");

	e->client = g_object_ref(client);
	e->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(e->seite, 12);
	gtk_widget_set_margin_bottom(e->seite, 12);
	gtk_widget_set_margin_start(e->seite, 12);
	gtk_widget_set_margin_end(e->seite, 12);

	gtk_widget_add_css_class(titel, "heading");
	gtk_box_append(GTK_BOX(kopf), titel);
	e->sb = sond_sb_haken_new(on_haken, e);
	gtk_widget_set_tooltip_text(e->sb,
			"Akten dieser Sachbearbeiter; solche ohne Sachbearbeiter erscheinen immer");
	gtk_box_append(GTK_BOX(kopf), gtk_label_new("für"));
	gtk_box_append(GTK_BOX(kopf), e->sb);
	gtk_box_append(GTK_BOX(e->seite), kopf);

	e->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(e->liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(e->liste), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), e->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(e->seite), scroll);

	e->btn_verfuegen = gtk_button_new_with_label("Verfügen …");
	gtk_widget_set_sensitive(e->btn_verfuegen, FALSE);
	gtk_box_append(GTK_BOX(leiste), e->btn_verfuegen);
	e->btn_verschieben = gtk_button_new_with_label("In andere Akte …");
	gtk_widget_set_sensitive(e->btn_verschieben, FALSE);
	g_signal_connect(e->btn_verschieben, "clicked", G_CALLBACK(on_verschieben), e);
	gtk_box_append(GTK_BOX(leiste), e->btn_verschieben);
	e->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(e->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), e->hinweis);
	gtk_box_append(GTK_BOX(e->seite), leiste);

	g_signal_connect(e->liste, "selected-rows-changed", G_CALLBACK(on_auswahl), e);
	g_signal_connect(e->liste, "row-activated", G_CALLBACK(on_aktiviert), e);
	g_signal_connect(e->btn_verfuegen, "clicked", G_CALLBACK(on_verfuegen), e);
	g_signal_connect(e->seite, "map", G_CALLBACK(on_map), e);
	g_object_set_data_full(G_OBJECT(e->seite), "eingang", e, eingang_free);
	e->auffrischen = sond_auffrischen_new(client, e->seite, NULL, e->liste, NULL, auffrischen, e);

return e->seite;
}
