/*
 sond (sond_process_file.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SRC_SOND_PROCESS_FILE_H_
#define SRC_SOND_PROCESS_FILE_H_

#include <glib.h>
#include <mupdf/fitz.h>

typedef struct _SondOcrPool SondOcrPool;
typedef struct _SondIndexCtx SondIndexCtx;
typedef struct _GError GError;
typedef struct _GHashTable GHashTable;
typedef struct _GArray GArray;
typedef char gchar;
typedef unsigned char guchar;
typedef void* gpointer;
typedef int gint;
typedef int gboolean;

/**
 * SondProcessFileCtx:
 *
 * Übergeordnete Struktur, die OCR-Pool und Index-Kontext zusammenfasst.
 * Wird als einziger Kontext-Parameter durch dispatch_buffer und alle
 * process_*-Funktionen durchgeschleift.
 * Jedes Feld kann NULL sein — dann wird der jeweilige Schritt übersprungen.
 */
/**
 * SondLockedKind / SondLockedItem:
 *
 * Teil, den der Lauf wegen eines Passwortschutzes übersprungen hat: weder
 * indiziert noch als abgedeckt markiert.
 * @filepart: Filepart-String ("a.zip//x.pdf")
 * @kind: Schicht, die das Passwort braucht - ZIP_ENTRY: der Eintrag im
 *        Archiv ist verschlüsselt; PDF: das PDF-Dokument selbst.
 */
typedef enum {
	SOND_LOCKED_ZIP_ENTRY = 0,
	SOND_LOCKED_PDF
} SondLockedKind;

typedef struct _SondPageRange SondPageRange;

typedef struct _SondLockedItem {
	gchar *filepart;
	SondLockedKind kind;
	SondPageRange *range; /* angeforderter Seitenbereich (Kopie) oder NULL */
} SondLockedItem;

typedef struct _SondProcessFileCtx {
	fz_context* ctx;
	gint cancel;
	gint progress;
	void(*log_func)(void*, gchar const*, ...);
	gpointer log_func_data;
    SondOcrPool  *ocr_pool;   /* NULL → keine OCR         */
    SondIndexCtx *index_ctx;  /* NULL → keine Indizierung */
    /* Wurzel des Projektverzeichnisses (zond->project_dir) - Obergrenze für
     * das Hochprüfen/Coalescen in der coverage-Tabelle nach erfolgreich
     * indizierten Dateien (sond_process_fileparts()). NULL → kein
     * Coalescing (z.B. wenn kein Projekt zugeordnet ist). */
    gchar *project_dir;
    /* Umgang mit bereits vorhandenem verstecktem Text beim OCRen.
     * Werte entsprechen SondOcrMode (sond_ocr.h):
     *   0 = SOND_OCR_MODE_NONE  - kein OCR
     *   1 = SOND_OCR_MODE_CHECK - prüfen, Seite ggf. überspringen (Default)
     *   2 = SOND_OCR_MODE_FORCE - versteckten Text löschen, neu OCRen
     * Als gint gehalten, damit dieser Header ohne sond_ocr.h auskommt. */
    gint ocr_mode;
    /* Übersprungene, passwortgeschützte Teile (SondLockedItem*), NULL, wenn
     * keine. Wird zu Beginn von sond_process_fileparts() geleert und nur vom
     * Lauf-Thread beschrieben; nach dessen Ende darf der Hauptthread lesen. */
    GPtrArray *locked;
    /* Zahl der Vermerke in locked seit Programmstart, auch der schon bekannten
     * (Differenz zeigt, ob unter einem Container etwas übersprungen wurde). */
    guint locked_events;
    /* Geöffnete ZIPs des laufenden Teils (ZipFrame*, innerstes zuletzt): Quelle für die
     * Auflistung virtueller ZIP-Ordner im Knotenstatus (sond_index_nodes.h). */
    GPtrArray *zip_frames;
    /* Auflistung eines Verzeichnisses außerhalb von Containern (SondNodeChild-Strukturen), wo
     * das Projektverzeichnis nicht lokal liegt (Server); NULL: project_dir lesen. */
    gboolean (*fs_list)(gpointer, gchar const*, GPtrArray*, GError**);
    gpointer fs_list_data;
} SondProcessFileCtx;

/* Schaltet die Erfassung der Geschwister im Knotenstatus für wctx->index_ctx ein
 * (sond_index_ctx_set_node_source). Nach dem Setzen von index_ctx und fs_list aufrufen;
 * sond_process_file_create_wctx() tut das selbst. */
void sond_process_file_install_node_source(SondProcessFileCtx* wctx);

/**
 * SondPageRange:
 * @von: erste Seite (0-basiert), -1 = ganze Datei
 * @bis: letzte Seite (0-basiert, inklusive), -1 = ganze Datei
 * @more: weitere, zum ersten Bereich (von/bis) disjunkte Seitenbereiche
 *         (GArray von SondPageSpan, aufsteigend), NULL = nur von/bis. Mehrere
 *         ausgewählte Anbindungen derselben Datei ergeben eine Vereinigung
 *         und nicht deren Hülle - Seiten dazwischen sind nicht gemeint.
 *         Nur über sond_page_range_add() füllen.
 * @gmessage_header_only: TRUE, wenn dieser Eintrag NICHT einen
 *         Seitenbereich beschreibt, sondern den "Message"-Knoten einer
 *         E-Mail - dort soll (statt der ganzen Mail) nur der Header
 *         (Von/An/CC/BCC/Betreff/Datum) indiziert werden. von/bis sind in
 *         diesem Fall irrelevant (-1/-1).
 * @pdf_pagetree_only: TRUE, wenn nur die Seiten (PageTree) einer PDF
 *         gemeint sind, ohne die eingebetteten Dateien (die sind eigene
 *         Fileparts "x.pdf//anhang.pdf"). von/bis = -1/-1. Abgedeckt wird
 *         unter dem Coverage-Schlüssel "x.pdf//", Chunks/pages bleiben
 *         unter "x.pdf".
 *
 * Seitenbereich, auf den Indizierung/OCR für eine Datei beschränkt werden
 * soll (z.B. weil nur eine an einen Baum-Punkt angebundene Teilstrecke
 * einer großen PDF interessiert). Wird als Wert in der GHashTable an
 * sond_process_fileparts() übergeben - ein NULL-Wert bedeutet "ganze Datei"
 * (bei PDF: Seiten und alle eingebetteten Dateien). Ein Seitenbereich
 * (von >= 0) umfasst nie eingebettete Dateien.
 */
typedef struct _SondPageSpan {
    gint von;
    gint bis;
} SondPageSpan;

typedef struct _SondPageRange {
    gint von;
    gint bis;
    GArray *more;
    gboolean gmessage_header_only;
    gboolean pdf_pagetree_only;
    /* angebundene Mail in BAUM_INHALT/_AUSWERTUNG: Header + Inline-Teile
     * (Mimeparts ohne Content-Disposition "attachment"), von/bis -1/-1.
     * Kein eigener Coverage-Schlüssel - Header ("x.eml//header") und
     * Inline-Teile ("x.eml//N") werden einzeln abgedeckt. */
    gboolean gmessage_message;
} SondPageRange;

SondPageRange* sond_page_range_new(gint von, gint bis);

/* Für die Anbindung des "Message"-Knotens einer E-Mail (s.o.) - erzeugt
 * einen Range-Eintrag mit von=bis=-1 und gmessage_header_only=TRUE. */
SondPageRange* sond_page_range_new_gmessage_header(void);

/* Nur die Seiten einer PDF (s.o.) - von=bis=-1, pdf_pagetree_only=TRUE. */
SondPageRange* sond_page_range_new_pdf_pagetree(void);

/* Angebundene Mail, Header + Inline-Teile (s.o.) - gmessage_message=TRUE. */
SondPageRange* sond_page_range_new_gmessage_message(void);

/* Kopie inkl. aller Flags; NULL bleibt NULL. */
SondPageRange* sond_page_range_copy(SondPageRange const *range);

void sond_page_range_free(gpointer p);

/* Seitenbereich dazunehmen (Vereinigung, überlappende und aneinander
 * grenzende Bereiche werden verschmolzen). Nur für Seitenbereiche
 * (von >= 0). */
void sond_page_range_add(SondPageRange* range, gint von, gint bis);

/* Anzahl der disjunkten Seitenbereiche (1 bei NULL und bei allen Einträgen
 * ohne Seitenbereich) */
gint sond_page_range_count(SondPageRange const* range);

/* i-ter Seitenbereich (aufsteigend); bei NULL bzw. ohne Seitenbereich -1/-1 */
void sond_page_range_get(SondPageRange const* range, gint i, gint* von,
		gint* bis);

/* Gehört die Seite zu einem der Bereiche? Ohne Seitenbereich (von < 0) TRUE. */
gboolean sond_page_range_contains(SondPageRange const* range, gint page);

/* Eintrag für sfp in ht (Key SondFilePart*, Wert SondPageRange*, NULL = ganze
 * Datei) durch die Vereinigung aus bisherigem und neuem Wert ersetzen: ganze
 * Datei vor "nur Seiten" vor Seitenbereich. Übernimmt die eine Referenz auf
 * sfp (GObject), die der Aufrufer hält, und das Eigentum an range. */
void sond_page_range_merge(GHashTable* ht, gpointer sfp, SondPageRange* range);

/* Die "Auswahl": was der Nutzer für Index erstellen/durchsuchen/löschen oder Pin markiert hat,
 * ohne Dateizugriff gesammelt. GHashTable gchar* (file_part, z.B. "x.zip//a.pdf") ->
 * SondPageRange* (NULL = ganze Datei). Schlüssel und Werte gehören der Tabelle. Objekte
 * (SondFilePart) entstehen erst beim Verarbeiten, s. sond_auswahl_aufloesen(). */
GHashTable* sond_auswahl_new(void);

/* Wie sond_page_range_merge(), mit dem Eintrag filepart (Eigentum geht an die Tabelle) */
void sond_auswahl_merge(GHashTable* ht, gchar* filepart, SondPageRange* range);

/* range: NULL = ganze Datei, sonst Seitenbereich bzw. Teil wie oben */
void sond_process_file(SondProcessFileCtx* wctx,
		guchar* data, gsize size, gchar const* filename,
		guchar** out_data, gsize* out_size, gint* out_pdf_count,
		SondPageRange const* range);

void sond_process_fileparts(SondProcessFileCtx* wctx, GHashTable* files);

/* Projektrelative Pfade der realen Dateien, die sond_process_fileparts() für
 * die Auswahl lesen würde (ohne bereits Indiziertes und Nicht-Indizierbares); für das
 * vorherige Laden nicht geladener SeaDrive-Dateien. g_ptr_array_unref(). */
GPtrArray* sond_auswahl_roots_to_read(SondProcessFileCtx* wctx, GHashTable* auswahl);

/* Löst die Auswahl in die Objekttabelle (SondFilePart* -> SondPageRange*, Kopien der
 * Bereiche) für sond_process_fileparts() auf. Teile in Containern werden mit Dateizugriff
 * aufgebaut: erst nach dem Laden der Dateien aufrufen. Nicht auflösbares wird gemeldet
 * (log_func) und übersprungen. g_hash_table_destroy(). */
GHashTable* sond_auswahl_aufloesen(SondProcessFileCtx* wctx, GHashTable* auswahl);

/* Datei im Dateisystem, die sich allein am Namen (Pfad oder Dateiname) als
 * nicht indizierbar erkennen läßt: Index-DB, Projektdatei, Endung eines nicht
 * indizierbaren Typs. Unbekannte oder fehlende Endung: FALSE. */
gboolean sond_file_name_not_indexable(gchar const* path);

/* Struktur eines Containers in der Index-DB festhalten: Anhänge einer PDF
 * (pdf_embedded) bzw. Mimeparts einer Mail (container_entrycount,
 * gmessage_inline). Andere Typen: nichts zu tun. Liest die Datei. */
typedef struct _SondFilePart SondFilePart;
gint sond_process_file_record_structure(SondIndexCtx* index_ctx,
		SondFilePart* container, GError** error);

/* Legt einen eigenen fz_context an: der Lauf (Thread) teilt
 * keinen Kontext mit der Oberfläche. */
SondProcessFileCtx* sond_process_file_create_wctx(
		void (*log_func)(void*, gchar const*, ...), gpointer log_func_data,
		gchar const* tessdata_path, gint num_ocr_threads,
		gchar const* index_db_filename, gchar const* embedding_model_path,
		gchar const* project_dir, GError **error);

void sond_process_file_destroy_wctx(SondProcessFileCtx*);

#endif /* SRC_SOND_PROCESS_FILE_H_ */
