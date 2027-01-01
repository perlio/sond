/*
 sond (sond_module_ausgang.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_ausgang.h"

#include <string.h>

#include "sond_schriftverkehr_server.h"
#include "sond_schriftverkehr.h"
#include "sond_ausgang_fenster.h"
#include "sond_mail_fenster.h"
#include "sond_email_fenster.h"
#include "../../sond_client_auffrischen.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_graph/sond_graph_node.h"

#define BUCH_TAGE 30    /* Vorgabe für das Ausgangsbuch */

typedef struct {
	SondClient *client;
	GtkWidget *seite;
	GtkWidget *offen, *buch;
	GtkWidget *von, *bis;
	GtkWidget *btn_oeffnen, *btn_versenden, *btn_zurueck, *btn_buch_oeffnen;
	GtkWidget *btn_drucken_auswahl;
	GtkWidget *btn_drucken, *btn_ausfertigen;
	GtkWidget *hinweis;
	gboolean laedt;
	SondAuffrischen *auffrischen;
} Ausgang;

/* an der Zeile */
typedef struct {
	gint64 id;              /* Dokument */
	gint64 akte_id;
	guint lfd_nr, year;
	gchar *datei;
	gboolean versandt;      /* wenigstens an einen */
	gboolean rechnung;      /* wird nicht zurückgenommen */
	gboolean entwurf;
	gboolean schreiben;     /* Entwurf, der auszufertigen ist */
	gboolean mail;          /* E-Mail-Entwurf, öffnet sich zum Weiterschreiben */
	gboolean bestaetigung;  /* versandt per beA, die Eingangsbestätigung fehlt */
	gint64 an_id;           /* offener Weg der Zeile */
	gchar *weg;             /* NULL: noch keiner festgelegt */
} Zeile;

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_free(z->datei);
	g_free(z->weg);
	g_free(z);
}

static void ausgang_free(gpointer data) {
	Ausgang *a = data;

	sond_auffrischen_free(a->auffrischen);
	g_clear_object(&a->client);
	g_free(a);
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

static Zeile* zeile_neu(const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	Zeile *z = g_new0(Zeile, 1);
	GPtrArray *regnr = akte ? sond_graph_node_get_property(akte, "regnr") : NULL;

	z->id = d->id;
	z->akte_id = akte ? k->akte_id : 0;
	z->datei = g_strdup(d->dateien ? d->dateien[0] : NULL);
	z->versandt = sond_empfaenger_versandt_an_einen(d->empfaenger);
	z->rechnung = d->rechnung != NULL;
	z->entwurf = g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0;
	z->mail = sond_email_ist_entwurf(d);
	z->schreiben = z->entwurf && !z->mail && sond_dokument_entwurf(d);
	if (z->schreiben) {
		g_free(z->datei);
		z->datei = g_strdup(sond_dokument_entwurf(d));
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

static void zeile_fertig(GtkWidget *liste, GtkWidget *box, Zeile *z) {
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_widget_set_margin_top(box, 3);
	gtk_widget_set_margin_bottom(box, 3);
	g_object_set_data_full(G_OBJECT(box), "zeile", z, zeile_free);
	/* ein Dokument hat je Empfänger eine Zeile */
	g_object_set_data(G_OBJECT(box), SOND_AUFFRISCHEN_SCHLUESSEL,
			GSIZE_TO_POINTER(((gsize) z->id << 32) ^ (gsize) z->an_id));
	gtk_list_box_append(GTK_LIST_BOX(liste), box);
}

/* je offenem Weg eine Zeile; ohne festgelegten Weg eine für das Schreiben */
static void offen_zeile(Ausgang *a, const SondKorbEintrag *k, SondGraphNode *akte,
		const SondEmpfaenger *e) {
	const SondDokument *d = k->dokument;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->ausgefertigt_am ?
			d->ausgefertigt_am : d->datum);
	g_autofree gchar *akte_text = akte ? kal_akte_text(akte) : g_strdup("ohne Akte");
	const gchar *name = e ? e->name : d->an_name;
	g_autofree gchar *an = name ? g_strconcat("an ", name, NULL) : NULL;
	Zeile *z = zeile_neu(k, akte);

	if (e) {
		z->an_id = e->an_id;
		z->weg = g_strdup(e->weg);
	}
	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	{
		g_autofree gchar *art = sond_dokument_art_text(d);

		gtk_box_append(GTK_BOX(box), spalte(!z->entwurf && !d->rechnung ? "ausgefertigt" : art,
				22, FALSE));
	}
	gtk_box_append(GTK_BOX(box), spalte(z->weg ? z->weg : "", 8, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(an ? an : "", 28, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(akte_text, 24, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(sond_dokument_titel(d), 28, TRUE));
	gtk_widget_set_tooltip_text(box, z->entwurf ? "Datum des Entwurfs" :
			"Zeitpunkt der Ausfertigung");
	zeile_fertig(a->offen, box, z);
}

static void bestaetigung_zeile(Ausgang *a, const SondKorbEintrag *k, SondGraphNode *akte,
		const SondEmpfaenger *e) {
	const SondDokument *d = k->dokument;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(e->datum);
	g_autofree gchar *akte_text = akte ? kal_akte_text(akte) : g_strdup("ohne Akte");
	g_autofree gchar *an = e->name ? g_strconcat("an ", e->name, NULL) : NULL;
	Zeile *z = zeile_neu(k, akte);

	z->an_id = e->an_id;
	z->bestaetigung = TRUE;
	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	gtk_box_append(GTK_BOX(box), spalte("Bestätigung fehlt", 18, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(e->weg, 8, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(an ? an : "", 28, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(akte_text, 24, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(sond_dokument_titel(d), 28, TRUE));
	gtk_widget_set_tooltip_text(box, "Zeitpunkt des Versands");
	zeile_fertig(a->offen, box, z);
}

static void offen_anhaengen(Ausgang *a, const SondKorbEintrag *k, SondGraphNode *akte) {
	const SondDokument *d = k->dokument;
	gboolean offen = FALSE;

	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		/* die Wege stehen erst mit der Ausfertigung fest */
		if (!sond_empfaenger_offen(e) || g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0)
			continue;
		offen_zeile(a, k, akte, e);
		offen = TRUE;
	}
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (e->datum && !e->bestaetigung && g_strcmp0(e->weg, "beA") == 0)
			bestaetigung_zeile(a, k, akte, e);
	}
	if (!offen && g_strcmp0(d->stand, SOND_DOKUMENT_VERSANDT) != 0)
		offen_zeile(a, k, akte, NULL);
}

static void buch_anhaengen(Ausgang *a, const SondKorbEintrag *k, SondGraphNode *akte,
		GHashTable *kuerzel) {
	const SondDokument *d = k->dokument;
	const SondEmpfaenger *e = k->empfaenger;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(e->datum);
	g_autofree gchar *akte_text = akte ? kal_akte_text(akte) : g_strdup("ohne Akte");
	const gchar *wer = e->von ? g_hash_table_lookup(kuerzel, e->von) : NULL;

	gtk_box_append(GTK_BOX(box), spalte(datum, 16, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(e->weg ? e->weg : "", 8, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(e->name ? e->name : "", 28, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(akte_text, 24, FALSE));
	gtk_box_append(GTK_BOX(box), spalte(sond_dokument_titel(d), 28, TRUE));
	gtk_box_append(GTK_BOX(box), spalte(wer ? wer : (e->von ? e->von : ""), 6, FALSE));
	zeile_fertig(a->buch, box, zeile_neu(k, akte));
}

/* Akten der Einträge in @akten nachladen; eine nicht ladbare erscheint ohne Angaben */
static void akten_laden(Ausgang *a, GPtrArray *eintraege, GHashTable *akten) {
	for (guint i = 0; i < eintraege->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(eintraege, i);
		SondGraphNode *n = NULL;
		gint64 *id = NULL;

		if (k->akte_id <= 0 || g_hash_table_contains(akten, &k->akte_id))
			continue;
		n = sond_client_load_node(a->client, k->akte_id, NULL);
		if (!n)
			continue;
		id = g_new(gint64, 1);
		*id = k->akte_id;
		g_hash_table_insert(akten, id, n);
	}
}

static gchar* datum_iso(GtkWidget *feld) {
	GDate tag;

	g_date_clear(&tag, 1);
	if (!sond_datum_feld_parse(gtk_editable_get_text(GTK_EDITABLE(feld)), &tag))
		return NULL;

	return g_strdup_printf("%04u-%02u-%02u", g_date_get_year(&tag), g_date_get_month(&tag),
			g_date_get_day(&tag));
}

static void knoepfe(Ausgang *a);

static void laden_jetzt(Ausgang *a) {
	g_autofree gchar *von = datum_iso(a->von);
	g_autofree gchar *bis = datum_iso(a->bis);
	GPtrArray *offen = NULL, *buch = NULL;
	GHashTable *akten = NULL, *kuerzel = NULL;
	GError *error = NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(a->offen));
	gtk_list_box_remove_all(GTK_LIST_BOX(a->buch));
	knoepfe(a);
	gtk_label_set_text(GTK_LABEL(a->hinweis), "");
	/* öffnet bei Bedarf den Anmeldedialog */
	if (!sond_client_login(a->client, NULL)) {
		gtk_label_set_text(GTK_LABEL(a->hinweis), "Nicht angemeldet");

		return;
	}
	if (!von || !bis) {
		gtk_label_set_text(GTK_LABEL(a->hinweis), "Der Zeitraum ist nicht lesbar.");

		return;
	}
	offen = sond_schriftverkehr_postausgang(a->client, &error);
	if (offen)
		buch = sond_schriftverkehr_ausgangsbuch(a->client, von, bis, &error);
	if (!buch) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Postausgang nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(a->hinweis), text);
		g_clear_error(&error);
		g_clear_pointer(&offen, g_ptr_array_unref);

		return;
	}

	akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	akten_laden(a, offen, akten);
	akten_laden(a, buch, akten);
	kuerzel = kal_sb_konten_laden(a->client);
	for (guint i = 0; i < offen->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(offen, i);

		offen_anhaengen(a, k, g_hash_table_lookup(akten, &k->akte_id));
	}
	for (guint i = 0; i < buch->len; i++) {
		SondKorbEintrag *k = g_ptr_array_index(buch, i);

		buch_anhaengen(a, k, g_hash_table_lookup(akten, &k->akte_id), kuerzel);
	}
	if (!offen->len)
		gtk_label_set_text(GTK_LABEL(a->hinweis), "Nichts im Postausgang");

	g_hash_table_destroy(kuerzel);
	g_hash_table_destroy(akten);
	g_ptr_array_unref(buch);
	g_ptr_array_unref(offen);
}

/* während des Anmeldedialogs kann erneut geladen werden sollen */
static void laden(Ausgang *a) {
	if (a->laedt)
		return;
	a->laedt = TRUE;
	laden_jetzt(a);
	a->laedt = FALSE;
}

static Zeile* gewaehlt(GtkWidget *liste) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(liste));

	return row ? g_object_get_data(G_OBJECT(gtk_list_box_row_get_child(row)), "zeile") : NULL;
}

static void knoepfe(Ausgang *a) {
	Zeile *o = gewaehlt(a->offen), *b = gewaehlt(a->buch);

	gtk_widget_set_sensitive(a->btn_oeffnen, o && o->akte_id > 0 && o->datei);
	gtk_widget_set_sensitive(a->btn_ausfertigen, o && o->akte_id > 0 && o->schreiben);
	gtk_widget_set_sensitive(a->btn_drucken, o && o->akte_id > 0 && !o->entwurf);
	gtk_widget_set_sensitive(a->btn_drucken_auswahl, o && o->akte_id > 0 && !o->entwurf);
	gtk_widget_set_sensitive(a->btn_versenden,
			o && !o->entwurf && (!o->bestaetigung || o->akte_id > 0));
	gtk_button_set_label(GTK_BUTTON(a->btn_versenden),
			o && o->bestaetigung ? "Eingangsbestätigung …" : "Versand …");
	gtk_button_set_label(GTK_BUTTON(a->btn_zurueck),
			o && o->entwurf ? "Verwerfen …" : "Zurücknehmen");
	gtk_widget_set_sensitive(a->btn_zurueck,
			o && o->akte_id > 0 && !o->versandt && (o->entwurf || !o->rechnung));
	gtk_widget_set_sensitive(a->btn_buch_oeffnen, b && b->akte_id > 0 && b->datei);
}

static void on_auswahl(GtkListBox *liste, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;
	knoepfe(user_data);
}

static GtkWindow* fenster_von(Ausgang *a) {
	GtkRoot *root = gtk_widget_get_root(a->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

static void oeffnen(Ausgang *a, Zeile *z) {
	if (z && z->akte_id > 0)
		sond_schriftverkehr_datei_oeffnen(fenster_von(a), a->client, z->lfd_nr, z->year,
				z->datei);
}

static void on_buch_oeffnen(GtkButton *button, gpointer user_data) {
	Ausgang *a = user_data;

	oeffnen(a, gewaehlt(a->buch));
}

static void on_oeffnen(GtkButton *button, gpointer user_data);

static void on_offen_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	on_oeffnen(NULL, user_data);
}

static void on_buch_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	on_buch_oeffnen(NULL, user_data);
}

static void geaendert(gpointer seite) {
	laden(g_object_get_data(G_OBJECT(seite), "ausgang"));
}

/* die Fenster arbeiten mit einem frisch geladenen Dokument */
static SondDokument* dokument_laden(Ausgang *a, Zeile *z) {
	GError *error = NULL;
	SondDokument *d = sond_schriftverkehr_laden_dokument(a->client, z->id, &error);

	if (!d) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Schreiben nicht geladen: %s", grund);

		gtk_label_set_text(GTK_LABEL(a->hinweis), text);
		g_clear_error(&error);
	}

	return d;
}

static void on_oeffnen(GtkButton *button, gpointer user_data) {
	Ausgang *a = user_data;
	Zeile *z = gewaehlt(a->offen);
	SondDokument *d = NULL;

	if (!z || !z->mail) {
		oeffnen(a, z);

		return;
	}
	d = z->akte_id > 0 ? dokument_laden(a, z) : NULL;
	if (d)
		sond_email_fenster_zeigen(fenster_von(a), a->client, z->akte_id, d, geaendert,
				g_object_ref(a->seite), g_object_unref);
}

static void on_ausfertigen(GtkButton *button, gpointer user_data) {
	Ausgang *a = user_data;
	Zeile *z = gewaehlt(a->offen);
	SondDokument *d = z ? dokument_laden(a, z) : NULL;

	if (d)
		sond_ausfertigen_fenster_zeigen(fenster_von(a), a->client, d, z->akte_id, geaendert,
				g_object_ref(a->seite), g_object_unref);
}

/* das Schreiben und seine Anlagen in einem Zug */
static void drucken(Ausgang *a, gboolean mit_auswahl) {
	Zeile *z = gewaehlt(a->offen);
	SondDokument *d = z ? dokument_laden(a, z) : NULL;
	GError *error = NULL;

	if (!d)
		return;
	gtk_label_set_text(GTK_LABEL(a->hinweis), "");
	if (!sond_ausgang_drucken(fenster_von(a), a->client, d, z->akte_id, z->weg, mit_auswahl,
			&error)) {
		if (error) {
			g_autofree gchar *grund = kal_fehlertext(error);
			g_autofree gchar *text = g_strdup_printf("Nicht gedruckt: %s", grund);

			gtk_label_set_text(GTK_LABEL(a->hinweis), text);
			g_clear_error(&error);
		}
	} else if (!mit_auswahl)
		gtk_label_set_text(GTK_LABEL(a->hinweis), "An den Drucker gesendet.");
	sond_dokument_free(d);
}

static void on_drucken(GtkButton *button, gpointer user_data) {
	drucken(user_data, FALSE);
}

static void on_drucken_auswahl(GtkButton *button, gpointer user_data) {
	drucken(user_data, TRUE);
}

static void on_versenden(GtkButton *button, gpointer user_data) {
	Ausgang *a = user_data;
	Zeile *z = gewaehlt(a->offen);
	SondDokument *d = z ? dokument_laden(a, z) : NULL;

	if (d && z->bestaetigung)
		sond_ausgang_bestaetigung(fenster_von(a), a->client, d, z->akte_id, z->an_id,
				geaendert, g_object_ref(a->seite), g_object_unref);
	else if (d)
		sond_versand_fenster_zeigen(fenster_von(a), a->client, d, z->akte_id, z->an_id, z->weg,
				geaendert, g_object_ref(a->seite), g_object_unref);
}

static void on_zurueck(GtkButton *button, gpointer user_data) {
	Ausgang *a = user_data;
	Zeile *z = gewaehlt(a->offen);
	SondDokument *d = z ? dokument_laden(a, z) : NULL;

	if (d)
		sond_ausgang_zuruecknehmen(fenster_von(a), a->client, d, z->akte_id, geaendert,
				g_object_ref(a->seite), g_object_unref);
}

static void on_laden(GtkButton *button, gpointer user_data) {
	laden(user_data);
}

static void auffrischen(gpointer user_data) {
	laden(user_data);
}

static gboolean laden_im_leerlauf(gpointer seite) {
	if (gtk_widget_get_mapped(seite))
		geaendert(seite);

	return G_SOURCE_REMOVE;
}

/* nicht direkt aus "map": der Anmeldedialog läuft in einer eigenen Schleife */
static void on_map(GtkWidget *seite, gpointer user_data) {
	g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, laden_im_leerlauf, g_object_ref(seite),
			g_object_unref);
}

static GtkWidget* liste_neu(Ausgang *a, GCallback aktiviert) {
	GtkWidget *liste = gtk_list_box_new();
	GtkWidget *scroll = gtk_scrolled_window_new();

	gtk_list_box_set_selection_mode(GTK_LIST_BOX(liste), GTK_SELECTION_SINGLE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(liste), FALSE);
	g_signal_connect(liste, "selected-rows-changed", G_CALLBACK(on_auswahl), a);
	g_signal_connect(liste, "row-activated", aktiviert, a);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(a->seite), scroll);

	return liste;
}

static GtkWidget* knopf(Ausgang *a, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, a);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

GtkWidget* sond_module_ausgang_new(SondClient *client) {
	Ausgang *a = g_new0(Ausgang, 1);
	GtkWidget *titel = gtk_label_new("Postausgang");
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *titel2 = gtk_label_new("Postausgangsbuch");
	GtkWidget *leiste2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autoptr(GDateTime) frueher = g_date_time_add_days(jetzt, -BUCH_TAGE);
	g_autofree gchar *heute = g_date_time_format(jetzt, "%d.%m.%Y");
	g_autofree gchar *ab = g_date_time_format(frueher, "%d.%m.%Y");

	a->client = g_object_ref(client);
	a->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(a->seite, 12);
	gtk_widget_set_margin_bottom(a->seite, 12);
	gtk_widget_set_margin_start(a->seite, 12);
	gtk_widget_set_margin_end(a->seite, 12);

	gtk_widget_add_css_class(titel, "heading");
	gtk_label_set_xalign(GTK_LABEL(titel), 0.0f);
	gtk_box_append(GTK_BOX(a->seite), titel);
	a->offen = liste_neu(a, G_CALLBACK(on_offen_aktiviert));
	a->btn_oeffnen = knopf(a, leiste, "Öffnen", G_CALLBACK(on_oeffnen));
	a->btn_ausfertigen = knopf(a, leiste, "Ausfertigen …", G_CALLBACK(on_ausfertigen));
	a->btn_drucken = knopf(a, leiste, "Drucken", G_CALLBACK(on_drucken));
	a->btn_drucken_auswahl = knopf(a, leiste, "Drucken mit Auswahl …",
			G_CALLBACK(on_drucken_auswahl));
	a->btn_versenden = knopf(a, leiste, "Versand …", G_CALLBACK(on_versenden));
	a->btn_zurueck = knopf(a, leiste, "Zurücknehmen", G_CALLBACK(on_zurueck));
	a->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(a->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), a->hinweis);
	gtk_box_append(GTK_BOX(a->seite), leiste);

	gtk_widget_add_css_class(titel2, "heading");
	gtk_widget_set_margin_top(kopf, 8);
	gtk_box_append(GTK_BOX(kopf), titel2);
	gtk_box_append(GTK_BOX(kopf), gtk_label_new("vom"));
	a->von = sond_datum_feld_new();
	gtk_editable_set_text(GTK_EDITABLE(a->von), ab);
	gtk_box_append(GTK_BOX(kopf), a->von);
	gtk_box_append(GTK_BOX(kopf), gtk_label_new("bis"));
	a->bis = sond_datum_feld_new();
	gtk_editable_set_text(GTK_EDITABLE(a->bis), heute);
	gtk_box_append(GTK_BOX(kopf), a->bis);
	knopf(a, kopf, "Anzeigen", G_CALLBACK(on_laden));
	gtk_box_append(GTK_BOX(a->seite), kopf);
	a->buch = liste_neu(a, G_CALLBACK(on_buch_aktiviert));
	a->btn_buch_oeffnen = knopf(a, leiste2, "Öffnen", G_CALLBACK(on_buch_oeffnen));
	gtk_box_append(GTK_BOX(a->seite), leiste2);

	g_object_set_data_full(G_OBJECT(a->seite), "ausgang", a, ausgang_free);
	g_signal_connect(a->seite, "map", G_CALLBACK(on_map), NULL);
	knoepfe(a);
	a->auffrischen = sond_auffrischen_new(client, a->seite, NULL, a->offen, a->buch, auffrischen, a);

	return a->seite;
}
