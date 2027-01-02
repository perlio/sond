/*
 sond (sond_rvg_fenster.c) - Akten, Beweisstücke, Unterlagen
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

/*
 * Links die Eingaben (Angelegenheiten mit ihren Positionen), rechts die laufend berechnete
 * Abrechnung. Das Modell ist SondRvgAbrechnung: Eingaben schreiben direkt hinein und lösen nur die
 * Neuberechnung aus; die Eingabeseite wird nur bei Zugang und Wegfall neu aufgebaut.
 */

#include "sond_rvg_fenster.h"

#include <string.h>

#include "sond_rvg.h"
#include "sond_rvg_datei.h"
#include "sond_rvg_nummer.h"
#include "sond_rvg_rechnung.h"
#include "../schriftverkehr/sond_dokument.h"
#include "sond_rvg_konto_server.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_rvg_kostenblatt.h"
#include "../../../gtk4/sond_datum_feld.h"

typedef struct {
	SondRvgAbrechnung *abr;
	GtkWindow *fenster;
	GtkWidget *eingaben;        /* Box der Angelegenheiten */
	GtkWidget *ergebnis;        /* Box der Abrechnung */
	GHashTable *ungueltig;      /* Felder mit unlesbarer Eingabe */
	GHashTable *abgewaehlt;     /* Positionen, deren Vorschlag der Nutzer entfernt hat */
	gboolean verwerfen;         /* Schließen ist bestätigt */
	guint32 angelegt;           /* Datum der Aktenanlage */
	SondClient *client;
	gint64 akte_id;
	gchar *akte;
	GPtrArray *wertfelder;      /* Felder Gegenstandswert, zeigen den Vorschlag */
	GtkSizeGroup *spalte_werte; /* Spalten der Positionszeilen */
	GtkSizeGroup *spalte_ag;
	GtkSizeGroup *spalte_anrechnung;
	GtkWidget *ust;
	GtkWidget *nachweis;
	GtkWidget *vorschuss;
	gchar *empfaenger, *zeitraum; /* aus einer geladenen Eingabedatei */
} Fenster;

typedef enum {
	FELD_TEXT,
	FELD_PFLICHTTEXT,           /* leer bleibt "", nicht NULL */
	FELD_BETRAG,
	FELD_SATZ,
	FELD_ZAHL,
	FELD_DATUM,
	FELD_JAHR
} FeldArt;

typedef struct {
	Fenster *f;
	FeldArt art;
	gpointer ziel;              /* gchar*, gint64, gint, guint bzw. guint32 */
} Bindung;

static void berechnen(Fenster *f);
static void eingaben_aufbauen(Fenster *f);

/* ---------------------------------------------------------------------------------------- */
/* Felder                                                                                   */

static void on_feld_geaendert(GtkEditable *editable, gpointer user_data) {
	Bindung *b = user_data;
	const gchar *text = gtk_editable_get_text(editable);
	gboolean ok = TRUE;

	switch (b->art) {
	case FELD_TEXT:
		g_free(*(gchar**) b->ziel);
		*(gchar**) b->ziel = text[0] ? g_strdup(text) : NULL;
		break;
	case FELD_PFLICHTTEXT:
		g_free(*(gchar**) b->ziel);
		*(gchar**) b->ziel = g_strdup(text);
		break;
	case FELD_BETRAG: {
		gint64 cent = 0;

		ok = sond_rvg_betrag_lesen(text, &cent);
		*(gint64*) b->ziel = ok ? cent : 0;
		break;
	}
	case FELD_SATZ:
		ok = sond_rvg_satz_lesen(text, b->ziel);
		break;
	case FELD_ZAHL:
	case FELD_JAHR: {
		guint64 zahl = 0;

		ok = !text[0] || g_ascii_string_to_unsigned(text, 10, 0, 1000000, &zahl, NULL);
		if (b->art == FELD_ZAHL)
			*(guint*) b->ziel = (guint) zahl;
		else
			*(gint*) b->ziel = (gint) zahl;
		break;
	}
	case FELD_DATUM: {
		GDate datum;

		g_date_clear(&datum, 1);
		ok = !text[0] || sond_datum_feld_parse(text, &datum);
		*(guint32*) b->ziel = text[0] && ok ?
				g_date_get_year(&datum) * 10000 + g_date_get_month(&datum) * 100
				+ g_date_get_day(&datum) : 0;
		break;
	}
	}

	if (ok) {
		g_hash_table_remove(b->f->ungueltig, editable);
		gtk_widget_remove_css_class(GTK_WIDGET(editable), "error");
	} else {
		g_hash_table_add(b->f->ungueltig, editable);
		gtk_widget_add_css_class(GTK_WIDGET(editable), "error");
	}

	berechnen(b->f);
}

static gchar* feld_text(FeldArt art, gconstpointer ziel) {
	switch (art) {
	case FELD_TEXT:
	case FELD_PFLICHTTEXT:
		return g_strdup(*(gchar* const*) ziel);
	case FELD_BETRAG:
		return *(const gint64*) ziel ? sond_rvg_betrag_text(*(const gint64*) ziel) : NULL;
	case FELD_SATZ:
		return *(const gint*) ziel ? sond_rvg_satz_text(*(const gint*) ziel) : NULL;
	case FELD_ZAHL:
		return *(const guint*) ziel ? g_strdup_printf("%u", *(const guint*) ziel) : NULL;
	case FELD_JAHR:
		return *(const gint*) ziel ? g_strdup_printf("%d", *(const gint*) ziel) : NULL;
	case FELD_DATUM: {
		guint32 d = *(const guint32*) ziel;

		return d ? g_strdup_printf("%02u.%02u.%04u", d % 100, d / 100 % 100, d / 10000) : NULL;
	}
	}

	return NULL;
}

/* an eine Box oder FlowBox hängen */
static void anhaengen(GtkWidget *behaelter, GtkWidget *kind) {
	if (GTK_IS_FLOW_BOX(behaelter))
		gtk_flow_box_insert(GTK_FLOW_BOX(behaelter), kind, -1);
	else
		gtk_box_append(GTK_BOX(behaelter), kind);
}

/* beschriftetes Eingabefeld, das ziel nachführt; an box angehängt */
static GtkWidget* feld(Fenster *f, GtkWidget *box, const gchar *name, FeldArt art, gpointer ziel,
		gint zeichen, const gchar *platzhalter) {
	GtkWidget *paar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	GtkWidget *entry = art == FELD_DATUM ? sond_datum_feld_new() : gtk_entry_new();
	Bindung *b = g_new(Bindung, 1);
	gchar *text = feld_text(art, ziel);

	*b = (Bindung) { f, art, ziel };
	if (name)
		gtk_box_append(GTK_BOX(paar), gtk_label_new(name));
	gtk_editable_set_width_chars(GTK_EDITABLE(entry), zeichen);
	gtk_editable_set_max_width_chars(GTK_EDITABLE(entry), zeichen);
	if (platzhalter)
		gtk_entry_set_placeholder_text(GTK_ENTRY(entry), platzhalter);
	if (text)
		gtk_editable_set_text(GTK_EDITABLE(entry), text);
	g_signal_connect_data(entry, "changed", G_CALLBACK(on_feld_geaendert), b,
			(GClosureNotify) (void (*)(void)) g_free, 0);
	gtk_box_append(GTK_BOX(paar), entry);
	anhaengen(box, paar);
	g_free(text);

	return entry;
}

static void on_haken_geaendert(GtkCheckButton *haken, gpointer user_data) {
	Bindung *b = user_data;

	*(gboolean*) b->ziel = gtk_check_button_get_active(haken);
	berechnen(b->f);
}

static void haken(Fenster *f, GtkWidget *box, const gchar *name, gboolean *ziel) {
	GtkWidget *check = gtk_check_button_new_with_label(name);
	Bindung *b = g_new(Bindung, 1);

	*b = (Bindung) { f, FELD_ZAHL, ziel };
	gtk_check_button_set_active(GTK_CHECK_BUTTON(check), *ziel);
	g_signal_connect_data(check, "toggled", G_CALLBACK(on_haken_geaendert), b,
			(GClosureNotify) (void (*)(void)) g_free, 0);
	anhaengen(box, check);
}

/* „Bestellung“ ändert, welche Felder die Positionen haben */
static void on_bestellung_geaendert(GtkCheckButton *haken, gpointer user_data) {
	Bindung *b = user_data;
	Fenster *f = b->f; /* b verschwindet mit dem Knopf */

	*(gboolean*) b->ziel = gtk_check_button_get_active(haken);
	eingaben_aufbauen(f);
}

static void haken_bestellung(Fenster *f, GtkWidget *box, gboolean *ziel) {
	GtkWidget *check = gtk_check_button_new_with_label("Bestellung");
	Bindung *b = g_new(Bindung, 1);

	*b = (Bindung) { f, FELD_ZAHL, ziel };
	gtk_check_button_set_active(GTK_CHECK_BUTTON(check), *ziel);
	g_signal_connect_data(check, "toggled", G_CALLBACK(on_bestellung_geaendert), b,
			(GClosureNotify) (void (*)(void)) g_free, 0);
	anhaengen(box, check);
}

static GtkWidget* label(const gchar *text, gfloat xalign) {
	GtkWidget *l = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(l), xalign);

	return l;
}

static void leeren(GtkWidget *box) {
	GtkWidget *kind = NULL;

	while ((kind = gtk_widget_get_first_child(box)))
		gtk_box_remove(GTK_BOX(box), kind);
}

static void rand_setzen(GtkWidget *w, gint rand) {
	gtk_widget_set_margin_start(w, rand);
	gtk_widget_set_margin_end(w, rand);
	gtk_widget_set_margin_top(w, rand);
	gtk_widget_set_margin_bottom(w, rand);
}

/* ---------------------------------------------------------------------------------------- */
/* Abrechnung rechts                                                                        */

static void zelle(GtkWidget *grid, const gchar *text, gint spalte, gint reihe, gint breite,
		gboolean rechts, const gchar *klasse) {
	GtkWidget *l = label(text ? text : "", rechts ? 1.0f : 0.0f);

	if (spalte == 2) {
		gtk_label_set_wrap(GTK_LABEL(l), TRUE);
		gtk_label_set_width_chars(GTK_LABEL(l), 24);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 36);
		gtk_widget_set_hexpand(l, TRUE);
	}
	gtk_widget_set_valign(l, GTK_ALIGN_START);
	if (klasse)
		gtk_widget_add_css_class(l, klasse);
	gtk_grid_attach(GTK_GRID(grid), l, spalte, reihe, breite, 1);
}

static void summenzeile(GtkWidget *grid, const gchar *text, gint64 cent, gint reihe,
		const gchar *klasse) {
	gchar *betrag = sond_rvg_betrag_text(cent);

	zelle(grid, text, 2, reihe, 3, FALSE, klasse);
	zelle(grid, betrag, 5, reihe, 1, TRUE, klasse);
	g_free(betrag);
}

static gchar* angelegenheit_name(const SondRvgAbrechnung *abr, guint i) {
	const SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

	if (a->anlage)
		return g_strdup("Auslagen (Anlage zur Rechnung)");

	return a->bezeichnung ?
			g_strdup_printf("Angelegenheit %u: %s", i + 1, a->bezeichnung) :
			g_strdup_printf("Angelegenheit %u", i + 1);
}

/* leere Wertfelder zeigen, womit gerechnet wird */
static void vorschlaege_zeigen(Fenster *f) {
	for (guint i = 0; i < f->wertfelder->len; i++) {
		GtkWidget *entry = g_ptr_array_index(f->wertfelder, i);
		gint64 wert = sond_rvg_wert_vorschlag(f->abr,
				g_object_get_data(G_OBJECT(entry), "position"));
		gchar *text = wert ? sond_rvg_betrag_text(wert) : g_strdup("erforderlich");

		gtk_entry_set_placeholder_text(GTK_ENTRY(entry), text);
		g_free(text);
	}
}

static void berechnen(Fenster *f) {
	GError *error = NULL;
	SondRvgErgebnis *erg = NULL;
	GtkWidget *grid = NULL;
	guint angelegenheit = 0;
	gint reihe = 0;

	leeren(f->ergebnis);
	vorschlaege_zeigen(f);

	if (g_hash_table_size(f->ungueltig)) {
		gtk_box_append(GTK_BOX(f->ergebnis),
				label("Eine Eingabe ist nicht lesbar (rot markiert).", 0.0f));

		return;
	}

	erg = sond_rvg_berechnen(f->abr, &error);
	if (!erg) {
		GtkWidget *l = label(error->message, 0.0f);

		gtk_label_set_wrap(GTK_LABEL(l), TRUE);
		gtk_box_append(GTK_BOX(f->ergebnis), l);
		g_error_free(error);

		return;
	}

	grid = gtk_grid_new();
	gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
	gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
	zelle(grid, "Pos.", 0, reihe, 1, FALSE, "dim-label");
	zelle(grid, "VV", 1, reihe, 1, FALSE, "dim-label");
	zelle(grid, "Gebührentatbestand", 2, reihe, 1, FALSE, "dim-label");
	zelle(grid, "Wert", 3, reihe, 1, TRUE, "dim-label");
	zelle(grid, "Satz", 4, reihe, 1, TRUE, "dim-label");
	zelle(grid, "€", 5, reihe++, 1, TRUE, "dim-label");

	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);
		gchar *wert = z->wert ? sond_rvg_betrag_text(z->wert) : NULL;
		gchar *satz = z->satz ? sond_rvg_satz_text(z->satz) : NULL;
		gchar *betrag = sond_rvg_betrag_text(z->betrag);

		if (sond_rvg_zeile_ist_auslage(z) || z->ohne_ust) {
			g_free(wert);
			g_free(satz);
			g_free(betrag);
			continue;
		}
		if (z->angelegenheit != angelegenheit) {
			gchar *kopf = NULL;

			angelegenheit = z->angelegenheit;
			kopf = angelegenheit == SOND_RVG_GESAMTMANDAT ?
					g_strdup("Auslagen für das Gesamtmandat") :
					angelegenheit_name(f->abr, angelegenheit);
			zelle(grid, kopf, 0, reihe++, 6, FALSE, "heading");
			g_free(kopf);
		}
		if (z->position) {
			gchar *pos = g_strdup_printf("%u.%u", z->angelegenheit + 1, z->position);

			zelle(grid, pos, 0, reihe, 1, FALSE, NULL);
			g_free(pos);
		}
		zelle(grid, z->nummer, 1, reihe, 1, FALSE, NULL);
		zelle(grid, z->text, 2, reihe, 1, FALSE, NULL);
		zelle(grid, wert, 3, reihe, 1, TRUE, NULL);
		zelle(grid, satz, 4, reihe, 1, TRUE, NULL);
		zelle(grid, betrag, 5, reihe++, 1, TRUE, NULL);
		g_free(wert);
		g_free(satz);
		g_free(betrag);
	}

	gtk_grid_attach(GTK_GRID(grid), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), 0, reihe++,
			6, 1);
	summenzeile(grid, "Gesamt Gebühren netto", erg->gebuehren, reihe++, "heading");
	{
		g_autoptr(GPtrArray) auslagen = sond_rvg_auslagen(f->abr, erg);

		for (guint i = 0; i < auslagen->len; i++) {
			const SondRvgAuslage *a = g_ptr_array_index(auslagen, i);
			g_autofree gchar *text = g_strconcat(a->text,
					a->anlage ? " (siehe Anlage)" : "", NULL);
			g_autofree gchar *betrag = sond_rvg_betrag_text(a->betrag);

			if (a->nummer)
				zelle(grid, a->nummer, 1, reihe, 1, FALSE, NULL);
			zelle(grid, text, 2, reihe, 3, FALSE, NULL);
			zelle(grid, betrag, 5, reihe++, 1, TRUE, NULL);
		}
		if (auslagen->len) {
			summenzeile(grid, "Gesamt Auslagen netto", erg->netto_voll - erg->gebuehren,
					reihe++, "heading");
			summenzeile(grid, "Netto", erg->netto, reihe++, NULL);
		}
	}
	if (f->abr->ust_prozent)
		summenzeile(grid, "Umsatzsteuer 19 % (VV 7008)", erg->ust, reihe++, NULL);
	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);
		g_autofree gchar *text = NULL;

		if (!z->ohne_ust)
			continue;
		text = g_strdup_printf("%s (ohne USt)", z->text);
		summenzeile(grid, text, z->betrag, reihe++, NULL);
	}
	summenzeile(grid, "Gesamtbetrag", erg->brutto, reihe++, "heading");
	if (f->abr->vorschuss) {
		summenzeile(grid, "abzüglich Zahlungen ohne Rechnung", -f->abr->vorschuss, reihe++, NULL);
		summenzeile(grid, "Zahlbetrag", erg->zahlbetrag, reihe++, "heading");
	}
	gtk_box_append(GTK_BOX(f->ergebnis), grid);

	for (guint i = 0; i < erg->hinweise->len; i++) {
		GtkWidget *l = label(g_ptr_array_index(erg->hinweise, i), 0.0f);

		gtk_label_set_wrap(GTK_LABEL(l), TRUE);
		gtk_widget_add_css_class(l, "warning");
		gtk_box_append(GTK_BOX(f->ergebnis), l);
	}

	sond_rvg_ergebnis_free(erg);
}

/* ---------------------------------------------------------------------------------------- */
/* Anrechnungsfenster                                                                       */

typedef struct {
	Fenster *f;
	SondRvgPosition *ziel;
	GtkWindow *fenster;
	GtkWidget *liste;
	GtkWidget *auswahl;         /* GtkDropDown: Herkunft */
	GPtrArray *quellen;         /* Positionen zu den ersten Einträgen der Auswahl */
} Anrechnungen;

/* "1.2 · VV 2300 · 5.000,00 € · 1,5 · … € · Angelegenheit 1: …" */
static gchar* position_name(const SondRvgAbrechnung *abr, const SondRvgPosition *pos) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);
		gint64 wert = 0, betrag = 0;
		gint satz = 0;
		guint k = 0;
		GString *s = NULL;
		gchar *name = NULL;

		if (!g_ptr_array_find(a->positionen, pos, &k))
			continue;

		s = g_string_new(NULL);
		g_string_append_printf(s, "%u.%u · VV %s", i + 1, k + 1, pos->vv->nummer);
		if (sond_rvg_position_betrag(abr, pos, &wert, &satz, &betrag)) {
			if (wert) {
				gchar *w = sond_rvg_betrag_text(wert);
				gchar *z = sond_rvg_satz_text(satz);

				g_string_append_printf(s, " · %s € · %s", w, z);
				g_free(w);
				g_free(z);
			}
			gchar *b = sond_rvg_betrag_text(betrag);

			g_string_append_printf(s, " · %s €", b);
			g_free(b);
		}
		name = angelegenheit_name(abr, i);
		g_string_append_printf(s, " · %s", name);
		g_free(name);

		return g_string_free(s, FALSE);
	}

	return g_strdup("?");
}

static void anrechnungen_aufbauen(Anrechnungen *an);

static void on_anrechnung_entfernen(GtkButton *button, gpointer user_data) {
	Anrechnungen *an = user_data;
	SondRvgAnrechnung *a = g_object_get_data(G_OBJECT(button), "anrechnung");

	/* ein entfernter Vorschlag soll nicht wiederkommen */
	g_hash_table_add(an->f->abgewaehlt, an->ziel);
	g_ptr_array_remove(an->ziel->anrechnungen, a);
	anrechnungen_aufbauen(an);
	berechnen(an->f);
}

static void anrechnungen_aufbauen(Anrechnungen *an) {
	Fenster *f = an->f;

	/* Felder dieses Fensters verschwinden gleich */
	g_hash_table_remove_all(f->ungueltig);
	leeren(an->liste);

	if (an->ziel->anrechnungen->len == 0)
		gtk_box_append(GTK_BOX(an->liste), label("Keine Anrechnung", 0.0f));

	for (guint i = 0; i < an->ziel->anrechnungen->len; i++) {
		SondRvgAnrechnung *a = g_ptr_array_index(an->ziel->anrechnungen, i);
		GtkWidget *rahmen = gtk_frame_new(NULL);
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
		GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		GtkWidget *felder = gtk_flow_box_new();
		GtkWidget *entfernen = gtk_button_new_with_label("Entfernen");
		gchar *titel = a->quelle ? position_name(f->abr, a->quelle) :
				g_strdup(a->quelle_vv ? "Früher abgerechnete Gebühr" : "Fester Betrag");
		GtkWidget *titel_label = label(titel, 0.0f);

		gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(felder), GTK_SELECTION_NONE);
		gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(felder), 3);
		gtk_label_set_wrap(GTK_LABEL(titel_label), TRUE);
		gtk_widget_set_hexpand(titel_label, TRUE);
		gtk_widget_add_css_class(titel_label, "heading");
		g_object_set_data(G_OBJECT(entfernen), "anrechnung", a);
		g_signal_connect(entfernen, "clicked", G_CALLBACK(on_anrechnung_entfernen), an);
		gtk_box_append(GTK_BOX(kopf), titel_label);
		gtk_box_append(GTK_BOX(kopf), entfernen);
		gtk_box_append(GTK_BOX(box), kopf);

		if (a->quelle_vv) {
			feld(f, felder, "VV", FELD_PFLICHTTEXT, &a->quelle_vv, 6, "2300");
			feld(f, felder, "Wert", FELD_BETRAG, &a->quelle_wert, 12, NULL);
			feld(f, felder, "Satz", FELD_SATZ, &a->quelle_satz, 5, "1,3");
			feld(f, felder, "Betrag (Rahmen-/Festgebühr)", FELD_BETRAG, &a->quelle_betrag, 10,
					NULL);
			feld(f, felder, "Rechnung", FELD_TEXT, &a->quelle_hinweis, 14, NULL);
			feld(f, felder, "erledigt im Jahr", FELD_JAHR, &a->quelle_erledigt_jahr, 5, NULL);
		}
		if (a->quelle || a->quelle_vv)
			feld(f, felder, "übergegangener Wert", FELD_BETRAG, &a->wert_uebergegangen, 12,
					"ganz");
		else
			feld(f, felder, "Betrag", FELD_BETRAG, &a->betrag_fest, 12, NULL);
		gtk_box_append(GTK_BOX(box), felder);

		rand_setzen(box, 8);
		gtk_frame_set_child(GTK_FRAME(rahmen), box);
		gtk_box_append(GTK_BOX(an->liste), rahmen);
		g_free(titel);
	}
}

static void on_anrechnung_neu(GtkButton *button, gpointer user_data) {
	Anrechnungen *an = user_data;
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(an->auswahl));
	SondRvgPosition *quelle = i < an->quellen->len ? g_ptr_array_index(an->quellen, i) : NULL;
	SondRvgAnrechnung *a = sond_rvg_anrechnung_new(an->ziel, quelle);

	if (i == an->quellen->len) /* früher abgerechnet */
		a->quelle_vv = g_strdup("2300");
	anrechnungen_aufbauen(an);
	berechnen(an->f);
}

static void anrechnungen_free(gpointer data) {
	Anrechnungen *an = data;

	g_ptr_array_unref(an->quellen);
	g_free(an);
}

/* die Fenster werden zerstört, ihre Felder dürfen nicht als ungültig stehenbleiben */
static gboolean on_anrechnungen_schliessen(GtkWindow *fenster, gpointer user_data) {
	Anrechnungen *an = user_data;

	g_hash_table_remove_all(an->f->ungueltig);
	eingaben_aufbauen(an->f);

	return FALSE;
}

static void on_anrechnungen_fertig(GtkButton *button, gpointer user_data) {
	gtk_window_close(user_data);
}

static gboolean on_anrechnungen_taste(GtkEventControllerKey *controller, guint keyval,
		guint keycode, GdkModifierType state, gpointer user_data) {
	if (keyval != GDK_KEY_Escape)
		return FALSE;
	gtk_window_close(user_data);

	return TRUE;
}

static void on_anrechnungen_clicked(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	Anrechnungen *an = g_new0(Anrechnungen, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *neu = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *dazu = gtk_button_new_with_label("Hinzufügen");
	GtkStringList *namen = gtk_string_list_new(NULL);

	an->f = f;
	an->ziel = g_object_get_data(G_OBJECT(button), "position");
	an->quellen = g_ptr_array_new();

	for (guint i = 0; i < f->abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(f->abr->angelegenheiten, i);

		for (guint k = 0; k < a->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(a->positionen, k);
			gchar *name = NULL;

			if (!sond_rvg_anrechnung_moeglich(f->abr, p, an->ziel))
				continue;
			name = position_name(f->abr, p);
			gtk_string_list_append(namen, name);
			g_ptr_array_add(an->quellen, p);
			g_free(name);
		}
	}
	gtk_string_list_append(namen, "Früher abgerechnete Gebühr");
	gtk_string_list_append(namen, "Fester Betrag");

	an->auswahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	gtk_widget_set_hexpand(an->auswahl, TRUE);
	g_signal_connect(dazu, "clicked", G_CALLBACK(on_anrechnung_neu), an);
	gtk_box_append(GTK_BOX(neu), an->auswahl);
	gtk_box_append(GTK_BOX(neu), dazu);

	an->liste = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), an->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(box), scroll);
	gtk_box_append(GTK_BOX(box), neu);
	rand_setzen(box, 12);

	an->fenster = GTK_WINDOW(gtk_window_new());

	gchar *nr = sond_rvg_position_nummer(f->abr, an->ziel);
	gchar *titel = g_strdup_printf("Anrechnung auf %s · VV %s", nr, an->ziel->vv->nummer);

	gtk_window_set_title(an->fenster, titel);
	g_free(titel);
	g_free(nr);

	GtkWidget *fertig = gtk_button_new_with_label("Schließen");
	GtkEventController *tasten = gtk_event_controller_key_new();

	gtk_widget_set_halign(fertig, GTK_ALIGN_END);
	g_signal_connect(fertig, "clicked", G_CALLBACK(on_anrechnungen_fertig), an->fenster);
	gtk_box_append(GTK_BOX(box), fertig);
	g_signal_connect(tasten, "key-pressed", G_CALLBACK(on_anrechnungen_taste), an->fenster);
	gtk_widget_add_controller(GTK_WIDGET(an->fenster), tasten);

	gtk_window_set_default_size(an->fenster, 760, 420);
	gtk_window_set_transient_for(an->fenster, f->fenster);
	gtk_window_set_modal(an->fenster, TRUE);
	gtk_window_set_destroy_with_parent(an->fenster, TRUE);
	gtk_window_set_child(an->fenster, box);
	g_object_set_data_full(G_OBJECT(an->fenster), "anrechnungen", an, anrechnungen_free);
	g_signal_connect(an->fenster, "close-request", G_CALLBACK(on_anrechnungen_schliessen), an);

	anrechnungen_aufbauen(an);
	gtk_window_present(an->fenster);
}

/* ---------------------------------------------------------------------------------------- */
/* Auswahl einer VV-Nummer                                                                  */

typedef struct {
	Fenster *f;
	SondRvgAngelegenheit *ang;
	GtkWindow *fenster;
	GtkWidget *suche;
	GtkWidget *liste;
} Auswahl;

static gboolean passt(const SondRvgVV *vv, const gchar *suche) {
	gchar *nadel = g_utf8_casefold(suche, -1);
	gchar *kopf = vv ? g_strdup_printf("%s %s", vv->nummer, vv->text) :
			g_strdup("Freie Position (Beratung, Vereinbarung, verauslagte Kosten)");
	gchar *heu = g_utf8_casefold(kopf, -1);
	gboolean ret = strstr(heu, nadel) != NULL;

	g_free(nadel);
	g_free(kopf);
	g_free(heu);

	return ret;
}

static gboolean filtern(GtkListBoxRow *row, gpointer user_data) {
	Auswahl *aw = user_data;

	return passt(g_object_get_data(G_OBJECT(row), "vv"),
			gtk_editable_get_text(GTK_EDITABLE(aw->suche)));
}

static void vorschlagen(Fenster *f) {
	GPtrArray *leer = g_ptr_array_new();

	/* wo der Nutzer den Vorschlag entfernt hat, soll keiner wiederkommen */
	for (guint i = 0; i < f->abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(f->abr->angelegenheiten, i);

		for (guint k = 0; k < a->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(a->positionen, k);

			if (p->anrechnungen->len == 0 && g_hash_table_contains(f->abgewaehlt, p))
				g_ptr_array_add(leer, p);
		}
	}

	sond_rvg_anrechnungen_vorschlagen(f->abr);

	for (guint i = 0; i < leer->len; i++) {
		SondRvgPosition *p = g_ptr_array_index(leer, i);

		g_ptr_array_set_size(p->anrechnungen, 0);
	}
	g_ptr_array_unref(leer);
}

static void waehlen(Auswahl *aw, GtkListBoxRow *row) {
	Fenster *f = aw->f;
	const SondRvgVV *vv = g_object_get_data(G_OBJECT(row), "vv");

	sond_rvg_position_new(aw->ang, vv ? vv->nummer : NULL);
	vorschlagen(f);
	gtk_window_destroy(aw->fenster); /* gibt aw frei */
	eingaben_aufbauen(f);
}

static void on_vv_gewaehlt(GtkListBox *liste, GtkListBoxRow *row, gpointer user_data) {
	waehlen(user_data, row);
}

static void on_suche_geaendert(GtkSearchEntry *suche, gpointer user_data) {
	Auswahl *aw = user_data;

	gtk_list_box_invalidate_filter(GTK_LIST_BOX(aw->liste));
}

/* Eingabetaste im Suchfeld: der erste Treffer */
static void on_suche_fertig(GtkSearchEntry *suche, gpointer user_data) {
	Auswahl *aw = user_data;
	GtkListBoxRow *row = NULL;

	for (gint i = 0; (row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(aw->liste), i)); i++) {
		if (filtern(row, aw)) {
			waehlen(aw, row);

			return;
		}
	}
}

static void auswahl_zeile(Auswahl *aw, const SondRvgVV *vv) {
	gchar *text = vv ? g_strdup_printf("%-8s %s", vv->nummer, vv->text) :
			g_strdup("Freie Position (Beratung, Vereinbarung, verauslagte Kosten)");
	GtkWidget *l = label(text, 0.0f);
	GtkWidget *row = gtk_list_box_row_new();

	gtk_widget_set_margin_start(l, 6);
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), l);
	g_object_set_data(G_OBJECT(row), "vv", (gpointer) vv);
	gtk_list_box_append(GTK_LIST_BOX(aw->liste), row);
	g_free(text);
}

static void on_position_neu(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	Auswahl *aw = g_new0(Auswahl, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	guint n = 0;
	const SondRvgVV *katalog = sond_rvg_vv_katalog(&n);

	aw->f = f;
	aw->ang = g_object_get_data(G_OBJECT(button), "angelegenheit");
	aw->suche = gtk_search_entry_new();
	aw->liste = gtk_list_box_new();

	for (guint i = 0; i < n; i++) {
		/* 1008 steht an der Gebühr, 7002 an der Angelegenheit, 7001 am Schluss */
		if (katalog[i].typ != SOND_RVG_TYP_ERHOEHUNG
				&& katalog[i].typ != SOND_RVG_TYP_PAUSCHALE
				&& g_strcmp0(katalog[i].nummer, "7001") != 0)
			auswahl_zeile(aw, &katalog[i]);
	}
	auswahl_zeile(aw, NULL);

	gtk_list_box_set_filter_func(GTK_LIST_BOX(aw->liste), filtern, aw, NULL);
	g_signal_connect(aw->liste, "row-activated", G_CALLBACK(on_vv_gewaehlt), aw);
	g_signal_connect(aw->suche, "search-changed", G_CALLBACK(on_suche_geaendert), aw);
	g_signal_connect(aw->suche, "activate", G_CALLBACK(on_suche_fertig), aw);

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), aw->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(box), aw->suche);
	gtk_box_append(GTK_BOX(box), scroll);
	rand_setzen(box, 12);

	aw->fenster = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(aw->fenster, "VV-Nummer oder Stichwort");
	gtk_window_set_default_size(aw->fenster, 620, 560);
	gtk_window_set_transient_for(aw->fenster, f->fenster);
	gtk_window_set_modal(aw->fenster, TRUE);
	gtk_window_set_destroy_with_parent(aw->fenster, TRUE);
	gtk_window_set_child(aw->fenster, box);
	g_object_set_data_full(G_OBJECT(aw->fenster), "auswahl", aw, g_free);
	gtk_window_present(aw->fenster);
	gtk_widget_grab_focus(aw->suche);
}

/* ---------------------------------------------------------------------------------------- */
/* Eingaben links                                                                           */

static void on_position_entfernen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	SondRvgPosition *pos = g_object_get_data(G_OBJECT(button), "position");

	g_hash_table_remove(f->abgewaehlt, pos);
	sond_rvg_position_entfernen(f->abr, g_object_get_data(G_OBJECT(button), "angelegenheit"),
			pos);
	eingaben_aufbauen(f);
}

static void wertfeld(Fenster *f, GtkWidget *felder, SondRvgPosition *pos) {
	GtkWidget *entry = feld(f, felder, "Wert", FELD_BETRAG, &pos->wert, 10, NULL);

	g_object_set_data(G_OBJECT(entry), "position", pos);
	g_ptr_array_add(f->wertfelder, entry);
}

/* fester Satz: in derselben Spalte wie ein wählbarer, nicht änderbar */
static void satz_fest(GtkWidget *felder, const SondRvgVV *vv) {
	GtkWidget *paar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	GtkWidget *entry = gtk_entry_new();
	gchar *text = sond_rvg_satz_text(vv->satz_min);

	gtk_editable_set_width_chars(GTK_EDITABLE(entry), 4);
	gtk_editable_set_max_width_chars(GTK_EDITABLE(entry), 4);
	gtk_editable_set_text(GTK_EDITABLE(entry), text);
	gtk_widget_set_sensitive(entry, FALSE);
	gtk_box_append(GTK_BOX(paar), gtk_label_new("Satz"));
	gtk_box_append(GTK_BOX(paar), entry);
	gtk_box_append(GTK_BOX(felder), paar);
	g_free(text);
}

/* Festgebühr des bestellten Anwalts: nur zur Ansicht */
static void betrag_fest(GtkWidget *felder, gint64 cent) {
	GtkWidget *paar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	GtkWidget *entry = gtk_entry_new();
	gchar *text = sond_rvg_betrag_text(cent);

	gtk_editable_set_width_chars(GTK_EDITABLE(entry), 10);
	gtk_editable_set_text(GTK_EDITABLE(entry), text);
	gtk_widget_set_sensitive(entry, FALSE);
	gtk_box_append(GTK_BOX(paar), gtk_label_new("Betrag"));
	gtk_box_append(GTK_BOX(paar), entry);
	gtk_box_append(GTK_BOX(felder), paar);
	g_free(text);
}

/* die zur Art der Gebühr passenden Felder */
static void positionsfelder(Fenster *f, GtkWidget *felder, SondRvgPosition *pos,
		gboolean bestellt) {
	const SondRvgVV *vv = pos->vv;
	gchar *platz = NULL;

	if (!vv) {
		feld(f, felder, "Betrag", FELD_BETRAG, &pos->betrag, 10, NULL);
		haken(f, felder, "ohne USt", &pos->ohne_ust);

		return;
	}

	if (bestellt && vv->betrag_best) {
		betrag_fest(felder, vv->betrag_best);

		return;
	}

	switch (vv->typ) {
	case SOND_RVG_TYP_SATZRAHMEN:
		wertfeld(f, felder, pos);
		platz = sond_rvg_satz_text(sond_rvg_satz_vorschlag(vv));
		feld(f, felder, "Satz", FELD_SATZ, &pos->satz, 4, platz);
		break;
	case SOND_RVG_TYP_SATZ:
		wertfeld(f, felder, pos);
		satz_fest(felder, vv);
		break;
	case SOND_RVG_TYP_BETRAGSRAHMEN: {
		gchar *min = sond_rvg_betrag_text(vv->betrag_min);
		gchar *max = sond_rvg_betrag_text(vv->betrag_max);

		platz = g_strdup_printf("Mitte (%s–%s)", min, max);
		feld(f, felder, "Betrag", FELD_BETRAG, &pos->betrag, 20, platz);
		g_free(min);
		g_free(max);
		break;
	}
	case SOND_RVG_TYP_FREIBETRAG:
	case SOND_RVG_TYP_AUSLAGE:
		feld(f, felder, "Betrag", FELD_BETRAG, &pos->betrag, 10, NULL);
		break;
	case SOND_RVG_TYP_HEBEGEBUEHR:
		feld(f, felder, "ausgezahlt", FELD_BETRAG, &pos->betrag, 10, NULL);
		break;
	case SOND_RVG_TYP_DOKUMENTE:
		feld(f, felder, "Seiten s/w", FELD_ZAHL, &pos->menge, 5, NULL);
		feld(f, felder, "farbig", FELD_ZAHL, &pos->menge_farbe, 5, NULL);
		break;
	case SOND_RVG_TYP_DATEIEN:
		feld(f, felder, "Dateien", FELD_ZAHL, &pos->menge, 5, NULL);
		break;
	case SOND_RVG_TYP_KILOMETER:
		feld(f, felder, "Kilometer", FELD_ZAHL, &pos->menge, 5, NULL);
		break;
	case SOND_RVG_TYP_ABWESENHEIT:
		feld(f, felder, "Minuten", FELD_ZAHL, &pos->menge, 5, NULL);
		haken(f, felder, "Ausland", &pos->ausland);
		break;
	default:
		break;
	}

	g_free(platz);
}

/* Knopf nur, wo eine Anrechnung in Betracht kommt */
static gboolean anrechnung_in_betracht(const SondRvgAbrechnung *abr, const SondRvgPosition *pos) {
	if (!pos->vv || pos->vv->art == SOND_RVG_ART_AUSLAGE)
		return FALSE;
	if (pos->anrechnungen->len || sond_rvg_anrechnung_frueher(pos->vv))
		return TRUE;

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < a->positionen->len; k++) {
			if (sond_rvg_anrechnung_moeglich(abr, g_ptr_array_index(a->positionen, k), pos))
				return TRUE;
		}
	}

	return FALSE;
}

/* Spalte fester Breite, damit die Felder aller Zeilen untereinander stehen */
static GtkWidget* spalte(GtkWidget *zeile, GtkSizeGroup *gruppe) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

	gtk_size_group_add_widget(gruppe, box);
	gtk_box_append(GTK_BOX(zeile), box);

	return box;
}

/* eine Zeile: Tatbestand, Eingaben, weitere Auftraggeber, Knöpfe */
static GtkWidget* position_zeile(Fenster *f, SondRvgAngelegenheit *ang, SondRvgPosition *pos) {
	GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *entfernen = gtk_button_new_from_icon_name("edit-delete-symbolic");
	GtkWidget *ag = NULL, *knopf = NULL;
	gchar *nr = sond_rvg_position_nummer(f->abr, pos);
	GtkWidget *nr_label = label(nr, 0.0f);

	gtk_label_set_width_chars(GTK_LABEL(nr_label), 4);
	gtk_box_append(GTK_BOX(zeile), nr_label);
	g_free(nr);

	if (pos->vv) {
		gchar *titel = g_strdup_printf("%s  %s", pos->vv->nummer, pos->vv->text);
		GtkWidget *l = label(titel, 0.0f);

		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
		gtk_label_set_width_chars(GTK_LABEL(l), 14);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 14);
		gtk_widget_set_tooltip_text(l, titel);
		gtk_widget_set_hexpand(l, TRUE);
		gtk_box_append(GTK_BOX(zeile), l);
		g_free(titel);
	} else {
		if (pos->minuten) {
			g_autofree gchar *dauer = sond_rvg_dauer_text(pos->minuten);
			g_autofree gchar *kopf = g_strdup_printf("%s %s, %s Std.", pos->tag ? pos->tag : "",
					pos->bearbeiter ? pos->bearbeiter : "", dauer);

			gtk_box_append(GTK_BOX(zeile), label(kopf, 0.0f));
		}

		GtkWidget *text = feld(f, zeile, NULL, FELD_TEXT, &pos->text, 14,
				pos->minuten ? "Tätigkeit" : "Freie Position");

		gtk_widget_set_hexpand(text, TRUE);
		gtk_widget_set_hexpand(gtk_widget_get_parent(text), TRUE);
	}

	positionsfelder(f, spalte(zeile, f->spalte_werte), pos, ang->pkh);

	ag = spalte(zeile, f->spalte_ag);
	if (pos->vv && (pos->vv->art == SOND_RVG_ART_GESCHAEFT
			|| pos->vv->art == SOND_RVG_ART_VERFAHREN))
		feld(f, ag, "weitere AG", FELD_ZAHL, &pos->weitere_auftraggeber, 2, NULL);

	knopf = spalte(zeile, f->spalte_anrechnung);
	if (anrechnung_in_betracht(f->abr, pos)) {
		gchar *text = pos->anrechnungen->len ?
				g_strdup_printf("Anrechnung (%u)", pos->anrechnungen->len) :
				g_strdup("Anrechnung");
		GtkWidget *anrechnung = gtk_button_new_with_label(text);

		gtk_widget_set_hexpand(anrechnung, TRUE);
		g_object_set_data(G_OBJECT(anrechnung), "position", pos);
		g_signal_connect(anrechnung, "clicked", G_CALLBACK(on_anrechnungen_clicked), f);
		gtk_box_append(GTK_BOX(knopf), anrechnung);
		g_free(text);
	}
	/* das Ausdehnen des Knopfs soll nicht auf die Spalte durchschlagen */
	gtk_widget_set_hexpand(knopf, FALSE);

	gtk_widget_set_tooltip_text(entfernen, "Position entfernen");
	g_object_set_data(G_OBJECT(entfernen), "position", pos);
	g_object_set_data(G_OBJECT(entfernen), "angelegenheit", ang);
	g_signal_connect(entfernen, "clicked", G_CALLBACK(on_position_entfernen), f);
	gtk_box_append(GTK_BOX(zeile), entfernen);

	return zeile;
}

static void on_angelegenheit_entfernen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	SondRvgAngelegenheit *ang = g_object_get_data(G_OBJECT(button), "angelegenheit");

	for (guint i = 0; i < ang->positionen->len; i++)
		g_hash_table_remove(f->abgewaehlt, g_ptr_array_index(ang->positionen, i));
	sond_rvg_angelegenheit_entfernen(f->abr, ang);
	eingaben_aufbauen(f);
}

static void eingaben_aufbauen(Fenster *f) {
	g_ptr_array_set_size(f->wertfelder, 0);
	g_hash_table_remove_all(f->ungueltig);
	leeren(f->eingaben);

	for (guint i = 0; i < f->abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(f->abr->angelegenheiten, i);
		GtkWidget *rahmen = gtk_frame_new(NULL);
		GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
		GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		GtkWidget *angaben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
		GtkWidget *weg = gtk_button_new_from_icon_name("edit-delete-symbolic");
		GtkWidget *neu = gtk_button_new_with_label("Position hinzufügen");
		gchar *nummer = g_strdup_printf("Angelegenheit %u", i + 1);
		GtkWidget *nummer_label = label(nummer, 0.0f);

		gtk_widget_add_css_class(nummer_label, "heading");
		gtk_box_append(GTK_BOX(kopf), nummer_label);
		g_free(nummer);

		if (ang->anlage) {
			gtk_label_set_text(GTK_LABEL(nummer_label), "Auslagen (Anlage zur Rechnung)");
			gtk_widget_set_hexpand(nummer_label, TRUE);
			gtk_widget_set_tooltip_text(weg, "Alle diese Auslagen entfernen");
			g_object_set_data(G_OBJECT(weg), "angelegenheit", ang);
			g_signal_connect(weg, "clicked", G_CALLBACK(on_angelegenheit_entfernen), f);
			gtk_box_append(GTK_BOX(kopf), weg);
			gtk_box_append(GTK_BOX(box), kopf);
			for (guint k = 0; k < ang->positionen->len; k++) {
				gtk_box_append(GTK_BOX(box),
						gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
				gtk_box_append(GTK_BOX(box),
						position_zeile(f, ang, g_ptr_array_index(ang->positionen, k)));
			}
			g_object_ref_sink(neu);
			g_object_unref(neu);
			rand_setzen(box, 10);
			gtk_frame_set_child(GTK_FRAME(rahmen), box);
			gtk_box_append(GTK_BOX(f->eingaben), rahmen);
			continue;
		}

		GtkWidget *bez = feld(f, kopf, NULL, FELD_TEXT, &ang->bezeichnung, 24, "Titel");

		gtk_widget_set_hexpand(bez, TRUE);
		gtk_widget_set_hexpand(gtk_widget_get_parent(bez), TRUE);
		gtk_widget_set_tooltip_text(weg, "Angelegenheit entfernen");
		g_object_set_data(G_OBJECT(weg), "angelegenheit", ang);
		g_signal_connect(weg, "clicked", G_CALLBACK(on_angelegenheit_entfernen), f);
		gtk_box_append(GTK_BOX(kopf), weg);
		gtk_box_append(GTK_BOX(box), kopf);

		feld(f, angaben, "Auftrag vom", FELD_DATUM, &ang->auftrag, 11, "TT.MM.JJJJ");
		haken_bestellung(f, angaben, &ang->pkh);
		haken(f, angaben, "Pauschale Nr. 7002 VV RVG", &ang->pauschale);
		gtk_box_append(GTK_BOX(box), angaben);

		for (guint k = 0; k < ang->positionen->len; k++) {
			gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
			gtk_box_append(GTK_BOX(box),
					position_zeile(f, ang, g_ptr_array_index(ang->positionen, k)));
		}

		g_object_set_data(G_OBJECT(neu), "angelegenheit", ang);
		g_signal_connect(neu, "clicked", G_CALLBACK(on_position_neu), f);
		gtk_widget_set_halign(neu, GTK_ALIGN_START);
		gtk_box_append(GTK_BOX(box), neu);

		rand_setzen(box, 10);
		gtk_frame_set_child(GTK_FRAME(rahmen), box);
		gtk_box_append(GTK_BOX(f->eingaben), rahmen);
	}

	berechnen(f);
}

static void angelegenheit_anlegen(Fenster *f) {
	sond_rvg_angelegenheit_new(f->abr, NULL)->auftrag = f->angelegt;
}

static void on_angelegenheit_neu(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	angelegenheit_anlegen(f);
	eingaben_aufbauen(f);
}

static void on_ust_geaendert(GtkCheckButton *check, gpointer user_data) {
	Fenster *f = user_data;

	f->abr->ust_prozent = gtk_check_button_get_active(check) ? 19 : 0;
	berechnen(f);
}

static void on_nachweis_geaendert(GtkCheckButton *check, gpointer user_data) {
	Fenster *f = user_data;

	f->abr->zeiten_einzeln = !gtk_check_button_get_active(check);
	berechnen(f);
}

/* ---------------------------------------------------------------------------------------- */
/* Fenster                                                                                  */

static void on_verwerfen_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
	GtkWindow *fenster = user_data;
	Fenster *f = g_object_get_data(G_OBJECT(fenster), "rvg");

	if (f && gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, NULL) == 1) {
		f->verwerfen = TRUE;
		gtk_window_destroy(fenster);
	}
	g_object_unref(fenster);
}

static void kostenblatt_uebernommen(gpointer data) {
	eingaben_aufbauen(data);
}

static void on_kostenblatt_clicked(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	sond_rvg_kostenblatt_fenster(f->fenster, f->client, f->akte_id, f->abr,
			kostenblatt_uebernommen, f);
}

static void on_rechnung_clicked(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;

	if (g_hash_table_size(f->ungueltig)) {
		GtkAlertDialog *dialog = gtk_alert_dialog_new(
				"Eine Eingabe ist nicht lesbar (rot markiert).");

		gtk_alert_dialog_show(dialog, f->fenster);
		g_object_unref(dialog);

		return;
	}
	sond_rvg_rechnung_dialog(f->fenster, f->client, f->abr, f->abgewaehlt, f->akte_id, f->akte,
			f->empfaenger, f->zeitraum);
}

/* ---------------------------------------------------------------------------------------- */
/* Eingabedatei laden                                                                       */

static void melden(Fenster *f, const gchar *text) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	gtk_alert_dialog_show(dialog, f->fenster);
	g_object_unref(dialog);
}

static gboolean erfasst(Fenster *f) {
	for (guint i = 0; i < f->abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(f->abr->angelegenheiten, i);

		if (a->positionen->len)
			return TRUE;
	}

	return FALSE;
}

/* den Inhalt in die vorhandene Abrechnung tauschen - an ihr hängen Felder */
static void uebernehmen(Fenster *f, SondRvgDatei *d) {
	SondRvgAbrechnung tmp = *f->abr;
	gint64 vorschuss = 0;
	gint ust = 0;
	gboolean einzeln = FALSE;
	gchar *text = NULL;
	GHashTableIter iter;
	gpointer pos = NULL;

	*f->abr = *d->abr;
	*d->abr = tmp;          /* der alte Inhalt geht mit d */

	g_hash_table_remove_all(f->abgewaehlt);
	g_hash_table_iter_init(&iter, d->abgewaehlt);
	while (g_hash_table_iter_next(&iter, &pos, NULL))
		g_hash_table_add(f->abgewaehlt, pos);

	g_free(f->empfaenger);
	g_free(f->zeitraum);
	f->empfaenger = g_strdup(d->empfaenger);
	f->zeitraum = g_strdup(d->zeitraum);
	g_object_set_data(G_OBJECT(f->fenster), "rvg-rechnung", NULL);

	vorschuss = f->abr->vorschuss;
	ust = f->abr->ust_prozent;
	einzeln = f->abr->zeiten_einzeln;
	eingaben_aufbauen(f);
	text = vorschuss ? sond_rvg_betrag_text(vorschuss) : g_strdup("");
	gtk_editable_set_text(GTK_EDITABLE(f->vorschuss), text);
	g_free(text);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(f->ust), ust != 0);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(f->nachweis), !einzeln);
}

/* die Rechnungen der Akte, deren Eingaben gespeichert sind: erst Entwürfe, dann gebuchte.
 * Je Eintrag eine Zeile in @namen und der JSON-Text in @texte */
static gboolean rechnungen_sammeln(Fenster *f, GtkStringList *namen, GPtrArray *texte,
		GError **error) {
	g_autoptr(GPtrArray) dokumente = sond_client_load_edges(f->client, f->akte_id,
			SOND_DOKUMENT_KANTE_AKTE, FALSE, error);
	g_autoptr(GPtrArray) gebucht = NULL;

	if (!dokumente)
		return FALSE;
	for (guint i = 0; i < dokumente->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(dokumente, i);
		SondDokument *d = sond_dokument_aus_knoten(en->node);

		if (d->rechnungseingaben && g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0) {
			g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum);
			g_autofree gchar *name = g_strdup_printf("Entwurf vom %s, %s", datum,
					d->an_name ? d->an_name : "ohne Empfänger");

			gtk_string_list_append(namen, name);
			g_ptr_array_add(texte, g_strdup(d->rechnungseingaben));
		}
		sond_dokument_free(d);
	}
	gebucht = sond_rvg_konto_liste(f->client, f->akte_id, error);
	if (!gebucht)
		return FALSE;
	for (guint i = 0; i < gebucht->len; i++) {
		const SondRechnung *r = g_ptr_array_index(gebucht, i);
		g_autofree gchar *datum = NULL, *name = NULL;

		if (!r->eingaben)
			continue;
		datum = kal_datum_anzeige(r->datum);
		name = g_strdup_printf("Rechnung Nr. %s vom %s%s", r->nummer, datum,
				r->storniert ? " (storniert)" : "");
		gtk_string_list_append(namen, name);
		g_ptr_array_add(texte, g_strdup(r->eingaben));
	}

	return TRUE;
}

static void on_rechnung_gewaehlt(GtkListView *liste, guint pos, gpointer user_data) {
	GtkWindow *auswahl = user_data;
	Fenster *f = g_object_get_data(G_OBJECT(gtk_window_get_transient_for(auswahl)), "rvg");
	GPtrArray *texte = g_object_get_data(G_OBJECT(auswahl), "texte");

	if (f && pos < texte->len) {
		GError *error = NULL;
		SondRvgDatei *d = sond_rvg_datei_aus_text(g_ptr_array_index(texte, pos), &error);

		if (d) {
			uebernehmen(f, d);
			sond_rvg_datei_free(d);
		} else
			melden(f, error->message);
		g_clear_error(&error);
	}
	gtk_window_destroy(auswahl);
}

static void zeile_bauen(GtkSignalListItemFactory *factory, GtkListItem *item, gpointer user_data) {
	GtkWidget *label = gtk_label_new(NULL);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_list_item_set_child(item, label);
}

static void zeile_fuellen(GtkSignalListItemFactory *factory, GtkListItem *item,
		gpointer user_data) {
	gtk_label_set_text(GTK_LABEL(gtk_list_item_get_child(item)),
			gtk_string_object_get_string(gtk_list_item_get_item(item)));
}

static void rechnung_waehlen(Fenster *f) {
	GtkStringList *namen = gtk_string_list_new(NULL);
	GPtrArray *texte = g_ptr_array_new_with_free_func(g_free);
	GtkListItemFactory *factory = NULL;
	GtkWidget *auswahl = NULL, *liste = NULL, *scroll = NULL;
	GError *error = NULL;

	if (!rechnungen_sammeln(f, namen, texte, &error)
			|| !g_list_model_get_n_items(G_LIST_MODEL(namen))) {
		melden(f, error ? error->message : "Zu dieser Akte gibt es noch keine Rechnung.");
		g_clear_error(&error);
		g_object_unref(namen);
		g_ptr_array_unref(texte);

		return;
	}
	factory = gtk_signal_list_item_factory_new();
	g_signal_connect(factory, "setup", G_CALLBACK(zeile_bauen), NULL);
	g_signal_connect(factory, "bind", G_CALLBACK(zeile_fuellen), NULL);
	liste = gtk_list_view_new(GTK_SELECTION_MODEL(gtk_single_selection_new(G_LIST_MODEL(namen))),
			factory);
	scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), liste);
	auswahl = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(auswahl), "Positionen laden (Doppelklick)");
	gtk_window_set_transient_for(GTK_WINDOW(auswahl), f->fenster);
	gtk_window_set_modal(GTK_WINDOW(auswahl), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(auswahl), TRUE);
	gtk_window_set_default_size(GTK_WINDOW(auswahl), 440, 300);
	gtk_window_set_child(GTK_WINDOW(auswahl), scroll);
	g_object_set_data_full(G_OBJECT(auswahl), "texte", texte, (GDestroyNotify) g_ptr_array_unref);
	g_signal_connect(liste, "activate", G_CALLBACK(on_rechnung_gewaehlt), auswahl);
	gtk_window_present(GTK_WINDOW(auswahl));
}

static void on_ersetzen_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
	GtkWindow *fenster = user_data;
	Fenster *f = g_object_get_data(G_OBJECT(fenster), "rvg");

	if (f && gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, NULL) == 1)
		rechnung_waehlen(f);
	g_object_unref(fenster);
}

static void on_laden_clicked(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	const gchar *knoepfe[] = { "Zurück", "Ersetzen", NULL };
	GtkAlertDialog *dialog = NULL;

	if (!erfasst(f) || sond_rvg_rechnung_erstellt(f->fenster)) {
		rechnung_waehlen(f);

		return;
	}

	dialog = gtk_alert_dialog_new("Die erfasste Abrechnung ersetzen?");
	gtk_alert_dialog_set_buttons(dialog, knoepfe);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_set_default_button(dialog, 0);
	gtk_alert_dialog_choose(dialog, f->fenster, NULL, on_ersetzen_antwort, g_object_ref(f->fenster));
	g_object_unref(dialog);
}

/* gespeichert werden die Eingaben erst mit der Rechnung - vor dem Verlust nachfragen */
static gboolean on_schliessen(GtkWindow *fenster, gpointer user_data) {
	Fenster *f = user_data;
	const gchar *knoepfe[] = { "Zurück", "Verwerfen", NULL };
	GtkAlertDialog *dialog = NULL;

	if (!erfasst(f) || f->verwerfen || sond_rvg_rechnung_erstellt(fenster))
		return FALSE;

	dialog = gtk_alert_dialog_new("Die erfasste Abrechnung verwerfen?");
	gtk_alert_dialog_set_detail(dialog, "Es liegt noch kein Entwurf in der E-Akte.");
	gtk_alert_dialog_set_buttons(dialog, knoepfe);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_set_default_button(dialog, 0);
	gtk_alert_dialog_choose(dialog, fenster, NULL, on_verwerfen_antwort, g_object_ref(fenster));
	g_object_unref(dialog);

	return TRUE;
}

static void fenster_free(gpointer data) {
	Fenster *f = data;

	sond_rvg_abrechnung_free(f->abr);
	g_hash_table_unref(f->ungueltig);
	g_hash_table_unref(f->abgewaehlt);
	g_ptr_array_unref(f->wertfelder);
	g_object_unref(f->spalte_werte);
	g_object_unref(f->spalte_ag);
	g_object_unref(f->spalte_anrechnung);
	g_object_unref(f->client);
	g_free(f->akte);
	g_free(f->empfaenger);
	g_free(f->zeitraum);
	g_free(f);
}

static GtkWidget* rollbereich(GtkWidget *kind) {
	GtkWidget *scroll = gtk_scrolled_window_new();

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), kind);
	gtk_widget_set_vexpand(scroll, TRUE);

	return scroll;
}

void sond_rvg_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		const gchar *akte, guint32 angelegt) {
	Fenster *f = g_new0(Fenster, 1);
	GtkWidget *teilung = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	GtkWidget *links = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	/* Angaben zur ganzen Abrechnung; eigene Zeile, sonst wird die linke Seite zu breit */
	GtkWidget *angaben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	GtkWidget *neu = gtk_button_new_with_label("Angelegenheit hinzufügen");
	GtkWidget *ust = gtk_check_button_new_with_label("Umsatzsteuer 19 %");
	gchar *titel = g_strdup_printf("Abrechnung %s", akte ? akte : "");

	f->abr = sond_rvg_abrechnung_new();
	f->ungueltig = g_hash_table_new(NULL, NULL);
	f->abgewaehlt = g_hash_table_new(NULL, NULL);
	f->angelegt = angelegt;
	f->client = g_object_ref(client);
	f->akte_id = akte_id;
	f->akte = g_strdup(akte ? akte : "");
	f->wertfelder = g_ptr_array_new();
	f->spalte_werte = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	f->spalte_ag = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	f->spalte_anrechnung = gtk_size_group_new(GTK_SIZE_GROUP_HORIZONTAL);
	angelegenheit_anlegen(f);

	f->eingaben = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	f->ergebnis = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	rand_setzen(f->ergebnis, 10);

	g_signal_connect(neu, "clicked", G_CALLBACK(on_angelegenheit_neu), f);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(ust), TRUE);
	g_signal_connect(ust, "toggled", G_CALLBACK(on_ust_geaendert), f);
	gtk_box_append(GTK_BOX(fuss), neu);
	gtk_box_append(GTK_BOX(angaben), ust);
	f->ust = ust;
	f->nachweis = gtk_check_button_new_with_label("Zeiten als Anlage");
	gtk_widget_set_tooltip_text(f->nachweis, "In der Rechnung nur die Summe, die einzelnen "
			"Zeiten als Leistungsnachweis dahinter");
	gtk_check_button_set_active(GTK_CHECK_BUTTON(f->nachweis), TRUE);
	g_signal_connect(f->nachweis, "toggled", G_CALLBACK(on_nachweis_geaendert), f);
	gtk_box_append(GTK_BOX(angaben), f->nachweis);

	GtkWidget *laden = gtk_button_new_with_label("Laden …");

	g_signal_connect(laden, "clicked", G_CALLBACK(on_laden_clicked), f);
	gtk_box_append(GTK_BOX(fuss), laden);

	GtkWidget *kostenblatt = gtk_button_new_with_label("Aus Kostenblatt …");

	g_signal_connect(kostenblatt, "clicked", G_CALLBACK(on_kostenblatt_clicked), f);
	gtk_box_append(GTK_BOX(fuss), kostenblatt);

	GtkWidget *rechnung = gtk_button_new_with_label("Rechnung …");

	gtk_widget_set_hexpand(rechnung, TRUE);
	gtk_widget_set_halign(rechnung, GTK_ALIGN_END);
	gtk_widget_add_css_class(rechnung, "suggested-action");
	g_signal_connect(rechnung, "clicked", G_CALLBACK(on_rechnung_clicked), f);
	gtk_box_append(GTK_BOX(fuss), rechnung);

	gtk_box_append(GTK_BOX(links), rollbereich(f->eingaben));
	gtk_box_append(GTK_BOX(links), fuss);
	gtk_box_append(GTK_BOX(links), angaben);
	f->vorschuss = feld(f, angaben, "Zahlungen ohne Rechnung", FELD_BETRAG, &f->abr->vorschuss, 12, NULL);
	rand_setzen(links, 10);

	gtk_paned_set_start_child(GTK_PANED(teilung), links);
	gtk_paned_set_end_child(GTK_PANED(teilung), rollbereich(f->ergebnis));
	gtk_paned_set_position(GTK_PANED(teilung), 740);
	/* nie schmaler als ihr Inhalt, sonst ist er links abgeschnitten */
	gtk_paned_set_shrink_start_child(GTK_PANED(teilung), FALSE);

	f->fenster = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(f->fenster, titel);
	gtk_window_set_default_size(f->fenster, 1340, 760);
	gtk_window_set_transient_for(f->fenster, parent);
	gtk_window_set_destroy_with_parent(f->fenster, TRUE);
	gtk_window_set_child(f->fenster, teilung);
	g_object_set_data_full(G_OBJECT(f->fenster), "rvg", f, fenster_free);
	g_signal_connect(f->fenster, "close-request", G_CALLBACK(on_schliessen), f);

	eingaben_aufbauen(f);
	gtk_window_present(f->fenster);
	g_free(titel);
}
