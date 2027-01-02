/*
 sond (sond_buchen_seite.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_buchen_seite.h"

#include <string.h>

#include "../../../gtk4/sond_datum_feld.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../rvg/sond_rvg.h"
#include "../rvg/sond_rvg_konto_server.h"
#include "../sond_akten_suche.h"
#include "sond_buchung_server.h"
#include "sond_konto_server.h"

#define SPALTEN 7

typedef struct {
	SondClient *client;
	GtkWidget *seite, *konto, *datum, *anfang, *l_anfang, *ende, *l_ende;
	/* die Eingabezeile */
	GtkWidget *z_datum, *z_betrag, *z_gegen, *z_ust, *z_akte, *z_akte_name, *z_text, *z_teil;
	GtkWidget *z_sb;
	GtkWidget *btn_uebernehmen, *btn_entfernen;
	GtkWidget *auf, *l_auf;     /* "Bezahlt auf": Rechnung oder § 366 */
	GArray *auf_ids;            /* gint64 je Eintrag der Auswahl, 0 = § 366 */
	GPtrArray *auf_nummern;
	GtkWidget *liste, *summe, *meldung, *btn_buchen, *btn_abbrechen;
	GtkSizeGroup *spalten[SPALTEN - 1];
	GPtrArray *konten;          /* SondKonto* */
	GPtrArray *buchungen;       /* SondBuchung*, gebucht */
	GPtrArray *abschluesse;     /* SondAbschluss* */
	GPtrArray *geld;            /* SondKonto* aus konten, in der Reihenfolge der Auswahl */
	GPtrArray *gegen;           /* ebenso für das Gegenkonto */
	GPtrArray *zeilen;          /* SondBuchung*, noch nicht gebucht */
	gint aendert;               /* Zeile in der Eingabe; -1 = neue */
	gint64 akte_id;             /* gewählte Akte der Eingabezeile */
	gchar *akte;
	gboolean fuellt;            /* Auswahl wird gerade gefüllt */
	GtkWidget *titel, *l_datum;
	GPtrArray *berichtigt;      /* SondBuchung*, die ersetzt werden; sonst NULL */
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	g_clear_pointer(&s->abschluesse, g_ptr_array_unref);
	for (guint i = 0; i < SPALTEN - 1; i++)
		g_object_unref(s->spalten[i]);
	g_ptr_array_unref(s->geld);
	g_ptr_array_unref(s->gegen);
	g_ptr_array_unref(s->zeilen);
	g_array_unref(s->auf_ids);
	g_ptr_array_unref(s->auf_nummern);
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	g_clear_pointer(&s->berichtigt, g_ptr_array_unref);
	g_free(s->akte);
	g_object_unref(s->client);
	g_free(s);
}

static const gchar* feld_text(GtkWidget *feld) {
	return gtk_editable_get_text(GTK_EDITABLE(feld));
}

static void text_setzen(GtkWidget *feld, const gchar *text) {
	gtk_editable_set_text(GTK_EDITABLE(feld), text ? text : "");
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

static SondKonto* geldkonto(Seite *s) {
	guint nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->konto));

	return nr < s->geld->len ? g_ptr_array_index(s->geld, nr) : NULL;
}

static SondKonto* gegenkonto(Seite *s) {
	guint nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->z_gegen));

	return nr < s->gegen->len ? g_ptr_array_index(s->gegen, nr) : NULL;
}

static const SondKonto* konto_mit(Seite *s, const gchar *nummer) {
	for (guint i = 0; s->konten && i < s->konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(s->konten, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}

	return NULL;
}

/* ---- Saldo und Liste ------------------------------------------------------------------------ */

static gint64 anfangssaldo(Seite *s) {
	SondKonto *k = geldkonto(s);

	return k ?
			sond_buchung_saldo(k, sond_abschluss_vor(s->abschluesse, 0), 0, s->buchungen) : 0;
}

static gint64 summe_von(GPtrArray *buchungen) {
	gint64 summe = 0;

	for (guint i = 0; buchungen && i < buchungen->len; i++)
		summe += ((SondBuchung*) g_ptr_array_index(buchungen, i))->betrag;

	return summe;
}

/* der Bestand am Ende: eingegeben, bei der Kasse ohne Eingabe aus den Zeilen. FALSE, wenn er
 * fehlt oder unlesbar ist */
static gboolean endbestand(Seite *s, gint64 *ende) {
	SondKonto *k = geldkonto(s);
	g_autofree gchar *text = g_strstrip(g_strdup(feld_text(s->ende)));

	if (!text[0] && k && g_strcmp0(k->finanz, SOND_KONTO_KASSE) == 0) {
		*ende = anfangssaldo(s) + summe_von(s->zeilen);

		return TRUE;
	}

	return sond_buchung_betrag_lesen(text, ende);
}

static void summe_zeigen(Seite *s) {
	SondKonto *k = geldkonto(s);
	gboolean geld = k && sond_konto_ist_geld(k);
	gint64 gebucht = 0, ende = 0;
	g_autofree gchar *a = NULL, *b = NULL, *text = NULL;

	gebucht = summe_von(s->zeilen);
	a = sond_rvg_betrag_text(gebucht);
	if (s->berichtigt) {
		b = sond_rvg_betrag_text(summe_von(s->berichtigt));
		text = g_strdup_printf("Erfasst: %s    vorher: %s", a, b);
		gtk_label_set_text(GTK_LABEL(s->summe), text);
		/* ohne Zeilen wird ersatzlos storniert; Umbuchungen bleiben ausgeglichen */
		gtk_widget_set_sensitive(s->btn_buchen, k && (geld || gebucht == 0));
		gtk_widget_set_sensitive(s->btn_abbrechen, TRUE);
		gtk_widget_set_sensitive(s->konto, FALSE);

		return;
	}
	if (!geld) {
		text = g_strdup_printf("Summe: %s (muss 0,00 sein)", a);
	} else if (endbestand(s, &ende)) {
		b = sond_rvg_betrag_text(ende - anfangssaldo(s) - gebucht);
		text = g_strdup_printf("Erfasst: %s    Differenz: %s", a, b);
	} else
		text = g_strdup_printf("Erfasst: %s", a);
	gtk_label_set_text(GTK_LABEL(s->summe), text);
	gtk_widget_set_sensitive(s->btn_buchen, k && s->zeilen->len
			&& (geld ? b && g_strcmp0(b, "0,00") == 0 : gebucht == 0));
	gtk_widget_set_sensitive(s->btn_abbrechen, s->zeilen->len > 0);
	/* mit erfassten Zeilen bleibt es bei diesem Konto */
	gtk_widget_set_sensitive(s->konto, s->zeilen->len == 0);
}

static GtkWidget* zeile_bauen(Seite *s, const gchar *const *texte) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

	for (guint i = 0; i < SPALTEN; i++) {
		GtkWidget *label = gtk_label_new(texte[i]);

		gtk_label_set_xalign(GTK_LABEL(label), i == 1 ? 1.0f : 0.0f);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		if (i == 2)
			gtk_label_set_width_chars(GTK_LABEL(label), 30);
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

static void liste_zeigen(Seite *s) {
	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	for (guint i = 0; i < s->zeilen->len; i++) {
		SondBuchung *b = g_ptr_array_index(s->zeilen, i);
		const SondKonto *k = konto_mit(s, b->gegenkonto);
		g_autofree gchar *datum = kal_datum_anzeige(b->datum);
		g_autofree gchar *betrag = sond_rvg_betrag_text(b->betrag);
		g_autofree gchar *gegen = g_strdup_printf("%s%s %s",
				i && b->unter > 1 ? "  ↳ " : "", b->gegenkonto, k ? k->name : "");
		g_autofree gchar *ust = b->ust ? g_strdup_printf("%d %%", b->ust) : g_strdup("");
		const gchar *texte[SPALTEN] = { datum, betrag, gegen, ust, b->akte ? b->akte : "",
				b->sb ? b->sb : "", b->text };
		GtkWidget *row = gtk_list_box_row_new();

		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), zeile_bauen(s, texte));
		gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
	}
	summe_zeigen(s);
}

/* ---- Rechnung, auf die gezahlt wird -------------------------------------------------------- */

static void auf_setzen(Seite *s, gint64 id) {
	for (guint i = 0; i < s->auf_ids->len; i++)
		if (g_array_index(s->auf_ids, gint64, i) == id)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(s->auf), i);
}

/* die offenen Rechnungen der gewählten Akte; nur bei einem Erlöskonto */
static void auf_fuellen(Seite *s) {
	SondKonto *gegen = gegenkonto(s);
	gboolean honorar = gegen && g_strcmp0(gegen->spalte, SOND_KONTO_HONORAR) == 0
			&& s->akte_id > 0;
	GtkStringList *namen = gtk_string_list_new(NULL);
	g_autoptr(GPtrArray) rechnungen = NULL;
	g_autoptr(GPtrArray) buchungen = NULL;
	g_autoptr(GPtrArray) alle = NULL;
	g_autofree gint64 *offen = NULL;
	GError *error = NULL;
	gint64 keine = 0;

	g_array_set_size(s->auf_ids, 0);
	g_ptr_array_set_size(s->auf_nummern, 0);
	gtk_string_list_append(namen, "nach § 366 BGB (älteste zuerst)");
	g_array_append_val(s->auf_ids, keine);
	g_ptr_array_add(s->auf_nummern, NULL);
	if (honorar) {
		rechnungen = sond_rvg_konto_liste(s->client, s->akte_id, &error);
		if (rechnungen)
			buchungen = sond_buchung_der_akte(s->client, s->akte_id, &error);
		if (!buchungen)
			fehler_melden(s, "Offene Rechnungen nicht geladen", &error);
	}
	if (buchungen) {
		/* was in diesem Auszug schon erfasst ist, zählt mit */
		alle = g_ptr_array_new();
		for (guint i = 0; i < buchungen->len; i++) {
			SondBuchung *b = g_ptr_array_index(buchungen, i);
			gboolean ersetzt = FALSE;

			for (guint n = 0; s->berichtigt && n < s->berichtigt->len; n++)
				ersetzt |= b->id
						== ((SondBuchung*) g_ptr_array_index(s->berichtigt, n))->id;
			if (!ersetzt)
				g_ptr_array_add(alle, b);
		}
		for (guint i = 0; i < s->zeilen->len; i++) {
			SondBuchung *b = g_ptr_array_index(s->zeilen, i);

			if ((gint) i != s->aendert && b->akte_id == s->akte_id)
				g_ptr_array_add(alle, b);
		}
		offen = g_new0(gint64, rechnungen->len + 1);
		sond_konto_offen(rechnungen, alle, s->konten, offen);
		/* die Liste kommt neueste zuerst */
		for (guint i = rechnungen->len; i > 0; i--) {
			const SondRechnung *r = g_ptr_array_index(rechnungen, i - 1);
			g_autofree gchar *datum = NULL, *betrag = NULL, *name = NULL;

			if (offen[i - 1] <= 0)
				continue;
			datum = kal_datum_anzeige(r->datum);
			betrag = sond_rvg_betrag_text(offen[i - 1]);
			name = g_strdup_printf("Rechnung %s vom %s, offen %s €", r->nummer, datum, betrag);
			gtk_string_list_append(namen, name);
			g_array_append_val(s->auf_ids, r->id);
			g_ptr_array_add(s->auf_nummern, g_strdup(r->nummer));
		}
	}
	gtk_drop_down_set_model(GTK_DROP_DOWN(s->auf), G_LIST_MODEL(namen));
	g_object_unref(namen);
	gtk_widget_set_visible(s->l_auf, honorar);
	gtk_widget_set_visible(s->auf, honorar);
}

/* ---- Eingabezeile --------------------------------------------------------------------------- */

static const gchar* sb_text(Seite *s) {
	return gtk_drop_down_get_selected(GTK_DROP_DOWN(s->z_sb)) ?
			gtk_string_object_get_string(
					gtk_drop_down_get_selected_item(GTK_DROP_DOWN(s->z_sb))) : NULL;
}

/* NULL = keiner; ein Kürzel, das nicht (mehr) zur Auswahl steht, kommt dazu */
static void sb_setzen(Seite *s, const gchar *kuerzel) {
	GtkStringList *liste = GTK_STRING_LIST(gtk_drop_down_get_model(GTK_DROP_DOWN(s->z_sb)));
	guint n = g_list_model_get_n_items(G_LIST_MODEL(liste)), nr = 0;

	if (kuerzel) {
		for (nr = 1; nr < n; nr++)
			if (g_strcmp0(gtk_string_list_get_string(liste, nr), kuerzel) == 0)
				break;
		if (nr == n)
			gtk_string_list_append(liste, kuerzel);
	}
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_sb), nr);
}

static void sb_fuellen(Seite *s) {
	g_autofree gchar *wahl = g_strdup(sb_text(s));
	g_autoptr(GPtrArray) kuerzel = kal_sb_kuerzel_laden(s->client, NULL);
	GtkStringList *liste = gtk_string_list_new(NULL);

	gtk_string_list_append(liste, "–");
	for (guint i = 0; kuerzel && i < kuerzel->len; i++)
		gtk_string_list_append(liste, g_ptr_array_index(kuerzel, i));
	gtk_drop_down_set_model(GTK_DROP_DOWN(s->z_sb), G_LIST_MODEL(liste));
	g_object_unref(liste);
	sb_setzen(s, wahl);
}

/* der Sachbearbeiter der Akte; bei mehreren der Angemeldete, sonst der erste */
static void sb_aus_akte(Seite *s, SondGraphNode *akte) {
	GPtrArray *sb = sond_graph_node_get_property(akte, "sb");
	g_autofree gchar *eigenes = NULL;
	g_autoptr(GPtrArray) alle = NULL;
	const gchar *wahl = NULL;

	if (!sb || !sb->len) {
		g_clear_pointer(&sb, g_ptr_array_unref);

		return;
	}
	alle = kal_sb_kuerzel_laden(s->client, &eigenes);
	wahl = g_ptr_array_index(sb, 0);
	for (guint i = 0; i < sb->len; i++)
		if (g_strcmp0(g_ptr_array_index(sb, i), eigenes) == 0)
			wahl = eigenes;
	sb_setzen(s, wahl);
	g_ptr_array_unref(sb);
}

static void akte_setzen(Seite *s, gint64 id, const gchar *regnr, const gchar *name) {
	s->akte_id = id;
	g_free(s->akte);
	s->akte = g_strdup(regnr);
	gtk_label_set_text(GTK_LABEL(s->z_akte_name), name ? name : "");
	auf_fuellen(s);
}

static void on_akte_gewaehlt(const SondAkteTreffer *t, SondSucheServer server,
		gpointer user_data) {
	Seite *s = user_data;

	if (!t->node) {
		melden(s, "Zum Buchen muss der Server die Akte liefern.");

		return;
	}
	s->fuellt = TRUE;
	text_setzen(s->z_akte, t->regnr_display);
	s->fuellt = FALSE;
	akte_setzen(s, sond_graph_node_get_id(t->node), t->regnr_display, t->kurzbezeichnung);
	sb_aus_akte(s, t->node);
	gtk_widget_grab_focus(s->z_text);
}

/* wird die Nummer geändert, gilt die gewählte Akte nicht mehr */
static void on_akte_text(GtkEditable *feld, gpointer user_data) {
	Seite *s = user_data;

	if (!s->fuellt && s->akte_id && g_strcmp0(feld_text(s->z_akte), s->akte) != 0)
		akte_setzen(s, 0, NULL, NULL);
}

static void eingabe_leeren(Seite *s) {
	s->aendert = -1;
	text_setzen(s->z_betrag, "");
	s->fuellt = TRUE;
	text_setzen(s->z_akte, "");
	s->fuellt = FALSE;
	akte_setzen(s, 0, NULL, NULL);
	sb_setzen(s, NULL);
	text_setzen(s->z_text, "");
	gtk_check_button_set_active(GTK_CHECK_BUTTON(s->z_teil), FALSE);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_gegen), 0);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_ust), 0);
	gtk_widget_set_sensitive(s->z_ust, TRUE);
	gtk_button_set_label(GTK_BUTTON(s->btn_uebernehmen), "Übernehmen");
	gtk_widget_set_sensitive(s->btn_entfernen, FALSE);
}

/* der Steuersatz des Kontos als Vorschlag */
static void on_gegen(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Seite *s = user_data;
	SondKonto *k = gegenkonto(s);

	if (s->fuellt)
		return;
	if (k)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_ust),
				sond_konto_ohne_ust(k) ? 0 : k->ust == 19 ? 2 : k->ust == 7 ? 1 : 0);
	gtk_widget_set_sensitive(s->z_ust, !k || !sond_konto_ohne_ust(k));
	auf_fuellen(s);
}

static void on_uebernehmen(GtkWidget *widget, gpointer user_data) {
	static const gint saetze[] = { 0, 7, 19 };
	Seite *s = user_data;
	SondKonto *gegen = gegenkonto(s);
	SondBuchung *b = sond_buchung_new();
	const gchar *fehlt = NULL;

	b->datum = kal_datum_zu_iso(feld_text(s->z_datum));
	b->text = g_strstrip(g_strdup(feld_text(s->z_text)));
	b->gegenkonto = g_strdup(gegen ? gegen->nummer : NULL);
	b->ust = gegen && sond_konto_ohne_ust(gegen) ? 0 :
			saetze[gtk_drop_down_get_selected(GTK_DROP_DOWN(s->z_ust))];
	b->akte_id = s->akte_id;
	b->akte = g_strdup(s->akte);
	b->sb = g_strdup(sb_text(s));
	b->unter = gtk_check_button_get_active(GTK_CHECK_BUTTON(s->z_teil)) ? 2 : 1;
	if (gtk_widget_get_visible(s->auf)) {
		guint nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(s->auf));

		if (nr < s->auf_ids->len) {
			b->rechnung_id = g_array_index(s->auf_ids, gint64, nr);
			b->rechnung = g_strdup(g_ptr_array_index(s->auf_nummern, nr));
		}
	}
	if (!b->datum)
		fehlt = "Das Datum fehlt.";
	else if (!sond_buchung_betrag_lesen(feld_text(s->z_betrag), &b->betrag) || !b->betrag)
		fehlt = "Der Betrag fehlt oder ist kein Betrag.";
	else if (!gegen)
		fehlt = "Das Gegenkonto fehlt.";
	else if (!b->akte_id && feld_text(s->z_akte)[0])
		fehlt = "Die Akte ist noch nicht gewählt (Eingabetaste im Feld).";
	else if (gegen->spalte && !b->akte_id && g_strcmp0(gegen->art, SOND_KONTO_ERLOES) != 0)
		fehlt = "Bei diesem Gegenkonto gehört eine Akte dazu.";
	else if (!b->text[0])
		fehlt = "Der Text fehlt.";
	if (fehlt) {
		melden(s, fehlt);
		sond_buchung_free(b);

		return;
	}
	melden(s, "");
	if (s->aendert >= 0) {
		sond_buchung_free(g_ptr_array_index(s->zeilen, s->aendert));
		g_ptr_array_index(s->zeilen, s->aendert) = b;
	} else
		g_ptr_array_add(s->zeilen, b);
	eingabe_leeren(s);
	liste_zeigen(s);
	gtk_widget_grab_focus(s->z_datum);
}

/* eine erfasste Zeile zurück in die Eingabe holen */
static void on_zeile(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	Seite *s = user_data;
	SondBuchung *b = NULL;
	g_autofree gchar *datum = NULL, *betrag = NULL;
	gint nr = gtk_list_box_row_get_index(row);

	if (nr < 0 || (guint) nr >= s->zeilen->len)
		return;
	b = g_ptr_array_index(s->zeilen, nr);
	datum = kal_datum_anzeige(b->datum);
	betrag = sond_rvg_betrag_text(b->betrag);
	s->aendert = nr;
	s->fuellt = TRUE;
	text_setzen(s->z_datum, datum);
	text_setzen(s->z_betrag, betrag);
	for (guint i = 1; i < s->gegen->len; i++)
		if (g_strcmp0(((SondKonto*) g_ptr_array_index(s->gegen, i))->nummer,
				b->gegenkonto) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_gegen), i);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->z_ust), b->ust == 19 ? 2 : b->ust == 7 ? 1 : 0);
	gtk_widget_set_sensitive(s->z_ust,
			!gegenkonto(s) || !sond_konto_ohne_ust(gegenkonto(s)));
	text_setzen(s->z_akte, b->akte);
	akte_setzen(s, b->akte_id, b->akte, NULL);
	s->fuellt = FALSE;
	auf_fuellen(s);
	auf_setzen(s, b->rechnung_id);
	sb_setzen(s, b->sb);
	text_setzen(s->z_text, b->text);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(s->z_teil), b->unter > 1);
	gtk_button_set_label(GTK_BUTTON(s->btn_uebernehmen), "Ändern");
	gtk_widget_set_sensitive(s->btn_entfernen, TRUE);
}

static void on_entfernen(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;

	if (s->aendert >= 0 && (guint) s->aendert < s->zeilen->len)
		g_ptr_array_remove_index(s->zeilen, s->aendert);
	eingabe_leeren(s);
	liste_zeigen(s);
}

/* ---- Konto wählen und laden ----------------------------------------------------------------- */

static void kopf_zeigen(Seite *s) {
	SondKonto *k = geldkonto(s);
	gboolean geld = k && sond_konto_ist_geld(k);
	gboolean bank = k && g_strcmp0(k->finanz, SOND_KONTO_BANK) == 0;
	g_autofree gchar *anfang = sond_rvg_betrag_text(anfangssaldo(s));

	/* beim Berichtigen gibt es keinen Auszug */
	if (s->berichtigt)
		geld = FALSE;
	gtk_widget_set_visible(s->titel, s->berichtigt != NULL);
	gtk_widget_set_visible(s->l_datum, !s->berichtigt);
	gtk_widget_set_visible(s->datum, !s->berichtigt);
	gtk_button_set_label(GTK_BUTTON(s->btn_buchen), s->berichtigt ? "Berichtigen" : "Buchen");

	gtk_widget_set_visible(s->l_anfang, geld);
	gtk_widget_set_visible(s->anfang, geld);
	gtk_widget_set_visible(s->l_ende, geld);
	gtk_widget_set_visible(s->ende, geld);
	gtk_label_set_text(GTK_LABEL(s->l_ende), bank ? "Endsaldo" : "Gezählter Bestand (freiwillig)");
	gtk_label_set_text(GTK_LABEL(s->anfang), anfang);
}

static void auswahl_fuellen(Seite *s, GtkWidget *dd, GPtrArray *ziel, gboolean geld,
		const gchar *wahl);

static void on_konto(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Seite *s = user_data;

	if (s->fuellt)
		return;
	text_setzen(s->ende, "");
	/* das gewählte Konto ist kein Gegenkonto */
	{
		g_autofree gchar *gegen = g_strdup(gegenkonto(s) ? gegenkonto(s)->nummer : NULL);

		s->fuellt = TRUE;
		auswahl_fuellen(s, s->z_gegen, s->gegen, FALSE, gegen);
		s->fuellt = FALSE;
	}
	kopf_zeigen(s);
	summe_zeigen(s);
}

static void on_ende(GtkEditable *feld, gpointer user_data) {
	summe_zeigen(user_data);
}

static void auswahl_fuellen(Seite *s, GtkWidget *dd, GPtrArray *ziel, gboolean geld,
		const gchar *wahl) {
	GtkStringList *namen = gtk_string_list_new(NULL);
	guint nr = GTK_INVALID_LIST_POSITION;

	g_ptr_array_set_size(ziel, 0);
	/* ein Dropdown ist nie ohne Auswahl: beim Gegenkonto ein leerer Eintrag vorneweg */
	if (!geld) {
		gtk_string_list_append(namen, "– wählen –");
		g_ptr_array_add(ziel, NULL);
		nr = 0;
	}
	for (guint i = 0; s->konten && i < s->konten->len; i++) {
		SondKonto *k = g_ptr_array_index(s->konten, i);
		g_autofree gchar *name = NULL;

		/* oben Bank, Kasse, Umbuchungen; als Gegenkonto alle außer Bank, Kasse und dem Konto */
		if (k->ausgeblendet || (geld ? !k->finanz :
				sond_konto_ist_geld(k) || k == geldkonto(s)))
			continue;
		if (g_strcmp0(k->nummer, wahl) == 0)
			nr = ziel->len;
		name = g_strdup_printf("%s %s", k->nummer, k->name);
		gtk_string_list_append(namen, name);
		g_ptr_array_add(ziel, k);
	}
	gtk_drop_down_set_model(GTK_DROP_DOWN(dd), G_LIST_MODEL(namen));
	/* beim Geldkonto ist eines gewählt, möglichst die Bank */
	for (guint i = 0; geld && nr == GTK_INVALID_LIST_POSITION && i < ziel->len; i++)
		if (g_strcmp0(((SondKonto*) g_ptr_array_index(ziel, i))->finanz, SOND_KONTO_BANK) == 0)
			nr = i;
	if (geld && nr == GTK_INVALID_LIST_POSITION && ziel->len)
		nr = 0;
	gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), nr);
	g_object_unref(namen);
}

static void laden(Seite *s) {
	SondKonto *bisher = geldkonto(s);
	g_autofree gchar *wahl = g_strdup(bisher ? bisher->nummer : NULL);
	g_autofree gchar *gegen = g_strdup(gegenkonto(s) ? gegenkonto(s)->nummer : NULL);
	GError *error = NULL;
	GPtrArray *konten = NULL, *buchungen = NULL, *auszuege = NULL, *abschluesse = NULL;
	g_autofree gchar *ab = NULL;

	melden(s, "");
	if (!sond_client_login(s->client, NULL))
		return;
	konten = sond_konto_liste(s->client, &error);
	if (konten)
		abschluesse = sond_abschluss_liste(s->client, konten, &error);
	if (abschluesse)
		ab = sond_abschluss_ab(sond_abschluss_vor(abschluesse, 0));
	if (!abschluesse
			|| !sond_buchung_laden(s->client, ab, TRUE, &buchungen, &auszuege, &error)) {
		/* das Geladene und die Erfassung bleiben */
		g_clear_pointer(&konten, g_ptr_array_unref);
		g_clear_pointer(&abschluesse, g_ptr_array_unref);
		fehler_melden(s, "Nicht geladen", &error);

		return;
	}
	s->fuellt = TRUE;
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	g_clear_pointer(&s->abschluesse, g_ptr_array_unref);
	s->abschluesse = abschluesse;
	s->konten = konten;
	s->buchungen = buchungen;
	g_ptr_array_unref(auszuege);      /* die Seite braucht nur die Buchungen */
	auswahl_fuellen(s, s->konto, s->geld, TRUE, wahl);
	auswahl_fuellen(s, s->z_gegen, s->gegen, FALSE, gegen);
	sb_fuellen(s);
	s->fuellt = FALSE;
	kopf_zeigen(s);
	liste_zeigen(s);
	if (!s->geld->len)
		melden(s, "Erst im Register \"Konten\" den Kontenplan anlegen.");
}

/* ---- Berichtigen ---------------------------------------------------------------------------- */

static void berichtigen_ende(Seite *s) {
	g_clear_pointer(&s->berichtigt, g_ptr_array_unref);
	g_ptr_array_set_size(s->zeilen, 0);
	eingabe_leeren(s);
	kopf_zeigen(s);
	liste_zeigen(s);
}

gboolean sond_buchen_seite_berichtigen(GtkWidget *seite, GPtrArray *originale,
		const gchar **grund) {
	Seite *s = g_object_get_data(G_OBJECT(seite), "seite");
	const SondBuchung *erste = g_ptr_array_index(originale, 0);
	g_autofree gchar *betrag = NULL, *titel = NULL;
	g_autofree gchar *datum = kal_datum_anzeige(erste->datum);
	guint konto = GTK_INVALID_LIST_POSITION;

	if (s->zeilen->len || s->berichtigt) {
		*grund = "Im Register \"Buchen\" sind noch Zeilen offen; erst buchen oder verwerfen.";

		return FALSE;
	}
	laden(s);
	for (guint i = 0; i < s->geld->len; i++)
		if (g_strcmp0(((SondKonto*) g_ptr_array_index(s->geld, i))->nummer, erste->konto) == 0)
			konto = i;
	if (konto == GTK_INVALID_LIST_POSITION) {
		*grund = "Das Konto der Buchung ist nicht geladen oder ausgeblendet.";

		return FALSE;
	}
	s->berichtigt = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	for (guint i = 0; i < originale->len; i++) {
		const SondBuchung *o = g_ptr_array_index(originale, i);

		g_ptr_array_add(s->berichtigt, sond_buchung_kopie(o));
		g_ptr_array_add(s->zeilen, sond_buchung_kopie(o));
	}
	s->fuellt = TRUE;
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->konto), konto);
	s->fuellt = FALSE;
	eingabe_leeren(s);
	text_setzen(s->z_datum, datum);
	betrag = sond_rvg_betrag_text(summe_von(s->berichtigt));
	titel = g_strdup_printf("Berichtigung von Nr. %u (Summe %s). Zeile anklicken zum Ändern; "
			"ohne Zeilen wird ersatzlos storniert.", erste->nummer, betrag);
	gtk_label_set_text(GTK_LABEL(s->titel), titel);
	kopf_zeigen(s);
	liste_zeigen(s);

	return TRUE;
}

static void berichtigen_speichern(Seite *s) {
	SondKonto *k = geldkonto(s);
	g_autofree gchar *hinweis = NULL, *text = NULL;
	GError *error = NULL;
	gboolean ersatzlos = !s->zeilen->len;
	guint erste = 0;

	if (!k || !s->berichtigt)
		return;
	erste = sond_buchung_stornieren(s->client, k, s->berichtigt,
			ersatzlos ? NULL : s->zeilen, &hinweis, &error);
	if (!erste) {
		if (error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT)) {
			melden(s, error->message);
			g_clear_error(&error);
		} else
			fehler_melden(s, "Nicht berichtigt", &error);

		return;
	}
	text = g_strdup_printf("%s%u.%s", ersatzlos ? "Storniert mit Nr. " :
			"Berichtigt, neue Nummern ab ", erste, hinweis);
	berichtigen_ende(s);
	laden(s);
	melden(s, text);
}

static void on_berichtigen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0)
		berichtigen_speichern(g_object_get_data(G_OBJECT(seite), "seite"));
	g_object_unref(seite);
}

/* nachfragen, wenn die Buchung entfällt, sich ein Saldo ändert oder eine Rechnung betroffen ist */
static void berichtigen(Seite *s) {
	SondKonto *k = geldkonto(s);
	const char *wahl[] = { NULL, "Abbrechen", NULL };
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkAlertDialog *dialog = NULL;
	g_autofree gchar *rechnungen = NULL;
	GString *detail = NULL;
	GError *error = NULL;
	gint64 mehr = 0;

	if (!k || !s->berichtigt)
		return;
	if (!sond_buchung_abgerechnet(s->client, s->berichtigt, &rechnungen, &error)) {
		fehler_melden(s, "Kostenblatt nicht geladen", &error);

		return;
	}
	detail = g_string_new(NULL);
	mehr = summe_von(s->zeilen) - summe_von(s->berichtigt);
	if (sond_konto_ist_geld(k) && mehr) {
		g_autofree gchar *betrag = sond_rvg_betrag_text(mehr);

		g_string_append_printf(detail, "Der Saldo von %s %s ändert sich um %s%s.\n",
				k->nummer, k->name, mehr > 0 ? "+" : "", betrag);
	}
	if (rechnungen)
		g_string_append_printf(detail, "Die Auslage ist abgerechnet (%s).\n", rechnungen);
	if (sond_buchung_erloese_ohne_akte(s->zeilen, s->konten))
		g_string_append(detail, "Ein Erlös steht ohne Akte und damit in keinem Aktenkonto.\n");
	if (s->zeilen->len && !detail->len) {
		g_string_free(detail, TRUE);
		berichtigen_speichern(s);

		return;
	}
	wahl[0] = s->zeilen->len ? "Berichtigen" : "Stornieren";
	dialog = gtk_alert_dialog_new(s->zeilen->len ? "Berichtigen?" : "Ersatzlos stornieren?");
	gtk_alert_dialog_set_detail(dialog, detail->str);
	g_string_free(detail, TRUE);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_berichtigen_antwort, g_object_ref(s->seite));
	g_object_unref(dialog);
}

/* ---- Buchen und Abbrechen ------------------------------------------------------------------- */

static void buchen(Seite *s) {
	SondKonto *k = geldkonto(s);
	SondAuszug *a = NULL;
	GError *error = NULL;
	guint erste = 0, letzte = 0;
	g_autofree gchar *text = NULL;
	guint auslagen = 0;

	if (!k)
		return;
	a = sond_auszug_new(k->nummer);
	a->datum = kal_datum_zu_iso(feld_text(s->datum));
	a->anfang = anfangssaldo(s);
	if (sond_konto_ist_geld(k)) {
		if (!endbestand(s, &a->ende)) {
			melden(s, "Der Endsaldo fehlt.");
			sond_auszug_free(a);

			return;
		}
	}
	if (sond_buchung_pruefen(k, a, s->zeilen, s->konten, &error))
		erste = sond_buchung_buchen(s->client, k, a, s->zeilen, &error);
	sond_auszug_free(a);
	if (!erste) {
		if (error && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT)) {
			melden(s, error->message);
			g_clear_error(&error);
		} else
			fehler_melden(s, "Nicht gebucht", &error);

		return;
	}
	letzte = ((SondBuchung*) g_ptr_array_index(s->zeilen, s->zeilen->len - 1))->nummer;
	text = erste == letzte ? g_strdup_printf("Gebucht als Nr. %u.", erste) :
			g_strdup_printf("Gebucht als Nr. %u bis %u.", erste, letzte);
	for (guint i = 0; i < s->zeilen->len; i++)
		auslagen += sond_buchung_ist_auslage(g_ptr_array_index(s->zeilen, i), s->konten);
	if (auslagen) {
		gchar *mit = g_strdup_printf("%s %u %s ins Kostenblatt übernommen.", text, auslagen,
				auslagen == 1 ? "Auslage" : "Auslagen");

		g_free(text);
		text = mit;
	}
	g_ptr_array_set_size(s->zeilen, 0);
	text_setzen(s->ende, "");
	eingabe_leeren(s);
	laden(s);
	liste_zeigen(s);
	melden(s, text);
}

static void on_ohne_akte_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0)
		buchen(g_object_get_data(G_OBJECT(seite), "seite"));
	g_object_unref(seite);
}

static void on_buchen(GtkButton *button, gpointer user_data) {
	static const gchar *const wahl[] = { "Ohne Akte buchen", "Abbrechen", NULL };
	Seite *s = user_data;
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkAlertDialog *dialog = NULL;
	guint ohne = 0;

	if (s->berichtigt) {
		berichtigen(s);

		return;
	}
	ohne = sond_buchung_erloese_ohne_akte(s->zeilen, s->konten);
	if (!ohne) {
		buchen(s);

		return;
	}
	dialog = gtk_alert_dialog_new(ohne == 1 ? "Erlös ohne Akte?" : "Erlöse ohne Akte?");
	gtk_alert_dialog_set_detail(dialog, "Ohne Akte erscheint die Zahlung in keinem "
			"Aktenkonto, und keine Rechnung wird damit ausgeglichen.");
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_ohne_akte_antwort, g_object_ref(s->seite));
	g_object_unref(dialog);
}

static void on_verwerfen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;
	Seite *s = g_object_get_data(G_OBJECT(seite), "seite");

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0) {
		if (s->berichtigt)
			berichtigen_ende(s);
		g_ptr_array_set_size(s->zeilen, 0);
		text_setzen(s->ende, "");
		eingabe_leeren(s);
		liste_zeigen(s);
	}
	g_object_unref(seite);
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	static const char *const wahl[] = { "Verwerfen", "Weiter erfassen", NULL };
	Seite *s = user_data;
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkAlertDialog *dialog = gtk_alert_dialog_new(s->berichtigt ? "Berichtigung verwerfen?" :
			"Erfasste Zeilen verwerfen?");
	g_autofree gchar *detail = s->berichtigt ?
			g_strdup("Die Buchung bleibt, wie sie ist.") :
			g_strdup_printf("%u Zeilen sind noch nicht gebucht.", s->zeilen->len);

	gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_verwerfen_antwort, g_object_ref(s->seite));
	g_object_unref(dialog);
}

static void on_map(GtkWidget *widget, gpointer user_data) {
	laden(user_data);
}

/* ---- Aufbau --------------------------------------------------------------------------------- */

static GtkWidget* beschriftet(GtkWidget *box, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_box_append(GTK_BOX(box), label);
	gtk_box_append(GTK_BOX(box), feld);

	return label;
}

static void spalte(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_widget_add_css_class(label, "dim-label");
	gtk_grid_attach(GTK_GRID(grid), label, nr, 0, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), feld, nr, 1, 1, 1);
}

static GtkWidget* auswahl_neu(gboolean suche) {
	GtkWidget *dd = gtk_drop_down_new(NULL, NULL);

	if (suche) {
		GtkExpression *e = gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, NULL,
				"string");

		gtk_drop_down_set_expression(GTK_DROP_DOWN(dd), e);
		gtk_expression_unref(e);
		gtk_drop_down_set_enable_search(GTK_DROP_DOWN(dd), TRUE);
	}

	return dd;
}

GtkWidget* sond_buchen_seite_new(SondClient *client) {
	static const gchar *const koepfe[SPALTEN] = { "Datum", "Betrag", "Gegenkonto", "USt",
			"Akte", "SB", "Text" };
	static const gchar *const ust_texte[] = { "0 %", "7 %", "19 %", NULL };
	Seite *s = g_new0(Seite, 1);
	GtkWidget *oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *unter = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *kopf = NULL;
	g_autofree gchar *heute = kal_heute_iso();
	g_autofree gchar *datum = kal_datum_anzeige(heute);

	s->client = g_object_ref(client);
	s->aendert = -1;
	s->geld = g_ptr_array_new();
	s->gegen = g_ptr_array_new();
	s->zeilen = g_ptr_array_new_with_free_func((GDestroyNotify) sond_buchung_free);
	s->auf_ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	s->auf_nummern = g_ptr_array_new_with_free_func(g_free);
	for (guint i = 0; i < SPALTEN - 1; i++)
		s->spalten[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	s->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

	/* der Auszug */
	s->konto = auswahl_neu(FALSE);
	s->datum = sond_datum_feld_new();
	text_setzen(s->datum, datum);
	s->anfang = gtk_label_new("");
	s->ende = gtk_entry_new();
	gtk_editable_set_width_chars(GTK_EDITABLE(s->ende), 14);
	beschriftet(oben, "Konto", s->konto);
	s->l_datum = beschriftet(oben, "Datum", s->datum);
	s->l_anfang = beschriftet(oben, "Anfangssaldo", s->anfang);
	s->l_ende = beschriftet(oben, "Endsaldo", s->ende);
	s->titel = gtk_label_new("");
	gtk_box_append(GTK_BOX(oben), s->titel);
	gtk_box_append(GTK_BOX(s->seite), oben);
	gtk_box_append(GTK_BOX(s->seite), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));

	/* die Eingabezeile */
	s->z_datum = sond_datum_feld_new();
	s->z_betrag = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(s->z_betrag), "-500,00");
	gtk_editable_set_width_chars(GTK_EDITABLE(s->z_betrag), 12);
	s->z_gegen = auswahl_neu(TRUE);
	s->z_ust = gtk_drop_down_new_from_strings(ust_texte);
	s->z_akte = sond_akten_suche_new(client);
	gtk_editable_set_width_chars(GTK_EDITABLE(s->z_akte), 8);
	sond_akten_suche_set_funcs(s->z_akte, on_akte_gewaehlt, NULL, s);
	s->z_sb = gtk_drop_down_new_from_strings((const char *const[]) { "–", NULL });
	s->z_text = gtk_entry_new();
	gtk_widget_set_hexpand(s->z_text, TRUE);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
	spalte(grid, 0, "Datum", s->z_datum);
	spalte(grid, 1, "Betrag (- = Abfluss)", s->z_betrag);
	spalte(grid, 2, "Gegenkonto", s->z_gegen);
	spalte(grid, 3, "USt", s->z_ust);
	spalte(grid, 4, "Akte", s->z_akte);
	spalte(grid, 5, "SB", s->z_sb);
	spalte(grid, 6, "Text", s->z_text);
	gtk_box_append(GTK_BOX(s->seite), grid);

	s->z_teil = gtk_check_button_new_with_label("Teil der Zeile darüber (aufteilen)");
	s->btn_uebernehmen = gtk_button_new_with_label("Übernehmen");
	s->btn_entfernen = gtk_button_new_with_label("Zeile entfernen");
	s->z_akte_name = gtk_label_new("");
	gtk_widget_add_css_class(s->z_akte_name, "dim-label");
	gtk_label_set_ellipsize(GTK_LABEL(s->z_akte_name), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(s->z_akte_name, TRUE);
	gtk_label_set_xalign(GTK_LABEL(s->z_akte_name), 1.0f);
	gtk_box_append(GTK_BOX(unter), s->btn_uebernehmen);
	gtk_box_append(GTK_BOX(unter), s->btn_entfernen);
	gtk_box_append(GTK_BOX(unter), s->z_teil);
	s->l_auf = gtk_label_new("Bezahlt auf");
	s->auf = gtk_drop_down_new(NULL, NULL);
	gtk_widget_set_visible(s->l_auf, FALSE);
	gtk_widget_set_visible(s->auf, FALSE);
	gtk_box_append(GTK_BOX(unter), s->l_auf);
	gtk_box_append(GTK_BOX(unter), s->auf);
	gtk_box_append(GTK_BOX(unter), s->z_akte_name);
	gtk_box_append(GTK_BOX(s->seite), unter);

	kopf = zeile_bauen(s, koepfe);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(s->seite), kopf);
	s->liste = gtk_list_box_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(s->seite), scroll);

	s->summe = gtk_label_new("");
	s->meldung = gtk_label_new("");
	gtk_label_set_wrap(GTK_LABEL(s->meldung), TRUE);
	gtk_widget_set_hexpand(s->meldung, TRUE);
	gtk_label_set_xalign(GTK_LABEL(s->meldung), 0.0f);
	s->btn_buchen = gtk_button_new_with_label("Buchen");
	gtk_widget_add_css_class(s->btn_buchen, "suggested-action");
	s->btn_abbrechen = gtk_button_new_with_label("Abbrechen");
	gtk_box_append(GTK_BOX(fuss), s->summe);
	gtk_box_append(GTK_BOX(fuss), s->meldung);
	gtk_box_append(GTK_BOX(fuss), s->btn_buchen);
	gtk_box_append(GTK_BOX(fuss), s->btn_abbrechen);
	gtk_box_append(GTK_BOX(s->seite), fuss);

	gtk_widget_set_margin_start(s->seite, 12);
	gtk_widget_set_margin_end(s->seite, 12);
	gtk_widget_set_margin_top(s->seite, 8);
	gtk_widget_set_margin_bottom(s->seite, 8);
	g_object_set_data_full(G_OBJECT(s->seite), "seite", s, seite_free);

	g_signal_connect(s->konto, "notify::selected", G_CALLBACK(on_konto), s);
	g_signal_connect(s->ende, "changed", G_CALLBACK(on_ende), s);
	g_signal_connect(s->z_gegen, "notify::selected", G_CALLBACK(on_gegen), s);
	g_signal_connect(s->z_akte, "changed", G_CALLBACK(on_akte_text), s);
	g_signal_connect(s->z_text, "activate", G_CALLBACK(on_uebernehmen), s);
	g_signal_connect(s->btn_uebernehmen, "clicked", G_CALLBACK(on_uebernehmen), s);
	g_signal_connect(s->btn_entfernen, "clicked", G_CALLBACK(on_entfernen), s);
	g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_zeile), s);
	g_signal_connect(s->btn_buchen, "clicked", G_CALLBACK(on_buchen), s);
	g_signal_connect(s->btn_abbrechen, "clicked", G_CALLBACK(on_abbrechen), s);
	g_signal_connect(s->seite, "map", G_CALLBACK(on_map), s);
	eingabe_leeren(s);
	text_setzen(s->z_datum, datum);
	kopf_zeigen(s);
	summe_zeigen(s);

	return s->seite;
}
