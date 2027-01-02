/*
 sond (sond_vormerkung_seite.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_vormerkung_seite.h"

#include <string.h>

#include "../../../gtk4/sond_datum_feld.h"
#include "../../sond_client_auffrischen.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_rvg.h"
#include "sond_uhr.h"
#include "sond_vormerkung_server.h"

#define SPALTEN 6

typedef struct {
	SondClient *client;
	GtkWidget *satz;        /* Stundensatz der Akte */
	GtkWidget *sb_box;      /* Haken der Sachbearbeiter der Akte */
	GtkWidget *seite, *liste, *hinweis;
	GtkWidget *ausblenden;
	GtkWidget *btn_neu, *btn_uhr, *btn_aendern, *btn_loeschen;
	GtkSizeGroup *spalten[SPALTEN - 1];
	gint64 akte_id;
	gboolean aenderbar;
	SondAuffrischen *auffrischen;
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	for (guint i = 0; i < SPALTEN - 1; i++)
		g_object_unref(s->spalten[i]);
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

		gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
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

static SondVormerkung* gewaehlt(Seite *s) {
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(s->liste));

	return row ? g_object_get_data(G_OBJECT(row), "vormerkung") : NULL;
}

static void knoepfe(Seite *s) {
	SondVormerkung *v = gewaehlt(s);
	/* Abgerechnetes bleibt, wie es in der Rechnung steht */
	gboolean da = s->aenderbar && v && !v->rechnung && !v->aus_journal;

	gtk_widget_set_sensitive(s->btn_neu, s->aenderbar);
	gtk_widget_set_sensitive(s->btn_uhr, s->aenderbar);
	/* was aus dem Journal kommt, wird nicht geändert */
	gtk_widget_set_sensitive(s->btn_aendern, da
			&& g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) != 0);
	gtk_widget_set_sensitive(s->btn_loeschen, da);
}

static void laden(Seite *s) {
	GError *error = NULL;
	GPtrArray *liste = NULL;
	gint minuten = 0;

	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	melden(s, "");
	if (s->akte_id <= 0 || !sond_client_login(s->client, NULL)) {
		knoepfe(s);

		return;
	}
	liste = sond_vormerkung_liste(s->client, s->akte_id, &error);
	if (!liste) {
		if (error)
			fehler_melden(s, "Nicht geladen", &error);
		knoepfe(s);

		return;
	}
	g_ptr_array_set_free_func(liste, NULL);   /* gehören dann den Zeilen */
	for (guint i = 0; i < liste->len; i++) {
		SondVormerkung *v = g_ptr_array_index(liste, i);

		if (v->rechnung && gtk_check_button_get_active(GTK_CHECK_BUTTON(s->ausblenden))) {
			sond_vormerkung_free(v);
			continue;
		}
		g_autofree gchar *datum = v->datum ? kal_datum_anzeige(v->datum) : NULL;
		g_autofree gchar *angabe = sond_vormerkung_angabe(v);
		const gchar *texte[SPALTEN] = { datum ? datum : "", v->bearbeiter ? v->bearbeiter : "",
				v->art ? v->art : "", angabe,
				v->rechnung ? v->rechnung : "",
				v->text ? v->text : "" };
		GtkWidget *row = gtk_list_box_row_new();

		GtkWidget *inhalt = zeile_bauen(s, texte);

		g_object_set_data(G_OBJECT(inhalt), SOND_AUFFRISCHEN_SCHLUESSEL,
				GSIZE_TO_POINTER((gsize) v->id));
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), inhalt);
		if (v->grau)
			gtk_widget_add_css_class(row, "dim-label");
		g_object_set_data_full(G_OBJECT(row), "vormerkung", v,
				(GDestroyNotify) sond_vormerkung_free);
		gtk_list_box_append(GTK_LIST_BOX(s->liste), row);
		if (!v->rechnung && g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0)
			minuten += MAX(sond_vormerkung_minuten(v), 0);
	}
	if (!liste->len)
		melden(s, "Noch kein Posten");
	else if (minuten) {
		g_autofree gchar *summe = g_strdup_printf("Offene Zeit: %d:%02d Std.", minuten / 60,
				minuten % 60);

		melden(s, summe);
	}
	g_ptr_array_unref(liste);
	knoepfe(s);
}

/* ---- Fenster für einen Eintrag -------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	gint64 akte_id;
	SondVormerkungFertig fertig;
	gpointer data;
	GDestroyNotify data_free;
	GtkWidget *fenster, *art, *datum, *bearbeiter, *von, *bis, *satz, *menge, *stufe,
			*text, *status;
	GtkWidget *l_von, *l_bis, *l_satz, *l_menge, *l_stufe;
	gint64 id;
} Eintrag;

static void eintrag_free(gpointer data) {
	Eintrag *e = data;

	if (e->data_free)
		e->data_free(e->data);
	g_object_unref(e->client);
	g_free(e);
}

static const gchar* dd_text(GtkWidget *dd) {
	GtkStringObject *o = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(dd));

	return o ? gtk_string_object_get_string(o) : NULL;
}

static const gchar* feld_text(GtkWidget *feld) {
	return gtk_editable_get_text(GTK_EDITABLE(feld));
}

static void paar_zeigen(GtkWidget *label, GtkWidget *feld, gboolean an) {
	gtk_widget_set_visible(label, an);
	gtk_widget_set_visible(feld, an);
}

/* nur die Felder, die zur Art gehören */
static void on_art(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Eintrag *e = user_data;
	const gchar *art = dd_text(e->art);
	gboolean zeit = g_strcmp0(art, SOND_VORMERKUNG_ZEIT) == 0;
	gboolean km = g_strcmp0(art, SOND_VORMERKUNG_KILOMETER) == 0;
	gboolean kopien = g_strcmp0(art, SOND_VORMERKUNG_KOPIEN) == 0;

	paar_zeigen(e->l_von, e->von, zeit);
	paar_zeigen(e->l_bis, e->bis, zeit);
	paar_zeigen(e->l_satz, e->satz, zeit);
	paar_zeigen(e->l_menge, e->menge, km || kopien);
	paar_zeigen(e->l_stufe, e->stufe, g_strcmp0(art, SOND_VORMERKUNG_ABWESENHEIT) == 0);
	gtk_label_set_text(GTK_LABEL(e->l_menge), kopien ? "Seiten" : "Kilometer");
}

static SondVormerkung* eintrag_lesen(Eintrag *e, GError **error) {
	SondVormerkung *v = sond_vormerkung_new(dd_text(e->art));
	const gchar *menge = feld_text(e->menge);
	gchar *ende = NULL;

	v->id = e->id;
	v->datum = kal_datum_zu_iso(feld_text(e->datum));
	v->bearbeiter = g_strdup(dd_text(e->bearbeiter));
	v->text = g_strstrip(g_strdup(feld_text(e->text)));
	v->von = kal_zeit_zu_text(feld_text(e->von));
	v->bis = kal_zeit_zu_text(feld_text(e->bis));
	if (!sond_rvg_betrag_lesen(feld_text(e->satz), &v->satz))
		v->satz = 0;
	if (g_strcmp0(v->art, SOND_VORMERKUNG_ABWESENHEIT) == 0)
		v->menge = gtk_drop_down_get_selected(GTK_DROP_DOWN(e->stufe)) + 1;
	else {
		v->menge = g_ascii_strtoll(menge, &ende, 10);
		if (*ende)
			v->menge = 0;
	}
	if (!sond_vormerkung_pruefen(v, error))
		g_clear_pointer(&v, sond_vormerkung_free);

	return v;
}

static void on_speichern(GtkButton *button, gpointer user_data) {
	Eintrag *e = user_data;
	GError *error = NULL;
	SondVormerkung *v = eintrag_lesen(e, &error);

	if (!v || !sond_vormerkung_speichern(e->client, e->akte_id, v, &error)) {
		g_autofree gchar *grund = error ? (v ? kal_fehlertext(error) :
				g_strdup(error->message)) : g_strdup("Nicht gespeichert");

		gtk_label_set_text(GTK_LABEL(e->status), grund);
		g_clear_error(&error);
		sond_vormerkung_free(v);

		return;
	}
	sond_vormerkung_free(v);
	if (e->fertig)
		e->fertig(e->data);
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

static void text_setzen(GtkWidget *feld, const gchar *text) {
	gtk_editable_set_text(GTK_EDITABLE(feld), text ? text : "");
}

/* der Sachbearbeiter der Akte; bei mehreren der Angemeldete, sonst der erste; NULL ohne */
static const gchar* akte_sb(GtkWidget *sb_box, const gchar *eigenes) {
	const gchar *erster = NULL;

	for (GtkWidget *kind = gtk_widget_get_first_child(sb_box); kind;
			kind = gtk_widget_get_next_sibling(kind)) {
		const gchar *kuerzel = NULL;

		if (!GTK_IS_CHECK_BUTTON(kind) || !gtk_check_button_get_active(GTK_CHECK_BUTTON(kind)))
			continue;
		kuerzel = gtk_check_button_get_label(GTK_CHECK_BUTTON(kind));
		if (g_strcmp0(kuerzel, eigenes) == 0)
			return kuerzel;
		if (!erster)
			erster = kuerzel;
	}

	return erster;
}

/* die Kürzel; vorgewählt @wahl, sonst der Sachbearbeiter der Akte, sonst das eigene */
static GtkWidget* bearbeiter_liste(SondClient *client, GtkWidget *sb_box, const gchar *wahl) {
	gchar *eigenes = NULL;
	GPtrArray *kuerzel = kal_sb_kuerzel_laden(client, &eigenes);
	const gchar *sb = sb_box ? akte_sb(sb_box, eigenes) : NULL;
	const gchar *gesucht = wahl ? wahl : sb ? sb : eigenes;
	GtkStringList *liste = gtk_string_list_new(NULL);
	guint nr = GTK_INVALID_LIST_POSITION;
	GtkWidget *dd = NULL;

	for (guint i = 0; kuerzel && i < kuerzel->len; i++) {
		gtk_string_list_append(liste, g_ptr_array_index(kuerzel, i));
		if (g_strcmp0(g_ptr_array_index(kuerzel, i), gesucht) == 0)
			nr = i;
	}
	if (nr == GTK_INVALID_LIST_POSITION && gesucht) {
		gtk_string_list_append(liste, gesucht);
		nr = g_list_model_get_n_items(G_LIST_MODEL(liste)) - 1;
	}
	dd = gtk_drop_down_new(G_LIST_MODEL(liste), NULL);
	if (nr != GTK_INVALID_LIST_POSITION)
		gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), nr);
	if (kuerzel)
		g_ptr_array_unref(kuerzel);
	g_free(eigenes);

	return dd;
}

static void eintrag_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		const SondVormerkung *alt, const gchar *satz_vorschlag, GtkWidget *sb_box,
		SondVormerkungFertig fertig, gpointer data, GDestroyNotify data_free, const gchar *hinweis) {
	Eintrag *e = g_new0(Eintrag, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *nein = gtk_button_new_with_label("Abbrechen");
	GtkWidget *ja = gtk_button_new_with_label("Ok");
	g_autofree gchar *heute = kal_heute_iso();
	g_autofree gchar *datum = kal_datum_anzeige(alt ? alt->datum : heute);
	guint nr = 0;

	e->client = g_object_ref(client);
	e->akte_id = akte_id;
	e->fertig = fertig;
	e->data = data;
	e->data_free = data_free;
	e->id = alt ? alt->id : 0;
	e->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(e->fenster), alt && alt->laeuft ? "Uhr stoppen" :
			alt ? "Posten ändern" : "Neuer Posten");
	gtk_window_set_default_size(GTK_WINDOW(e->fenster), 420, -1);
	gtk_window_set_transient_for(GTK_WINDOW(e->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(e->fenster), TRUE);
	g_object_set_data_full(G_OBJECT(e->fenster), "daten", e, eintrag_free);

	e->art = gtk_drop_down_new_from_strings(sond_vormerkung_arten);
	for (guint i = 0; alt && sond_vormerkung_arten[i]; i++)
		if (g_strcmp0(alt->art, sond_vormerkung_arten[i]) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(e->art), i);
	gtk_widget_set_sensitive(e->art, !alt);
	e->datum = sond_datum_feld_new();
	text_setzen(e->datum, datum);
	e->bearbeiter = bearbeiter_liste(client, sb_box, alt ? alt->bearbeiter : NULL);
	e->von = gtk_entry_new();
	e->bis = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(e->von), "09:00");
	gtk_entry_set_placeholder_text(GTK_ENTRY(e->bis), "10:15");
	e->satz = gtk_entry_new();
	e->menge = gtk_entry_new();
	e->stufe = gtk_drop_down_new_from_strings(sond_vormerkung_stufen);
	e->text = gtk_entry_new();
	if (alt) {
		text_setzen(e->von, alt->von);
		text_setzen(e->bis, alt->bis);
		if (alt->laeuft) {
			g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
			g_autofree gchar *uhrzeit = g_date_time_format(jetzt, "%H:%M");
			g_autofree gchar *ende = sond_vormerkung_ende(alt, heute, uhrzeit);

			text_setzen(e->bis, ende);
		}
		text_setzen(e->text, alt->text);
		if (alt->satz) {
			g_autofree gchar *t = sond_rvg_betrag_text(alt->satz);

			text_setzen(e->satz, t);
		}
		if (g_strcmp0(alt->art, SOND_VORMERKUNG_ABWESENHEIT) == 0) {
			if (alt->menge >= 1 && alt->menge <= 3)
				gtk_drop_down_set_selected(GTK_DROP_DOWN(e->stufe), alt->menge - 1);
		} else if (alt->menge) {
			g_autofree gchar *t = g_strdup_printf("%" G_GINT64_FORMAT, alt->menge);

			text_setzen(e->menge, t);
		}
	} else
		text_setzen(e->satz, satz_vorschlag);

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	zeile(grid, nr++, "Art", e->art);
	zeile(grid, nr++, "Datum", e->datum);
	zeile(grid, nr++, "Bearbeiter", e->bearbeiter);
	e->l_von = zeile(grid, nr++, "Von", e->von);
	e->l_bis = zeile(grid, nr++, "Bis", e->bis);
	e->l_satz = zeile(grid, nr++, "Stundensatz €", e->satz);
	e->l_menge = zeile(grid, nr++, "Kilometer", e->menge);
	e->l_stufe = zeile(grid, nr++, "Dauer", e->stufe);
	zeile(grid, nr++, "Text", e->text);
	on_art(NULL, NULL, e);
	g_signal_connect(e->art, "notify::selected", G_CALLBACK(on_art), e);

	e->status = gtk_label_new(hinweis ? hinweis : "");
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
	/* beim Stoppen fehlt meist nur noch der Text */
	if (alt && alt->laeuft)
		gtk_widget_grab_focus(e->text);
}

void sond_vormerkung_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		const SondVormerkung *v, const gchar *hinweis, SondVormerkungFertig fertig,
		gpointer data, GDestroyNotify data_free) {
	eintrag_fenster(parent, client, akte_id, v, NULL, NULL, fertig, data, data_free, hinweis);
}

static void seite_neu_laden(gpointer seite) {
	laden(g_object_get_data(seite, "seite"));
}

static void fenster_zeigen(Seite *s, const SondVormerkung *alt) {
	GtkRoot *root = gtk_widget_get_root(s->seite);

	eintrag_fenster(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, s->client, s->akte_id, alt,
			feld_text(s->satz), s->sb_box, seite_neu_laden, g_object_ref(s->seite),
			g_object_unref, NULL);
}

static void on_uhr(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	GtkRoot *root = gtk_widget_get_root(s->seite);

	sond_uhr_starten(s->client, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, s->akte_id,
			feld_text(s->satz), seite_neu_laden, g_object_ref(s->seite),
			g_object_unref);
}

/* ---- Seite ---------------------------------------------------------------------------------- */

static void on_neu(GtkButton *button, gpointer user_data) {
	fenster_zeigen(user_data, NULL);
}

static void on_aendern(GtkButton *button, gpointer user_data) {
	SondVormerkung *v = gewaehlt(user_data);

	if (v)
		fenster_zeigen(user_data, v);
}

static void on_aktiviert(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	Seite *s = user_data;

	SondVormerkung *v = gewaehlt(s);

	if (s->aenderbar && v && !v->rechnung && !v->aus_journal
			&& g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) != 0)
		on_aendern(NULL, s);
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

		if (sond_vormerkung_loeschen(s->client, l->id, &error))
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
	SondVormerkung *v = gewaehlt(s);
	GtkRoot *root = gtk_widget_get_root(s->seite);
	GtkAlertDialog *dialog = NULL;
	Loeschen *l = NULL;
	g_autofree gchar *datum = NULL, *angabe = NULL, *detail = NULL;

	if (!v)
		return;
	datum = v->datum ? kal_datum_anzeige(v->datum) : g_strdup("");
	angabe = sond_vormerkung_angabe(v);
	detail = g_strdup_printf("%s, %s: %s", datum, v->art ? v->art : "", angabe);
	l = g_new0(Loeschen, 1);
	l->seite = g_object_ref(s->seite);
	l->id = v->id;
	dialog = gtk_alert_dialog_new("Posten aus dem Kostenblatt löschen?");
	gtk_alert_dialog_set_detail(dialog, detail);
	gtk_alert_dialog_set_buttons(dialog, wahl);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_set_cancel_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, NULL,
			on_loeschen_antwort, l);
	g_object_unref(dialog);
}

static void on_auswahl(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	/* beim Schließen meldet die Liste noch eine Änderung, die Knöpfe sind dann schon weg */
	if (gtk_widget_get_root(GTK_WIDGET(liste)) != NULL)
		knoepfe(user_data);
}

/* jedes Mal neu laden: abgerechnet wird auf einer anderen Seite */
static void on_map(GtkWidget *widget, gpointer user_data) {
	Seite *s = user_data;

	laden(s);
}

static void on_ausblenden(GtkCheckButton *haken, gpointer user_data) {
	laden(user_data);
}

static GtkWidget* knopf(Seite *s, GtkWidget *leiste, const gchar *text, GCallback cb) {
	GtkWidget *b = gtk_button_new_with_label(text);

	g_signal_connect(b, "clicked", cb, s);
	gtk_box_append(GTK_BOX(leiste), b);

	return b;
}

/* auch ein Stopp über die Titelleiste oder von anderswo */
static void auffrischen(gpointer user_data) {
	laden(user_data);
}

GtkWidget* sond_vormerkung_seite_new(SondClient *client, GtkWidget *satz, GtkWidget *sb_box) {
	static const gchar *const koepfe[SPALTEN] = { "Datum", "Bearbeiter", "Art", "Angabe", "Abgerechnet", "Text" };
	Seite *s = g_new0(Seite, 1);
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *kopf = NULL;

	s->client = g_object_ref(client);
	s->satz = satz;
	s->sb_box = sb_box;
	for (guint i = 0; i < SPALTEN - 1; i++)
		s->spalten[i] = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	s->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

	/* oben, was Neues anlegt; unten, was die markierte Zeile betrifft */
	s->btn_neu = knopf(s, leiste, "Neu …", G_CALLBACK(on_neu));
	s->btn_uhr = knopf(s, leiste, "Uhr starten", G_CALLBACK(on_uhr));
	s->hinweis = gtk_label_new("");
	gtk_widget_add_css_class(s->hinweis, "dim-label");
	gtk_box_append(GTK_BOX(leiste), s->hinweis);
	s->ausblenden = gtk_check_button_new_with_label("Abgerechnete ausblenden");
	gtk_widget_set_hexpand(s->ausblenden, TRUE);
	gtk_widget_set_halign(s->ausblenden, GTK_ALIGN_END);
	g_signal_connect(s->ausblenden, "toggled", G_CALLBACK(on_ausblenden), s);
	gtk_box_append(GTK_BOX(leiste), s->ausblenden);
	gtk_box_append(GTK_BOX(s->seite), leiste);

	kopf = zeile_bauen(s, koepfe);
	gtk_widget_add_css_class(kopf, "dim-label");
	gtk_box_append(GTK_BOX(s->seite), kopf);

	s->liste = gtk_list_box_new();
	g_signal_connect(s->liste, "row-selected", G_CALLBACK(on_auswahl), s);
	g_signal_connect(s->liste, "row-activated", G_CALLBACK(on_aktiviert), s);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(s->liste), FALSE);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 180);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), s->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(s->seite), scroll);

	gtk_box_append(GTK_BOX(fuss), gtk_label_new("Markiert:"));
	s->btn_aendern = knopf(s, fuss, "Ändern …", G_CALLBACK(on_aendern));
	s->btn_loeschen = knopf(s, fuss, "Löschen …", G_CALLBACK(on_loeschen));
	gtk_box_append(GTK_BOX(s->seite), fuss);

	g_signal_connect(s->seite, "map", G_CALLBACK(on_map), s);
	g_object_set_data_full(G_OBJECT(s->seite), "seite", s, seite_free);
	knoepfe(s);
	s->auffrischen = sond_auffrischen_new(client, s->seite, NULL, s->liste, NULL, auffrischen, s);

	return s->seite;
}

void sond_vormerkung_seite_laden(GtkWidget *seite, gint64 akte_id) {
	Seite *s = g_object_get_data(G_OBJECT(seite), "seite");

	s->akte_id = akte_id;
	gtk_list_box_remove_all(GTK_LIST_BOX(s->liste));
	melden(s, "");
	if (gtk_widget_get_mapped(seite))
		laden(s);
	else
		knoepfe(s);
}

void sond_vormerkung_seite_set_aenderbar(GtkWidget *seite, gboolean aenderbar) {
	Seite *s = g_object_get_data(G_OBJECT(seite), "seite");

	s->aenderbar = aenderbar;
	knoepfe(s);
}
