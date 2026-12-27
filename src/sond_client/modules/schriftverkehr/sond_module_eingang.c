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
#include "sond_schreiben_fenster.h"
#include "sond_schriftverkehr.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_graph/sond_graph_node.h"

typedef struct {
	SondClient *client;
	GtkWidget *seite;
	GtkWidget *liste;
	/* "Neu": Eingänge der Akten welchen Anwalts */
	GtkWidget *sb_box;      /* die Haken */
	GtkWidget *sb_alle;
	GPtrArray *sb_haken;    /* je Anwalt ein GtkCheckButton, Label = Kürzel */
	gboolean sb_fest;       /* Vorgabe ist gesetzt */
	gboolean sb_setzt;      /* Haken werden gerade gesetzt */
	GtkWidget *btn_verfuegen, *btn_verschieben;
	/* "Auszuführen" */
	GtkWidget *aufgaben;
	GtkWidget *dd_fuer;
	GtkStringList *fuer;    /* "Alle", "Sekretariat", Kürzel */
	gboolean fuer_fest;     /* Vorgabe ist gesetzt */
	guint fuer_beide;       /* Stelle von "Ich und Sekretariat", 0 = gibt es nicht */
	GtkWidget *btn_oeffnen, *btn_schreiben, *btn_erledigt, *btn_aufgabe_verschieben;
	GtkWidget *hinweis;
	gboolean laedt;
} Eingang;

/* Angaben zur Akte eines Eintrags, an der Zeile */
typedef struct {
	gint64 id;              /* Dokument */
	gint64 akte_id;
	guint lfd_nr, year;
	gchar *akte_text;
	/* nur bei Aufgaben */
	gint64 punkt_id;
	gchar *punkt_art;
	gchar *datei;
} Zeile;

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_free(z->akte_text);
	g_free(z->punkt_art);
	g_free(z->datei);
	g_free(z);
}

static void eingang_free(gpointer data) {
	Eingang *e = data;

	g_clear_object(&e->client);
	g_ptr_array_unref(e->sb_haken);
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

/* Ist einer der angehakten Anwälte Sachbearbeiter der Akte? Ohne Akte oder ohne Sachbearbeiter:
 * geht jeden an */
static gboolean angehakt(Eingang *e, SondGraphNode *akte) {
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	gboolean ja = !sb || !sb->len
			|| gtk_check_button_get_active(GTK_CHECK_BUTTON(e->sb_alle));

	for (guint i = 0; !ja && i < sb->len; i++)
		for (guint k = 0; !ja && k < e->sb_haken->len; k++) {
			GtkCheckButton *haken = g_ptr_array_index(e->sb_haken, k);

			ja = gtk_check_button_get_active(haken)
					&& g_strcmp0(g_ptr_array_index(sb, i),
							gtk_check_button_get_label(haken)) == 0;
		}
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
	gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

static void eingang_anhaengen(Eingang *e, const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum, d->zeit);
	g_autofree gchar *von = d->von_name ? g_strconcat("von ", d->von_name, NULL) : NULL;
	Zeile *z = zeile_neu(k, akte);

	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(d->weg ? d->weg : "", 10, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(z->akte_text ? z->akte_text : "ohne Akte", 28, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(d->betreff ? d->betreff : "", 30, TRUE));
	gtk_box_append(GTK_BOX(box), spalte(von ? von : "", 24, FALSE));
	zeile_fertig(e->liste, box, z);
}

static void aufgabe_anhaengen(Eingang *e, const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	const SondVerfuegung *v = k->verfuegung;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *verfuegt = sond_zeitpunkt_anzeige(d->verfuegt_am, d->verfuegt_zeit);
	g_autofree gchar *eingang = sond_zeitpunkt_anzeige(d->datum, d->zeit);
	g_autofree gchar *tip = g_strdup_printf("Verfügt %s\nEingegangen %s", verfuegt, eingang);
	g_autofree gchar *faellig = v->faellig ? kal_datum_anzeige(v->faellig) : NULL;
	g_autofree gchar *bis = faellig ? g_strconcat("bis ", faellig, NULL) : NULL;
	g_autofree gchar *was = v->text ? g_strconcat(v->art, ": ", v->text, NULL) : g_strdup(v->art);
	Zeile *z = zeile_neu(k, akte);

	z->punkt_id = v->id;
	z->punkt_art = g_strdup(v->art);
	z->datei = g_strdup(d->dateien ? d->dateien[0] : NULL);

	gtk_box_append(GTK_BOX(box), spalte(verfuegt, 16, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(was, 30, TRUE));
	gtk_box_append(GTK_BOX(box), spalte(v->fuer ? v->fuer : "", 11, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(bis ? bis : "", 14, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(z->akte_text ? z->akte_text : "ohne Akte", 24, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(d->betreff ? d->betreff : "", 24, FALSE));
	gtk_widget_set_tooltip_text(box, tip);
	zeile_fertig(e->aufgaben, box, z);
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

/* Auswahl "für"; beim ersten Mal das eigene Kürzel, im Sekretariat samt dessen Aufgaben,
 * ohne Kürzel das Sekretariat */
static void fuer_fuellen(Eingang *e, GPtrArray *kuerzel, const gchar *eigenes,
		gboolean sekretariat) {
	guint wahl = 0;

	if (e->fuer_fest)
		return;
	for (guint i = 0; i < kuerzel->len; i++) {
		gtk_string_list_append(e->fuer, g_ptr_array_index(kuerzel, i));
		if (g_strcmp0(g_ptr_array_index(kuerzel, i), eigenes) == 0)
			wahl = i + 2;
	}
	if (sekretariat && wahl) {
		e->fuer_beide = kuerzel->len + 2;
		gtk_string_list_append(e->fuer, "Ich und Sekretariat");
		wahl = e->fuer_beide;
	}
	gtk_drop_down_set_selected(GTK_DROP_DOWN(e->dd_fuer), wahl ? wahl : 1);
	e->fuer_fest = TRUE;
}

static void laden(Eingang *e);

/* "Alle" setzt oder löscht alle Haken, ein einzelner führt "Alle" nach */
static void on_haken(GtkCheckButton *haken, gpointer user_data) {
	Eingang *e = user_data;
	gboolean alle = TRUE;

	if (e->sb_setzt)
		return;
	e->sb_setzt = TRUE;
	if (GTK_WIDGET(haken) == e->sb_alle) {
		alle = gtk_check_button_get_active(haken);
		for (guint i = 0; i < e->sb_haken->len; i++)
			gtk_check_button_set_active(g_ptr_array_index(e->sb_haken, i), alle);
	} else {
		for (guint i = 0; alle && i < e->sb_haken->len; i++)
			alle = gtk_check_button_get_active(g_ptr_array_index(e->sb_haken, i));
		gtk_check_button_set_active(GTK_CHECK_BUTTON(e->sb_alle), alle);
	}
	e->sb_setzt = FALSE;
	if (gtk_widget_get_mapped(e->seite))
		laden(e);
}

/* Haken je Anwalt; beim ersten Mal der eigene, wenn man Anwalt ist, sonst alle */
static void sb_fuellen(Eingang *e) {
	g_autofree gchar *eigenes = NULL;
	GPtrArray *anwaelte = NULL;
	gboolean ich = FALSE;

	if (e->sb_fest)
		return;
	anwaelte = kal_sb_laden(e->client, &eigenes, NULL, TRUE);
	if (!anwaelte->len) {   /* nicht geladen: beim nächsten Mal wieder */
		g_ptr_array_unref(anwaelte);

		return;
	}
	for (guint i = 0; i < anwaelte->len; i++)
		ich = ich || g_strcmp0(g_ptr_array_index(anwaelte, i), eigenes) == 0;
	e->sb_setzt = TRUE;
	for (guint i = 0; i < anwaelte->len; i++) {
		const gchar *kuerzel = g_ptr_array_index(anwaelte, i);
		GtkWidget *haken = gtk_check_button_new_with_label(kuerzel);

		gtk_check_button_set_active(GTK_CHECK_BUTTON(haken),
				!ich || g_strcmp0(kuerzel, eigenes) == 0);
		g_signal_connect(haken, "toggled", G_CALLBACK(on_haken), e);
		g_ptr_array_add(e->sb_haken, haken);
		gtk_box_append(GTK_BOX(e->sb_box), haken);
	}
	gtk_check_button_set_active(GTK_CHECK_BUTTON(e->sb_alle), !ich || anwaelte->len == 1);
	e->sb_setzt = FALSE;
	e->sb_fest = TRUE;
	g_ptr_array_unref(anwaelte);
}

/* Aufgaben mit Fälligkeit zuerst nach dieser, die übrigen nach der Verfügung */
static gint aufgaben_vergleich(gconstpointer a, gconstpointer b) {
	const SondKorbEintrag *x = *(SondKorbEintrag* const*) a;
	const SondKorbEintrag *y = *(SondKorbEintrag* const*) b;

	const gchar *a_faellig = x->verfuegung->faellig, *b_faellig = y->verfuegung->faellig;

	return sond_zeitpunkt_vergleich(a_faellig ? a_faellig : x->dokument->verfuegt_am,
			a_faellig ? NULL : x->dokument->verfuegt_zeit,
			b_faellig ? b_faellig : y->dokument->verfuegt_am,
			b_faellig ? NULL : y->dokument->verfuegt_zeit);
}

static void laden_jetzt(Eingang *e) {
	GError *error = NULL;
	g_autofree gchar *eigenes = NULL;
	GPtrArray *eintraege = NULL, *aufgaben = NULL, *kuerzel = NULL;
	GHashTable *akten = NULL;
	const gchar *fuer = NULL;
	guint wahl = 0;
	gboolean sekretariat = FALSE, beide = FALSE;

	gtk_list_box_remove_all(GTK_LIST_BOX(e->liste));
	gtk_list_box_remove_all(GTK_LIST_BOX(e->aufgaben));
	gtk_widget_set_sensitive(e->btn_verfuegen, FALSE);
	gtk_label_set_text(GTK_LABEL(e->hinweis), "");
	/* öffnet bei Bedarf den Anmeldedialog */
	if (!sond_client_login(e->client, NULL)) {
		gtk_label_set_text(GTK_LABEL(e->hinweis), "Nicht angemeldet");

		return;
	}
	eintraege = sond_schriftverkehr_zu_verfuegen(e->client, &error);
	if (eintraege)
		aufgaben = sond_schriftverkehr_auszufuehren(e->client, &error);
	if (!aufgaben) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Eingänge nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(e->hinweis), text);
		g_clear_error(&error);
		if (eintraege)
			g_ptr_array_unref(eintraege);

		return;
	}

	akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	akten_laden(e, eintraege, akten);
	akten_laden(e, aufgaben, akten);
	kuerzel = kal_sb_laden(e->client, &eigenes, &sekretariat, FALSE);
	fuer_fuellen(e, kuerzel, eigenes, sekretariat);

	sb_fuellen(e);

	for (guint i = 0; i < eintraege->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(eintraege, i);
		SondGraphNode *akte = g_hash_table_lookup(akten, &k->akte_id);

		if (angehakt(e, akte))
			eingang_anhaengen(e, k, akte);
	}

	wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(e->dd_fuer));
	beide = e->fuer_beide && wahl == e->fuer_beide;
	if (wahl > 0 && !beide)
		fuer = gtk_string_list_get_string(e->fuer, wahl);
	g_ptr_array_sort(aufgaben, aufgaben_vergleich);
	for (guint i = 0; i < aufgaben->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(aufgaben, i);

		const gchar *an = k->verfuegung->fuer;
		gboolean passt = beide ?
				g_strcmp0(an, eigenes) == 0 ||
						g_strcmp0(an, KAL_ROLLE_SEKRETARIAT) == 0 :
				!fuer || g_strcmp0(an, fuer) == 0;

		if (passt)
			aufgabe_anhaengen(e, k, g_hash_table_lookup(akten, &k->akte_id));
	}

	if (!gtk_list_box_get_row_at_index(GTK_LIST_BOX(e->liste), 0))
		gtk_label_set_text(GTK_LABEL(e->hinweis), "Nichts Neues");

	g_ptr_array_unref(kuerzel);
	g_hash_table_destroy(akten);
	g_ptr_array_unref(aufgaben);
	g_ptr_array_unref(eintraege);
}

/* ---- Aufgaben ------------------------------------------------------------------------------ */

static Zeile* aufgabe_gewaehlt(Eingang *e) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(e->aufgaben));

	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL;
}

static GtkWindow* fenster_von(Eingang *e) {
	GtkRoot *root = gtk_widget_get_root(e->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void on_aufgabe_auswahl(GtkListBox *liste, gpointer user_data) {
	Eingang *e = user_data;
	Zeile *z = aufgabe_gewaehlt(e);

	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;

	gtk_widget_set_sensitive(e->btn_oeffnen, z && z->akte_id > 0 && z->datei);
	gtk_widget_set_sensitive(e->btn_schreiben, z && z->akte_id > 0
			&& (g_strcmp0(z->punkt_art, SOND_VERFUEGUNG_DURCHSCHRIFT) == 0
					|| g_strcmp0(z->punkt_art, SOND_VERFUEGUNG_ANTWORT) == 0
					|| g_strcmp0(z->punkt_art, SOND_AUFGABE_DURCHSCHRIFT) == 0
					|| g_strcmp0(z->punkt_art, SOND_AUFGABE_VORLAGE) == 0));
	gtk_widget_set_sensitive(e->btn_erledigt, z != NULL);
	gtk_widget_set_sensitive(e->btn_aufgabe_verschieben, z && z->akte_id > 0);
}

static void on_oeffnen(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;
	Zeile *z = aufgabe_gewaehlt(e);

	if (z && z->akte_id > 0)
		sond_schriftverkehr_datei_oeffnen(fenster_von(e), e->client, z->lfd_nr, z->year,
				z->datei);
}

static void on_aufgabe_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	on_oeffnen(NULL, user_data);
}

/* Absender des Eingangs, 0 = keiner als Kontakt erfasst */
static gint64 absender(Eingang *e, gint64 dokument_id) {
	GPtrArray *kanten = sond_client_load_edges(e->client, dokument_id, SOND_DOKUMENT_KANTE_VON,
			FALSE, NULL);
	gint64 id = 0;

	if (kanten && kanten->len)
		id = sond_graph_node_get_id(((SondClientEdgeNode*) g_ptr_array_index(kanten, 0))->node);
	if (kanten)
		g_ptr_array_unref(kanten);

	return id;
}

/* an wen die Durchschrift @aufgabe_id geht, 0 = nicht festgehalten */
static gint64 durchschrift_an(Eingang *e, gint64 aufgabe_id) {
	GPtrArray *kanten = sond_client_load_edges(e->client, aufgabe_id, SOND_AUFGABE_KANTE_AN,
			FALSE, NULL);
	gint64 id = 0;

	if (kanten && kanten->len)
		id = sond_graph_node_get_id(((SondClientEdgeNode*) g_ptr_array_index(kanten, 0))->node);
	if (kanten)
		g_ptr_array_unref(kanten);

	return id;
}

static void on_schreiben(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;
	Zeile *z = aufgabe_gewaehlt(e);
	gboolean antwort = FALSE;
	gint64 an = 0;

	if (!z || z->akte_id <= 0)
		return;
	antwort = g_strcmp0(z->punkt_art, SOND_VERFUEGUNG_ANTWORT) == 0
			|| g_strcmp0(z->punkt_art, SOND_AUFGABE_VORLAGE) == 0;
	if (antwort)
		an = absender(e, z->id);
	else if (g_strcmp0(z->punkt_art, SOND_AUFGABE_DURCHSCHRIFT) == 0)
		an = durchschrift_an(e, z->punkt_id);
	sond_schreiben_fenster_zeigen(fenster_von(e), e->client, z->akte_id, an,
			antwort ? NULL : "Mandant", NULL, NULL, NULL);
}

static void on_erledigt(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;
	Zeile *z = aufgabe_gewaehlt(e);
	SondGraphNode *node = NULL;
	SondVerfuegung *v = NULL;
	GError *error = NULL;
	gboolean ok = FALSE;
	g_autofree gchar *meldung = NULL;

	if (!z)
		return;
	node = sond_client_load_node(e->client, z->punkt_id, &error);
	if (node) {
		v = sond_verfuegung_aus_knoten(node);
		g_object_unref(node);
		ok = sond_schriftverkehr_ausgefuehrt(e->client, v, &error);
	}
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		meldung = g_strdup_printf("Nicht abgehakt: %s", grund);
	}
	g_clear_error(&error);
	sond_verfuegung_free(v);
	laden(e);
	if (meldung && meldung[0])
		gtk_label_set_text(GTK_LABEL(e->hinweis), meldung);
}

static void verfuegt(gpointer user_data) {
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
	sond_verfuegen_fenster_zeigen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, e->client,
			sond_dokument_aus_knoten(node), z->akte_id, z->lfd_nr, z->year, z->akte_text,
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

	if (z && z->akte_id > 0)
		sond_verschieben_fenster(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, e->client,
				z->id, z->akte_id, z->lfd_nr, z->year, verfuegt, e, NULL);
}

static void on_verschieben(GtkButton *button, gpointer user_data) {
	Eingang *e = user_data;
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(e->liste));

	verschieben(e, row ?
			g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL);
}

static void on_aufgabe_verschieben(GtkButton *button, gpointer user_data) {
	verschieben(user_data, aufgabe_gewaehlt(user_data));
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	verfuegen(user_data, row);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	Eingang *e = user_data;

	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;

	gtk_widget_set_sensitive(e->btn_verfuegen,
			gtk_list_box_get_selected_row(liste) != NULL);
	gtk_widget_set_sensitive(e->btn_verschieben,
			gtk_list_box_get_selected_row(liste) != NULL);
}

static void on_laden(GtkButton *button, gpointer user_data) {
	laden(user_data);
}

static void on_fuer(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Eingang *e = user_data;

	/* laden() setzt die Vorgabe selbst und sperrt dabei */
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

GtkWidget* sond_module_eingang_new(SondClient *client) {
	Eingang *e = g_new0(Eingang, 1);
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *titel = gtk_label_new("Neu");
	GtkWidget *neu_laden = gtk_button_new_with_label("Aktualisieren");

	e->client = g_object_ref(client);
	e->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(e->seite, 12);
	gtk_widget_set_margin_bottom(e->seite, 12);
	gtk_widget_set_margin_start(e->seite, 12);
	gtk_widget_set_margin_end(e->seite, 12);

	gtk_widget_add_css_class(titel, "heading");
	gtk_box_append(GTK_BOX(kopf), titel);
	e->sb_haken = g_ptr_array_new();
	e->sb_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	gtk_widget_set_tooltip_text(e->sb_box,
			"Akten dieser Sachbearbeiter; solche ohne Sachbearbeiter erscheinen immer");
	e->sb_alle = gtk_check_button_new_with_label("Alle");
	g_signal_connect(e->sb_alle, "toggled", G_CALLBACK(on_haken), e);
	gtk_box_append(GTK_BOX(e->sb_box), e->sb_alle);
	gtk_box_append(GTK_BOX(kopf), gtk_label_new("für"));
	gtk_box_append(GTK_BOX(kopf), e->sb_box);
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
	gtk_box_append(GTK_BOX(leiste), neu_laden);
	e->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(e->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), e->hinweis);
	gtk_box_append(GTK_BOX(e->seite), leiste);

	/* zweite Liste: was aus Verfügungen noch auszuführen ist */
	GtkWidget *kopf2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *titel2 = gtk_label_new("Auszuführen");
	GtkWidget *scroll2 = gtk_scrolled_window_new();
	GtkWidget *leiste2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	static const gchar *fest[] = { "Alle", SOND_VERFUEGUNG_SEKRETARIAT, NULL };

	gtk_widget_add_css_class(titel2, "heading");
	gtk_widget_set_margin_top(kopf2, 8);
	gtk_box_append(GTK_BOX(kopf2), titel2);
	gtk_box_append(GTK_BOX(kopf2), gtk_label_new("für"));
	e->fuer = gtk_string_list_new(fest);
	e->dd_fuer = gtk_drop_down_new(G_LIST_MODEL(e->fuer), NULL);
	gtk_box_append(GTK_BOX(kopf2), e->dd_fuer);
	gtk_box_append(GTK_BOX(e->seite), kopf2);

	e->aufgaben = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(e->aufgaben), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(e->aufgaben), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll2), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll2), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll2), e->aufgaben);
	gtk_widget_set_vexpand(scroll2, TRUE);
	gtk_box_append(GTK_BOX(e->seite), scroll2);

	e->btn_oeffnen = gtk_button_new_with_label("Öffnen");
	e->btn_schreiben = gtk_button_new_with_label("Neues Schreiben …");
	e->btn_erledigt = gtk_button_new_with_label("Ausgeführt");
	gtk_box_append(GTK_BOX(leiste2), e->btn_oeffnen);
	gtk_box_append(GTK_BOX(leiste2), e->btn_schreiben);
	gtk_box_append(GTK_BOX(leiste2), e->btn_erledigt);
	e->btn_aufgabe_verschieben = gtk_button_new_with_label("In andere Akte …");
	gtk_widget_set_sensitive(e->btn_aufgabe_verschieben, FALSE);
	g_signal_connect(e->btn_aufgabe_verschieben, "clicked",
			G_CALLBACK(on_aufgabe_verschieben), e);
	gtk_box_append(GTK_BOX(leiste2), e->btn_aufgabe_verschieben);
	gtk_box_append(GTK_BOX(e->seite), leiste2);
	gtk_widget_set_sensitive(e->btn_oeffnen, FALSE);
	gtk_widget_set_sensitive(e->btn_schreiben, FALSE);
	gtk_widget_set_sensitive(e->btn_erledigt, FALSE);

	g_signal_connect(e->aufgaben, "selected-rows-changed", G_CALLBACK(on_aufgabe_auswahl), e);
	g_signal_connect(e->aufgaben, "row-activated", G_CALLBACK(on_aufgabe_aktiviert), e);
	g_signal_connect(e->btn_oeffnen, "clicked", G_CALLBACK(on_oeffnen), e);
	g_signal_connect(e->btn_schreiben, "clicked", G_CALLBACK(on_schreiben), e);
	g_signal_connect(e->btn_erledigt, "clicked", G_CALLBACK(on_erledigt), e);
	g_signal_connect(e->dd_fuer, "notify::selected", G_CALLBACK(on_fuer), e);

	g_signal_connect(e->liste, "selected-rows-changed", G_CALLBACK(on_auswahl), e);
	g_signal_connect(e->liste, "row-activated", G_CALLBACK(on_aktiviert), e);
	g_signal_connect(e->btn_verfuegen, "clicked", G_CALLBACK(on_verfuegen), e);
	g_signal_connect(neu_laden, "clicked", G_CALLBACK(on_laden), e);
	g_signal_connect(e->seite, "map", G_CALLBACK(on_map), e);
	g_object_set_data_full(G_OBJECT(e->seite), "eingang", e, eingang_free);

	return e->seite;
}
