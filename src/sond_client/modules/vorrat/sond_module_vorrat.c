/*
 sond (sond_module_vorrat.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_vorrat.h"

#include "sond_aufgabe_server.h"
#include "sond_stapel.h"
#include "sond_sb_haken.h"
#include "sond_auftrag_maske.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../kalender/sond_kalender_frist.h"
#include "../schriftverkehr/sond_dokument.h"
#include "../schriftverkehr/sond_schriftverkehr.h"
#include "../schriftverkehr/sond_schreiben_fenster.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"
#include "../schriftverkehr/sond_email_fenster.h"
#include "../schriftverkehr/sond_neu_knopf.h"
#include "../schriftverkehr/sond_durchschrift.h"
#include "../schriftverkehr/sond_verschieben_fenster.h"
#include "../../../sond_graph/sond_graph_db.h"
#include "../../../sond_graph/sond_graph_edge.h"

#define JE_ANFRAGE 1000

typedef struct {
	SondClient *client;
	GtkWidget *seite;
	/* "Stapel" */
	GtkWidget *stapel;
	GtkWidget *sb;
	/* "Aufträge" */
	GtkWidget *auftraege;
	GtkWidget *dd_fuer;
	GtkStringList *fuer;    /* "Alle", "Sekretariat", Kürzel */
	gboolean fuer_fest;     /* Vorgabe ist gesetzt */
	guint fuer_beide;       /* Stelle von "Ich und Sekretariat", 0 = gibt es nicht */
	GtkWidget *btn_a_bearbeiten;
	GtkWidget *hinweis;
	GtkWidget *auftragsseite, *hinweis2;
	GtkWidget *akte_fenster;        /* das offene, sonst NULL */
	gboolean laedt;
} Vorrat;

/* was eine Zeile über ihren Punkt weiß */
typedef struct {
	gint64 id;              /* Aufgabe bzw. Termin */
	gint64 akte_id;
	gint64 dokument_id;
	guint lfd_nr, year;
	gchar *art;             /* Aufgabe: SOND_AUFGABE_..., Termin: NULL */
	gboolean termin, frist;
	gchar *datei;           /* aus dem Anlass */
	gboolean entwurf;       /* der Anlass ist kein Eingang, sondern ein eigener Entwurf */
	gchar *frist_bis;       /* nur Frist im Stapel: "Klagefrist bis 30.12.2026" */
	gchar *satz;            /* nur Stapel: der Grund, wie er in der Zeile steht */
	gchar *datum;           /* nur Stapel: "JJJJ-MM-TT" */
} Zeile;

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_free(z->art);
	g_free(z->datei);
	g_free(z->frist_bis);
	g_free(z->satz);
	g_free(z->datum);
	g_free(z);
}

static void vorrat_free(gpointer data) {
	Vorrat *v = data;

	g_clear_object(&v->client);
	g_free(v);
}

static void laden(Vorrat *v);

static void melden(Vorrat *v, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(v->hinweis), text);
	gtk_label_set_text(GTK_LABEL(v->hinweis2), text);
}

/* eine Zeile als lesbarer Satz; vorn der Pfeil, wenn ein Eingang dahinter steht. Liefert die
 * Box und in @label (nullable) den Satz */
static GtkWidget* satz_zeile(const gchar *satz, const SondDokument *d, GtkWidget **label) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *platz = d ? sond_schriftverkehr_zeichen_eingang() :
			gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *text = gtk_label_new(satz);
	g_autofree gchar *eingang = NULL;

	gtk_widget_set_size_request(platz, 24, -1);
	gtk_label_set_xalign(GTK_LABEL(text), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(text), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(text, TRUE);
	gtk_box_append(GTK_BOX(box), platz);
	gtk_box_append(GTK_BOX(box), text);
	if (d) {
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->datum);

		eingang = g_strdup_printf("%s\nMit Eingang %s: %s", satz, tag,
				sond_dokument_titel(d));
	}
	gtk_widget_set_tooltip_text(box, eingang ? eingang : satz);
	if (label)
		*label = text;

	return box;
}

static void zeile_fertig(GtkWidget *liste, GtkWidget *box, gint einzug, Zeile *z) {
	gtk_widget_set_margin_start(box, einzug);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	g_object_set_data_full(G_OBJECT(box), "zeile", z, zeile_free);
	gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

/* die gewählte Zeile der Liste, NULL = keine */
static const Zeile* gewaehlt(GtkWidget *liste) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(liste));

	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL;
}

/* was zu einer Akte angezeigt wird */
typedef struct {
	gchar *text;
	GPtrArray *sb;          /* Kürzel, darf fehlen */
	guint lfd_nr, year;
} Akte;

static void akte_free(gpointer data) {
	Akte *a = data;

	g_free(a->text);
	if (a->sb)
		g_ptr_array_unref(a->sb);
	g_free(a);
}

/* den Aktenknoten @node für dieses Laden merken */
static const Akte* akte_merken(GHashTable *akten, gint64 id, SondGraphNode *node) {
	Akte *a = g_hash_table_lookup(akten, &id);
	GPtrArray *regnr = NULL;
	gint64 *key = NULL;

	if (a)
		return a;
	a = g_new0(Akte, 1);
	a->text = kal_akte_text(node);
	a->sb = sond_graph_node_get_property(node, "sb");
	/* regnr: Jahr, laufende Nummer */
	regnr = sond_graph_node_get_property(node, "regnr");
	if (regnr && regnr->len >= 2) {
		a->year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
		a->lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
	}
	if (regnr)
		g_ptr_array_unref(regnr);
	key = g_new(gint64, 1);
	*key = id;
	g_hash_table_insert(akten, key, a);

	return a;
}

/* die Akte @id, je Laden nur einmal gelesen; NULL, wenn nicht lesbar */
static const Akte* akte_holen(Vorrat *v, GHashTable *akten, gint64 id) {
	const Akte *a = g_hash_table_lookup(akten, &id);
	SondGraphNode *node = NULL;

	if (a || id <= 0)
		return a;
	node = sond_client_load_node(v->client, id, NULL);
	if (!node)
		return NULL;
	a = akte_merken(akten, id, node);
	g_object_unref(node);

	return a;
}

static gboolean termine_laden(Vorrat *v, SondStapelArt art, const gchar *heute,
		GPtrArray *punkte, GHashTable *akten, GError **error) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	GError *local = NULL;
	GPtrArray *knoten = NULL;
	GPtrArray *neue = g_ptr_array_new();
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	gboolean ok = TRUE;

	criteria->label = g_strdup("Termin");
	criteria->limit = 0;
	sond_graph_node_search_criteria_add_property_filter(criteria, "typ",
			art == SOND_STAPEL_FRIST ? "Frist" : "Wiedervorlage");
	knoten = sond_client_search_nodes(v->client, criteria, &local);
	sond_graph_node_search_criteria_free(criteria);
	if (!knoten && local) {
		g_propagate_error(error, local);
		ok = FALSE;
	}
	for (guint i = 0; knoten && i < knoten->len; i++) {
		SondGraphNode *node = g_ptr_array_index(knoten, i);
		g_autofree gchar *ende = sond_graph_node_get_property_string(node, "ende");
		g_autofree gchar *beginn = sond_graph_node_get_property_string(node, "beginn");
		/* maßgeblich ist das Ende: Ablauf der Frist bzw. Tag der Wiedervorlage; beim
		 * Verschieben bleibt der alte Beginn stehen */
		const gchar *stichtag = ende && ende[0] ? ende : beginn;
		g_autofree gchar *erledigt = sond_graph_node_get_property_string(node, "erledigt_am");
		SondStapelPunkt *p = NULL;

		/* auch ferne Fristen: sie erscheinen, wenn die Akte ohnehin im Stapel liegt */
		if (erledigt || !stichtag
				|| (art != SOND_STAPEL_FRIST && !sond_stapel_faellig(art, stichtag, heute)))
			continue;
		p = g_new0(SondStapelPunkt, 1);
		p->art = art;
		p->id = sond_graph_node_get_id(node);
		p->datum = g_strndup(stichtag, 10);
		p->text = sond_graph_node_get_property_string(node, "grund");
		if (!p->text)   /* Einträge aus dem Import */
			p->text = sond_graph_node_get_property_string(node, "titel");
		{
			g_autofree gchar *fuer = sond_graph_node_get_property_string(node,
					"weggelegt_fuer");

			p->weggelegt = g_strcmp0(fuer, p->datum) == 0;
		}
		g_ptr_array_add(neue, p);
		g_array_append_val(ids, p->id);
	}
	if (knoten)
		g_ptr_array_unref(knoten);

	/* die Akte steht an der eingehenden Kante "Termin" */
	for (guint i = 0; ok && i < ids->len; i += JE_ANFRAGE) {
		GPtrArray *kanten = sond_client_load_edges_multi(v->client, &g_array_index(ids, gint64, i),
				MIN(JE_ANFRAGE, ids->len - i), "Termin", TRUE, error);

		if (!kanten) {
			ok = FALSE;
			break;
		}
		for (guint k = 0; k < kanten->len; k++) {
			SondClientEdgeNode *en = g_ptr_array_index(kanten, k);

			for (guint n = 0; n < neue->len; n++) {
				SondStapelPunkt *p = g_ptr_array_index(neue, n);

				if (p->id == sond_graph_edge_get_target_id(en->edge))
					p->akte_id = sond_graph_edge_get_source_id(en->edge);
			}
			/* die Akte kommt mit der Kante, kein eigener Abruf nötig */
			if (en->node)
				akte_merken(akten, sond_graph_edge_get_source_id(en->edge), en->node);
		}
		g_ptr_array_unref(kanten);
	}
	for (guint n = 0; n < neue->len; n++)
		g_ptr_array_add(punkte, g_ptr_array_index(neue, n));
	g_ptr_array_unref(neue);
	g_array_unref(ids);

	return ok;
}

/* Anlass einer Aufgabe: Betreff und erste Datei */
static SondDokument* anlass_laden(Vorrat *v, gint64 dokument_id) {
	SondGraphNode *node = dokument_id > 0 ?
			sond_client_load_node(v->client, dokument_id, NULL) : NULL;
	SondDokument *d = node ? sond_dokument_aus_knoten(node) : NULL;

	g_clear_object(&node);

	return d;
}

/* " [Eingang 'abcd.pdf']" (g_free), ohne Eingang leer */
static gchar* eingang_hinweis(const SondDokument *d) {
	g_autofree gchar *name = d && d->dateien && d->dateien[0] ?
			g_path_get_basename(d->dateien[0]) : NULL;

	if (!d)
		return g_strdup("");

	return g_strdup_printf(" [%s '%s']",
			g_strcmp0(d->richtung, "eingang") == 0 ? "Eingang" : "Entwurf",
			name ? name : "?");
}

/* eine Akte im Stapel: ein Eintrag der Liste, ihre Gründe nur zum Lesen */
typedef struct {
	gint64 akte_id;         /* 0 = ohne Akte */
	guint lfd_nr, year;
	gchar *text;
	GPtrArray *gruende;     /* Zeile */
	GtkWidget *box;         /* der Eintrag */
} Block;

static void block_free(gpointer data) {
	Block *b = data;

	g_free(b->text);
	g_ptr_array_unref(b->gruende);
	g_free(b);
}

static Block* akte_anhaengen(Vorrat *v, gint64 akte_id, const Akte *akte) {
	Block *b = g_new0(Block, 1);
	GtkWidget *label = gtk_label_new(akte ? akte->text : "ohne Akte");

	b->akte_id = akte ? akte_id : 0;
	b->lfd_nr = akte ? akte->lfd_nr : 0;
	b->year = akte ? akte->year : 0;
	b->text = g_strdup(akte ? akte->text : "ohne Akte");
	b->gruende = g_ptr_array_new_with_free_func(zeile_free);
	b->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_margin_start(b->box, 6);
	gtk_widget_set_margin_end(b->box, 6);
	gtk_widget_set_margin_top(b->box, 6);
	gtk_widget_set_margin_bottom(b->box, 6);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(b->box), label);
	g_object_set_data_full(G_OBJECT(b->box), "block", b, block_free);
	gtk_list_box_append(GTK_LIST_BOX(v->stapel), b->box);

	return b;
}

static Block* block_von(GtkListBoxRow *row) {
	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "block") : NULL;
}

static Block* block_der_akte(Vorrat *v, gint64 akte_id) {
	GtkListBoxRow *row = NULL;

	for (gint i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(v->stapel), i)); i++)
		if (block_von(row)->akte_id == akte_id)
			return block_von(row);

	return NULL;
}

/* eine Zeile des Stapels als lesbarer Satz */
static void punkt_anhaengen(Vorrat *v, Block *block, const SondStapelPunkt *p, const Akte *akte,
		const gchar *heute, GHashTable *konten) {
	SondDokument *d = anlass_laden(v, p->dokument_id);
	g_autofree gchar *datum = kal_datum_anzeige(p->datum);
	const gchar *text = p->text && p->text[0] ? p->text : NULL;
	const gchar *von = p->von ? g_hash_table_lookup(konten, p->von) : NULL;
	g_autofree gchar *anfang = NULL, *satz = NULL, *eingang = eingang_hinweis(d);
	GtkWidget *box = NULL, *label = NULL;
	Zeile *z = g_new0(Zeile, 1);

	z->id = p->id;
	z->akte_id = akte ? p->akte_id : 0;
	z->dokument_id = p->dokument_id;
	z->lfd_nr = akte ? akte->lfd_nr : 0;
	z->year = akte ? akte->year : 0;
	z->termin = p->art != SOND_STAPEL_VORLAGE;
	z->frist = p->art == SOND_STAPEL_FRIST;
	z->art = z->termin ? NULL : g_strdup(SOND_AUFGABE_VORLAGE);
	z->datei = g_strdup(d && d->dateien ? d->dateien[0] : NULL);
	z->entwurf = d && g_strcmp0(d->richtung, "eingang") != 0;
	if (z->frist)
		z->frist_bis = g_strdup_printf("%s bis %s",
				p->text && p->text[0] ? p->text : "Frist", datum);

	if (p->art == SOND_STAPEL_FRIST)
		anfang = g_strdup_printf("Frist bis %s", datum);
	else if (p->art == SOND_STAPEL_WIEDERVORLAGE)
		anfang = g_strdup_printf("Wiedervorlage %s", datum);
	else
		anfang = g_strdup_printf("Vorlagewunsch %s am %s", von ? von : "?", datum);
	{
		g_autofree gchar *laeuft = p->bei ?
				g_strdup_printf(" (Auftrag an %s läuft)", p->bei) : NULL;

		satz = g_strconcat(anfang, text ? ": " : "", text ? text : "", eingang,
				laeuft ? laeuft : "", NULL);
	}
	z->satz = g_strdup(satz);
	z->datum = g_strdup(p->datum);
	box = satz_zeile(satz, d, &label);
	/* eine abgelaufene Frist fällt auf */
	if (z->frist && g_strcmp0(p->datum, heute) <= 0)
		gtk_widget_add_css_class(label, "error");
	gtk_widget_set_margin_start(box, 18);
	gtk_box_append(GTK_BOX(block->box), box);
	g_ptr_array_add(block->gruende, z);
	sond_dokument_free(d);
}

/* wie weit eine angefangene Durchschrift ist, "" = noch nichts (g_free) */
static gchar* durchschrift_stand(Vorrat *v, const SondAufgabe *a) {
	const gchar *stand = "";

	for (guint i = 0; g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) == 0 && a->ergebnisse
			&& a->ergebnisse[i]; i++) {
		SondDokument *d = anlass_laden(v, g_ascii_strtoll(a->ergebnisse[i], NULL, 10));

		if (d && g_strcmp0(d->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0)
			stand = sond_dokument_entwurf(d) ?
					" (Anschreiben ausgefertigt, noch nicht versandt)" :
					" (E-Mail erzeugt, noch nicht gesendet)";
		else if (d && g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0)
			stand = " (Anschreiben als Entwurf)";
		sond_dokument_free(d);
	}

	return g_strdup(stand);
}

/* "69/26 Kurz: Mandant anrufen - Sekretariat, seit 27.12.2026" */
static void auftrag_anhaengen(Vorrat *v, const SondAufgabe *a, const Akte *akte,
		const gchar *heute) {
	SondDokument *d = anlass_laden(v, a->dokument_id);
	g_autofree gchar *angelegt = kal_datum_anzeige(a->angelegt_am);
	g_autofree gchar *was = g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) == 0 ?
			g_strdup_printf("Durchschrift an %s", a->text ? a->text : "?") :
			g_strcmp0(a->art, SOND_AUFGABE_DIKTAT) == 0 ?
					g_strdup_printf("Diktat%s%s", a->text ? ": " : "",
							a->text ? a->text : "") :
					g_strdup_printf("%s%s", a->text ? a->text : a->art,
							a->tondatei ? " (Diktat)" : "");
	g_autofree gchar *frist = a->faellig ? kal_datum_anzeige(a->faellig) : NULL;
	g_autofree gchar *eingang = eingang_hinweis(d);
	g_autofree gchar *stand = durchschrift_stand(v, a);
	g_autofree gchar *satz = g_strdup_printf("%s%s%s%s: %s%s%s \342\200\223 %s, seit %s",
			frist ? "Frist bis " : "", frist ? frist : "", frist ? " \302\267 " : "",
			akte ? akte->text : "ohne Akte", was, eingang, stand, a->fuer ? a->fuer : "?",
			angelegt);
	GtkWidget *box = NULL, *label = NULL;
	Zeile *z = g_new0(Zeile, 1);

	z->id = a->id;
	z->akte_id = akte ? a->akte_id : 0;
	z->dokument_id = a->dokument_id;
	z->lfd_nr = akte ? akte->lfd_nr : 0;
	z->year = akte ? akte->year : 0;
	z->art = g_strdup(a->art);
	z->datei = g_strdup(d && d->dateien ? d->dateien[0] : NULL);
	box = satz_zeile(satz, d, &label);
	if (a->faellig && sond_stapel_faellig(SOND_STAPEL_FRIST, a->faellig, heute))
		gtk_widget_add_css_class(label, "error");
	zeile_fertig(v->auftraege, box, 6, z);
	sond_dokument_free(d);
}

/* Auswahl "für"; beim ersten Mal das eigene Kürzel, im Sekretariat samt dessen Aufgaben,
 * ohne Kürzel das Sekretariat */
static void fuer_fuellen(Vorrat *v) {
	g_autofree gchar *eigenes = NULL;
	gboolean sekretariat = FALSE;
	GPtrArray *kuerzel = NULL;
	guint wahl = 0;

	if (v->fuer_fest)
		return;
	kuerzel = kal_sb_laden(v->client, &eigenes, &sekretariat, FALSE);
	for (guint i = 0; i < kuerzel->len; i++) {
		gtk_string_list_append(v->fuer, g_ptr_array_index(kuerzel, i));
		if (g_strcmp0(g_ptr_array_index(kuerzel, i), eigenes) == 0)
			wahl = i + 2;
	}
	if (sekretariat && wahl) {
		v->fuer_beide = kuerzel->len + 2;
		gtk_string_list_append(v->fuer, "Ich und Sekretariat");
		wahl = v->fuer_beide;
	}
	gtk_drop_down_set_selected(GTK_DROP_DOWN(v->dd_fuer), wahl ? wahl : 1);
	v->fuer_fest = TRUE;
	g_ptr_array_unref(kuerzel);
}

/* passt der Empfänger @an zur Auswahl "für"? */
static gboolean fuer_passt(Vorrat *v, const gchar *an, const gchar *eigenes) {
	guint wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(v->dd_fuer));

	if (v->fuer_beide && wahl == v->fuer_beide)
		return g_strcmp0(an, eigenes) == 0 || g_strcmp0(an, KAL_ROLLE_SEKRETARIAT) == 0;

	return wahl == 0 || g_strcmp0(an, gtk_string_list_get_string(v->fuer, wahl)) == 0;
}

static void on_auswahl_auftraege(GtkListBox *liste, gpointer user_data);

/* Fristen, zu denen ein Auftrag läuft: dort vermerken, an wen er ging; der Auftrag bekommt als
 * Fälligkeit die nächste davon */
static void auftraege_zuordnen(GPtrArray *aufgaben, GPtrArray *punkte) {
	for (guint i = 0; i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		for (guint g = 0; a->gruende && a->gruende[g]; g++) {
			gint64 id = g_ascii_strtoll(a->gruende[g], NULL, 10);

			for (guint k = 0; k < punkte->len; k++) {
				SondStapelPunkt *p = g_ptr_array_index(punkte, k);

				if (p->id != id || p->art != SOND_STAPEL_FRIST)
					continue;
				if (!a->faellig || g_strcmp0(p->datum, a->faellig) < 0) {
					g_free(a->faellig);
					a->faellig = g_strdup(p->datum);
				}
				g_free(p->bei);
				p->bei = g_strdup(a->fuer);
			}
		}
	}
}

static void laden_jetzt(Vorrat *v) {
	GError *error = NULL;
	g_autofree gchar *eigenes = NULL;
	g_autofree gchar *heute = kal_heute_iso();
	GPtrArray *aufgaben = NULL, *punkte = NULL;
	GHashTable *akten = NULL, *konten = NULL;
	gint64 akte_vorher = -1;
	Block *block = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(v->stapel));
	gtk_list_box_remove_all(GTK_LIST_BOX(v->auftraege));
	on_auswahl_auftraege(GTK_LIST_BOX(v->auftraege), v);
	melden(v, "");
	/* öffnet bei Bedarf den Anmeldedialog */
	if (!sond_client_login(v->client, NULL)) {
		melden(v, "Nicht angemeldet");

		return;
	}
	sond_sb_haken_fuellen(v->sb, v->client);
	fuer_fuellen(v);
	g_ptr_array_unref(kal_sb_kuerzel_laden(v->client, &eigenes));

	punkte = g_ptr_array_new_with_free_func((GDestroyNotify) sond_stapel_punkt_free);
	akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, akte_free);
	aufgaben = sond_aufgabe_offene(v->client, &error);
	if (!aufgaben
			|| !termine_laden(v, SOND_STAPEL_WIEDERVORLAGE, heute, punkte, akten, &error)
			|| !termine_laden(v, SOND_STAPEL_FRIST, heute, punkte, akten, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht geladen: %s", grund);

		melden(v, text);
		g_clear_error(&error);
		if (aufgaben)
			g_ptr_array_unref(aufgaben);
		g_ptr_array_unref(punkte);
		g_hash_table_destroy(akten);

		return;
	}

	for (guint i = 0; i < aufgaben->len; i++) {
		SondAufgabe *a = g_ptr_array_index(aufgaben, i);

		if (g_strcmp0(a->art, SOND_AUFGABE_VORLAGE) == 0)
			g_ptr_array_add(punkte, sond_stapel_punkt_aus_vorlage(a));
	}
	auftraege_zuordnen(aufgaben, punkte);
	/* Aufträge mit Frist zuerst */
	for (guint runde = 0; runde < 2; runde++)
		for (guint i = 0; i < aufgaben->len; i++) {
			SondAufgabe *a = g_ptr_array_index(aufgaben, i);

			if (g_strcmp0(a->art, SOND_AUFGABE_VORLAGE) != 0 && (a->faellig == NULL) == runde
					&& fuer_passt(v, a->fuer, eigenes))
				auftrag_anhaengen(v, a, akte_holen(v, akten, a->akte_id), heute);
		}

	/* welche Akten liegen im Stapel? Eine Vorlage geht an den, dem vorgelegt wird, der Rest an
	 * den Sachbearbeiter */
	GHashTable *im_stapel = g_hash_table_new(g_int64_hash, g_int64_equal);

	for (guint i = 0; i < punkte->len; i++) {
		SondStapelPunkt *p = g_ptr_array_index(punkte, i);
		const Akte *akte = akte_holen(v, akten, p->akte_id);

		if (sond_stapel_traegt(p, heute)
				&& (p->art == SOND_STAPEL_VORLAGE ? sond_sb_haken_hat(v->sb, p->fuer) :
						sond_sb_haken_passt(v->sb, akte ? akte->sb : NULL)))
			g_hash_table_add(im_stapel, &p->akte_id);
	}

	konten = kal_sb_konten_laden(v->client);
	sond_stapel_ordnen(punkte);
	for (guint i = 0; i < punkte->len; i++) {
		SondStapelPunkt *p = g_ptr_array_index(punkte, i);
		const Akte *akte = NULL;

		if (!g_hash_table_contains(im_stapel, &p->akte_id))
			continue;
		akte = akte_holen(v, akten, p->akte_id);
		/* alle Fristen der Akte, fremde Vorlagen und Wiedervorlagen nicht */
		if (p->art == SOND_STAPEL_VORLAGE ? !sond_sb_haken_hat(v->sb, p->fuer) :
				p->art == SOND_STAPEL_WIEDERVORLAGE
						&& !sond_sb_haken_passt(v->sb, akte ? akte->sb : NULL))
			continue;
		if (p->akte_id != akte_vorher)
			block = akte_anhaengen(v, p->akte_id, akte);
		akte_vorher = p->akte_id;
		punkt_anhaengen(v, block, p, akte, heute, konten);
	}
	g_hash_table_destroy(im_stapel);
	g_hash_table_destroy(konten);
	if (akte_vorher == -1)
		melden(v, "Der Stapel ist leer");

	g_hash_table_destroy(akten);
	g_ptr_array_unref(aufgaben);
	g_ptr_array_unref(punkte);
}

/* während des Anmeldedialogs kann erneut geladen werden sollen */
static void laden(Vorrat *v) {
	if (v->laedt)
		return;
	v->laedt = TRUE;
	laden_jetzt(v);
	v->laedt = FALSE;
}

/* ---- Bedienung ------------------------------------------------------------------------------- */

static GtkWindow* fenster_von(Vorrat *v) {
	GtkRoot *root = gtk_widget_get_root(v->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void geaendert(gpointer user_data) {
	laden(user_data);
}

/* Empfänger bzw. Absender hinter der ersten Kante @label, 0 = keiner */
static gint64 kontakt_hinter(Vorrat *v, gint64 id, const gchar *label) {
	GPtrArray *kanten = sond_client_load_edges(v->client, id, label, FALSE, NULL);
	gint64 kontakt = 0;

	if (kanten && kanten->len)
		kontakt = sond_graph_node_get_id(
				((SondClientEdgeNode*) g_ptr_array_index(kanten, 0))->node);
	if (kanten)
		g_ptr_array_unref(kanten);

	return kontakt;
}

static void oeffnen(Vorrat *v, const Zeile *z) {
	if (z && z->akte_id > 0 && z->datei)
		sond_schriftverkehr_datei_oeffnen(fenster_von(v), v->client, z->lfd_nr, z->year,
				z->datei);
}

/* aus einer Aufgabe; das Ergebnis wird an ihr vermerkt */
static void schreiben(Vorrat *v, const Zeile *z) {
	if (!z || z->akte_id <= 0)
		return;
	sond_schreiben_fenster_zur_aufgabe(fenster_von(v), v->client, z->akte_id, 0, NULL, z->id,
			NULL, NULL, NULL);
}

static void on_haken(gpointer user_data);

static void durchgeschrieben(gpointer user_data) {
	on_haken(g_object_get_data(G_OBJECT(user_data), "vorrat"));
}

/* per E-Mail oder per Post versenden */
static void durchschreiben(Vorrat *v, const Zeile *z) {
	if (!z || z->akte_id <= 0)
		return;
	sond_durchschrift_fenster(fenster_von(v), v->client, z->akte_id,
			kontakt_hinter(v, z->id, SOND_AUFGABE_KANTE_AN), z->dokument_id, z->id,
			durchgeschrieben, g_object_ref(v->auftragsseite), g_object_unref);
}

/* die nächste Frist, die die Akte im Stapel hält (g_free), NULL = keine */
static gchar* frist_im_stapel(Vorrat *v, gint64 akte_id) {
	const Block *b = block_der_akte(v, akte_id);

	for (guint i = 0; b && i < b->gruende->len; i++) {
		const Zeile *z = g_ptr_array_index(b->gruende, i);

		if (z->frist_bis)
			return g_strdup(z->frist_bis);
	}

	return NULL;
}

/* Alles, was die Akte angezeigt auf den Stapel bringt: Vorlagen und Wiedervorlagen sind damit
 * erledigt, nahe Fristen bleiben offen und kommen vor Ablauf wieder. Lädt neu. */
static void vom_stapel(Vorrat *v, gint64 akte_id) {
	g_autofree gchar *heute = kal_heute_iso();
	g_autofree gchar *meldung = NULL;
	GArray *erledigt = g_array_new(FALSE, FALSE, sizeof(gint64));
	GArray *weg = g_array_new(FALSE, FALSE, sizeof(gint64));
	const Block *b = block_der_akte(v, akte_id);
	GError *error = NULL;
	gboolean ok = TRUE;

	for (guint i = 0; b && i < b->gruende->len; i++) {
		const Zeile *z = g_ptr_array_index(b->gruende, i);

		if (!z->frist)
			g_array_append_val(erledigt, z->id);
		else if (sond_stapel_faellig(SOND_STAPEL_FRIST, z->datum, heute))
			g_array_append_val(weg, z->id);
	}
	for (guint i = 0; ok && i < erledigt->len; i++)
		ok = sond_aufgabe_server_grund_erledigen(v->client,
				g_array_index(erledigt, gint64, i), &error);
	for (guint i = 0; ok && i < weg->len; i++)
		ok = sond_aufgabe_server_frist_weglegen(v->client, g_array_index(weg, gint64, i),
				&error);
	g_array_unref(erledigt);
	g_array_unref(weg);
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung = g_strdup_printf("Nicht (vollständig) vom Stapel: %s", grund);
	}
	g_clear_error(&error);
	laden(v);
	if (ok) {
		g_autofree gchar *frist = frist_im_stapel(v, akte_id);

		if (frist)
			meldung = g_strdup_printf("Akte bleibt im Stapel: %s", frist);
	}
	if (meldung)
		melden(v, meldung);
}

/* nur mit Anlass: der Eingang zieht um und wird neu verfügt */
static void verschieben(Vorrat *v, const Zeile *z) {
	if (z && z->akte_id > 0 && z->dokument_id > 0)
		sond_verschieben_fenster(fenster_von(v), v->client, z->dokument_id, z->akte_id,
				z->lfd_nr, z->year, geaendert, v, NULL);
}

static void text_anhaengen(GtkWidget *box, const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_box_append(GTK_BOX(box), label);
}

/* ---- Fenster zu einem Auftrag ------------------------------------------------------------------------- */

typedef struct {
	Vorrat *v;
	GtkWidget *fenster;
	Zeile z;                /* eigene Kopie, die Liste kann neu geladen werden */
} Vorlage;

static void vorlage_free(gpointer data) {
	Vorlage *w = data;

	g_object_unref(w->v->seite);
	g_free(w->z.art);
	g_free(w->z.datei);
	g_free(w);
}

typedef void (*Handlung)(Vorrat *v, const Zeile *z);

/* das Fenster schließen und dann handeln; "Öffnen" lässt es stehen */
static void on_vorlage_knopf(GtkButton *button, gpointer user_data) {
	Vorlage *w = user_data;
	Handlung tun = (Handlung) g_object_get_data(G_OBJECT(button), "handlung");
	Vorrat *v = w->v;
	Zeile z = w->z;

	if (tun == oeffnen) {
		oeffnen(v, &w->z);

		return;
	}
	z.art = g_strdup(w->z.art);
	z.datei = g_strdup(w->z.datei);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
	if (tun)
		tun(v, &z);
	g_free(z.art);
	g_free(z.datei);
}

static void on_abspielen(GtkButton *button, gpointer user_data) {
	Vorlage *w = user_data;

	sond_schriftverkehr_datei_oeffnen(GTK_WINDOW(w->fenster), w->v->client, w->z.lfd_nr,
			w->z.year, g_object_get_data(G_OBJECT(button), "datei"));
}

/* "Neu" in der Aufgabe: Fenster zu, dann schreiben */
static void on_neu_wahl(gboolean email, gpointer user_data) {
	Vorlage *w = user_data;
	Vorrat *v = w->v;
	Zeile z = { .id = w->z.id, .akte_id = w->z.akte_id };

	gtk_window_destroy(GTK_WINDOW(w->fenster));
	if (email)
		sond_email_fenster_zur_aufgabe(fenster_von(v), v->client, z.akte_id, z.id);
	else
		schreiben(v, &z);
}

/* ein E-Mail-Entwurf öffnet sich zum Weiterschreiben statt als Datei */
static void on_mail_entwurf(GtkButton *button, gpointer user_data) {
	Vorlage *w = user_data;
	Vorrat *v = w->v;
	gint64 akte_id = w->z.akte_id;
	gint64 id = *(gint64*) g_object_get_data(G_OBJECT(button), "dokument");
	GError *error = NULL;
	SondDokument *d = sond_schriftverkehr_laden_dokument(v->client, id, &error);

	gtk_window_destroy(GTK_WINDOW(w->fenster));
	if (!d) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht geladen: %s", grund);

		melden(v, text);
		g_clear_error(&error);

		return;
	}
	sond_email_fenster_zeigen(fenster_von(v), v->client, akte_id, d, NULL, NULL, NULL);
}

/* Knopf zum Öffnen eines Dokuments (@id), das zur Aufgabe gehört */
static void dokument_knopf(Vorlage *w, GtkWidget *box, gint64 id, const SondDokument *d) {
	gboolean mail = sond_email_ist_entwurf(d);
	g_autofree gchar *name = d->dateien ? g_path_get_basename(d->dateien[0]) : NULL;
	g_autofree gchar *titel = NULL;
	GtkWidget *button = NULL;

	if (!name)
		return;
	titel = mail ? g_strdup_printf("E-Mail-Entwurf öffnen: %s", sond_dokument_titel(d)) :
			g_strdup_printf("Öffnen: %s", name);
	button = gtk_button_new_with_label(titel);
	gtk_widget_set_halign(button, GTK_ALIGN_START);
	gtk_widget_set_sensitive(button, w->z.akte_id > 0);
	if (mail) {
		gint64 *merken = g_new(gint64, 1);

		*merken = id;
		g_object_set_data_full(G_OBJECT(button), "dokument", merken, g_free);
		g_signal_connect(button, "clicked", G_CALLBACK(on_mail_entwurf), w);
	} else {
		g_object_set_data_full(G_OBJECT(button), "datei", g_strdup(d->dateien[0]), g_free);
		g_signal_connect(button, "clicked", G_CALLBACK(on_abspielen), w);
	}
	gtk_box_append(GTK_BOX(box), button);
}

static void vorlage_knopf(Vorlage *w, GtkWidget *leiste, const gchar *text, Handlung tun,
		gboolean aktiv) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_object_set_data(G_OBJECT(button), "handlung", (gpointer) tun);
	gtk_widget_set_sensitive(button, aktiv);
	g_signal_connect(button, "clicked", G_CALLBACK(on_vorlage_knopf), w);
	gtk_box_append(GTK_BOX(leiste), button);
}

/* der Auftrag ist ausgeführt: er und die Fristen, die er wahren sollte, sind erledigt */
static void ausfuehren(Vorrat *v, const Zeile *z) {
	SondAufgabe *a = NULL;
	GError *error = NULL;
	gboolean ok = FALSE;
	g_autofree gchar *meldung = NULL;

	a = sond_aufgabe_server_laden(v->client, z->id, &error);
	ok = a && sond_aufgabe_server_ausfuehren(v->client, a, &error);
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung = g_strdup_printf("Nicht (vollständig) abgehakt: %s", grund);
	}
	g_clear_error(&error);
	sond_aufgabe_free(a);
	laden(v);
	if (meldung)
		melden(v, meldung);
}

typedef struct {
	Vorrat *v;
	Zeile z;
} Abhaken;

static void abhaken_free(gpointer data) {
	Abhaken *h = data;

	g_object_unref(h->v->seite);
	g_free(h);
}

static void abhaken(gpointer user_data) {
	Abhaken *h = user_data;

	ausfuehren(h->v, &h->z);
}

/* bei einer Durchschrift zuerst nach einem unversandten Anschreiben fragen */
static void erledigt(Vorrat *v, const Zeile *z) {
	Abhaken *h = NULL;

	if (g_strcmp0(z->art, SOND_AUFGABE_DURCHSCHRIFT) != 0) {
		ausfuehren(v, z);

		return;
	}
	h = g_new0(Abhaken, 1);
	h->v = v;
	h->z.id = z->id;
	g_object_ref(v->seite);
	sond_durchschrift_aufraeumen(fenster_von(v), v->client, z->akte_id, z->id, TRUE, abhaken, h,
			abhaken_free);
}

/* der Entwurf geht an den, der den Auftrag erteilt hat: die Akte liegt wieder in seinem Stapel */
static void durchsicht(Vorrat *v, const Zeile *z) {
	g_autofree gchar *meldung = NULL;
	GHashTable *konten = NULL;
	SondAufgabe *auftrag = NULL;
	const gchar *kuerzel = NULL;
	GError *error = NULL;
	gboolean ok = FALSE;

	auftrag = sond_aufgabe_server_laden(v->client, z->id, &error);
	konten = kal_sb_konten_laden(v->client);
	if (auftrag && auftrag->angelegt_von)
		kuerzel = g_hash_table_lookup(konten, auftrag->angelegt_von);
	if (auftrag && !kuerzel)
		meldung = g_strdup("Wer den Auftrag erteilt hat, hat kein Kürzel als Sachbearbeiter.");
	else if (auftrag) {
		/* je Entwurf eine Vorlage; die erste löst den Auftrag ab */
		guint vorgelegt = 0;

		for (guint i = 0; auftrag->ergebnisse && auftrag->ergebnisse[i]; i++) {
			SondDokument *entwurf = anlass_laden(v,
					g_ascii_strtoll(auftrag->ergebnisse[i], NULL, 10));
			gboolean offen = entwurf
					&& g_strcmp0(entwurf->stand, SOND_DOKUMENT_ENTWURF) == 0;

			sond_dokument_free(entwurf);
			if (!offen)     /* schon hinaus oder verworfen */
				continue;

			SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, kuerzel);

			a->text = g_strconcat("Entwurf zur Durchsicht", auftrag->text ? ": " : "",
					auftrag->text ? auftrag->text : "", NULL);
			a->akte_id = auftrag->akte_id;
			a->dokument_id = g_ascii_strtoll(auftrag->ergebnisse[i], NULL, 10);
			a->gruende = g_strdupv(auftrag->gruende);
			ok = vorgelegt++ == 0 ?
					sond_aufgabe_server_weitergeben(v->client, z->id,
							SOND_AUFGABE_WEITERGEGEBEN, a, &error) :
					sond_aufgabe_anlegen(v->client, a, &error);
			sond_aufgabe_free(a);
			if (!ok)
				break;
		}
	}
	if (!ok && !meldung) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung = g_strdup_printf("Nicht weitergegeben: %s", grund);
	}
	g_clear_error(&error);
	g_hash_table_destroy(konten);
	sond_aufgabe_free(auftrag);
	laden(v);
	if (meldung)
		melden(v, meldung);
}

/* der Auftrag wird zur Vorlage an mich, die Akte liegt wieder im Stapel */
static void zurueckholen(Vorrat *v, const Zeile *z) {
	g_autofree gchar *eigenes = NULL;
	g_autofree gchar *meldung = NULL;
	SondAufgabe *auftrag = NULL;
	GError *error = NULL;
	gboolean ok = FALSE;

	g_ptr_array_unref(kal_sb_kuerzel_laden(v->client, &eigenes));
	if (!eigenes) {
		melden(v, "Zurückholen kann nur, wer ein Kürzel als Sachbearbeiter hat.");

		return;
	}
	auftrag = sond_aufgabe_server_laden(v->client, z->id, &error);
	if (auftrag) {
		SondAufgabe *a = sond_aufgabe_new(SOND_AUFGABE_VORLAGE, eigenes);

		a->text = g_strdup(auftrag->text);
		a->akte_id = auftrag->akte_id;
		a->dokument_id = auftrag->dokument_id;
		a->gruende = g_strdupv(auftrag->gruende);
		ok = sond_aufgabe_server_weitergeben(v->client, z->id, SOND_AUFGABE_ZURUECKGEGEBEN, a,
				&error);
		sond_aufgabe_free(a);
		sond_aufgabe_free(auftrag);
	}
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung = g_strdup_printf("Nicht zurückgeholt: %s", grund);
	}
	g_clear_error(&error);
	laden(v);
	if (meldung)
		melden(v, meldung);
}

static void vorlage_zeigen(Vorrat *v, const Zeile *z) {
	GError *error = NULL;
	SondAufgabe *a = sond_aufgabe_server_laden(v->client, z->id, &error);
	SondDokument *d = NULL;
	GHashTable *kuerzel = NULL;
	Vorlage *w = NULL;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	if (!a) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht geladen: %s", grund);

		melden(v, text);
		g_clear_error(&error);
		g_object_ref_sink(box);
		g_object_unref(box);
		g_object_ref_sink(leiste);
		g_object_unref(leiste);

		return;
	}
	d = anlass_laden(v, z->dokument_id);
	kuerzel = kal_sb_konten_laden(v->client);

	w = g_new0(Vorlage, 1);
	w->v = v;
	g_object_ref(v->seite);     /* hält @v, solange das Fenster offen ist */
	w->z = *z;
	w->z.art = g_strdup(z->art);
	w->z.datei = g_strdup(z->datei);
	w->z.frist_bis = NULL;

	w->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(w->fenster), a->art);
	gtk_window_set_default_size(GTK_WINDOW(w->fenster), 480, -1);
	gtk_window_set_modal(GTK_WINDOW(w->fenster), TRUE);
	if (fenster_von(v))
		gtk_window_set_transient_for(GTK_WINDOW(w->fenster), fenster_von(v));
	g_object_set_data_full(G_OBJECT(w->fenster), "vorlage", w, vorlage_free);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_window_set_child(GTK_WINDOW(w->fenster), box);

	{
		const gchar *von = a->angelegt_von ?
				g_hash_table_lookup(kuerzel, a->angelegt_von) : NULL;
		g_autofree gchar *wann = sond_zeitpunkt_anzeige(a->angelegt_am);
		gboolean vorlage = g_strcmp0(a->art, SOND_AUFGABE_VORLAGE) == 0;
		g_autofree gchar *wer = g_strdup_printf("%s %s am %s%s%s",
				vorlage ? "Vorlagewunsch für" : "Auftrag an", a->fuer ? a->fuer : "?", wann,
				von ? " von " : "", von ? von : "");

		text_anhaengen(box, wer);
	}
	if (a->text && g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) == 0) {
		g_autofree gchar *an = g_strconcat("Durchschrift an ", a->text, NULL);

		text_anhaengen(box, an);
	} else if (a->text)
		text_anhaengen(box, a->text);
	for (guint i = 0; a->gruende && a->gruende[i]; i++) {
		SondGraphNode *grund = sond_client_load_node(v->client,
				g_ascii_strtoll(a->gruende[i], NULL, 10), NULL);

		if (!i)
			text_anhaengen(box, "Damit soll gewahrt werden:");
		if (grund) {
			g_autofree gchar *satz = sond_aufgabe_grund_satz(grund, kuerzel);

			text_anhaengen(box, satz);
			g_object_unref(grund);
		}
	}
	if (d) {
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->datum);
		g_autofree gchar *anlass = g_strcmp0(d->richtung, "eingang") == 0 ?
				g_strdup_printf("Eingang %s%s%s: %s", tag, d->von_name ? " von " : "",
						d->von_name ? d->von_name : "", sond_dokument_titel(d)) :
				g_strdup_printf("Unser Dokument vom %s: %s", tag, sond_dokument_titel(d));

		gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
		text_anhaengen(box, anlass);
		if (sond_email_ist_entwurf(d))
			dokument_knopf(w, box, z->dokument_id, d);
		else
			vorlage_knopf(w, leiste, "Öffnen", oeffnen, z->akte_id > 0 && z->datei);
	}
	if (a->tondatei) {
		GtkWidget *button = gtk_button_new_with_label("Diktat abspielen");

		g_object_set_data_full(G_OBJECT(button), "datei", g_strdup(a->tondatei), g_free);
		gtk_widget_set_sensitive(button, z->akte_id > 0);
		g_signal_connect(button, "clicked", G_CALLBACK(on_abspielen), w);
		gtk_box_append(GTK_BOX(leiste), button);
	}
	{
		gboolean entwuerfe = FALSE;

		for (guint i = 0; a->ergebnisse && a->ergebnisse[i]; i++) {
			gint64 id = g_ascii_strtoll(a->ergebnisse[i], NULL, 10);
			SondDokument *ergebnis = anlass_laden(v, id);

			if (ergebnis) {
				dokument_knopf(w, box, id, ergebnis);
				if (g_strcmp0(ergebnis->stand, SOND_DOKUMENT_ENTWURF) == 0)
					entwuerfe = TRUE;
			}
			sond_dokument_free(ergebnis);
		}
		/* die Durchschrift hat bis auf Weiteres ihren eigenen Weg */
		if (g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) != 0) {
			GtkWidget *neu = sond_neu_knopf(on_neu_wahl, w);

			gtk_widget_set_sensitive(neu, z->akte_id > 0);
			gtk_box_append(GTK_BOX(leiste), neu);
		} else if (z->dokument_id > 0)
			vorlage_knopf(w, leiste, "Durchschrift ausführen …", durchschreiben,
					z->akte_id > 0);
		if (g_strcmp0(a->art, SOND_AUFGABE_DIKTAT) == 0 && entwuerfe)
			vorlage_knopf(w, leiste, "Zur Durchsicht", durchsicht, z->akte_id > 0);
	}
	if (d && g_strcmp0(d->richtung, "eingang") == 0)
		vorlage_knopf(w, leiste, "In andere Akte …", verschieben, z->akte_id > 0);
	if (g_strcmp0(a->art, SOND_AUFGABE_VORLAGE) != 0) {
		if (g_strcmp0(a->art, SOND_AUFGABE_DURCHSCHRIFT) != 0)
			vorlage_knopf(w, leiste, "Zurück in den Stapel", zurueckholen, z->akte_id > 0);
		vorlage_knopf(w, leiste, "Erledigt", erledigt, TRUE);
	}
	vorlage_knopf(w, leiste, "Schließen", NULL, TRUE);
	gtk_box_append(GTK_BOX(box), leiste);

	g_hash_table_destroy(kuerzel);
	sond_dokument_free(d);
	sond_aufgabe_free(a);
	gtk_window_present(GTK_WINDOW(w->fenster));
}

/* ---- Fenster zur Akte im Stapel ----------------------------------------------------------------- */

typedef struct {
	Vorrat *v;
	gint64 akte_id;
	guint lfd_nr, year;
	SondAuftragMaske *maske;
	GtkWidget *fenster, *gruende, *status;
} AktenFenster;

static void akten_fenster_free(gpointer data) {
	AktenFenster *w = data;

	g_object_unref(w->v->seite);
	sond_auftrag_maske_free(w->maske);
	g_free(w);
}

static void gruende_fuellen(AktenFenster *w);

/* nach einer Änderung an Frist oder Wiedervorlage: Liste und Gründe neu, die Aufträge bleiben */
static void on_grund_geaendert(gpointer user_data) {
	Vorrat *v = user_data;

	laden(v);
	if (v->akte_fenster)
		gruende_fuellen(g_object_get_data(G_OBJECT(v->akte_fenster), "akte"));
}

static void on_grund_bearbeiten(GtkButton *button, gpointer user_data) {
	AktenFenster *w = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");
	gboolean frist = g_object_get_data(G_OBJECT(button), "frist") != NULL;

	kalender_wvfrist_dialog(GTK_WINDOW(w->fenster), w->v->client, *id, frist, w->akte_id,
			on_grund_geaendert, w->v);
}

static void on_grund_oeffnen(GtkButton *button, gpointer user_data) {
	AktenFenster *w = user_data;

	sond_schriftverkehr_datei_oeffnen(GTK_WINDOW(w->fenster), w->v->client, w->lfd_nr, w->year,
			g_object_get_data(G_OBJECT(button), "datei"));
}

static void on_grund_verschieben(GtkButton *button, gpointer user_data) {
	AktenFenster *w = user_data;
	Vorrat *v = w->v;
	gint64 dokument_id = *(gint64*) g_object_get_data(G_OBJECT(button), "id");
	gint64 akte_id = w->akte_id;
	guint lfd_nr = w->lfd_nr, year = w->year;

	g_object_ref(v->seite);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
	sond_verschieben_fenster(fenster_von(v), v->client, dokument_id, akte_id, lfd_nr, year,
			geaendert, v, NULL);
	g_object_unref(v->seite);
}

static GtkWidget* grund_knopf(AktenFenster *w, GtkWidget *zeile, const gchar *text,
		GCallback tun, gint64 id) {
	GtkWidget *button = gtk_button_new_with_label(text);
	gint64 *wert = g_new(gint64, 1);

	*wert = id;
	g_object_set_data_full(G_OBJECT(button), "id", wert, g_free);
	g_signal_connect(button, "clicked", tun, w);
	gtk_box_append(GTK_BOX(zeile), button);

	return button;
}

static void gruende_fuellen(AktenFenster *w) {
	const Block *b = block_der_akte(w->v, w->akte_id);
	GtkWidget *kind = NULL;

	while ((kind = gtk_widget_get_first_child(w->gruende)))
		gtk_box_remove(GTK_BOX(w->gruende), kind);
	if (!b)
		text_anhaengen(w->gruende, "Nichts mehr: die Akte liegt nicht mehr im Stapel.");
	for (guint i = 0; b && i < b->gruende->len; i++) {
		const Zeile *z = g_ptr_array_index(b->gruende, i);
		GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
		GtkWidget *label = gtk_label_new(z->satz);

		gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_widget_set_hexpand(label, TRUE);
		gtk_box_append(GTK_BOX(zeile), label);
		if (z->termin) {
			GtkWidget *button = grund_knopf(w, zeile, "Bearbeiten …",
					G_CALLBACK(on_grund_bearbeiten), z->id);

			if (z->frist)
				g_object_set_data(G_OBJECT(button), "frist", button);
		}
		if (z->datei) {
			GtkWidget *button = grund_knopf(w, zeile, "Öffnen", G_CALLBACK(on_grund_oeffnen),
					z->id);

			g_object_set_data_full(G_OBJECT(button), "datei", g_strdup(z->datei), g_free);
			if (!z->entwurf)
				grund_knopf(w, zeile, "In andere Akte …", G_CALLBACK(on_grund_verschieben),
						z->dokument_id);
		}
		gtk_box_append(GTK_BOX(w->gruende), zeile);
	}
}

static void on_neue_wv(GtkButton *button, gpointer user_data) {
	AktenFenster *w = user_data;

	kalender_wvfrist_dialog(GTK_WINDOW(w->fenster), w->v->client, 0, FALSE, w->akte_id, NULL,
			NULL);
}

/* die Aufträge anlegen, dann die Akte vom Stapel nehmen */
/* Aufträge anlegen und das Fenster schließen; je nach Knopf verlässt die Akte den Stapel */
static void on_akte_ok(GtkButton *button, gpointer user_data) {
	AktenFenster *w = user_data;
	Vorrat *v = w->v;
	gint64 akte_id = w->akte_id;
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_aufgabe_free);
	const gchar *fehler = NULL;
	GError *error = NULL;
	gboolean ok = TRUE;
	guint angelegt = 0;
	gboolean lassen = g_object_get_data(G_OBJECT(button), "lassen") != NULL;

	if (!sond_auftrag_maske_sammeln(w->maske, aufgaben, &fehler)) {
		gtk_label_set_text(GTK_LABEL(w->status), fehler);

		return;
	}
	ok = sond_auftrag_maske_ablegen(w->maske, aufgaben, &error);
	for (; ok && angelegt < aufgaben->len; angelegt++)
		ok = sond_aufgabe_anlegen(v->client, g_ptr_array_index(aufgaben, angelegt), &error);
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht angelegt: %s", grund);

		/* alles oder nichts, damit ein zweiter Versuch nichts doppelt anlegt */
		for (guint i = 0; i + 1 < angelegt; i++)
			sond_aufgabe_server_loeschen(v->client,
					((SondAufgabe*) g_ptr_array_index(aufgaben, i))->id, NULL);
		gtk_label_set_text(GTK_LABEL(w->status), text);
		g_clear_error(&error);

		return;
	}
	g_object_ref(v->seite);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
	if (lassen)
		laden(v);
	else
		vom_stapel(v, akte_id);
	g_object_unref(v->seite);
}

static void akte_zeigen(Vorrat *v, const Block *b) {
	AktenFenster *w = NULL;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *button = NULL, *ueber = NULL;

	if (!b || b->akte_id <= 0) {
		g_object_ref_sink(box);
		g_object_unref(box);
		g_object_ref_sink(leiste);
		g_object_unref(leiste);

		return;
	}
	w = g_new0(AktenFenster, 1);
	w->v = v;
	g_object_ref(v->seite);
	w->akte_id = b->akte_id;
	w->lfd_nr = b->lfd_nr;
	w->year = b->year;
	w->maske = sond_auftrag_maske_new(v->client, w->akte_id, w->lfd_nr, w->year, 0);
	for (guint i = 0; i < b->gruende->len; i++) {
		const Zeile *z = g_ptr_array_index(b->gruende, i);

		if (z->frist)
			sond_auftrag_maske_frist(w->maske, z->id, z->satz);
		g_autofree gchar *klein = z->datei ? g_ascii_strdown(z->datei, -1) : NULL;

		/* Durchschrift nur von einer PDF */
		if (z->dokument_id > 0 && klein && g_str_has_suffix(klein, ".pdf") && !z->entwurf) {
			g_autofree gchar *name = g_path_get_basename(z->datei);

			sond_auftrag_maske_eingang(w->maske, z->dokument_id, name);
		}
	}

	w->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(w->fenster), b->text);
	gtk_window_set_default_size(GTK_WINDOW(w->fenster), 760, -1);
	gtk_window_set_modal(GTK_WINDOW(w->fenster), TRUE);
	if (fenster_von(v))
		gtk_window_set_transient_for(GTK_WINDOW(w->fenster), fenster_von(v));
	g_object_set_data_full(G_OBJECT(w->fenster), "akte", w, akten_fenster_free);
	v->akte_fenster = w->fenster;
	g_object_add_weak_pointer(G_OBJECT(w->fenster), (gpointer*) &v->akte_fenster);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_window_set_child(GTK_WINDOW(w->fenster), box);

	ueber = gtk_label_new(b->text);
	gtk_label_set_xalign(GTK_LABEL(ueber), 0.0f);
	gtk_widget_add_css_class(ueber, "heading");
	gtk_box_append(GTK_BOX(box), ueber);
	text_anhaengen(box, "Warum liegt sie hier?");
	w->gruende = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(w->gruende, 18);
	gtk_box_append(GTK_BOX(box), w->gruende);
	gruende_fuellen(w);

	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	text_anhaengen(box, "Was soll geschehen?");
	gtk_box_append(GTK_BOX(box), sond_auftrag_maske_widget(w->maske));
	button = gtk_button_new_with_label("+ Wiedervorlage");
	gtk_widget_set_halign(button, GTK_ALIGN_START);
	g_signal_connect(button, "clicked", G_CALLBACK(on_neue_wv), w);
	gtk_box_append(GTK_BOX(box), button);

	w->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(w->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(w->status), TRUE);
	gtk_box_append(GTK_BOX(box), w->status);

	button = gtk_button_new_with_label("Vom Stapel nehmen");
	gtk_widget_set_tooltip_text(button, "Aufträge anlegen und die Akte vom Stapel nehmen");
	gtk_widget_add_css_class(button, "suggested-action");
	g_signal_connect(button, "clicked", G_CALLBACK(on_akte_ok), w);
	gtk_box_append(GTK_BOX(leiste), button);
	button = gtk_button_new_with_label("Auf dem Stapel lassen");
	gtk_widget_set_tooltip_text(button, "Aufträge anlegen, die Akte bleibt liegen");
	g_object_set_data(G_OBJECT(button), "lassen", GINT_TO_POINTER(1));
	g_signal_connect(button, "clicked", G_CALLBACK(on_akte_ok), w);
	gtk_box_append(GTK_BOX(leiste), button);
	button = gtk_button_new_with_label("Abbrechen");
	g_signal_connect_swapped(button, "clicked", G_CALLBACK(gtk_window_destroy), w->fenster);
	gtk_box_append(GTK_BOX(leiste), button);
	gtk_box_append(GTK_BOX(box), leiste);

	gtk_window_present(GTK_WINDOW(w->fenster));
}

static void on_auswahl_auftraege(GtkListBox *liste, gpointer user_data) {
	Vorrat *v = user_data;
	const Zeile *z = NULL;

	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;
	z = gewaehlt(v->auftraege);
	gtk_widget_set_sensitive(v->btn_a_bearbeiten, z != NULL);
}

static void on_aktiviert_stapel(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	akte_zeigen(user_data, block_von(row));
}

static void on_aktiviert_auftraege(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	Vorrat *v = user_data;

	if (gewaehlt(v->auftraege))
		vorlage_zeigen(v, gewaehlt(v->auftraege));
}

static void on_a_bearbeiten(GtkButton *button, gpointer user_data) {
	Vorrat *v = user_data;

	if (gewaehlt(v->auftraege))
		vorlage_zeigen(v, gewaehlt(v->auftraege));
}

static void on_laden(GtkButton *button, gpointer user_data) {
	laden(user_data);
}

static void on_haken(gpointer user_data) {
	Vorrat *v = user_data;

	if (gtk_widget_get_mapped(v->seite) || gtk_widget_get_mapped(v->auftragsseite))
		laden(v);
}

static void on_fuer(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	/* laden() setzt die Vorgabe selbst und sperrt dabei */
	on_haken(user_data);
}

static gboolean laden_im_leerlauf(gpointer seite) {
	Vorrat *v = g_object_get_data(G_OBJECT(seite), "vorrat");

	if (gtk_widget_get_mapped(seite))
		laden(v);

	return G_SOURCE_REMOVE;
}

/* nicht direkt aus "map": der Anmeldedialog läuft in einer eigenen Schleife */
static void on_map(GtkWidget *seite, gpointer user_data) {
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, laden_im_leerlauf, g_object_ref(seite),
			g_object_unref);
}

/* ---- Aufbau ---------------------------------------------------------------------------------- */

static GtkWidget* liste_bauen(Vorrat *v, GtkWidget *seite, GCallback auswahl, GCallback aktiviert) {
	GtkWidget *liste = gtk_list_box_new();
	GtkWidget *scroll = gtk_scrolled_window_new();

	gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(liste), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(seite), scroll);
	if (auswahl)
		g_signal_connect(liste, "selected-rows-changed", auswahl, v);
	g_signal_connect(liste, "row-activated", aktiviert, v);

	return liste;
}

static GtkWidget* knopf(Vorrat *v, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *button = gtk_button_new_with_label(text);

	gtk_widget_set_sensitive(button, FALSE);
	g_signal_connect(button, "clicked", cb, v);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

static GtkWidget* kopfzeile(GtkWidget *seite, const gchar *titel) {
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *label = gtk_label_new(titel);

	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(kopf), label);
	gtk_box_append(GTK_BOX(kopf), gtk_label_new("für"));
	gtk_box_append(GTK_BOX(seite), kopf);

	return kopf;
}

GtkWidget* sond_module_vorrat_new(SondClient *client) {
	Vorrat *v = g_new0(Vorrat, 1);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *leiste2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *neu_laden = gtk_button_new_with_label("Aktualisieren");
	GtkWidget *kopf = NULL;
	static const gchar *fest[] = { "Alle", KAL_ROLLE_SEKRETARIAT, NULL };

	v->client = g_object_ref(client);
	v->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(v->seite, 12);
	gtk_widget_set_margin_bottom(v->seite, 12);
	gtk_widget_set_margin_start(v->seite, 12);
	gtk_widget_set_margin_end(v->seite, 12);

	kopf = kopfzeile(v->seite, "Stapel");
	v->sb = sond_sb_haken_new(on_haken, v);
	gtk_widget_set_tooltip_text(v->sb, "Vorlagen an diese Anwälte; Wiedervorlagen und Fristen "
			"ihrer Akten und der Akten ohne Sachbearbeiter");
	gtk_box_append(GTK_BOX(kopf), v->sb);

	v->stapel = liste_bauen(v, v->seite, NULL, G_CALLBACK(on_aktiviert_stapel));
	/* ein Klick auf die Akte öffnet sie */
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(v->stapel), TRUE);
	g_signal_connect(neu_laden, "clicked", G_CALLBACK(on_laden), v);
	gtk_box_append(GTK_BOX(leiste), neu_laden);
	v->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(v->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), v->hinweis);
	gtk_box_append(GTK_BOX(v->seite), leiste);

	v->auftragsseite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(v->auftragsseite, 12);
	gtk_widget_set_margin_bottom(v->auftragsseite, 12);
	gtk_widget_set_margin_start(v->auftragsseite, 12);
	gtk_widget_set_margin_end(v->auftragsseite, 12);
	kopf = kopfzeile(v->auftragsseite, "Aufträge");
	v->fuer = gtk_string_list_new(fest);
	v->dd_fuer = gtk_drop_down_new(G_LIST_MODEL(v->fuer), NULL);
	gtk_box_append(GTK_BOX(kopf), v->dd_fuer);

	v->auftraege = liste_bauen(v, v->auftragsseite, G_CALLBACK(on_auswahl_auftraege),
			G_CALLBACK(on_aktiviert_auftraege));
	v->btn_a_bearbeiten = knopf(v, leiste2, "Bearbeiten …", G_CALLBACK(on_a_bearbeiten));
	neu_laden = gtk_button_new_with_label("Aktualisieren");
	g_signal_connect(neu_laden, "clicked", G_CALLBACK(on_laden), v);
	gtk_box_append(GTK_BOX(leiste2), neu_laden);
	v->hinweis2 = gtk_label_new("");
	gtk_widget_add_css_class(v->hinweis2, "dim-label");
	gtk_box_append(GTK_BOX(leiste2), v->hinweis2);
	gtk_box_append(GTK_BOX(v->auftragsseite), leiste2);
	/* das zweite Register hält das erste und damit @v */
	g_object_set_data(G_OBJECT(v->auftragsseite), "vorrat", v);
	g_object_set_data_full(G_OBJECT(v->auftragsseite), "halter", g_object_ref_sink(v->seite),
			g_object_unref);
	g_signal_connect(v->auftragsseite, "map", G_CALLBACK(on_map), v);

	g_signal_connect(v->dd_fuer, "notify::selected", G_CALLBACK(on_fuer), v);
	g_signal_connect(v->seite, "map", G_CALLBACK(on_map), v);
	g_object_set_data_full(G_OBJECT(v->seite), "vorrat", v, vorrat_free);

	return v->seite;
}

GtkWidget* sond_module_vorrat_auftraege(GtkWidget *seite) {
	return ((Vorrat*) g_object_get_data(G_OBJECT(seite), "vorrat"))->auftragsseite;
}
