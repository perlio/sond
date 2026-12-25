/*
 sond (sond_rvg_odt.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_rvg_odt.h"

#include <string.h>
#include <gio/gio.h>

#include "../sond_odt.h"

#define TABELLE "{{gebuehrentabelle}}"
#define SPALTEN 6

typedef struct {
	const SondRvgRechnung *r;
	const SondRvgAbrechnung *abr;
	const SondRvgErgebnis *erg;
	gboolean tabelle;           /* wurde eingesetzt */
	gboolean nummer;
} Fuellen;

static void fehler(GError **error, const gchar *format, const gchar *text) {
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, format, text);
}

/* ---------------------------------------------------------------------------------------- */
/* Gebührentabelle                                                                          */

static void absatz(xmlNodePtr zelle, const gchar *stil, const gchar *text) {
	xmlNodePtr p = sond_odt_element(zelle, SOND_ODT_NS_TEXT, "text", "p");

	sond_odt_attribut(p, SOND_ODT_NS_TEXT, "text", "style-name", stil);
	if (text)
		xmlNodeAddContent(p, BAD_CAST text);
}

static xmlNodePtr zelle(xmlNodePtr reihe, const gchar *zellstil, const gchar *stil,
		const gchar *text, gint breite) {
	xmlNodePtr z = sond_odt_element(reihe, SOND_ODT_NS_TABLE, "table", "table-cell");

	sond_odt_attribut(z, SOND_ODT_NS_TABLE, "table", "style-name", zellstil);
	sond_odt_attribut(z, SOND_ODT_NS_OFFICE, "office", "value-type", "string");
	if (breite > 1) {
		gchar *n = g_strdup_printf("%d", breite);

		sond_odt_attribut(z, SOND_ODT_NS_TABLE, "table", "number-columns-spanned", n);
		g_free(n);
	}
	absatz(z, stil, text);
	for (gint i = 1; i < breite; i++)
		sond_odt_element(reihe, SOND_ODT_NS_TABLE, "table", "covered-table-cell");

	return z;
}

static xmlNodePtr reihe(xmlNodePtr tabelle) {
	return sond_odt_element(tabelle, SOND_ODT_NS_TABLE, "table", "table-row");
}

static void summe(xmlNodePtr tabelle, const gchar *text, gint64 cent, gboolean fett,
		const gchar *zellstil) {
	xmlNodePtr r = reihe(tabelle);
	gchar *betrag = sond_rvg_betrag_text(cent);

	zelle(r, zellstil, fett ? "rvg_fett" : "rvg_text", text, SPALTEN - 1);
	zelle(r, zellstil, fett ? "rvg_rechts_fett" : "rvg_rechts", betrag, 1);
	g_free(betrag);
}

static gchar* ueberschrift(const SondRvgAbrechnung *abr, guint i) {
	const SondRvgAngelegenheit *a = NULL;

	if (i == SOND_RVG_GESAMTMANDAT)
		return g_strdup("Auslagen für das Gesamtmandat");

	a = g_ptr_array_index(abr->angelegenheiten, i);
	if (a->bezeichnung)
		return abr->angelegenheiten->len > 1 ?
				g_strdup_printf("Angelegenheit %u: %s", i + 1, a->bezeichnung) :
				g_strdup(a->bezeichnung);

	return abr->angelegenheiten->len > 1 ? g_strdup_printf("Angelegenheit %u", i + 1) : NULL;
}

static xmlNodePtr tabelle_bauen(const Fuellen *f, xmlNodePtr bei) {
	static const gchar *koepfe[SPALTEN] = { "Pos.", "VV", "Gebührentatbestand", "Wert", "Satz",
			"Betrag €" };
	const SondRvgErgebnis *erg = f->erg;
	xmlNodePtr t = xmlNewDocNode(bei->doc, NULL, BAD_CAST "table", NULL);
	xmlNodePtr r = NULL;
	guint angelegenheit = 0;

	/* erst einhängen, dann kennen die Kinder die Namensräume */
	xmlAddPrevSibling(bei, t);
	xmlSetNs(t, sond_odt_ns(bei, SOND_ODT_NS_TABLE, "table"));
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "name", "Gebuehren");
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "style-name", "rvg_tabelle");
	for (gint i = 0; i < SPALTEN; i++) {
		gchar *stil = g_strdup_printf("rvg_spalte%d", i);

		sond_odt_attribut(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-column"), SOND_ODT_NS_TABLE, "table", "style-name",
				stil);
		g_free(stil);
	}

	r = reihe(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-header-rows"));
	for (gint i = 0; i < SPALTEN; i++)
		zelle(r, "rvg_linie_unten", i >= 3 ? "rvg_rechts_fett" : "rvg_fett", koepfe[i], 1);

	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);
		gchar *pos = z->position ?
				g_strdup_printf("%u.%u", z->angelegenheit + 1, z->position) : NULL;
		gchar *wert = z->wert ? sond_rvg_betrag_text(z->wert) : NULL;
		gchar *satz = z->satz ? sond_rvg_satz_text(z->satz) : NULL;
		gchar *betrag = sond_rvg_betrag_text(z->betrag);

		if (i == 0 || z->angelegenheit != angelegenheit) {
			gchar *kopf = ueberschrift(f->abr, z->angelegenheit);

			angelegenheit = z->angelegenheit;
			if (kopf)
				zelle(reihe(t), "rvg_zelle", "rvg_fett", kopf, SPALTEN);
			g_free(kopf);
		}
		r = reihe(t);
		zelle(r, "rvg_zelle", "rvg_text", pos, 1);
		zelle(r, "rvg_zelle", "rvg_text", z->nummer, 1);
		zelle(r, "rvg_zelle", "rvg_text", z->text, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", wert, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", satz, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", betrag, 1);
		g_free(pos);
		g_free(wert);
		g_free(satz);
		g_free(betrag);
	}

	summe(t, "Netto", erg->netto, FALSE, "rvg_linie_oben");
	if (f->abr->ust_prozent) {
		gchar *text = g_strdup_printf("Umsatzsteuer %d %% (VV 7008)", f->abr->ust_prozent);

		summe(t, text, erg->ust, FALSE, "rvg_zelle");
		g_free(text);
	}
	if (erg->durchlaufend)
		summe(t, "Durchlaufende Posten", erg->durchlaufend, FALSE, "rvg_zelle");
	summe(t, "Gesamtbetrag", erg->brutto, TRUE, "rvg_zelle");
	if (f->abr->vorschuss) {
		summe(t, "abzüglich Vorschüsse", -f->abr->vorschuss, FALSE, "rvg_zelle");
		summe(t, "Zahlbetrag", erg->zahlbetrag, TRUE, "rvg_zelle");
	}

	return t;
}

static xmlNodePtr stil_neu(xmlNodePtr stile, const gchar *name, const gchar *familie) {
	xmlNodePtr s = sond_odt_element(stile, SOND_ODT_NS_STYLE, "style", "style");

	sond_odt_attribut(s, SOND_ODT_NS_STYLE, "style", "name", name);
	sond_odt_attribut(s, SOND_ODT_NS_STYLE, "style", "family", familie);

	return s;
}

/* die Formate der Tabelle als automatische Stile in content.xml */
static void stile_anlegen(xmlDocPtr doc) {
	static const gchar *breiten[SPALTEN] = { "1.1cm", "1.4cm", "8.3cm", "2.4cm", "1.2cm",
			"2.6cm" };
	xmlNodePtr wurzel = xmlDocGetRootElement(doc);
	xmlNodePtr stile = NULL, s = NULL, p = NULL;

	for (xmlNodePtr n = wurzel->children; n; n = n->next) {
		if (sond_odt_ist(n, SOND_ODT_NS_OFFICE, "automatic-styles"))
			stile = n;
	}
	if (!stile) {
		stile = xmlNewDocNode(doc, NULL, BAD_CAST "automatic-styles", NULL);
		xmlSetNs(stile, sond_odt_ns(wurzel, SOND_ODT_NS_OFFICE, "office"));
		/* muss vor office:body stehen */
		for (xmlNodePtr n = wurzel->children; n; n = n->next) {
			if (sond_odt_ist(n, SOND_ODT_NS_OFFICE, "body")) {
				xmlAddPrevSibling(n, stile);
				break;
			}
		}
	}

	s = stil_neu(stile, "rvg_tabelle", "table");
	p = sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "table-properties");
	sond_odt_attribut(p, SOND_ODT_NS_STYLE, "style", "width", "17cm");
	sond_odt_attribut(p, SOND_ODT_NS_TABLE, "table", "align", "margins");

	for (gint i = 0; i < SPALTEN; i++) {
		gchar *name = g_strdup_printf("rvg_spalte%d", i);

		s = stil_neu(stile, name, "table-column");
		sond_odt_attribut(sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "table-column-properties"), SOND_ODT_NS_STYLE, "style",
				"column-width", breiten[i]);
		g_free(name);
	}

	for (gint i = 0; i < 3; i++) {
		static const gchar *namen[] = { "rvg_zelle", "rvg_linie_unten", "rvg_linie_oben" };
		static const gchar *rand[] = { NULL, "border-bottom", "border-top" };

		s = stil_neu(stile, namen[i], "table-cell");
		p = sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "table-cell-properties");
		sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "padding", "0.05cm");
		if (rand[i])
			sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", rand[i], "0.5pt solid #000000");
	}

	for (gint i = 0; i < 4; i++) {
		static const gchar *namen[] = { "rvg_text", "rvg_rechts", "rvg_fett", "rvg_rechts_fett" };

		s = stil_neu(stile, namen[i], "paragraph");
		if (i == 1 || i == 3)
			sond_odt_attribut(sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "paragraph-properties"), SOND_ODT_NS_FO, "fo",
					"text-align", "end");
		p = sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "text-properties");
		sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "font-size", "10pt");
		if (i >= 2)
			sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "font-weight", "bold");
	}
}

/* ---------------------------------------------------------------------------------------- */
/* Platzhalter                                                                              */

static gchar* wert_fuer(const gchar *name, gpointer data) {
	Fuellen *f = data;
	const gchar *wert = NULL;

	if (g_str_equal(name, "rechnungsnummer")) {
		f->nummer = TRUE;
		wert = f->r->nummer;
	} else if (g_str_equal(name, "datum"))
		wert = f->r->datum;
	else if (g_str_equal(name, "empfaenger"))
		wert = f->r->empfaenger;
	else if (g_str_equal(name, "akte"))
		wert = f->r->akte;
	else if (g_str_equal(name, "leistungszeitraum"))
		wert = f->r->zeitraum;
	else if (g_str_equal(name, "zahlbetrag"))
		return sond_rvg_betrag_text(f->erg->zahlbetrag);
	else
		return NULL; /* Unbekanntes bleibt stehen */

	return g_strdup(wert ? wert : "");
}

static void stile(xmlDocPtr content, gpointer data) {
	stile_anlegen(content);
}

static gboolean tabellen_absatz(xmlNodePtr p, gpointer data) {
	Fuellen *f = data;
	xmlChar *inhalt = xmlNodeGetContent(p);
	gboolean tabelle = g_str_equal(g_strstrip((gchar*) inhalt), TABELLE);

	xmlFree(inhalt);
	if (tabelle) {
		tabelle_bauen(f, p);
		f->tabelle = TRUE;
	}

	return tabelle;
}

static gboolean pruefen(gpointer data, GError **error) {
	const Fuellen *f = data;

	if (!f->tabelle) {
		fehler(error, "In der Vorlage fehlt ein Absatz mit %s", TABELLE);

		return FALSE;
	}
	if (!f->nummer) {
		fehler(error, "In der Vorlage fehlt %s", "{{rechnungsnummer}}");

		return FALSE;
	}

	return TRUE;
}

gboolean sond_rvg_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondRvgRechnung *r,
		const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg, GError **error) {
	Fuellen f = { r, abr, erg, FALSE, FALSE };
	SondOdtFuellung fuellung = { wert_fuer, stile, tabellen_absatz, pruefen, &f };

	return sond_odt_erstellen(vorlage, ziel, &fuellung, error);
}

gboolean sond_rvg_odt_vorlage_schreiben(const gchar *pfad, GError **error) {
	static const gchar *absaetze[] = {
			"Kanzlei – Briefkopf in dieser Vorlage anpassen", "", "{{empfaenger}}", "",
			"{{datum}}", "", "Rechnung Nr. {{rechnungsnummer}}", "Akte: {{akte}}",
			"Leistungszeitraum: {{leistungszeitraum}}", "",
			"für unsere Tätigkeit berechnen wir nach dem RVG:", "", TABELLE, "",
			"Bitte überweisen Sie {{zahlbetrag}} € unter Angabe der Rechnungsnummer.",
			"Steuernummer: …   IBAN: …", "", "", "Rechtsanwalt" };
	return sond_odt_vorlage_schreiben(pfad, absaetze, G_N_ELEMENTS(absaetze), error);
}
