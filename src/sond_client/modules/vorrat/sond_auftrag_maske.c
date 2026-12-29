/*
 sond (sond_auftrag_maske.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_auftrag_maske.h"

#include <gio/gio.h>

#include "../kalender/sond_kalender_hilfen.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

/* Durchschrift zuletzt: ohne Eingang fehlt sie in der Auswahl */
typedef enum {
	ART_DIKTAT, ART_SONSTIGES, ART_VORLAGE, ART_DURCHSCHRIFT
} MaskenArt;

typedef struct {
	GtkWidget *box;
	GtkWidget *art, *ton, *text, *dokument, *beteiligter, *durch, *wer;
	guint eigenes;                  /* Vorgabe für eine Vorlage */
	GtkWidget *fristen;             /* Box mit den Haken */
	GPtrArray *haken;               /* je Frist einer */
} Zeile;

struct _SondAuftragMaske {
	SondClient *client;
	gint64 akte_id, dokument_id;
	gboolean ohne_durchschrift;
	guint lfd_nr, year;
	GtkWidget *widget, *zeilen_box;
	GPtrArray *zeilen;
	GtkStringList *personen, *beteiligte, *dokumente;
	GArray *kontakte, *dokument_ids, *frist_ids;
	GPtrArray *frist_texte;
	guint mandant, eigenes;
};

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_ptr_array_unref(z->haken);
	g_free(z);
}

void sond_auftrag_maske_free(SondAuftragMaske *m) {
	if (!m)
		return;
	g_clear_object(&m->client);
	g_ptr_array_unref(m->zeilen);
	g_clear_object(&m->personen);
	g_clear_object(&m->beteiligte);
	g_clear_object(&m->dokumente);
	g_array_unref(m->kontakte);
	g_array_unref(m->dokument_ids);
	g_array_unref(m->frist_ids);
	g_ptr_array_unref(m->frist_texte);
	g_free(m);
}

/* ---- zuletzt benutzter Ordner der Tondateien, je Arbeitsplatz --------------------------------- */

static gchar* merkdatei(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "diktat_ordner", NULL);
}

static gchar* ordner_lesen(void) {
	g_autofree gchar *datei = merkdatei();
	gchar *inhalt = NULL;

	if (!g_file_get_contents(datei, &inhalt, NULL, NULL))
		return NULL;

	return g_strstrip(inhalt);
}

static void ordner_merken(const gchar *pfad) {
	g_autofree gchar *datei = merkdatei();
	g_autofree gchar *dir = g_path_get_dirname(datei);
	g_autofree gchar *ordner = g_path_get_dirname(pfad);

	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(datei, ordner, -1, NULL);
}

/* ---- Tondatei wählen -------------------------------------------------------------------------- */

static void on_ton_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *button = user_data;
	GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, NULL);

	if (file) {
		gchar *pfad = g_file_get_path(file);
		g_autofree gchar *name = g_file_get_basename(file);

		if (pfad) {
			ordner_merken(pfad);
			gtk_button_set_label(GTK_BUTTON(button), name);
			gtk_widget_set_tooltip_text(button, pfad);
			g_object_set_data_full(G_OBJECT(button), "pfad", pfad, g_free);
		}
		g_object_unref(file);
	}
	g_object_unref(button);
}

static void on_ton(GtkButton *button, gpointer user_data) {
	GtkFileDialog *dialog = gtk_file_dialog_new();
	GtkFileFilter *ton = gtk_file_filter_new();
	GtkFileFilter *alle = gtk_file_filter_new();
	GListStore *filter = g_list_store_new(GTK_TYPE_FILE_FILTER);
	g_autofree gchar *ordner = ordner_lesen();
	GtkRoot *fenster = gtk_widget_get_root(GTK_WIDGET(button));

	gtk_file_dialog_set_title(dialog, "Tondatei wählen");
	gtk_file_filter_set_name(ton, "Diktate (ds2, dss, wav, mp3)");
	gtk_file_filter_add_suffix(ton, "ds2");
	gtk_file_filter_add_suffix(ton, "dss");
	gtk_file_filter_add_suffix(ton, "wav");
	gtk_file_filter_add_suffix(ton, "mp3");
	gtk_file_filter_set_name(alle, "Alle Dateien");
	gtk_file_filter_add_pattern(alle, "*");
	g_list_store_append(filter, ton);
	g_list_store_append(filter, alle);
	gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filter));
	if (ordner) {
		GFile *start = g_file_new_for_path(ordner);

		gtk_file_dialog_set_initial_folder(dialog, start);
		g_object_unref(start);
	}
	gtk_file_dialog_open(dialog, GTK_IS_WINDOW(fenster) ? GTK_WINDOW(fenster) : NULL, NULL,
			on_ton_gewaehlt, g_object_ref(button));
	g_object_unref(ton);
	g_object_unref(alle);
	g_object_unref(filter);
	g_object_unref(dialog);
}

/* ---- Zeilen ----------------------------------------------------------------------------------- */

static void on_art(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Zeile *z = user_data;
	guint art = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));

	gtk_widget_set_visible(z->ton, art == ART_DIKTAT);
	gtk_widget_set_visible(z->text, art != ART_DURCHSCHRIFT);
	gtk_entry_set_placeholder_text(GTK_ENTRY(z->text),
			art == ART_DIKTAT ? "Stichwort, z. B. Klageerwiderung" :
			art == ART_VORLAGE ? "was ist zu tun? (kann leer bleiben)" : "z. B. Mandant anrufen");
	gtk_widget_set_visible(z->fristen, art == ART_DIKTAT || art == ART_SONSTIGES);
	gtk_label_set_text(GTK_LABEL(z->wer), art == ART_VORLAGE ? "an" : "durch");
	/* vorgelegt wird einem Anwalt, nicht dem Sekretariat */
	if (art == ART_VORLAGE && !gtk_drop_down_get_selected(GTK_DROP_DOWN(z->durch)))
		gtk_drop_down_set_selected(GTK_DROP_DOWN(z->durch), z->eigenes);
	gtk_widget_set_visible(z->beteiligter, art == ART_DURCHSCHRIFT);
	if (z->dokument)
		gtk_widget_set_visible(z->dokument, art == ART_DURCHSCHRIFT);
}

static void on_entfernen(GtkButton *button, gpointer user_data) {
	SondAuftragMaske *m = user_data;
	Zeile *z = g_object_get_data(G_OBJECT(button), "zeile");

	gtk_box_remove(GTK_BOX(m->zeilen_box), z->box);
	g_ptr_array_remove(m->zeilen, z);
}

static GtkWidget* auswahl(GtkStringList *liste, guint vorwahl) {
	GtkWidget *dd = gtk_drop_down_new(G_LIST_MODEL(g_object_ref(liste)), NULL);

	if (vorwahl < g_list_model_get_n_items(G_LIST_MODEL(liste)))
		gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), vorwahl);

	return dd;
}

static void haken_fuellen(SondAuftragMaske *m, Zeile *z) {
	for (guint i = 0; i < m->frist_texte->len; i++) {
		g_autofree gchar *text = g_strconcat("wahrt: ",
				g_ptr_array_index(m->frist_texte, i), NULL);
		GtkWidget *haken = gtk_check_button_new_with_label(text);

		gtk_box_append(GTK_BOX(z->fristen), haken);
		g_ptr_array_add(z->haken, haken);
	}
}

static void on_mehr(GtkButton *button, gpointer user_data) {
	SondAuftragMaske *m = user_data;
	static const gchar *const mit[] = { "Diktat", "sonst. Auftrag", "Vorlage", "Durchschrift",
			NULL };
	static const gchar *const ohne[] = { "Diktat", "sonst. Auftrag", "Vorlage", NULL };
	Zeile *z = g_new0(Zeile, 1);
	GtkWidget *oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *weg = gtk_button_new_with_label("✕");

	z->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	z->haken = g_ptr_array_new();
	z->art = gtk_drop_down_new_from_strings(
			!m->ohne_durchschrift && (m->dokument_id > 0 || m->dokument_ids->len) ? mit : ohne);
	z->ton = gtk_button_new_with_label("Tondatei …");
	g_signal_connect(z->ton, "clicked", G_CALLBACK(on_ton), NULL);
	z->text = gtk_entry_new();
	gtk_widget_set_hexpand(z->text, TRUE);
	z->beteiligter = auswahl(m->beteiligte, m->mandant);
	gtk_widget_set_hexpand(z->beteiligter, TRUE);
	if (m->dokument_id <= 0)
		z->dokument = auswahl(m->dokumente, 0);
	z->durch = auswahl(m->personen, 0);
	z->eigenes = m->eigenes;
	z->wer = gtk_label_new("durch");
	gtk_widget_set_tooltip_text(weg, "Auftrag entfernen");
	g_object_set_data(G_OBJECT(weg), "zeile", z);
	g_signal_connect(weg, "clicked", G_CALLBACK(on_entfernen), m);

	gtk_box_append(GTK_BOX(oben), z->art);
	gtk_box_append(GTK_BOX(oben), z->ton);
	gtk_box_append(GTK_BOX(oben), z->text);
	if (z->dokument)
		gtk_box_append(GTK_BOX(oben), z->dokument);
	gtk_box_append(GTK_BOX(oben), z->beteiligter);
	gtk_box_append(GTK_BOX(oben), z->wer);
	gtk_box_append(GTK_BOX(oben), z->durch);
	gtk_box_append(GTK_BOX(oben), weg);
	gtk_box_append(GTK_BOX(z->box), oben);

	z->fristen = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_margin_start(z->fristen, 24);
	haken_fuellen(m, z);
	gtk_box_append(GTK_BOX(z->box), z->fristen);

	g_signal_connect(z->art, "notify::selected", G_CALLBACK(on_art), z);
	on_art(G_OBJECT(z->art), NULL, z);
	gtk_box_append(GTK_BOX(m->zeilen_box), z->box);
	g_ptr_array_add(m->zeilen, z);
}

void sond_auftrag_maske_ohne_durchschrift(SondAuftragMaske *m) {
	m->ohne_durchschrift = TRUE;
}

void sond_auftrag_maske_zeile(SondAuftragMaske *m) {
	if (m->akte_id > 0)
		on_mehr(NULL, m);
}

static void beteiligte_laden(SondAuftragMaske *m) {
	GPtrArray *kanten = sond_client_load_edges(m->client, m->akte_id, "Beteiligter", FALSE,
			NULL);

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		g_autofree gchar *name = kontakt_wert(en->node, "name");
		g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
		g_autofree gchar *eintrag = g_strconcat(vorname, vorname[0] ? " " : "", name, NULL);
		gint64 id = sond_graph_node_get_id(en->node);

		if (m->mandant == GTK_INVALID_LIST_POSITION && g_str_has_prefix(rolle, "Mandant"))
			m->mandant = i;
		g_array_append_val(m->kontakte, id);
		gtk_string_list_append(m->beteiligte, eintrag);
	}
	g_clear_pointer(&kanten, g_ptr_array_unref);
}

static gint nach_ende(gconstpointer a, gconstpointer b) {
	SondClientEdgeNode *x = *(SondClientEdgeNode* const*) a;
	SondClientEdgeNode *y = *(SondClientEdgeNode* const*) b;
	g_autofree gchar *ex = sond_graph_node_get_property_string(x->node, "ende");
	g_autofree gchar *ey = sond_graph_node_get_property_string(y->node, "ende");

	return g_strcmp0(ex, ey);
}

/* die offenen Fristen der Akte, nächste zuerst: ein Auftrag kann sie wahren */
static void fristen_laden(SondAuftragMaske *m) {
	GPtrArray *kanten = sond_client_load_edges(m->client, m->akte_id, "Termin", FALSE, NULL);

	if (!kanten)
		return;
	g_ptr_array_sort(kanten, nach_ende);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *typ = sond_graph_node_get_property_string(en->node, "typ");
		g_autofree gchar *am = sond_graph_node_get_property_string(en->node, "erledigt_am");
		gint64 id = sond_graph_node_get_id(en->node);

		if (g_strcmp0(typ, "Frist") != 0 || am)
			continue;
		g_array_append_val(m->frist_ids, id);
		g_ptr_array_add(m->frist_texte, sond_aufgabe_grund_satz(en->node, NULL));
	}
	g_ptr_array_unref(kanten);
}

SondAuftragMaske* sond_auftrag_maske_new(SondClient *client, gint64 akte_id, guint lfd_nr,
		guint year, gint64 dokument_id) {
	SondAuftragMaske *m = g_new0(SondAuftragMaske, 1);
	GPtrArray *kuerzel = NULL;
	GtkWidget *mehr = gtk_button_new_with_label("+ Auftrag");

	m->client = g_object_ref(client);
	m->akte_id = akte_id;
	m->lfd_nr = lfd_nr;
	m->year = year;
	m->dokument_id = dokument_id;
	m->zeilen = g_ptr_array_new_with_free_func(zeile_free);
	m->personen = gtk_string_list_new(NULL);
	m->beteiligte = gtk_string_list_new(NULL);
	m->dokumente = gtk_string_list_new(NULL);
	m->kontakte = g_array_new(FALSE, FALSE, sizeof(gint64));
	m->dokument_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	m->frist_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	m->frist_texte = g_ptr_array_new_with_free_func(g_free);
	m->mandant = GTK_INVALID_LIST_POSITION;

	gtk_string_list_append(m->personen, KAL_ROLLE_SEKRETARIAT);
	g_autofree gchar *eigenes = NULL;

	kuerzel = kal_sb_laden(client, &eigenes, NULL, FALSE);
	for (guint i = 0; i < kuerzel->len; i++) {
		gtk_string_list_append(m->personen, g_ptr_array_index(kuerzel, i));
		if (g_strcmp0(g_ptr_array_index(kuerzel, i), eigenes) == 0)
			m->eigenes = i + 1;     /* vorn steht das Sekretariat */
	}
	g_ptr_array_unref(kuerzel);
	if (akte_id > 0) {
		beteiligte_laden(m);
		fristen_laden(m);
	}

	m->widget = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	m->zeilen_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_halign(mehr, GTK_ALIGN_START);
	gtk_widget_set_sensitive(mehr, akte_id > 0);
	g_signal_connect(mehr, "clicked", G_CALLBACK(on_mehr), m);
	gtk_box_append(GTK_BOX(m->widget), m->zeilen_box);
	gtk_box_append(GTK_BOX(m->widget), mehr);

	return m;
}

GtkWidget* sond_auftrag_maske_widget(SondAuftragMaske *m) {
	return m->widget;
}

void sond_auftrag_maske_fristen_neu(SondAuftragMaske *m) {
	g_autoptr(GArray) alt = m->frist_ids;
	GtkWidget *kind = NULL;

	if (m->akte_id <= 0)
		return;
	m->frist_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_ptr_array_set_size(m->frist_texte, 0);
	fristen_laden(m);
	for (guint i = 0; i < m->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(m->zeilen, i);
		g_autoptr(GArray) an = g_array_new(FALSE, FALSE, sizeof(gint64));

		for (guint k = 0; k < z->haken->len; k++)
			if (gtk_check_button_get_active(GTK_CHECK_BUTTON(g_ptr_array_index(z->haken, k))))
				g_array_append_val(an, g_array_index(alt, gint64, k));
		while ((kind = gtk_widget_get_first_child(z->fristen)))
			gtk_box_remove(GTK_BOX(z->fristen), kind);
		g_ptr_array_set_size(z->haken, 0);
		haken_fuellen(m, z);
		/* angehakt bleibt angehakt */
		for (guint k = 0; k < z->haken->len; k++)
			for (guint n = 0; n < an->len; n++)
				if (g_array_index(an, gint64, n) == g_array_index(m->frist_ids, gint64, k))
					gtk_check_button_set_active(
							GTK_CHECK_BUTTON(g_ptr_array_index(z->haken, k)), TRUE);
	}
}

void sond_auftrag_maske_vorlage(SondAuftragMaske *m) {
	SondGraphNode *akte = NULL;
	GPtrArray *sb = NULL;
	Zeile *z = NULL;

	if (m->akte_id <= 0)
		return;
	on_mehr(NULL, m);
	z = g_ptr_array_index(m->zeilen, m->zeilen->len - 1);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(z->art), ART_VORLAGE);
	akte = sond_client_load_node(m->client, m->akte_id, NULL);
	sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	for (guint i = 0; sb && sb->len
			&& i < g_list_model_get_n_items(G_LIST_MODEL(m->personen)); i++)
		if (g_strcmp0(gtk_string_list_get_string(m->personen, i),
				g_ptr_array_index(sb, 0)) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(z->durch), i);
	if (sb)
		g_ptr_array_unref(sb);
	g_clear_object(&akte);
}

void sond_auftrag_maske_eingang(SondAuftragMaske *m, gint64 dokument_id, const gchar *name) {
	g_array_append_val(m->dokument_ids, dokument_id);
	gtk_string_list_append(m->dokumente, name);
}

gboolean sond_auftrag_maske_sammeln(SondAuftragMaske *m, GPtrArray *aufgaben,
		const gchar **fehler) {
	for (guint i = 0; i < m->zeilen->len; i++) {
		const Zeile *z = g_ptr_array_index(m->zeilen, i);
		guint art = gtk_drop_down_get_selected(GTK_DROP_DOWN(z->art));
		GtkStringObject *durch = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(z->durch));
		SondAufgabe *a = sond_aufgabe_new(art == ART_DIKTAT ? SOND_AUFGABE_DIKTAT :
				art == ART_VORLAGE ? SOND_AUFGABE_VORLAGE :
				art == ART_DURCHSCHRIFT ? SOND_AUFGABE_DURCHSCHRIFT : SOND_AUFGABE_AUFTRAG,
				durch ? gtk_string_object_get_string(durch) : KAL_ROLLE_SEKRETARIAT);

		a->akte_id = m->akte_id;
		a->dokument_id = m->dokument_id;
		g_ptr_array_add(aufgaben, a);
		if (art == ART_DURCHSCHRIFT) {
			guint an = gtk_drop_down_get_selected(GTK_DROP_DOWN(z->beteiligter));

			if (z->dokument) {
				guint d = gtk_drop_down_get_selected(GTK_DROP_DOWN(z->dokument));

				a->dokument_id = d < m->dokument_ids->len ?
						g_array_index(m->dokument_ids, gint64, d) : 0;
			}
			if (an >= m->kontakte->len) {
				*fehler = "An wen geht die Durchschrift? Die Akte hat keine Beteiligten.";

				return FALSE;
			}
			if (a->dokument_id <= 0) {
				*fehler = "Von welchem Dokument soll die Durchschrift gehen?";

				return FALSE;
			}
			a->an_id = g_array_index(m->kontakte, gint64, an);
			a->text = g_strdup(gtk_string_list_get_string(m->beteiligte, an));
		} else {
			g_autofree gchar *text = g_strstrip(g_strdup(
					gtk_editable_get_text(GTK_EDITABLE(z->text))));
			/* eine vor dem Wechsel der Art gewählte Tondatei zählt nicht */
			const gchar *pfad = art == ART_DIKTAT ?
					g_object_get_data(G_OBJECT(z->ton), "pfad") : NULL;

			if (!text[0] && !pfad && art != ART_VORLAGE) {
				*fehler = art == ART_DIKTAT ? "Was ist zu tun? Es fehlen Text und Tondatei." :
						"Was ist zu tun? Es fehlt der Text.";

				return FALSE;
			}
			a->text = text[0] ? g_strdup(text) : NULL;
			a->tonquelle = g_strdup(pfad);
		}
		if (art == ART_DIKTAT || art == ART_SONSTIGES) {
			g_autoptr(GStrvBuilder) fristen = g_strv_builder_new();

			for (guint k = 0; k < z->haken->len; k++) {
				g_autofree gchar *id = NULL;

				if (!gtk_check_button_get_active(
						GTK_CHECK_BUTTON(g_ptr_array_index(z->haken, k))))
					continue;
				id = g_strdup_printf("%" G_GINT64_FORMAT,
						g_array_index(m->frist_ids, gint64, k));
				g_strv_builder_add(fristen, id);
			}
			a->gruende = g_strv_builder_end(fristen);
		}
	}

	return TRUE;
}

gboolean sond_auftrag_maske_ablegen(SondAuftragMaske *m, GPtrArray *aufgaben, GError **error) {
	g_autofree gchar *root = NULL, *name = NULL, *dir = NULL, *diktate = NULL;

	for (guint i = 0; i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);
		g_autofree gchar *ziel = NULL;
		GFile *von = NULL, *nach = NULL;
		gboolean ok = FALSE;

		if (!a->tonquelle)
			continue;
		if (!dir) {
			root = sond_client_find_seadrive_root(m->client, error);
			if (!root)
				return FALSE;
			name = sond_akten_library_name(m->lfd_nr, m->year);
			dir = sond_import_find_library_dir(root, name, error);
			if (!dir)
				return FALSE;
			diktate = g_build_filename(dir, SOND_AUFGABE_DIKTATE, NULL);
			g_mkdir_with_parents(diktate, 0700);
		}
		g_free(a->tondatei);
		a->tondatei = sond_aufgabe_tonziel(dir, a->tonquelle);
		ziel = g_build_filename(dir, a->tondatei, NULL);
		von = g_file_new_for_path(a->tonquelle);
		nach = g_file_new_for_path(ziel);
		ok = g_file_copy(von, nach, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
		g_object_unref(von);
		g_object_unref(nach);
		if (!ok)
			return FALSE;
	}

	return TRUE;
}
