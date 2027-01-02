/*
 sond (sond_konten_seite.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_konten_seite.h"

#include <string.h>

#include "../../sond_client_auffrischen.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../rvg/sond_rvg.h"
#include "sond_buchung_server.h"
#include "sond_konto_server.h"

#define SPALTEN 7

typedef struct {
	SondClient *client;
	GtkWidget *seite, *liste, *hinweis, *alle;
	GtkWidget *btn_neu, *btn_aendern, *btn_loeschen, *btn_vorschlag, *btn_abschluss;
	GtkWidget *jahr, *stand;    /* Jahreswahl und "abgeschlossen am" */
	guint jahr_gewaehlt;
	gboolean fuellt;
	GPtrArray *abschluesse;     /* SondAbschluss* */
	GtkSizeGroup *spalten[SPALTEN - 1];
	GPtrArray *konten;          /* SondKonto*, wie zuletzt geladen */
	GPtrArray *buchungen;       /* SondBuchung*, für Saldo und Sperren */
	SondAuffrischen *auffrischen;
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	for (guint i = 0; i < SPALTEN - 1; i++)
		g_object_unref(s->spalten[i]);
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	g_clear_pointer(&s->abschluesse, g_ptr_array_unref);
	sond_auffrischen_free(s->auffrischen);
	g_object_unref(s->client);
	g_free(s);
}

static void melden(Seite *s, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(s->hinweis), text);
}

static void fehler_melden(Seite *s, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	melden(s, text);
	g_clear_error(error);
}

static GtkWidget* zeile_bauen(Seite *s, const gchar *const *texte) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);

	for (guint i = 0; i < SPALTEN; i++) {
		GtkWidget *label = gtk_label_new(texte[i]);

		/* die Beträge rechtsbündig */
		gtk_label_set_xalign(GTK_LABEL(label), i >= SPALTEN - 2 ? 1.0f : 0.0f);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		if (i == 1) {
			gtk_label_set_width_chars(GTK_LABEL(label), 36);
			gtk_widget_set_hexpand(label, TRUE);
		}
		if (i < SPALTEN - 1)
			gtk_size_group_add_widget(s->spalten[i], label);
		else
			gtk_label_set_width_chars(GTK_LABEL(label), 14);
		gtk_box_append(GTK_BOX(box), label);
	}
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);

	return box;
}

static SondKonto* gewaehlt(Seite *s) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));

	return row ? g_object_get_data(G_OBJECT(row), "konto") : NULL;
}

static void knoepfe(Seite *s) {
	gboolean da = gewaehlt(s) != NULL;

	gtk_widget_set_sensitive(s->btn_neu, s->konten != NULL);
	gtk_widget_set_sensitive(s->btn_aendern, da);
	gtk_widget_set_sensitive(s->btn_loeschen, da);
}

static guint dieses_jahr(void) {
	g_autofree gchar *heute = kal_heute_iso();

	return (guint) g_ascii_strtoull(heute, NULL, 10);
}

/* abschließen geht nur für vergangene, offene Jahre; aufheben für jedes abgeschlossene */
static void abschluss_zeigen(Seite *s) {
	guint bis = sond_abschluss_bis(s->abschluesse);
	const SondAbschluss *a = NULL;
	g_autofree gchar *text = NULL;

	for (guint i = 0; s->abschluesse && i < s->abschluesse->len; i++) {
		const SondAbschluss *x = g_ptr_array_index(s->abschluesse, i);

		if (x->jahr == s->jahr_gewaehlt)
			a = x;
	}
	if (a) {
		g_autofree gchar *tag = g_strndup(a->am ? a->am : "", 10);
		g_autofree gchar *am = kal_datum_anzeige(tag);

		text = g_strdup_printf("abgeschlossen am %s von %s", am, a->von ? a->von : "?");
	} else if (s->jahr_gewaehlt <= bis)
		text = g_strdup_printf("abgeschlossen mit %u", bis);
	gtk_label_set_text(GTK_LABEL(s->stand), text ? text : "");
	gtk_button_set_label(GTK_BUTTON(s->btn_abschluss),
			s->jahr_gewaehlt <= bis ? "Abschluss aufheben …" : "Jahr abschließen …");
	gtk_widget_set_sensitive(s->btn_abschluss, s->konten && s->konten->len
			&& (s->jahr_gewaehlt <= bis || s->jahr_gewaehlt < dieses_jahr()));
}

/* vom laufenden Jahr zurück bis zum ältesten, von dem etwas bekannt ist */
static void jahre_fuellen(Seite *s) {
	GtkStringList *jahre = gtk_string_list_new(NULL);
	guint heute = dieses_jahr(), erstes = heute - 1, wahl = 0;

	for (guint i = 0; s->abschluesse && i < s->abschluesse->len; i++)
		erstes = MIN(erstes, ((SondAbschluss*) g_ptr_array_index(s->abschluesse, i))->jahr);
	for (guint i = 0; s->konten && i < s->konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(s->konten, i);

		if (k->anfang_datum && g_ascii_strtoull(k->anfang_datum, NULL, 10) > 2000)
			erstes = MIN(erstes, (guint) g_ascii_strtoull(k->anfang_datum, NULL, 10));
	}
	erstes = MAX(erstes, 2000);
	for (guint j = heute; j >= erstes; j--) {
		g_autofree gchar *text = g_strdup_printf("%u", j);

		if (j == s->jahr_gewaehlt)
			wahl = heute - j;
		gtk_string_list_append(jahre, text);
	}
	s->fuellt = TRUE;
	if (!gtk_drop_down_get_model(GTK_DROP_DOWN(s->jahr))
			|| g_list_model_get_n_items(gtk_drop_down_get_model(GTK_DROP_DOWN(s->jahr)))
					!= g_list_model_get_n_items(G_LIST_MODEL(jahre)))
		gtk_drop_down_set_model(GTK_DROP_DOWN(s->jahr), G_LIST_MODEL(jahre));
	gtk_drop_down_set_selected(GTK_DROP_DOWN(s->jahr), wahl);
	s->fuellt = FALSE;
	s->jahr_gewaehlt = heute - wahl;
	g_object_unref(jahre);
}

static void zeigen(Seite *s) {
	gboolean alle = gtk_check_button_get_active(GTK_CHECK_BUTTON(s->alle));

	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	for (guint i = 0; s->konten && i < s->konten->len; i++) {
		SondKonto *k = g_ptr_array_index(s->konten, i);
		g_autofree gchar *ust = k->ust ? g_strdup_printf("%d %%", k->ust) : g_strdup("");
		g_autofree gchar *anfang = NULL, *name = NULL, *saldo = NULL;
		gboolean geld = sond_konto_ist_geld(k);
		gint64 stand = 0, ende = 0;
		GtkWidget *row = NULL;

		if (k->ausgeblendet && !alle)
			continue;
		const SondAbschluss *basis = sond_abschluss_vor(s->abschluesse, s->jahr_gewaehlt);

		/* der Stand am 1.1. nur bei Konten, deren Saldo vorgetragen wird */
		if (g_strcmp0(k->art, SOND_KONTO_BESTAND) == 0)
			stand = sond_buchung_saldo(k, basis, s->jahr_gewaehlt - 1, s->buchungen);
		ende = sond_buchung_saldo(k, basis, s->jahr_gewaehlt, s->buchungen);
		if (geld || stand)
			anfang = sond_rvg_betrag_text(stand);
		name = k->ausgeblendet ? g_strconcat(k->name, " (ausgeblendet)", NULL) :
				g_strdup(k->name);
		saldo = geld || ende || sond_buchung_bebucht(s->buchungen, k->nummer) ?
				sond_rvg_betrag_text(ende) : g_strdup("");
		const gchar *texte[SPALTEN] = { k->nummer, name, k->finanz ? k->finanz : k->art,
				k->spalte ? k->spalte : "", ust,
				anfang ? anfang : "", saldo };

		row = gtk_list_box_row_new();
		GtkWidget *inhalt = zeile_bauen(s, texte);

		g_object_set_data(G_OBJECT(inhalt), SOND_AUFFRISCHEN_SCHLUESSEL,
				GSIZE_TO_POINTER((gsize) k->id));
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), inhalt);
		g_object_set_data(G_OBJECT(row), "konto", k);
		gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
	}
	abschluss_zeigen(s);
	knoepfe(s);
}

static void laden(Seite *s) {
	GError *error = NULL;

	/* erst die Zeilen, sie zeigen auf die Konten */
	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	g_clear_pointer(&s->konten, g_ptr_array_unref);
	g_clear_pointer(&s->buchungen, g_ptr_array_unref);
	g_clear_pointer(&s->abschluesse, g_ptr_array_unref);
	melden(s, "");
	gtk_widget_set_visible(s->btn_vorschlag, FALSE);
	if (sond_client_login(s->client, NULL)) {
		s->konten = sond_konto_liste(s->client, &error);
		if (s->konten)
			s->abschluesse = sond_abschluss_liste(s->client, s->konten, &error);
		if (s->abschluesse) {
			GPtrArray *auszuege = NULL;
			g_autofree gchar *ab = NULL;

			jahre_fuellen(s);
			/* nur, was seit dem Abschluss davor gebucht ist */
			ab = sond_abschluss_ab(sond_abschluss_vor(s->abschluesse, s->jahr_gewaehlt));
			if (sond_buchung_laden(s->client, ab, FALSE, &s->buchungen, &auszuege, &error))
				g_ptr_array_unref(auszuege);
		}
		/* ohne Buchungen lieber nichts ändern lassen */
		if (!s->buchungen)
			g_clear_pointer(&s->konten, g_ptr_array_unref);
		if (!s->konten && error)
			fehler_melden(s, "Nicht geladen", &error);
	}
	if (s->konten && !s->konten->len)
		melden(s, "Noch kein Konto");
	gtk_widget_set_visible(s->btn_vorschlag, s->konten != NULL);
	zeigen(s);
}

/* fehlende Konten des Vorschlags anlegen; vorhandene Nummern bleiben unberührt */
static void on_vorschlag(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	g_autoptr(GPtrArray) vorschlag = sond_konto_vorschlag();
	GError *error = NULL;

	for (guint i = 0; i < vorschlag->len; i++) {
		SondKonto *k = g_ptr_array_index(vorschlag, i);

		if (!sond_konto_pruefen(k, s->konten, NULL))
			continue;
		if (!sond_konto_speichern(s->client, k, &error)) {
			g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("");
			g_autofree gchar *text = g_strdup_printf("Nach %u Konten abgebrochen: %s", i, grund);

			g_clear_error(&error);
			laden(s);
			melden(s, text);
			gtk_widget_set_visible(s->btn_vorschlag, TRUE);

			return;
		}
	}
	laden(s);
}

/* ---- Fenster für ein Konto ------------------------------------------------------------------ */

typedef struct {
	GtkWidget *seite;       /* mit Referenz */
	GtkWidget *fenster, *nummer, *name, *art, *finanz, *spalte, *ust, *anfang,
			*datum, *ausgeblendet, *status;
	GtkWidget *l_finanz, *l_spalte, *l_anfang, *l_datum;
	GtkWidget *vv, *l_vv;       /* Gruppe der Auslage in der Rechnung */
	gboolean bebucht;
	gint64 id;
} Eintrag;

static const gchar *const ust_texte[] = { "0 %", "7 %", "19 %", NULL };
static const gint ust_saetze[] = { 0, 7, 19 };
static const gchar *const finanz_texte[] = { "nein", SOND_KONTO_BANK, SOND_KONTO_KASSE,
		SOND_KONTO_UMBUCHUNG, NULL };
/* die Aktenkonto-Spalten, die zur Art passen */
static const gchar *const spalten_bestand[] = { "keine", SOND_KONTO_AUSLAGEN,
		SOND_KONTO_FREMDGELD, NULL };
static const gchar *const vv_texte[] = { "Vorb. 7 (ohne Nummer)", "7004 Fahrtkosten",
		"7006 sonstige Reisekosten", NULL };
static const gchar *const vv_werte[] = { NULL, "7004", "7006" };
static void eintrag_free(gpointer data) {
	Eintrag *e = data;

	g_object_unref(e->seite);
	g_free(e);
}

static const gchar* feld_text(GtkWidget *feld) {
	return gtk_editable_get_text(GTK_EDITABLE(feld));
}

static void text_setzen(GtkWidget *feld, const gchar *text) {
	gtk_editable_set_text(GTK_EDITABLE(feld), text ? text : "");
}

static void paar_zeigen(GtkWidget *label, GtkWidget *feld, gboolean an) {
	gtk_widget_set_visible(label, an);
	gtk_widget_set_visible(feld, an);
}

static guint stelle(const gchar *const *liste, const gchar *wert);

static const gchar* art_gewaehlt(Eintrag *e) {
	return sond_konto_arten[gtk_drop_down_get_selected(GTK_DROP_DOWN(e->art))];
}

static const gchar* finanz_gewaehlt(Eintrag *e) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(e->finanz));

	return g_strcmp0(art_gewaehlt(e), SOND_KONTO_BESTAND) == 0 && i ? finanz_texte[i] : NULL;
}

/* nur bei Beständen zu wählen; Erlöse sind immer Honorar */
static const gchar* spalte_gewaehlt(Eintrag *e) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(e->spalte));

	if (g_strcmp0(art_gewaehlt(e), SOND_KONTO_ERLOES) == 0)
		return SOND_KONTO_HONORAR;
	if (!i || g_strcmp0(art_gewaehlt(e), SOND_KONTO_BESTAND) != 0 || finanz_gewaehlt(e))
		return NULL;

	return spalten_bestand[i];
}

/* nur die Felder, die zur Art passen */
static void on_art(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Eintrag *e = user_data;
	const gchar *art = art_gewaehlt(e);
	const gchar *finanz = finanz_gewaehlt(e);
	gboolean bestand = g_strcmp0(art, SOND_KONTO_BESTAND) == 0;
	gboolean stand = bestand && g_strcmp0(finanz, SOND_KONTO_UMBUCHUNG) != 0;
	g_autofree gchar *nummer = g_strstrip(g_strdup(feld_text(e->nummer)));
	gboolean ohne = nummer[0] == '1';

	if (ohne)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->ust), 0);
	gtk_widget_set_sensitive(e->ust, !ohne);
	paar_zeigen(e->l_finanz, e->finanz, bestand);
	paar_zeigen(e->l_spalte, e->spalte, bestand && !finanz);
	paar_zeigen(e->l_vv, e->vv, g_strcmp0(art, SOND_KONTO_AUFWAND) == 0);
	paar_zeigen(e->l_anfang, e->anfang, stand);
	paar_zeigen(e->l_datum, e->datum, stand);
}

/* bei einem neuen Konto folgt die Art der Nummer */
static void art_vorgeben(Eintrag *e) {
	g_autofree gchar *nummer = g_strstrip(g_strdup(feld_text(e->nummer)));

	if (!e->id)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->art),
				stelle(sond_konto_arten, sond_konto_art_vorgabe(nummer)));
	on_art(NULL, NULL, e);
}

static void on_nummer(GtkEditable *feld, gpointer user_data) {
	art_vorgeben(user_data);
}

static SondKonto* eintrag_lesen(Eintrag *e, Seite *s, GError **error) {
	g_autofree gchar *nummer = g_strstrip(g_strdup(feld_text(e->nummer)));
	g_autofree gchar *name = g_strstrip(g_strdup(feld_text(e->name)));
	g_autofree gchar *betrag = g_strstrip(g_strdup(feld_text(e->anfang)));
	SondKonto *k = sond_konto_new(nummer, name, art_gewaehlt(e));
	gboolean minus = betrag[0] == '-';

	k->id = e->id;
	k->finanz = g_strdup(finanz_gewaehlt(e));
	k->spalte = g_strdup(spalte_gewaehlt(e));
	k->ust = ust_saetze[gtk_drop_down_get_selected(GTK_DROP_DOWN(e->ust))];
	k->ausgeblendet = gtk_check_button_get_active(GTK_CHECK_BUTTON(e->ausgeblendet));
	if (g_strcmp0(k->art, SOND_KONTO_AUFWAND) == 0)
		k->vv = g_strdup(vv_werte[gtk_drop_down_get_selected(GTK_DROP_DOWN(e->vv))]);
	if (g_strcmp0(k->art, SOND_KONTO_BESTAND) == 0
			&& g_strcmp0(k->finanz, SOND_KONTO_UMBUCHUNG) != 0) {
		k->anfang_datum = kal_datum_zu_iso(feld_text(e->datum));
		/* mit Vorzeichen wie gebucht */
		if (betrag[minus] && !sond_rvg_betrag_lesen(betrag + minus, &k->anfang)) {
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
					"Der Anfangsbestand ist kein Betrag.");
			sond_konto_free(k);

			return NULL;
		}
		if (minus)
			k->anfang = -k->anfang;
	}
	if (!sond_konto_pruefen(k, s->konten, error))
		g_clear_pointer(&k, sond_konto_free);
	for (guint i = 0; k && s->konten && i < s->konten->len; i++) {
		const SondKonto *alt = g_ptr_array_index(s->konten, i);

		if (alt->id == k->id && e->bebucht
				&& !sond_buchung_konto_aenderbar(alt, k, error))
			g_clear_pointer(&k, sond_konto_free);
	}

	return k;
}

static void on_speichern(GtkButton *button, gpointer user_data) {
	Eintrag *e = user_data;
	Seite *s = g_object_get_data(G_OBJECT(e->seite), "seite");
	GError *error = NULL;
	SondKonto *k = eintrag_lesen(e, s, &error);

	if (!k || !sond_konto_speichern(s->client, k, &error)) {
		g_autofree gchar *grund = error ? (k ? kal_fehlertext(error) :
				g_strdup(error->message)) : g_strdup("Nicht gespeichert");

		gtk_label_set_text(GTK_LABEL(e->status), grund);
		g_clear_error(&error);
		sond_konto_free(k);

		return;
	}
	sond_konto_free(k);
	laden(s);
	gtk_window_destroy(GTK_WINDOW(e->fenster));
}

static void on_abbrechen(GtkButton *button, gpointer fenster) {
	gtk_window_destroy(GTK_WINDOW(fenster));
}

static GtkWidget* zeile(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, nr, 1, 1);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_grid_attach(GTK_GRID(grid), feld, 1, nr, 1, 1);

	return label;
}

static guint stelle(const gchar *const *liste, const gchar *wert) {
	for (guint i = 0; wert && liste[i]; i++)
		if (g_strcmp0(liste[i], wert) == 0)
			return i;

	return 0;
}

static void fenster_zeigen(Seite *s, const SondKonto *alt) {
	g_autofree gchar *gesperrt = NULL;
	Eintrag *e = g_new0(Eintrag, 1);
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *nein = gtk_button_new_with_label("Abbrechen");
	GtkWidget *ja = gtk_button_new_with_label("Ok");
	gint nr = 0;

	e->seite = g_object_ref(s->seite);
	e->id = alt ? alt->id : 0;
	e->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(e->fenster), alt ? "Konto ändern" : "Neues Konto");
	gtk_window_set_default_size(GTK_WINDOW(e->fenster), 420, -1);
	gtk_window_set_transient_for(GTK_WINDOW(e->fenster),
			GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL);
	gtk_window_set_modal(GTK_WINDOW(e->fenster), TRUE);
	g_object_set_data_full(G_OBJECT(e->fenster), "daten", e, eintrag_free);

	e->nummer = gtk_entry_new();
	e->name = gtk_entry_new();
	e->art = gtk_drop_down_new_from_strings(sond_konto_arten);
	e->finanz = gtk_drop_down_new_from_strings(finanz_texte);
	e->spalte = gtk_drop_down_new_from_strings(spalten_bestand);
	e->ust = gtk_drop_down_new_from_strings(ust_texte);
	e->anfang = gtk_entry_new();
	e->vv = gtk_drop_down_new_from_strings(vv_texte);
	e->datum = sond_datum_feld_new();
	e->ausgeblendet = gtk_check_button_new_with_label("nicht mehr anbieten");
	if (alt) {
		GError *error = NULL;

		/* im Zweifel sperren, aber sagen warum */
		if (!sond_buchung_konto_bebucht(s->client, alt->nummer, &e->bebucht, &error)) {
			e->bebucht = TRUE;
			gesperrt = g_strdup_printf("Ob auf dem Konto gebucht ist, ließ sich nicht "
					"abfragen (%s); deshalb sind Felder gesperrt.",
					error ? error->message : "unbekannter Fehler");
			g_clear_error(&error);
		}
	}
	if (alt) {
		text_setzen(e->nummer, alt->nummer);
		text_setzen(e->name, alt->name);
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->art), stelle(sond_konto_arten, alt->art));
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->finanz),
				alt->finanz ? stelle(finanz_texte, alt->finanz) : 0);
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->spalte),
				alt->spalte ? stelle(spalten_bestand, alt->spalte) : 0);
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->ust),
				alt->ust == 19 ? 2 : alt->ust == 7 ? 1 : 0);
		gtk_check_button_set_active(GTK_CHECK_BUTTON(e->ausgeblendet), alt->ausgeblendet);
		gtk_drop_down_set_selected(GTK_DROP_DOWN(e->vv),
				g_strcmp0(alt->vv, "7004") == 0 ? 1 : g_strcmp0(alt->vv, "7006") == 0 ? 2 : 0);
		if (alt->anfang_datum) {
			g_autofree gchar *betrag = sond_rvg_betrag_text(alt->anfang);
			g_autofree gchar *datum = kal_datum_anzeige(alt->anfang_datum);

			text_setzen(e->anfang, betrag);
			text_setzen(e->datum, datum);
		}
	}

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	zeile(grid, nr++, "Nummer", e->nummer);
	zeile(grid, nr++, "Name", e->name);
	zeile(grid, nr++, "Art", e->art);
	e->l_finanz = zeile(grid, nr++, "Finanzkonto", e->finanz);
	e->l_spalte = zeile(grid, nr++, "Im Aktenkonto", e->spalte);
	e->l_vv = zeile(grid, nr++, "Auslage in Rechnung", e->vv);
	zeile(grid, nr++, "USt-Vorschlag", e->ust);
	e->l_anfang = zeile(grid, nr++, "Anfangsbestand €", e->anfang);
	e->l_datum = zeile(grid, nr++, "Stand vom", e->datum);
	zeile(grid, nr++, "Ausblenden", e->ausgeblendet);
	if (alt && e->bebucht) {
		gtk_widget_set_sensitive(e->nummer, FALSE);
		gtk_widget_set_sensitive(e->art, FALSE);
		gtk_widget_set_sensitive(e->finanz, FALSE);
		gtk_widget_set_sensitive(e->spalte, FALSE);
		gtk_widget_set_sensitive(e->anfang, FALSE);
		gtk_widget_set_sensitive(e->datum, FALSE);
	}
	on_art(NULL, NULL, e);
	g_signal_connect(e->finanz, "notify::selected", G_CALLBACK(on_art), e);
	g_signal_connect(e->nummer, "changed", G_CALLBACK(on_nummer), e);
	g_signal_connect(e->art, "notify::selected", G_CALLBACK(on_art), e);

	e->status = gtk_label_new(gesperrt ? gesperrt : "");
	gtk_label_set_xalign(GTK_LABEL(e->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(e->status), TRUE);
	gtk_widget_add_css_class(ja, "suggested-action");
	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(fuss), nein);
	gtk_box_append(GTK_BOX(fuss), ja);
	g_signal_connect(nein, "clicked", G_CALLBACK(on_abbrechen), e->fenster);
	g_signal_connect(ja, "clicked", G_CALLBACK(on_speichern), e);
	gtk_box_append(GTK_BOX(box), grid);
	gtk_box_append(GTK_BOX(box), e->status);
	gtk_box_append(GTK_BOX(box), fuss);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_window_set_child(GTK_WINDOW(e->fenster), box);
	gtk_window_set_default_widget(GTK_WINDOW(e->fenster), ja);
	gtk_window_present(GTK_WINDOW(e->fenster));
}

/* ---- Seite ---------------------------------------------------------------------------------- */

static void on_neu(GtkButton *button, gpointer user_data) {
	fenster_zeigen(user_data, NULL);
}

static void on_aendern(GtkButton *button, gpointer user_data) {
	SondKonto *k = gewaehlt(user_data);

	if (k)
		fenster_zeigen(user_data, k);
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	on_aendern(NULL, user_data);
}

typedef struct {
	GtkWidget *seite;       /* mit Referenz */
	gint64 id;
} Loeschen;

static void on_loeschen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Loeschen *l = user_data;
	Seite *s = g_object_get_data(G_OBJECT(l->seite), "seite");

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0) {
		GError *error = NULL;

		if (sond_konto_loeschen(s->client, l->id, &error))
			laden(s);
		else
			fehler_melden(s, "Nicht gelöscht", &error);
	}
	g_object_unref(l->seite);
	g_free(l);
}

static void on_loeschen(GtkButton *button, gpointer user_data) {
	static const char *const wahl[] = { "Löschen", "Abbrechen", NULL };
	Seite *s = user_data;
	SondKonto *k = gewaehlt(s);
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkAlertDialog *dialog = NULL;
	Loeschen *l = NULL;
	g_autofree gchar *detail = NULL;

	if (!k)
		return;
	{
		gboolean bebucht = FALSE;
		GError *error = NULL;

		if (!sond_buchung_konto_bebucht(s->client, k->nummer, &bebucht, &error)) {
			fehler_melden(s, "Nicht gelöscht", &error);

			return;
		}
		if (bebucht) {
			melden(s, "Auf das Konto ist gebucht; es lässt sich nur ausblenden.");

			return;
		}
	}
	detail = g_strdup_printf("%s %s", k->nummer, k->name);
	l = g_new0(Loeschen, 1);
	l->seite = g_object_ref(s->seite);
	l->id = k->id;
	dialog = gtk_alert_dialog_new("Konto löschen?");
	gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_loeschen_antwort, l);
	g_object_unref(dialog);
}

typedef struct {
	GtkWidget *seite;       /* mit Referenz */
	guint jahr;
	gboolean aufheben;
} Abschliessen;

static void on_abschluss_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Abschliessen *a = user_data;
	Seite *s = g_object_get_data(G_OBJECT(a->seite), "seite");

	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 0) {
		GError *error = NULL;
		gboolean ok = a->aufheben ? sond_abschluss_aufheben(s->client, a->jahr, &error) :
				sond_abschluss_speichern(s->client, a->jahr, &error);

		/* auch nach einem Abbruch kann sich etwas geändert haben */
		laden(s);
		if (!ok)
			fehler_melden(s, a->aufheben ? "Nicht aufgehoben" : "Nicht abgeschlossen", &error);
	}
	g_object_unref(a->seite);
	g_free(a);
}

/* "2022" oder "die Jahre 2022 bis 2026" */
static gchar* jahre_text(guint von, guint bis) {
	return von < bis ? g_strdup_printf("die Jahre %u bis %u", von, bis) :
			g_strdup_printf("das Jahr %u", bis);
}

static void on_abschluss(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	GtkRoot *root = gtk_widget_get_root(s->seite);
	Abschliessen *a = g_new0(Abschliessen, 1);
	const char *wahl[] = { NULL, "Abbrechen", NULL };
	GtkAlertDialog *dialog = NULL;
	guint bis = sond_abschluss_bis(s->abschluesse);
	g_autofree gchar *jahre = NULL, *detail = NULL;

	a->seite = g_object_ref(s->seite);
	a->jahr = s->jahr_gewaehlt;
	a->aufheben = a->jahr <= bis;
	wahl[0] = a->aufheben ? "Aufheben" : "Abschließen";
	dialog = a->aufheben ? gtk_alert_dialog_new("Abschluss %u aufheben?", a->jahr) :
			gtk_alert_dialog_new("Jahr %u abschließen?", a->jahr);
	if (a->aufheben) {
		jahre = jahre_text(a->jahr, bis);
		detail = g_strdup_printf("Damit werden %s wieder geöffnet. Die Buchungen bleiben "
				"unberührt.", jahre);
	} else {
		/* ohne früheren Abschluss ist alles geladen, auch die ältesten Buchungen */
		jahre = jahre_text(sond_abschluss_erstes(s->abschluesse, s->konten, s->buchungen,
				a->jahr), a->jahr);
		detail = g_strdup_printf("Abgeschlossen werden %s. Die Salden werden festgehalten; bis "
				"zum 31.12.%u kann dann weder gebucht noch berichtigt werden.", jahre, a->jahr);
	}
	gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_abschluss_antwort, a);
	g_object_unref(dialog);
}

static void nachladen(gpointer user_data) {
	GtkWidget *seite = user_data;

	laden(g_object_get_data(G_OBJECT(seite), "seite"));
	g_object_unref(seite);
}

static void on_jahr(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Seite *s = user_data;
	guint jahr = dieses_jahr() - gtk_drop_down_get_selected(GTK_DROP_DOWN(s->jahr));

	/* die Meldung kommt auch nachträglich, wenn nur die Liste neu gefüllt wurde */
	if (s->fuellt || jahr == s->jahr_gewaehlt)
		return;
	s->jahr_gewaehlt = jahr;
	/* erst danach: das Laden kann die Liste ersetzen, aus der gerade gewählt wird */
	g_idle_add_once(nachladen, g_object_ref(s->seite));
}

static void on_auswahl(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) != NULL)
		knoepfe(user_data);
}

static void on_alle(GtkCheckButton *haken, gpointer user_data) {
	zeigen(user_data);
}

static void auffrischen(gpointer user_data) {
	laden(user_data);
}

static void on_map(GtkWidget *widget, gpointer user_data) {
	laden(user_data);
}

static GtkWidget* knopf(Seite *s, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *b = gtk_button_new_with_label(text);

	g_signal_connect(b, "clicked", cb, s);
	gtk_box_append(GTK_BOX(leiste), b);

	return b;
}

GtkWidget* sond_konten_seite_new(SondClient *client) {
	static const gchar *const koepfe[SPALTEN] = { "Nummer", "Name", "Art", "Aktenkonto", "USt",
			"Stand 1.1. €", "Saldo €" };
	Seite *s = g_new0(Seite, 1);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *kopf = NULL;

	s->client = g_object_ref(client);
	for (guint i = 0; i < SPALTEN - 1; i++)
		s->spalten[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	s->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

	/* oben, was Neues anlegt; unten, was die markierte Zeile betrifft */
	s->jahr_gewaehlt = dieses_jahr();
	gtk_box_append(GTK_BOX(leiste), gtk_label_new("Jahr"));
	s->jahr = gtk_drop_down_new(NULL, NULL);
	g_signal_connect(s->jahr, "notify::selected", G_CALLBACK(on_jahr), s);
	gtk_box_append(GTK_BOX(leiste), s->jahr);
	s->stand = gtk_label_new("");
	gtk_widget_add_css_class(s->stand, "dim-label");
	s->btn_neu = knopf(s, leiste, "Neu …", G_CALLBACK(on_neu));
	s->btn_vorschlag = knopf(s, leiste, "Vorschlag SKR03 anlegen",
			G_CALLBACK(on_vorschlag));
	s->alle = gtk_check_button_new_with_label("auch ausgeblendete");
	g_signal_connect(s->alle, "toggled", G_CALLBACK(on_alle), s);
	gtk_box_append(GTK_BOX(leiste), s->alle);
	s->btn_abschluss = knopf(s, leiste, "Jahr abschließen …", G_CALLBACK(on_abschluss));
	gtk_box_append(GTK_BOX(leiste), s->stand);
	s->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(s->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), s->hinweis);
	gtk_box_append(GTK_BOX(s->seite), leiste);

	kopf = zeile_bauen(s, koepfe);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(s->seite), kopf);

	s->liste = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
	g_signal_connect(s->liste, "row-selected", G_CALLBACK(on_auswahl), s);
	g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_aktiviert), s);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(s->seite), scroll);

	s->btn_aendern = knopf(s, fuss, "Ändern …", G_CALLBACK(on_aendern));
	s->btn_loeschen = knopf(s, fuss, "Löschen …", G_CALLBACK(on_loeschen));
	gtk_box_append(GTK_BOX(s->seite), fuss);

	gtk_widget_set_margin_start(s->seite, 12);
	gtk_widget_set_margin_end(s->seite, 12);
	gtk_widget_set_margin_top(s->seite, 8);
	gtk_widget_set_margin_bottom(s->seite, 8);
	g_object_set_data_full(G_OBJECT(s->seite), "seite", s, seite_free);
	g_signal_connect(s->seite, "map", G_CALLBACK(on_map), s);
	knoepfe(s);
	s->auffrischen = sond_auffrischen_new(client, s->seite, NULL, s->liste, NULL, auffrischen, s);

	return s->seite;
}
