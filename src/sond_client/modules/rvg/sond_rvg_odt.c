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

/*
 * Die Vorlage wird kopiert und in content.xml und styles.xml (Kopf- und Fußzeilen) ausgefüllt.
 * LibreOffice verteilt getippten Text oft auf mehrere text:span, deshalb werden die Platzhalter
 * im zusammengesetzten Text eines Absatzes gesucht.
 */

#include "sond_rvg_odt.h"

#include <stdlib.h>
#include <string.h>
#include <zip.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#define NS_OFFICE "urn:oasis:names:tc:opendocument:xmlns:office:1.0"
#define NS_TEXT "urn:oasis:names:tc:opendocument:xmlns:text:1.0"
#define NS_TABLE "urn:oasis:names:tc:opendocument:xmlns:table:1.0"
#define NS_STYLE "urn:oasis:names:tc:opendocument:xmlns:style:1.0"
#define NS_FO "urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"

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
/* XML-Hilfen                                                                               */

static xmlNsPtr ns(xmlNodePtr bei, const gchar *href, const gchar *praefix) {
	xmlNsPtr n = xmlSearchNsByHref(bei->doc, bei, BAD_CAST href);

	/* in der Wurzel nachtragen, was die Vorlage nicht deklariert */
	return n ? n : xmlNewNs(xmlDocGetRootElement(bei->doc), BAD_CAST href, BAD_CAST praefix);
}

static xmlNodePtr element(xmlNodePtr eltern, const gchar *href, const gchar *praefix,
		const gchar *name) {
	xmlNodePtr n = xmlNewDocNode(eltern->doc, NULL, BAD_CAST name, NULL);

	xmlAddChild(eltern, n);
	xmlSetNs(n, ns(eltern, href, praefix));

	return n;
}

static void attribut(xmlNodePtr n, const gchar *href, const gchar *praefix, const gchar *name,
		const gchar *wert) {
	xmlSetNsProp(n, ns(n, href, praefix), BAD_CAST name, BAD_CAST wert);
}

static gboolean ist(xmlNodePtr n, const gchar *href, const gchar *name) {
	return n->type == XML_ELEMENT_NODE && n->ns
			&& xmlStrEqual(n->ns->href, BAD_CAST href) && xmlStrEqual(n->name, BAD_CAST name);
}

static gboolean ist_absatz(xmlNodePtr n) {
	return ist(n, NS_TEXT, "p") || ist(n, NS_TEXT, "h");
}

/* ---------------------------------------------------------------------------------------- */
/* Gebührentabelle                                                                          */

static void absatz(xmlNodePtr zelle, const gchar *stil, const gchar *text) {
	xmlNodePtr p = element(zelle, NS_TEXT, "text", "p");

	attribut(p, NS_TEXT, "text", "style-name", stil);
	if (text)
		xmlNodeAddContent(p, BAD_CAST text);
}

static xmlNodePtr zelle(xmlNodePtr reihe, const gchar *zellstil, const gchar *stil,
		const gchar *text, gint breite) {
	xmlNodePtr z = element(reihe, NS_TABLE, "table", "table-cell");

	attribut(z, NS_TABLE, "table", "style-name", zellstil);
	attribut(z, NS_OFFICE, "office", "value-type", "string");
	if (breite > 1) {
		gchar *n = g_strdup_printf("%d", breite);

		attribut(z, NS_TABLE, "table", "number-columns-spanned", n);
		g_free(n);
	}
	absatz(z, stil, text);
	for (gint i = 1; i < breite; i++)
		element(reihe, NS_TABLE, "table", "covered-table-cell");

	return z;
}

static xmlNodePtr reihe(xmlNodePtr tabelle) {
	return element(tabelle, NS_TABLE, "table", "table-row");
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
	xmlSetNs(t, ns(bei, NS_TABLE, "table"));
	attribut(t, NS_TABLE, "table", "name", "Gebuehren");
	attribut(t, NS_TABLE, "table", "style-name", "rvg_tabelle");
	for (gint i = 0; i < SPALTEN; i++) {
		gchar *stil = g_strdup_printf("rvg_spalte%d", i);

		attribut(element(t, NS_TABLE, "table", "table-column"), NS_TABLE, "table", "style-name",
				stil);
		g_free(stil);
	}

	r = reihe(element(t, NS_TABLE, "table", "table-header-rows"));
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
	xmlNodePtr s = element(stile, NS_STYLE, "style", "style");

	attribut(s, NS_STYLE, "style", "name", name);
	attribut(s, NS_STYLE, "style", "family", familie);

	return s;
}

/* die Formate der Tabelle als automatische Stile in content.xml */
static void stile_anlegen(xmlDocPtr doc) {
	static const gchar *breiten[SPALTEN] = { "1.1cm", "1.4cm", "8.3cm", "2.4cm", "1.2cm",
			"2.6cm" };
	xmlNodePtr wurzel = xmlDocGetRootElement(doc);
	xmlNodePtr stile = NULL, s = NULL, p = NULL;

	for (xmlNodePtr n = wurzel->children; n; n = n->next) {
		if (ist(n, NS_OFFICE, "automatic-styles"))
			stile = n;
	}
	if (!stile) {
		stile = xmlNewDocNode(doc, NULL, BAD_CAST "automatic-styles", NULL);
		xmlSetNs(stile, ns(wurzel, NS_OFFICE, "office"));
		/* muss vor office:body stehen */
		for (xmlNodePtr n = wurzel->children; n; n = n->next) {
			if (ist(n, NS_OFFICE, "body")) {
				xmlAddPrevSibling(n, stile);
				break;
			}
		}
	}

	s = stil_neu(stile, "rvg_tabelle", "table");
	p = element(s, NS_STYLE, "style", "table-properties");
	attribut(p, NS_STYLE, "style", "width", "17cm");
	attribut(p, NS_TABLE, "table", "align", "margins");

	for (gint i = 0; i < SPALTEN; i++) {
		gchar *name = g_strdup_printf("rvg_spalte%d", i);

		s = stil_neu(stile, name, "table-column");
		attribut(element(s, NS_STYLE, "style", "table-column-properties"), NS_STYLE, "style",
				"column-width", breiten[i]);
		g_free(name);
	}

	for (gint i = 0; i < 3; i++) {
		static const gchar *namen[] = { "rvg_zelle", "rvg_linie_unten", "rvg_linie_oben" };
		static const gchar *rand[] = { NULL, "border-bottom", "border-top" };

		s = stil_neu(stile, namen[i], "table-cell");
		p = element(s, NS_STYLE, "style", "table-cell-properties");
		attribut(p, NS_FO, "fo", "padding", "0.05cm");
		if (rand[i])
			attribut(p, NS_FO, "fo", rand[i], "0.5pt solid #000000");
	}

	for (gint i = 0; i < 4; i++) {
		static const gchar *namen[] = { "rvg_text", "rvg_rechts", "rvg_fett", "rvg_rechts_fett" };

		s = stil_neu(stile, namen[i], "paragraph");
		if (i == 1 || i == 3)
			attribut(element(s, NS_STYLE, "style", "paragraph-properties"), NS_FO, "fo",
					"text-align", "end");
		p = element(s, NS_STYLE, "style", "text-properties");
		attribut(p, NS_FO, "fo", "font-size", "10pt");
		if (i >= 2)
			attribut(p, NS_FO, "fo", "font-weight", "bold");
	}
}

/* ---------------------------------------------------------------------------------------- */
/* Platzhalter                                                                              */

static void textknoten(xmlNodePtr n, GPtrArray *knoten) {
	for (xmlNodePtr k = n->children; k; k = k->next) {
		if (k->type == XML_TEXT_NODE)
			g_ptr_array_add(knoten, k);
		else if (k->type == XML_ELEMENT_NODE && !ist_absatz(k))
			textknoten(k, knoten);
	}
}

static gchar* wert_fuer(Fuellen *f, const gchar *name) {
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

/* Zeilenumbrüche eines Textknotens zu text:line-break */
static void umbrueche(xmlNodePtr k) {
	gchar **zeilen = NULL;
	xmlNodePtr nach = k;

	if (!k->content || !strchr((const gchar*) k->content, '\n'))
		return;
	zeilen = g_strsplit((const gchar*) k->content, "\n", -1);
	xmlNodeSetContent(k, NULL);
	xmlNodeAddContent(k, BAD_CAST zeilen[0]);
	for (guint i = 1; zeilen[i]; i++) {
		xmlNodePtr bruch = xmlNewDocNode(k->doc, NULL, BAD_CAST "line-break", NULL);
		xmlNodePtr text = xmlNewDocText(k->doc, BAD_CAST zeilen[i]);

		xmlSetNs(bruch, ns(k->parent, NS_TEXT, "text"));
		xmlAddNextSibling(nach, bruch);
		nach = xmlAddNextSibling(bruch, text);
	}
	g_strfreev(zeilen);
}

static void absatz_fuellen(Fuellen *f, xmlNodePtr p) {
	GPtrArray *knoten = g_ptr_array_new();
	GPtrArray *texte = g_ptr_array_new_with_free_func(g_free);
	GString *alles = g_string_new(NULL);
	GArray *anfang = g_array_new(FALSE, FALSE, sizeof(gsize));
	gssize ende = 0;

	textknoten(p, knoten);
	for (guint i = 0; i < knoten->len; i++) {
		xmlNodePtr k = g_ptr_array_index(knoten, i);
		const gchar *text = k->content ? (const gchar*) k->content : "";

		g_array_append_val(anfang, alles->len);
		g_ptr_array_add(texte, g_strdup(text));
		g_string_append(alles, text);
	}

	/* von hinten, dann bleiben die Stellen davor gültig */
	ende = alles->len;
	for (;;) {
		const gchar *zu = g_strrstr_len(alles->str, ende, "}}");
		const gchar *auf = zu ? g_strrstr_len(alles->str, zu - alles->str, "{{") : NULL;
		gsize von = 0, bis = 0;
		gchar *name = NULL, *wert = NULL;

		if (!auf)
			break;
		von = auf - alles->str;
		bis = zu - alles->str + 2;
		name = g_strndup(auf + 2, zu - auf - 2);
		wert = wert_fuer(f, name);
		g_free(name);
		ende = von;
		if (!wert)
			continue;

		for (guint i = knoten->len; i > 0; i--) {
			gsize a = g_array_index(anfang, gsize, i - 1);
			gchar *text = g_ptr_array_index(texte, i - 1);
			gsize laenge = strlen(text);
			GString *neu = NULL;

			if (a >= bis || a + laenge <= von)
				continue;
			neu = g_string_new_len(text, von > a ? von - a : 0);
			if (von >= a)
				g_string_append(neu, wert);
			if (bis < a + laenge)
				g_string_append(neu, text + (bis - a));
			g_free(text);
			texte->pdata[i - 1] = g_string_free(neu, FALSE);
		}
		g_free(wert);
	}

	for (guint i = 0; i < knoten->len; i++) {
		xmlNodePtr k = g_ptr_array_index(knoten, i);

		if (g_strcmp0((const gchar*) k->content, g_ptr_array_index(texte, i)) != 0) {
			xmlNodeSetContent(k, NULL);
			xmlNodeAddContent(k, BAD_CAST g_ptr_array_index(texte, i));
			umbrueche(k);
		}
	}

	g_array_unref(anfang);
	g_string_free(alles, TRUE);
	g_ptr_array_unref(texte);
	g_ptr_array_unref(knoten);
}

static void durchlaufen(Fuellen *f, xmlNodePtr n, gboolean tabelle_erlaubt) {
	xmlNodePtr naechster = NULL;

	for (xmlNodePtr k = n->children; k; k = naechster) {
		naechster = k->next;
		if (k->type != XML_ELEMENT_NODE)
			continue;
		if (ist_absatz(k) && tabelle_erlaubt) {
			xmlChar *inhalt = xmlNodeGetContent(k);
			gboolean tabelle = g_str_equal(g_strstrip((gchar*) inhalt), TABELLE);

			xmlFree(inhalt);
			if (tabelle) {
				tabelle_bauen(f, k);
				xmlUnlinkNode(k);
				xmlFreeNode(k);
				f->tabelle = TRUE;
				continue;
			}
		}
		/* erst die Kinder (Textrahmen im Absatz), dann der Absatz selbst */
		durchlaufen(f, k, tabelle_erlaubt);
		if (ist_absatz(k))
			absatz_fuellen(f, k);
	}
}

#define MIMETYPE "application/vnd.oasis.opendocument.text"
#define MIMETYPE_VORLAGE MIMETYPE "-template"

static gboolean teil_ersetzen(zip_t *zip, const gchar *name, const gchar *daten, gsize laenge) {
	/* libzip gibt den Puffer mit free() frei */
	void *kopie = malloc(laenge);
	zip_source_t *quelle = NULL;
	zip_int64_t index = -1;

	if (kopie)
		memcpy(kopie, daten, laenge);
	quelle = kopie ? zip_source_buffer(zip, kopie, laenge, 1) : NULL;
	if (quelle)
		index = zip_file_add(zip, name, quelle, ZIP_FL_OVERWRITE);
	if (index < 0) {
		if (quelle)
			zip_source_free(quelle);
		else
			free(kopie);

		return FALSE;
	}
	if (strcmp(name, "mimetype") == 0)
		zip_set_file_compression(zip, index, ZIP_CM_STORE, 0);

	return TRUE;
}

static gchar* teil_lesen(zip_t *zip, const gchar *name) {
	zip_stat_t st;
	zip_file_t *datei = NULL;
	gchar *daten = NULL;

	if (zip_stat(zip, name, 0, &st) != 0)
		return NULL;
	datei = zip_fopen(zip, name, 0);
	if (!datei)
		return NULL;
	daten = g_malloc0(st.size + 1);
	if (zip_fread(datei, daten, st.size) != (zip_int64_t) st.size)
		g_clear_pointer(&daten, g_free);
	zip_fclose(datei);

	return daten;
}

/* aus einer Textvorlage (.ott) ein Textdokument machen */
static gboolean zum_dokument(zip_t *zip, GError **error) {
	static const gchar *teile[] = { "mimetype", "META-INF/manifest.xml" };

	for (guint i = 0; i < G_N_ELEMENTS(teile); i++) {
		gchar *alt = teil_lesen(zip, teile[i]);
		gchar **stuecke = NULL;
		gchar *neu = NULL;
		gboolean ok = TRUE;

		if (alt && strstr(alt, MIMETYPE_VORLAGE)) {
			stuecke = g_strsplit(alt, MIMETYPE_VORLAGE, -1);
			neu = g_strjoinv(MIMETYPE, stuecke);
			ok = teil_ersetzen(zip, teile[i], neu, strlen(neu));
		}
		g_strfreev(stuecke);
		g_free(neu);
		g_free(alt);
		if (!ok) {
			fehler(error, "%s konnte nicht geschrieben werden", teile[i]);

			return FALSE;
		}
	}

	return TRUE;
}

static gboolean teil_fuellen(Fuellen *f, zip_t *zip, const gchar *name, gboolean inhalt,
		GError **error) {
	zip_stat_t st;
	zip_file_t *datei = NULL;
	gchar *daten = NULL;
	xmlDocPtr doc = NULL;
	xmlChar *aus = NULL;
	gint laenge = 0;
	zip_source_t *quelle = NULL;
	void *kopie = NULL;

	if (zip_stat(zip, name, 0, &st) != 0) {
		if (!inhalt)
			return TRUE;
		fehler(error, "In der Vorlage fehlt %s", name);

		return FALSE;
	}
	daten = g_malloc(st.size + 1);
	datei = zip_fopen(zip, name, 0);
	if (!datei || zip_fread(datei, daten, st.size) != (zip_int64_t) st.size) {
		if (datei)
			zip_fclose(datei);
		g_free(daten);
		fehler(error, "%s der Vorlage ist nicht lesbar", name);

		return FALSE;
	}
	zip_fclose(datei);

	doc = xmlReadMemory(daten, st.size, name, NULL, XML_PARSE_NONET);
	g_free(daten);
	if (!doc) {
		fehler(error, "%s der Vorlage ist kein gültiges XML", name);

		return FALSE;
	}
	if (inhalt)
		stile_anlegen(doc);
	durchlaufen(f, xmlDocGetRootElement(doc), inhalt);

	xmlDocDumpMemoryEnc(doc, &aus, &laenge, "UTF-8");
	xmlFreeDoc(doc);
	/* libzip gibt den Puffer mit free() frei */
	kopie = malloc(laenge);
	if (kopie)
		memcpy(kopie, aus, laenge);
	xmlFree(aus);
	quelle = kopie ? zip_source_buffer(zip, kopie, laenge, 1) : NULL;
	if (!quelle || zip_file_add(zip, name, quelle, ZIP_FL_OVERWRITE) < 0) {
		if (quelle)
			zip_source_free(quelle);
		else
			free(kopie);
		fehler(error, "%s konnte nicht geschrieben werden", name);

		return FALSE;
	}

	return TRUE;
}

gboolean sond_rvg_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondRvgRechnung *r,
		const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg, GError **error) {
	Fuellen f = { r, abr, erg, FALSE, FALSE };
	GFile *von = g_file_new_for_path(vorlage);
	GFile *nach = g_file_new_for_path(ziel);
	zip_t *zip = NULL;
	gboolean ok = FALSE;
	gint code = 0;

	ok = g_file_copy(von, nach, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
	g_object_unref(von);
	g_object_unref(nach);
	if (!ok)
		return FALSE;

	ok = FALSE;
	zip = zip_open(ziel, 0, &code);
	if (!zip) {
		fehler(error, "Die Vorlage '%s' ist keine ODT-Datei", vorlage);
		goto ende;
	}
	if (!teil_fuellen(&f, zip, "content.xml", TRUE, error)
			|| !teil_fuellen(&f, zip, "styles.xml", FALSE, error))
		goto ende;
	if (!f.tabelle) {
		fehler(error, "In der Vorlage fehlt ein Absatz mit %s", TABELLE);
		goto ende;
	}
	if (!f.nummer) {
		fehler(error, "In der Vorlage fehlt %s", "{{rechnungsnummer}}");
		goto ende;
	}
	if (!zum_dokument(zip, error))
		goto ende;
	if (zip_close(zip) != 0) {
		fehler(error, "'%s' konnte nicht geschrieben werden", ziel);
		goto ende;
	}
	zip = NULL;
	ok = TRUE;

ende:
	if (zip)
		zip_discard(zip);
	if (!ok)
		g_remove(ziel);

	return ok;
}

/* ---------------------------------------------------------------------------------------- */
/* Standardvorlage                                                                          */

#define NAMENSRAEUME \
	"xmlns:office=\"" NS_OFFICE "\" xmlns:text=\"" NS_TEXT "\" xmlns:style=\"" NS_STYLE "\" " \
	"xmlns:fo=\"" NS_FO "\" xmlns:table=\"" NS_TABLE "\" office:version=\"1.2\""

static const gchar *manifest =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		"<manifest:manifest xmlns:manifest=\"urn:oasis:names:tc:opendocument:xmlns:manifest:1.0\" "
		"manifest:version=\"1.2\">"
		"<manifest:file-entry manifest:full-path=\"/\" manifest:media-type=\"" MIMETYPE_VORLAGE "\"/>"
		"<manifest:file-entry manifest:full-path=\"content.xml\" manifest:media-type=\"text/xml\"/>"
		"<manifest:file-entry manifest:full-path=\"styles.xml\" manifest:media-type=\"text/xml\"/>"
		"</manifest:manifest>";

static const gchar *stile =
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		"<office:document-styles " NAMENSRAEUME ">"
		"<office:styles>"
		"<style:default-style style:family=\"paragraph\">"
		"<style:text-properties fo:font-size=\"11pt\" fo:language=\"de\" fo:country=\"DE\"/>"
		"</style:default-style>"
		"<style:style style:name=\"Standard\" style:family=\"paragraph\"/>"
		"</office:styles>"
		"<office:automatic-styles>"
		"<style:page-layout style:name=\"seite\">"
		"<style:page-layout-properties fo:page-width=\"21cm\" fo:page-height=\"29.7cm\" "
		"fo:margin-top=\"2cm\" fo:margin-bottom=\"2cm\" fo:margin-left=\"2.5cm\" "
		"fo:margin-right=\"1.5cm\"/>"
		"</style:page-layout>"
		"</office:automatic-styles>"
		"<office:master-styles>"
		"<style:master-page style:name=\"Standard\" style:page-layout-name=\"seite\"/>"
		"</office:master-styles>"
		"</office:document-styles>";

gboolean sond_rvg_odt_vorlage_schreiben(const gchar *pfad, GError **error) {
	static const gchar *absaetze[] = {
			"Kanzlei – Briefkopf in dieser Vorlage anpassen", "", "{{empfaenger}}", "",
			"{{datum}}", "", "Rechnung Nr. {{rechnungsnummer}}", "Akte: {{akte}}",
			"Leistungszeitraum: {{leistungszeitraum}}", "",
			"für unsere Tätigkeit berechnen wir nach dem RVG:", "", TABELLE, "",
			"Bitte überweisen Sie {{zahlbetrag}} € unter Angabe der Rechnungsnummer.",
			"Steuernummer: …   IBAN: …", "", "", "Rechtsanwalt" };
	GString *inhalt = g_string_new("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<office:document-content " NAMENSRAEUME "><office:body><office:text>");
	const gchar *teile[][2] = { { "mimetype", MIMETYPE_VORLAGE }, { "META-INF/manifest.xml", NULL },
			{ "styles.xml", NULL }, { "content.xml", NULL } };
	zip_t *zip = NULL;
	gint code = 0;

	for (guint i = 0; i < G_N_ELEMENTS(absaetze); i++)
		g_string_append_printf(inhalt, "<text:p text:style-name=\"Standard\">%s</text:p>",
				absaetze[i]);
	g_string_append(inhalt, "</office:text></office:body></office:document-content>");
	teile[1][1] = manifest;
	teile[2][1] = stile;
	teile[3][1] = inhalt->str;

	zip = zip_open(pfad, ZIP_CREATE | ZIP_EXCL, &code);
	if (!zip) {
		fehler(error, "Vorlage '%s' konnte nicht angelegt werden", pfad);
		g_string_free(inhalt, TRUE);

		return FALSE;
	}
	for (guint i = 0; i < G_N_ELEMENTS(teile); i++) {
		zip_source_t *quelle = zip_source_buffer(zip, teile[i][1], strlen(teile[i][1]), 0);
		zip_int64_t index = quelle ? zip_file_add(zip, teile[i][0], quelle, ZIP_FL_ENC_UTF_8) : -1;

		if (index < 0) {
			if (quelle)
				zip_source_free(quelle);
			zip_discard(zip);
			g_string_free(inhalt, TRUE);
			fehler(error, "Vorlage '%s' konnte nicht geschrieben werden", pfad);

			return FALSE;
		}
		/* mimetype muss unkomprimiert vorn stehen */
		if (i == 0)
			zip_set_file_compression(zip, index, ZIP_CM_STORE, 0);
	}
	if (zip_close(zip) != 0) {
		zip_discard(zip);
		g_string_free(inhalt, TRUE);
		fehler(error, "Vorlage '%s' konnte nicht geschrieben werden", pfad);

		return FALSE;
	}
	g_string_free(inhalt, TRUE);

	return TRUE;
}
