/*
 sond (sond_odt.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_odt.h"

#include <stdlib.h>
#include <string.h>
#include <zip.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

static void fehler(GError **error, const gchar *format, const gchar *text) {
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, format, text);
}

/* ---------------------------------------------------------------------------------------- */
/* XML-Hilfen                                                                               */

xmlNsPtr sond_odt_ns(xmlNodePtr bei, const gchar *href, const gchar *praefix) {
	xmlNsPtr n = xmlSearchNsByHref(bei->doc, bei, BAD_CAST href);

	/* in der Wurzel nachtragen, was die Vorlage nicht deklariert */
	return n ? n : xmlNewNs(xmlDocGetRootElement(bei->doc), BAD_CAST href, BAD_CAST praefix);
}

xmlNodePtr sond_odt_element(xmlNodePtr eltern, const gchar *href, const gchar *praefix,
		const gchar *name) {
	xmlNodePtr n = xmlNewDocNode(eltern->doc, NULL, BAD_CAST name, NULL);

	xmlAddChild(eltern, n);
	xmlSetNs(n, sond_odt_ns(eltern, href, praefix));

	return n;
}

void sond_odt_attribut(xmlNodePtr n, const gchar *href, const gchar *praefix, const gchar *name,
		const gchar *wert) {
	xmlSetNsProp(n, sond_odt_ns(n, href, praefix), BAD_CAST name, BAD_CAST wert);
}

gboolean sond_odt_ist(xmlNodePtr n, const gchar *href, const gchar *name) {
	return n->type == XML_ELEMENT_NODE && n->ns
			&& xmlStrEqual(n->ns->href, BAD_CAST href) && xmlStrEqual(n->name, BAD_CAST name);
}

gboolean sond_odt_ist_absatz(xmlNodePtr n) {
	return sond_odt_ist(n, SOND_ODT_NS_TEXT, "p") || sond_odt_ist(n, SOND_ODT_NS_TEXT, "h");
}

/* ---------------------------------------------------------------------------------------- */
/* Platzhalter                                                                              */

static void textknoten(xmlNodePtr n, GPtrArray *knoten) {
	for (xmlNodePtr k = n->children; k; k = k->next) {
		if (k->type == XML_TEXT_NODE)
			g_ptr_array_add(knoten, k);
		else if (k->type == XML_ELEMENT_NODE && !sond_odt_ist_absatz(k))
			textknoten(k, knoten);
	}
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

		xmlSetNs(bruch, sond_odt_ns(k->parent, SOND_ODT_NS_TEXT, "text"));
		xmlAddNextSibling(nach, bruch);
		nach = xmlAddNextSibling(bruch, text);
	}
	g_strfreev(zeilen);
}

static void absatz_fuellen(const SondOdtFuellung *f, xmlNodePtr p) {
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
		wert = f->wert(name, f->data);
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

static void durchlaufen(const SondOdtFuellung *f, xmlNodePtr n, gboolean inhalt) {
	xmlNodePtr naechster = NULL;

	for (xmlNodePtr k = n->children; k; k = naechster) {
		naechster = k->next;
		if (k->type != XML_ELEMENT_NODE)
			continue;
		/* ersetzt der Aufrufer den Absatz (Tabelle), fällt er weg */
		if (sond_odt_ist_absatz(k) && inhalt && f->absatz && f->absatz(k, f->data)) {
			xmlUnlinkNode(k);
			xmlFreeNode(k);
			continue;
		}
		/* erst die Kinder (Textrahmen im Absatz), dann der Absatz selbst */
		durchlaufen(f, k, inhalt);
		if (sond_odt_ist_absatz(k))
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

static gboolean teil_fuellen(const SondOdtFuellung *f, zip_t *zip, const gchar *name, gboolean inhalt,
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
	if (inhalt && f->stile)
		f->stile(doc, f->data);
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

gboolean sond_odt_erstellen(const gchar *vorlage, const gchar *ziel, const SondOdtFuellung *f,
		GError **error) {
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
	if (!teil_fuellen(f, zip, "content.xml", TRUE, error)
			|| !teil_fuellen(f, zip, "styles.xml", FALSE, error))
		goto ende;
	if (f->pruefen && !f->pruefen(f->data, error))
		goto ende;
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
	"xmlns:office=\"" SOND_ODT_NS_OFFICE "\" xmlns:text=\"" SOND_ODT_NS_TEXT "\" xmlns:style=\"" SOND_ODT_NS_STYLE "\" " \
	"xmlns:fo=\"" SOND_ODT_NS_FO "\" xmlns:table=\"" SOND_ODT_NS_TABLE "\" office:version=\"1.2\""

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

gboolean sond_odt_vorlage_schreiben(const gchar *pfad, const gchar *const *absaetze, guint n,
		GError **error) {
	GString *inhalt = g_string_new("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<office:document-content " NAMENSRAEUME "><office:body><office:text>");
	const gchar *teile[][2] = { { "mimetype", MIMETYPE_VORLAGE }, { "META-INF/manifest.xml", NULL },
			{ "styles.xml", NULL }, { "content.xml", NULL } };
	zip_t *zip = NULL;
	gint code = 0;

	for (guint i = 0; i < n; i++)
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
