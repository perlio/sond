/*
 sond (sond_pdf_helper.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026  peloamerica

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

#ifndef SRC_SOND_PDF_HELPER_H_
#define SRC_SOND_PDF_HELPER_H_

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

typedef int gint;
typedef char gchar;
typedef void* gpointer;
typedef int gboolean;

typedef struct _GBytes GBytes;
typedef struct _GError GError;

#define ERROR_PDF_VAL(x) { if (error) *error = g_error_new( \
						g_quark_from_static_string("mupdf"), fz_caught(ctx), \
						"%s\n%s", __func__, fz_caught_message(ctx)); \
						return x; }

#define ERROR_PDF ERROR_PDF_VAL(-1)


fz_buffer* pdf_text_filter_page(fz_context*, pdf_page*, gint, GError**);

/* Kopiert die Seiten page_from..page_to von doc_src nach doc_dest, ab
 * Position page (< 0: ans Ende anhängen), samt Annotationen. */
gint pdf_copy_page(fz_context*, pdf_document*, gint, gint, pdf_document*, gint,
		gboolean, GError**);

/* Fügt Seite page_src von doc_src an Position page_dest (< 0: ans Ende) in
 * doc_dest ein und nimmt ihre Annotationen mit - pdf_graft_mapped_page()
 * lässt /Annots weg. Nicht übernommen werden Verweise auf die Quelle (P,
 * Parent, IRT), Popups, Links und Formularfelder. Versteckte Annotationen
 * (im Viewer gelöschte Anmerkungen bleiben als "versteckt" im Dokument)
 * nur bei versteckte_mit. map gehört zu doc_dest und doc_src. */
gint pdf_graft_page_mit_annots(fz_context*, pdf_graft_map*, pdf_document*,
		pdf_document*, gint, gint, gboolean, GError**);

gint pdf_page_rotate(fz_context*, pdf_obj*, gint, GError**);

fz_buffer* pdf_doc_to_buf(fz_context* ctx, pdf_document* doc, GError** error);

/* Wie pdf_doc_to_buf(), schreibt aber ohne Verschlüsselung. Das Dokument muss
 * authentifiziert sein (Passwort bekannt). */
fz_buffer* pdf_doc_to_buf_decrypted(fz_context* ctx, pdf_document* doc,
		GError** error);

pdf_obj* pdf_get_EF_F(fz_context* ctx, pdf_obj* val, gchar const** path, GError** error);

gint pdf_walk_embedded_files(fz_context*, pdf_document*,
		gint (*) (fz_context*, pdf_obj*, pdf_obj*, pdf_obj*, gpointer, GError**),
		gpointer, GError**);

gint pdf_insert_emb_file(fz_context* ctx, pdf_document* doc,
		fz_buffer* buf, gchar const* filename,
		gchar const* mime_type, GError** error);

/* Adressierung eingebetteter Dateien, als UTF-8 mit "%" ->
 * "%25" und "/" -> "%2F" kodiert: der Dateiname (/UF bzw. /F), wenn kein
 * anderer Eintrag denselben Dateinamen hat und keiner ihn als Schlüssel im
 * EmbeddedFiles-Namensbaum trägt; sonst der (eindeutige) Schlüssel.
 * Angezeigt wird immer der Dateiname. pdf_emb_normalize_keys() setzt nach
 * derselben Regel den Schlüssel auf den Dateinamen - die Adresse ändert
 * sich dadurch nicht. */
gchar* pdf_emb_escape(gchar const* name);

/* Adressen aller Einträge: Schlüssel ist das Wert-Objekt (val) aus dem
 * Namensbaum (gültig, solange doc offen ist), Wert die Adresse. Leere
 * Tabelle ohne Namensbaum, NULL bei Fehler. */
typedef struct _GHashTable GHashTable;
GHashTable* pdf_emb_addresses_new(fz_context* ctx, pdf_document* doc,
		GError** error);

/* Welche Adressen der übrigen Einträge ändern sich, wenn der Eintrag mit
 * address_target entfernt (filename_new NULL) bzw. in filename_new
 * umbenannt wird? Kann passieren, weil dadurch ein Dateiname eindeutig wird
 * (Adresse dann Dateiname statt Schlüssel). Ergebnis: parallele Listen alt
 * -> neu (ohne das Ziel selbst), leer wenn nichts betroffen ist. */
typedef struct _GPtrArray GPtrArray;
gint pdf_emb_address_changes(fz_context* ctx, pdf_document* doc,
		gchar const* address_target, gchar const* filename_new,
		GPtrArray** addresses_old, GPtrArray** addresses_new, GError** error);

/* Setzt den Schlüssel auf den Dateinamen, wo dieser die Adresse ist (s.o.),
 * und baut den Namensbaum dann flach und sortiert neu auf. Wird von
 * pdf_doc_to_buf() bei jedem Schreiben aufgerufen. */
gint pdf_emb_normalize_keys(fz_context* ctx, pdf_document* doc, GError** error);

fz_pixmap* pdf_render_pixmap(fz_context *ctx, pdf_page* page,
		float scale, GError** error);

gint pdf_set_content_stream(fz_context*, pdf_page*, fz_buffer*, GError**);

/**
 * Liest den aktuellen Content-Stream einer Seite (page_ref) komplett in
 * einen neuen fz_buffer. Gemeinsam genutzt von seiten.c (Journal alt/neu
 * bei OCR) und sond_ocr.c (alten Content vor die neue OCR-Textebene
 * setzen).
 */
fz_buffer* pdf_get_content_stream_as_buffer(fz_context*, pdf_obj* page_ref,
		GError**);

gint pdf_get_sond_font(fz_context* ctx, pdf_document* doc, pdf_obj**, GError** error);

pdf_obj* pdf_put_sond_font(fz_context* ctx, pdf_document* doc, GError** error);

/**
 * Sucht die SOND-Schrift im Dokument und legt sie an, wenn es sie noch nicht gibt.
 * *font_ref ist immer eine eigene Referenz - der Aufrufer gibt sie mit pdf_drop_obj() frei
 * (anders als bei pdf_get_sond_font(), das nur eine geliehene liefert). 0 oder -1.
 */
gint pdf_get_or_put_sond_font(fz_context* ctx, pdf_document* doc, pdf_obj** font_ref,
		GError** error);

/**
 * Analysiert den Content-Stream einer Seite auf vorhandenen Text, gleich
 * welchen Textmodus (Tr). *has_text: TRUE, sobald die Seite überhaupt Text
 * enthält, sichtbar oder unsichtbar - maßgeblich dafür, ob OCR im Modus
 * "prüfen" übersprungen werden kann. *has_hidden_text: TRUE, wenn davon
 * mindestens ein Textlauf mit Tr 3 (unsichtbar, typischerweise von früherer
 * OCR) stammt - maßgeblich dafür, ob im Modus "erzwingen" vor dem Neu-OCRen
 * etwas zu entfernen ist. Beide Ausgabeparameter dürfen einzeln NULL sein,
 * wenn der jeweilige Wert nicht gebraucht wird.
 */
gint pdf_page_has_text(fz_context* ctx, pdf_page* page,
		gboolean* has_text, gboolean* has_hidden_text, GError** error);

pdf_annot* pdf_annot_lookup_index(fz_context*, pdf_page*, gint);

/**
 * Erzeugt einen seekbaren fz_stream aus einem GBytes-Puffer.
 * Der Stream hält eine eigene Kopie der Daten (via fz_buffer).
 */
fz_stream* sond_gbytes_to_fz_stream(fz_context* ctx, GBytes* bytes, GError** error);

/**
 * Öffnet eine PDF-Datei als fz_stream mit Long-Path-Support (Windows: fz_open_file_w,
 * Linux/Mac: fz_open_file). Der Stream schließt die Datei beim fz_drop_stream selbst.
 */
fz_stream* sond_pdf_open_file(fz_context* ctx, const gchar* path, GError** error);

#endif /* SRC_SOND_PDF_HELPER_H_ */
