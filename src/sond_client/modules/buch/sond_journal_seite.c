/*
 sond (sond_journal_seite.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_journal_seite.h"

#include <string.h>

#include "../../../gtk4/sond_datum_feld.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../rvg/sond_rvg.h"
#include "../rvg/sond_rvg_konto_server.h"
#include "../sond_akten_suche.h"
#include "sond_buchung_server.h"
#include "sond_konto_server.h"
#include "sond_buchen_seite.h"

#define SPALTEN 10

typedef struct {
	SondClient *client;
	GtkWidget *seite, *buchen, *notebook;
	GtkWidget *von, *bis, *konto, *akte, *sb;
	GtkWidget *liste, *meldung, *btn_storno, *btn_berichtigen;
	GtkSizeGroup *spalten[SPALTEN - 1];
	GPtrArray *konten;          /* SondKonto* */
	GPtrArray *buchungen;       /* SondBuchung* */
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	for (guint i = 0; i < SPALTEN - 1; i++)
		g_object_unref(s->spalten[i]);
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	g_object_unref(s->client);
	g_free(s);
}

static void melden(Seite *s, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(s->meldung), text);
}

static void fehler_melden(Seite *s, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	melden(s, text);
	g_clear_error(error);
}

static const SondKonto* konto_mit(Seite *s, const gchar *nummer) {
	for (guint i = 0; s->konten && i < s->konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(s->konten, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}

	return NULL;
}

static SondBuchung* gewaehlt(Seite *s) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));

	return row ? g_object_get_data(G_OBJECT(row), "buchung") : NULL;
}

static void knoepfe(Seite *s) {
	SondBuchung *b = gewaehlt(s);
	gboolean geht = b && sond_buchung_gilt(b);

	gtk_widget_set_sensitive(s->btn_storno, geht);
	gtk_widget_set_sensitive(s->btn_berichtigen, geht);
}

/* ---- Liste ---------------------------------------------------------------------------------- */

static GtkWidget* zeile_bauen(Seite *s, const gchar *const *texte) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

	for (guint i = 0; i < SPALTEN; i++) {
		GtkWidget *label = gtk_label_new(texte[i]);

		gtk_label_set_xalign(GTK_LABEL(label), i == 4 ? 1.0f : 0.0f);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		if (i == 2 || i == 3) {
			gtk_label_set_width_chars(GTK_LABEL(label), 18);
			gtk_label_set_max_width_chars(GTK_LABEL(label), 18);
		}
		if (i < SPALTEN - 1)
			gtk_size_group_add_widget(s->spalten[i], label);
		else
			gtk_widget_set_hexpand(label, TRUE);
		gtk_box_append(GTK_BOX(box), label);
	}
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);

	return box;
}

static gint neueste_zuerst(gconstpointer a, gconstpointer b) {
	const SondBuchung *x = *(SondBuchung* const*) a, *y = *(SondBuchung* const*) b;

	if (x->nummer != y->nummer)
		return x->nummer > y->nummer ? -1 : 1;

	return (x->unter > y->unter) - (x->unter < y->unter);
}

static const gchar* feld_text(GtkWidget *feld) {
	return gtk_editable_get_text(GTK_EDITABLE(feld));
}

static void liste_zeigen(Seite *s) {
	g_autofree gchar *von = kal_datum_zu_iso(feld_text(s->von));
	g_autofree gchar *bis = kal_datum_zu_iso(feld_text(s->bis));
	g_autofree gchar *akte = g_strstrip(g_strdup(feld_text(s->akte)));
	const SondKonto *wahl = NULL;
	guint nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->konto));
	guint zahl = 0;
	gint64 summe = 0;
	g_autofree gchar *betraege = NULL, *text = NULL;

	GtkStringObject *sb_wahl = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->sb)) ?
			gtk_drop_down_get_selected_item(GTK_DROP_DOWN(s->sb)) : NULL;
	const gchar *sb = sb_wahl ? gtk_string_object_get_string(sb_wahl) : NULL;

	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	if (!s->buchungen)
		return;
	if (nr > 0 && s->konten && nr <= s->konten->len)
		wahl = g_ptr_array_index(s->konten, nr - 1);
	g_ptr_array_sort(s->buchungen, neueste_zuerst);
	for (guint i = 0; i < s->buchungen->len; i++) {
		SondBuchung *b = g_ptr_array_index(s->buchungen, i);
		const SondKonto *k = konto_mit(s, b->konto);
		const SondKonto *g = konto_mit(s, b->gegenkonto);
		g_autofree gchar *nummer = NULL, *datum = NULL, *betrag = NULL, *ust = NULL;
		g_autofree gchar *konto = NULL, *gegen = NULL, *tipp = NULL;
		GtkWidget *row = NULL;

		if ((von && g_strcmp0(b->datum, von) < 0) || (bis && g_strcmp0(b->datum, bis) > 0)
				|| (wahl && g_strcmp0(b->konto, wahl->nummer) != 0
						&& g_strcmp0(b->gegenkonto, wahl->nummer) != 0)
				|| (akte[0] && !(b->akte && strstr(b->akte, akte)))
				|| (sb && g_strcmp0(b->sb, sb) != 0))
			continue;
		nummer = b->unter > 1 ? g_strdup_printf("%u.%u", b->nummer, b->unter) :
				g_strdup_printf("%u", b->nummer);
		datum = kal_datum_anzeige(b->datum);
		betrag = sond_rvg_betrag_text(b->betrag);
		konto = g_strdup_printf("%s %s", b->konto, k ? k->name : "");
		gegen = g_strdup_printf("%s %s", b->gegenkonto, g ? g->name : "");
		ust = b->ust ? g_strdup_printf("%d %%", b->ust) : g_strdup("");
		{
			const gchar *texte[SPALTEN] = { nummer, datum, konto, gegen, betrag, ust,
					b->akte ? b->akte : "", b->sb ? b->sb : "",
					b->storniert ? "storniert" : "", b->text };

			row = gtk_list_box_row_new();
			gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), zeile_bauen(s, texte));
		}
		if (!sond_buchung_gilt(b))
			gtk_widget_add_css_class(row, "dim-label");
		tipp = g_strdup_printf("erfasst %s von %s", b->erfasst_am ? b->erfasst_am : "?",
				b->erfasst_von ? b->erfasst_von : "?");
		gtk_widget_set_tooltip_text(row, tipp);
		g_object_set_data(G_OBJECT(row), "buchung", b);
		gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
		zahl++;
		summe += b->betrag;
	}
	betraege = sond_rvg_betrag_text(summe);
	text = g_strdup_printf("%u %s, Summe %s", zahl, zahl == 1 ? "Buchung" : "Buchungen",
			betraege);
	melden(s, text);
	knoepfe(s);
}

static void on_filter(GtkEditable *feld, gpointer user_data) {
	liste_zeigen(user_data);
}

static void on_konto(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	liste_zeigen(user_data);
}

static void on_auswahl(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	/* beim Schließen ist der Rest der Seite schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) == NULL)
		return;
	knoepfe(user_data);
}

static void laden(Seite *s) {
	GError *error = NULL;
	GPtrArray *konten = NULL, *buchungen = NULL, *auszuege = NULL;
	GtkStringList *namen = NULL;
	g_autofree gchar *wahl = NULL, *sb = NULL;
	GtkStringList *kuerzel = NULL;
	guint sb_neu = 0;
	guint nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->konto));
	guint neu = 0;

	if (!sond_client_login(s->client, NULL))
		return;
	konten = sond_konto_liste(s->client, &error);
	if (!konten || !sond_buchung_laden(s->client, &buchungen, &auszuege, &error)
			|| !sond_buchung_zuordnen(s->client, buchungen, &error)) {
		g_clear_pointer(&konten, g_ptr_array_unref);
		g_clear_pointer(&buchungen, g_ptr_array_unref);
		g_clear_pointer(&auszuege, g_ptr_array_unref);
		fehler_melden(s, "Nicht geladen", &error);

		return;
	}
	g_ptr_array_unref(auszuege);
	if (nr > 0 && s->konten && nr <= s->konten->len)
		wahl = g_strdup(((SondKonto*) g_ptr_array_index(s->konten, nr - 1))->nummer);
	/* die Zeilen zeigen auf die alten Buchungen */
	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	s->konten = konten;
	s->buchungen = buchungen;
	namen = gtk_string_list_new(NULL);
	gtk_string_list_append(namen, "alle Konten");
	for (guint i = 0; i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);
		g_autofree gchar *name = g_strdup_printf("%s %s", k->nummer, k->name);

		gtk_string_list_append(namen, name);
		if (g_strcmp0(k->nummer, wahl) == 0)
			neu = i + 1;
	}
	g_signal_handlers_block_by_func(s->konto, on_konto, s);
	gtk_drop_down_set_model(GTK_DROP_DOWN(s->konto), G_LIST_MODEL(namen));
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->konto), neu);
	g_signal_handlers_unblock_by_func(s->konto, on_konto, s);
	g_object_unref(namen);
	/* zur Auswahl stehen die SB, die in den Buchungen vorkommen */
	if (gtk_drop_down_get_selected(GTK_DROP_DOWN(s->sb)))
		sb = g_strdup(gtk_string_object_get_string(
				gtk_drop_down_get_selected_item(GTK_DROP_DOWN(s->sb))));
	kuerzel = gtk_string_list_new(NULL);
	gtk_string_list_append(kuerzel, "alle");
	for (guint i = 0; i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);
		guint n = g_list_model_get_n_items(G_LIST_MODEL(kuerzel)), k = 1;

		while (b->sb && k < n
				&& g_strcmp0(gtk_string_list_get_string(kuerzel, k), b->sb) != 0)
			k++;
		if (b->sb && k == n)
			gtk_string_list_append(kuerzel, b->sb);
	}
	for (guint i = 1; sb && i < g_list_model_get_n_items(G_LIST_MODEL(kuerzel)); i++)
		if (g_strcmp0(gtk_string_list_get_string(kuerzel, i), sb) == 0)
			sb_neu = i;
	g_signal_handlers_block_by_func(s->sb, on_konto, s);
	gtk_drop_down_set_model(GTK_DROP_DOWN(s->sb), G_LIST_MODEL(kuerzel));
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->sb), sb_neu);
	g_signal_handlers_unblock_by_func(s->sb, on_konto, s);
	g_object_unref(kuerzel);
	liste_zeigen(s);
}

/* ---- Storno und Berichtigen ----------------------------------------------------------------- */

/* die betroffenen Zeilen, als Kopien mit Akte und Rechnung; NULL mit Meldung */
static GPtrArray* gruppe_holen(Seite *s) {
	SondBuchung *b = gewaehlt(s);
	g_autoptr(GPtrArray) zeiger = NULL;
	GPtrArray *gruppe = NULL;
	GError *error = NULL;

	if (!b || !sond_buchung_gilt(b))
		return NULL;
	zeiger = sond_buchung_gruppe(s->buchungen, b, s->konten);
	gruppe = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	for (guint i = 0; i < zeiger->len; i++)
		g_ptr_array_add(gruppe, sond_buchung_kopie(g_ptr_array_index(zeiger, i)));
	if (!sond_buchung_zuordnen(s->client, gruppe, &error)) {
		fehler_melden(s, "Nicht geladen", &error);
		g_clear_pointer(&gruppe, g_ptr_array_unref);
	}

	return gruppe;
}

static void stornieren(Seite *s, GPtrArray *gruppe) {
	const SondBuchung *erste = g_ptr_array_index(gruppe, 0);
	const SondKonto *k = konto_mit(s, erste->konto);
	g_autofree gchar *hinweis = NULL, *text = NULL;
	GError *error = NULL;
	guint neu = 0;

	if (!k)
		return;
	neu = sond_buchung_stornieren(s->client, k, gruppe, NULL, &hinweis, &error);
	if (!neu) {
		fehler_melden(s, "Nicht storniert", &error);

		return;
	}
	text = g_strdup_printf("Storniert mit Nr. %u.%s", neu, hinweis);
	laden(s);
	melden(s, text);
}

static void on_storno_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;
	Seite *s = g_object_get_data(G_OBJECT(seite), "seite");
	GPtrArray *gruppe = g_object_steal_data(G_OBJECT(source), "gruppe");

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0)
		stornieren(s, gruppe);
	g_ptr_array_unref(gruppe);
	g_object_unref(seite);
}

static void on_storno(GtkButton *button, gpointer user_data) {
	static const char *const wahl[] = { "Stornieren", "Abbrechen", NULL };
	Seite *s = user_data;
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GPtrArray *gruppe = gruppe_holen(s);
	GtkAlertDialog *dialog = NULL;
	const SondBuchung *erste = NULL, *letzte = NULL;
	const SondKonto *k = NULL;
	g_autofree gchar *rechnungen = NULL, *betrag = NULL;
	GString *detail = NULL;
	GError *error = NULL;
	gint64 summe = 0;

	if (!gruppe)
		return;
	if (!sond_buchung_abgerechnet(s->client, gruppe, &rechnungen, &error)) {
		fehler_melden(s, "Kostenblatt nicht geladen", &error);
		g_ptr_array_unref(gruppe);

		return;
	}
	erste = g_ptr_array_index(gruppe, 0);
	letzte = g_ptr_array_index(gruppe, gruppe->len - 1);
	k = konto_mit(s, erste->konto);
	for (guint i = 0; i < gruppe->len; i++)
		summe += ((SondBuchung*) g_ptr_array_index(gruppe, i))->betrag;
	dialog = erste->nummer == letzte->nummer ?
			gtk_alert_dialog_new("Buchung Nr. %u stornieren?", erste->nummer) :
			gtk_alert_dialog_new("Buchungen Nr. %u bis %u stornieren?", erste->nummer,
					letzte->nummer);
	detail = g_string_new(NULL);
	if (gruppe->len > 1)
		g_string_append_printf(detail, "Es sind %u Zeilen.\n", gruppe->len);
	if (k && sond_konto_ist_geld(k) && summe) {
		betrag = sond_rvg_betrag_text(-summe);
		g_string_append_printf(detail, "Der Saldo von %s %s ändert sich um %s. Stimmt die "
				"Bewegung und nur die Zuordnung nicht, ist \"Berichtigen\" richtig.\n",
				k->nummer, k->name, betrag);
	}
	if (rechnungen)
		g_string_append_printf(detail, "Die Auslage ist abgerechnet (%s); es entsteht ein "
				"Aktenvermerk.\n", rechnungen);
	gtk_alert_dialog_set_detail(dialog, detail->str);
	g_string_free(detail, TRUE);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	g_object_set_data(G_OBJECT(dialog), "gruppe", gruppe);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_storno_antwort, g_object_ref(s->seite));
	g_object_unref(dialog);
}

static void on_berichtigen(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	g_autoptr(GPtrArray) gruppe = gruppe_holen(s);
	const gchar *grund = NULL;

	if (!gruppe)
		return;
	if (!sond_buchen_seite_berichtigen(s->buchen, gruppe, &grund)) {
		melden(s, grund);

		return;
	}
	gtk_notebook_set_current_page(GTK_NOTEBOOK(s->notebook),
			gtk_notebook_page_num(GTK_NOTEBOOK(s->notebook), s->buchen));
}

static void on_map(GtkWidget *widget, gpointer user_data) {
	laden(user_data);
}

/* ---- Aufbau --------------------------------------------------------------------------------- */

GtkWidget* sond_journal_seite_new(SondClient *client, GtkWidget *buchen, GtkWidget *notebook) {
	static const gchar *const koepfe[SPALTEN] = { "Nr.", "Datum", "Konto", "Gegenkonto",
			"Betrag", "USt", "Akte", "SB", "", "Text" };
	Seite *s = g_new0(Seite, 1);
	GtkWidget *oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *kopf = NULL;
	g_autofree gchar *heute = kal_heute_iso();
	g_autofree gchar *anfang = NULL, *von = NULL;

	s->client = g_object_ref(client);
	s->buchen = buchen;
	s->notebook = notebook;
	for (guint i = 0; i < SPALTEN - 1; i++)
		s->spalten[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	s->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

	s->von = sond_datum_feld_new();
	s->bis = sond_datum_feld_new();
	anfang = g_strdup_printf("%.4s-01-01", heute);
	von = kal_datum_anzeige(anfang);
	gtk_editable_set_text(GTK_EDITABLE(s->von), von);
	s->konto = gtk_drop_down_new_from_strings((const char *const[]) { "alle Konten", NULL });
	s->akte = gtk_entry_new();
	gtk_editable_set_width_chars(GTK_EDITABLE(s->akte), 10);
	gtk_box_append(GTK_BOX(oben), gtk_label_new("Von"));
	gtk_box_append(GTK_BOX(oben), s->von);
	gtk_box_append(GTK_BOX(oben), gtk_label_new("bis"));
	gtk_box_append(GTK_BOX(oben), s->bis);
	gtk_box_append(GTK_BOX(oben), gtk_label_new("Konto"));
	gtk_box_append(GTK_BOX(oben), s->konto);
	gtk_box_append(GTK_BOX(oben), gtk_label_new("Akte"));
	gtk_box_append(GTK_BOX(oben), s->akte);
	s->sb = gtk_drop_down_new_from_strings((const char *const[]) { "alle", NULL });
	gtk_box_append(GTK_BOX(oben), gtk_label_new("SB"));
	gtk_box_append(GTK_BOX(oben), s->sb);
	gtk_box_append(GTK_BOX(s->seite), oben);

	kopf = zeile_bauen(s, koepfe);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(s->seite), kopf);
	s->liste = gtk_list_box_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(s->seite), scroll);

	s->meldung = gtk_label_new("");
	gtk_label_set_wrap(GTK_LABEL(s->meldung), TRUE);
	gtk_widget_set_hexpand(s->meldung, TRUE);
	gtk_label_set_xalign(GTK_LABEL(s->meldung), 0.0f);
	s->btn_berichtigen = gtk_button_new_with_label("Berichtigen …");
	s->btn_storno = gtk_button_new_with_label("Stornieren …");
	gtk_box_append(GTK_BOX(fuss), s->meldung);
	gtk_box_append(GTK_BOX(fuss), s->btn_berichtigen);
	gtk_box_append(GTK_BOX(fuss), s->btn_storno);
	gtk_box_append(GTK_BOX(s->seite), fuss);

	gtk_widget_set_margin_start(s->seite, 12);
	gtk_widget_set_margin_end(s->seite, 12);
	gtk_widget_set_margin_top(s->seite, 8);
	gtk_widget_set_margin_bottom(s->seite, 8);
	g_object_set_data_full(G_OBJECT(s->seite), "seite", s, seite_free);

	g_signal_connect(s->von, "changed", G_CALLBACK(on_filter), s);
	g_signal_connect(s->bis, "changed", G_CALLBACK(on_filter), s);
	g_signal_connect(s->akte, "changed", G_CALLBACK(on_filter), s);
	g_signal_connect(s->konto, "notify::selected", G_CALLBACK(on_konto), s);
	g_signal_connect(s->sb, "notify::selected", G_CALLBACK(on_konto), s);
	g_signal_connect(s->liste, "row-selected", G_CALLBACK(on_auswahl), s);
	g_signal_connect(s->btn_storno, "clicked", G_CALLBACK(on_storno), s);
	g_signal_connect(s->btn_berichtigen, "clicked", G_CALLBACK(on_berichtigen), s);
	g_signal_connect(s->seite, "map", G_CALLBACK(on_map), s);
	knoepfe(s);

	return s->seite;
}
