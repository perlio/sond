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

#define ANREDE "{{anrede}}"
#define SPALTEN 6

typedef struct {
	const SondRvgRechnung *r;
	const SondRvgAbrechnung *abr;
	const SondRvgErgebnis *erg;
	gboolean eingesetzt;        /* der Rechnungstext */
	gboolean nummer;            /* steht in der Vorlage */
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
		return sond_rvg_anzahl(abr) > 1 ?
				g_strdup_printf("Angelegenheit %u: %s", i + 1, a->bezeichnung) :
				g_strdup(a->bezeichnung);

	return sond_rvg_anzahl(abr) > 1 ? g_strdup_printf("Angelegenheit %u", i + 1) : NULL;
}

static void spalten_anlegen(xmlNodePtr t) {
	for (gint i = 0; i < SPALTEN; i++) {
		gchar *stil = g_strdup_printf("rvg_spalte%d", i);

		sond_odt_attribut(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-column"),
				SOND_ODT_NS_TABLE, "table", "style-name", stil);
		g_free(stil);
	}
}

/* "Angelegenheit 2: Berufung" bzw. "Gesamtmandat" */
static gchar* zugehoerigkeit(const Fuellen *f, guint i) {
	return i == SOND_RVG_GESAMTMANDAT ? g_strdup("Gesamtmandat") : ueberschrift(f->abr, i);
}

/* stehen die Zeiten im Leistungsnachweis und in der Rechnung nur als Summe? */
static gboolean im_nachweis(const Fuellen *f, const SondRvgZeile *z) {
	return z->leistung && !f->abr->zeiten_einzeln;
}

/* Überschrift auf neuer Seite und Tabelle mit Kopfzeile; die Nummer setzt notfalls erst das
 * Ausfertigen ein */
static xmlNodePtr anlage_beginnen(const Fuellen *f, xmlNodePtr rumpf, const gchar *was,
		const gchar *name) {
	g_autofree gchar *kopf = g_strconcat("Anlage zur Rechnung Nr. ",
			f->r->nummer ? f->r->nummer : "{{rechnungsnummer}}", ": ", was, NULL);
	xmlNodePtr p = sond_odt_element(rumpf, SOND_ODT_NS_TEXT, "text", "p"), t = NULL;

	sond_odt_attribut(p, SOND_ODT_NS_TEXT, "text", "style-name", "rvg_anlage");
	xmlNodeAddContent(p, BAD_CAST kopf);
	t = sond_odt_element(rumpf, SOND_ODT_NS_TABLE, "table", "table");
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "name", name);
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "style-name", "rvg_tabelle");
	spalten_anlegen(t);

	return t;
}

static xmlNodePtr rumpf_suchen(xmlNodePtr bei) {
	xmlNodePtr rumpf = bei->parent;

	while (rumpf && !sond_odt_ist(rumpf, SOND_ODT_NS_OFFICE, "text"))
		rumpf = rumpf->parent;

	return rumpf;
}

/* Datum, Tätigkeit, Dauer, Stundensatz und Betrag je Zeiteintrag */
static void nachweis_bauen(const Fuellen *f, xmlNodePtr bei) {
	xmlNodePtr rumpf = rumpf_suchen(bei), t = NULL, r = NULL;
	guint angelegenheit = G_MAXUINT - 1, minuten = 0;
	gint64 gesamt = 0;

	for (guint i = 0; i < f->erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(f->erg->zeilen, i);
		const SondRvgPosition *p = z->leistung;

		if (!im_nachweis(f, z) || !rumpf)
			continue;
		if (!t) {
			t = anlage_beginnen(f, rumpf, "Leistungsnachweis", "Leistungsnachweis");
			r = reihe(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-header-rows"));
			zelle(r, "rvg_linie_unten", "rvg_fett", "Datum", 2);
			zelle(r, "rvg_linie_unten", "rvg_fett", "Tätigkeit", 1);
			zelle(r, "rvg_linie_unten", "rvg_rechts_fett", "Std.", 1);
			zelle(r, "rvg_linie_unten", "rvg_rechts_fett", "Satz €", 1);
			zelle(r, "rvg_linie_unten", "rvg_rechts_fett", "Betrag €", 1);
		}
		if (sond_rvg_anzahl(f->abr) > 1 && z->angelegenheit != angelegenheit) {
			g_autofree gchar *wozu = zugehoerigkeit(f, z->angelegenheit);

			angelegenheit = z->angelegenheit;
			if (wozu)
				zelle(reihe(t), "rvg_zelle", "rvg_fett", wozu, SPALTEN);
		}

		g_autofree gchar *dauer = sond_rvg_dauer_text(p->minuten);
		g_autofree gchar *satz = sond_rvg_betrag_text(p->stundensatz);
		g_autofree gchar *betrag = sond_rvg_betrag_text(z->betrag);
		g_autofree gchar *text = p->bearbeiter && p->bearbeiter[0] ?
				g_strdup_printf("%s%s(%s)", p->text ? p->text : "",
						p->text && p->text[0] ? " " : "", p->bearbeiter) :
				g_strdup(p->text);

		r = reihe(t);
		zelle(r, "rvg_zelle", "rvg_text", p->tag, 2);
		zelle(r, "rvg_zelle", "rvg_text", text, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", dauer, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", satz, 1);
		zelle(r, "rvg_zelle", "rvg_rechts", betrag, 1);
		minuten += p->minuten;
		gesamt += z->betrag;
	}
	if (t) {
		g_autofree gchar *dauer = sond_rvg_dauer_text(minuten);
		g_autofree gchar *text = g_strdup_printf("Summe, %s Std.", dauer);

		summe(t, text, gesamt, TRUE, "rvg_linie_oben");
	}
}

/* die Aufschlüsselung auf eigener Seite am Ende des Dokuments */
static void anlage_bauen(const Fuellen *f, xmlNodePtr bei) {
	g_autoptr(GPtrArray) auslagen = sond_rvg_auslagen(f->abr, f->erg);
	gint64 gesamt = 0;
	gboolean noetig = FALSE;
	xmlNodePtr rumpf = rumpf_suchen(bei);
	xmlNodePtr t = NULL, r = NULL;

	for (guint i = 0; i < auslagen->len; i++)
		noetig |= ((SondRvgAuslage*) g_ptr_array_index(auslagen, i))->anlage;
	if (!noetig)
		return;
	if (!rumpf)
		return;

	t = anlage_beginnen(f, rumpf, "Auslagen", "Anlage");
	r = reihe(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-header-rows"));
	zelle(r, "rvg_linie_unten", "rvg_fett", "VV", 2);
	zelle(r, "rvg_linie_unten", "rvg_fett", "Auslage", SPALTEN - 3);
	zelle(r, "rvg_linie_unten", "rvg_rechts_fett", "Betrag €", 1);

	for (guint i = 0; i < auslagen->len; i++) {
		const SondRvgAuslage *a = g_ptr_array_index(auslagen, i);

		if (!a->anlage)
			continue;
		for (guint k = 0; k < a->zeilen->len; k++) {
			const SondRvgZeile *z = g_ptr_array_index(a->zeilen, k);
			g_autofree gchar *betrag = sond_rvg_betrag_text(z->betrag);
			g_autofree gchar *wozu = NULL, *text = NULL;

			/* nur was zu einer von mehreren Angelegenheiten gehört, wird benannt */
			if (sond_rvg_anzahl(f->abr) > 1 && (z->angelegenheit == SOND_RVG_GESAMTMANDAT
					|| z->angelegenheit < sond_rvg_anzahl(f->abr)))
				wozu = zugehoerigkeit(f, z->angelegenheit);
			text = wozu ? g_strdup_printf("%s – %s", wozu, z->text) : g_strdup(z->text);
			r = reihe(t);
			zelle(r, "rvg_zelle", "rvg_text", z->nummer, 2);
			zelle(r, "rvg_zelle", "rvg_text", text, SPALTEN - 3);
			zelle(r, "rvg_zelle", "rvg_rechts", betrag, 1);
		}
		g_autofree gchar *zwischen = a->nummer ?
				g_strdup_printf("Summe Nr. %s", a->nummer) : g_strdup_printf("Summe %s", a->text);

		summe(t, zwischen, a->betrag, FALSE, "rvg_linie_oben");
		gesamt += a->betrag;
	}
	summe(t, "Summe der Anlage", gesamt, TRUE, "rvg_linie_oben");
}

static xmlNodePtr tabelle_bauen(const Fuellen *f, xmlNodePtr bei) {
	static const gchar *koepfe[SPALTEN] = { "Pos.", "VV", "Gebührentatbestand", "Wert", "Satz",
			"Betrag €" };
	const SondRvgErgebnis *erg = f->erg;
	xmlNodePtr t = xmlNewDocNode(bei->doc, NULL, BAD_CAST "table", NULL);
	xmlNodePtr r = NULL;
	guint angelegenheit = G_MAXUINT - 1;    /* noch keine */
	guint minuten = 0;      /* Zeiten, die zur Summenzeile auflaufen */
	gint64 zeiten = 0;

	/* erst einhängen, dann kennen die Kinder die Namensräume */
	xmlAddPrevSibling(bei, t);
	xmlSetNs(t, sond_odt_ns(bei, SOND_ODT_NS_TABLE, "table"));
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "name", "Gebuehren");
	sond_odt_attribut(t, SOND_ODT_NS_TABLE, "table", "style-name", "rvg_tabelle");
	spalten_anlegen(t);
	r = reihe(sond_odt_element(t, SOND_ODT_NS_TABLE, "table", "table-header-rows"));
	for (gint i = 0; i < SPALTEN; i++)
		zelle(r, "rvg_linie_unten", i >= 3 ? "rvg_rechts_fett" : "rvg_fett", koepfe[i], 1);

	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		/* erst die Gebühren; Auslagen und Durchlaufendes folgen */
		if (sond_rvg_zeile_ist_auslage(z) || z->ohne_ust)
			continue;

		gchar *pos = z->position ?
				g_strdup_printf("%u.%u", z->angelegenheit + 1, z->position) : NULL;
		gchar *wert = z->wert ? sond_rvg_betrag_text(z->wert) : NULL;
		gchar *satz = z->satz ? sond_rvg_satz_text(z->satz) : NULL;
		gchar *betrag = sond_rvg_betrag_text(z->betrag);

		if (z->angelegenheit != angelegenheit) {
			/* die Stornorechnung hat keine Angelegenheiten */
			gchar *kopf = f->abr->angelegenheiten->len ?
					ueberschrift(f->abr, z->angelegenheit) : NULL;

			angelegenheit = z->angelegenheit;
			if (kopf)
				zelle(reihe(t), "rvg_zelle", "rvg_fett", kopf, SPALTEN);
			g_free(kopf);
		}
		if (im_nachweis(f, z)) {
			const SondRvgZeile *n = i + 1 < erg->zeilen->len ?
					g_ptr_array_index(erg->zeilen, i + 1) : NULL;

			minuten += z->leistung->minuten;
			zeiten += z->betrag;
			/* eine Zeile je Angelegenheit, sobald keine Zeit mehr folgt */
			if (!n || !im_nachweis(f, n) || n->angelegenheit != z->angelegenheit) {
				g_autofree gchar *dauer = sond_rvg_dauer_text(minuten);
				g_autofree gchar *text = g_strdup_printf(
						"Zeitvergütung, %s Std. (siehe Anlage)", dauer);
				g_autofree gchar *summe_text = sond_rvg_betrag_text(zeiten);

				r = reihe(t);
				zelle(r, "rvg_zelle", "rvg_text", NULL, 2);
				zelle(r, "rvg_zelle", "rvg_text", text, SPALTEN - 3);
				zelle(r, "rvg_zelle", "rvg_rechts", summe_text, 1);
				minuten = 0;
				zeiten = 0;
			}
			g_free(pos);
			g_free(wert);
			g_free(satz);
			g_free(betrag);
			continue;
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

	g_autoptr(GPtrArray) auslagen = sond_rvg_auslagen(f->abr, erg);

	/* die Stornorechnung nennt nur einen Nettobetrag */
	if (!f->abr->angelegenheiten->len)
		summe(t, "Netto", erg->netto_voll, FALSE, "rvg_linie_oben");
	else
		summe(t, "Gesamt Gebühren netto", erg->gebuehren, TRUE, "rvg_linie_oben");
	for (guint i = 0; i < auslagen->len; i++) {
		const SondRvgAuslage *a = g_ptr_array_index(auslagen, i);
		g_autofree gchar *text = g_strconcat(a->text, a->anlage ? " (siehe Anlage)" : "", NULL);
		g_autofree gchar *betrag = sond_rvg_betrag_text(a->betrag);

		r = reihe(t);
		zelle(r, "rvg_zelle", "rvg_text", NULL, 1);
		zelle(r, "rvg_zelle", "rvg_text", a->nummer, 1);
		zelle(r, "rvg_zelle", "rvg_text", text, SPALTEN - 3);
		zelle(r, "rvg_zelle", "rvg_rechts", betrag, 1);
	}
	if (auslagen->len)
		summe(t, "Gesamt Auslagen netto", erg->netto_voll - erg->gebuehren, TRUE,
				"rvg_linie_oben");
	for (guint i = 0; i < erg->abzuege->len; i++) {
		const SondRvgAbzug *z = g_ptr_array_index(erg->abzuege, i);
		gchar *netto = sond_rvg_betrag_text(z->netto);
		gchar *ust = sond_rvg_betrag_text(z->ust);
		gchar *text = g_strdup_printf("abzüglich Rechnung Nr. %s vom %s (netto %s zzgl. USt %s)",
				z->nummer, z->datum, netto, ust);

		summe(t, text, -z->netto, FALSE, "rvg_zelle");
		g_free(text);
		g_free(ust);
		g_free(netto);
	}
	if (erg->abzuege->len || auslagen->len)
		summe(t, "Zwischensumme netto", erg->netto, FALSE, "rvg_linie_oben");
	if (f->abr->ust_prozent) {
		gchar *text = g_strdup_printf("Umsatzsteuer %d %% (VV 7008)", f->abr->ust_prozent);

		summe(t, text, erg->ust, FALSE, "rvg_zelle");
		g_free(text);
	}
	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);
		g_autofree gchar *text = NULL;

		if (!z->ohne_ust)
			continue;
		text = g_strdup_printf("%s (ohne USt)", z->text);
		summe(t, text, z->betrag, FALSE, "rvg_zelle");
	}
	summe(t, "Gesamtbetrag", erg->brutto, TRUE, "rvg_zelle");
	if (f->abr->vorschuss)
		summe(t, "abzüglich Zahlungen ohne Rechnung", -f->abr->vorschuss, FALSE, "rvg_zelle");
	if (erg->offen) {
		summe(t, "Zu zahlen aus dieser Rechnung", erg->zahlbetrag, TRUE, "rvg_zelle");
		for (guint i = 0; i < erg->abzuege->len; i++) {
			const SondRvgAbzug *z = g_ptr_array_index(erg->abzuege, i);
			gchar *text = NULL;

			if (!z->offen)
				continue;
			text = g_strdup_printf("zuzüglich noch offen aus Rechnung Nr. %s", z->nummer);
			summe(t, text, z->offen, FALSE, "rvg_zelle");
			g_free(text);
		}
		summe(t, "Insgesamt noch zu zahlen", erg->zahlbetrag + erg->offen, TRUE, "rvg_zelle");
	} else if (f->abr->vorschuss || erg->abzuege->len)
		summe(t, "Zahlbetrag", erg->zahlbetrag, TRUE, "rvg_zelle");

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

	/* die Überschrift der Anlage beginnt eine neue Seite */
	s = stil_neu(stile, "rvg_anlage", "paragraph");
	p = sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "paragraph-properties");
	sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "break-before", "page");
	sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "margin-bottom", "0.4cm");
	p = sond_odt_element(s, SOND_ODT_NS_STYLE, "style", "text-properties");
	sond_odt_attribut(p, SOND_ODT_NS_FO, "fo", "font-weight", "bold");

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

/* die Betreffzeilen der Akte, darunter Nummer und Leistungszeitraum der Rechnung */
static gchar* betreff_bilden(const SondRvgRechnung *r) {
	GString *s = g_string_new(r->betreffzeilen);

	g_string_append_printf(s, "%s%s Nr. %s", s->len ? "\n" : "",
			r->storno ? "Stornorechnung" : "Rechnung",
			r->nummer ? r->nummer : "{{rechnungsnummer}}");
	if (r->zeitraum && r->zeitraum[0])
		g_string_append_printf(s, "\nLeistungszeitraum: %s", r->zeitraum);

	return g_string_free(s, FALSE);
}

static gchar* wert_fuer(const gchar *name, gpointer data) {
	Fuellen *f = data;
	const gchar *wert = NULL;

	/* ohne Wert bleibt der Platzhalter bis zum Ausfertigen stehen */
	if (g_str_equal(name, "rechnungsnummer")) {
		f->nummer = TRUE;
		return g_strdup(f->r->nummer);
	} else if (g_str_equal(name, "betreffzeilen")) {
		f->nummer = TRUE;
		return betreff_bilden(f->r);
	} else if (g_str_equal(name, "datum"))
		return g_strdup(f->r->datum);
	else if (g_str_equal(name, "empfaenger") || g_str_equal(name, "anschrift"))
		wert = f->r->empfaenger;
	else if (g_str_equal(name, "anrede"))
		wert = f->r->anrede;
	else if (g_str_equal(name, "unser_zeichen"))
		wert = f->r->unser_zeichen;
	else if (g_str_equal(name, "akte"))
		wert = f->r->akte;
	else if (g_str_equal(name, "regnr"))
		wert = f->r->regnr;
	else if (g_str_equal(name, "kurzbez"))
		wert = f->r->kurzbez;
	else if (g_str_equal(name, "leistungszeitraum"))
		wert = f->r->zeitraum;
	else if (g_str_equal(name, "zahlbetrag"))
		return sond_rvg_betrag_text(f->erg->zahlbetrag + f->erg->offen);
	else
		return NULL; /* Unbekanntes bleibt stehen */

	return g_strdup(wert ? wert : "");
}

static void stile(xmlDocPtr content, gpointer data) {
	stile_anlegen(content);
}

/* ein Absatz vor @bei, in dessen Format */
static void zeile_davor(xmlNodePtr bei, const gchar *text) {
	xmlNodePtr p = xmlDocCopyNode(bei, bei->doc, 2);       /* ohne Inhalt */

	xmlAddPrevSibling(bei, p);
	xmlNodeAddContent(p, BAD_CAST text);
}

/* Zeitvergütung ohne eine Gebühr nach dem VV: die Rechnung beruft sich nicht auf das RVG */
static gboolean nur_zeiten(const Fuellen *f) {
	gboolean zeit = FALSE;

	for (guint i = 0; i < f->erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(f->erg->zeilen, i);

		if (z->art == SOND_RVG_ZEILE_GEBUEHR)
			return FALSE;
		zeit |= z->leistung != NULL;
	}

	return zeit;
}

static void rechnungstext_bauen(const Fuellen *f, xmlNodePtr p) {
	gboolean storno = f->r->storno;
	gint64 zahlen = f->erg->zahlbetrag + f->erg->offen;

	zeile_davor(p, "");
	if (!storno) {
		zeile_davor(p, nur_zeiten(f) ? "Für unsere Tätigkeit berechnen wir:" :
				"Für unsere Tätigkeit berechnen wir nach dem RVG:");
		zeile_davor(p, "");
	}
	tabelle_bauen(f, p);
	nachweis_bauen(f, p);
	anlage_bauen(f, p);
	if (!storno && zahlen > 0) {
		g_autofree gchar *betrag = sond_rvg_betrag_text(zahlen);
		g_autofree gchar *text = g_strdup_printf(
				"Bitte überweisen Sie %s € unter Angabe der Rechnungsnummer.", betrag);

		zeile_davor(p, "");
		zeile_davor(p, text);
	}
}

/* hinter den Absatz mit der Anrede; er selbst bleibt */
static gboolean text_absatz(xmlNodePtr p, gpointer data) {
	Fuellen *f = data;
	xmlChar *inhalt = xmlNodeGetContent(p);
	gboolean hier = !f->eingesetzt && strstr((const gchar*) inhalt, ANREDE);

	xmlFree(inhalt);
	if (hier) {
		xmlNodePtr ende = xmlDocCopyNode(p, p->doc, 2);

		xmlAddNextSibling(p, ende);
		rechnungstext_bauen(f, ende);
		xmlUnlinkNode(ende);
		xmlFreeNode(ende);
		f->eingesetzt = TRUE;
	}

	return FALSE;
}

static gboolean pruefen(gpointer data, GError **error) {
	const Fuellen *f = data;

	if (!f->eingesetzt) {
		fehler(error, "In der Vorlage fehlt %s", ANREDE);

		return FALSE;
	}
	if (!f->nummer) {
		fehler(error, "In der Vorlage fehlt %s", "{{betreffzeilen}}");

		return FALSE;
	}

	return TRUE;
}

gboolean sond_rvg_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondRvgRechnung *r,
		const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg, GError **error) {
	Fuellen f = { r, abr, erg, FALSE, FALSE };
	SondOdtFuellung fuellung = { wert_fuer, stile, text_absatz, pruefen, &f };

	return sond_odt_erstellen(vorlage, ziel, &fuellung, error);
}
