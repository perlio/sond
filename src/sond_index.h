/*
 sond (sond_index.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef SRC_SOND_INDEX_H_
#define SRC_SOND_INDEX_H_

#include <glib.h>
#include <sqlite3.h>
#include <mupdf/fitz.h>

G_BEGIN_DECLS

/**
 * SondIndexCtx:
 *
 * Kontext für die Indizierung von Dateien.
 * NULL bedeutet: keine Indizierung gewünscht.
 *
 * @db:            SQLite-Datenbankverbindung (lokale Arbeitskopie)
 * @db_path:       Pfad zur lokalen SQLite-Datei
 * @llama_model:   llama.cpp-Modell für Embeddings (opaker Zeiger)
 * @llama_ctx:     llama.cpp-Kontext für Embedding-Berechnungen (opaker Zeiger)
 * @n_embd:        Dimension der Embedding-Vektoren
 * @chunk_size:    Maximale Chunk-Größe in Byte
 * @chunk_overlap: Überlappung zwischen Chunks in Byte
 * @embedding_model_changed:
 *                 TRUE, wenn beim Öffnen festgestellt wurde, daß das jetzt
 *                 konfigurierte Embedding-Modell von dem abweicht, mit dem
 *                 die in der DB gespeicherten Embeddings zuletzt berechnet
 *                 wurden (Name oder Dimension unterschiedlich). Vorhandene
 *                 Embeddings sind dann nicht mehr mit neu berechneten
 *                 vergleichbar und müssen neu berechnet werden, siehe
 *                 sond_index_ctx_embedding_model_changed().
 */
typedef struct _SondIndexCtx {
    sqlite3  *db;
    gchar    *db_path;
#ifdef SOND_WITH_EMBEDDINGS
    gpointer  llama_model;   /* struct llama_model*   - opak */
    gpointer  llama_ctx;     /* struct llama_context* - opak */
    gint      n_embd;
#endif
    gint      chunk_size;
    gint      chunk_overlap;
    gboolean  embedding_model_changed;
    /* intern (sond_index.c): wiederverwendetes INSERT für Chunks. Am Ende,
     * damit sich der Aufbau für Dateien, die nur auf db zugreifen, nicht
     * ändert. */
    sqlite3_stmt *stmt_insert_chunk;
    /* Auflistung der Kinder eines Knotens für sond_index_nodes (s.
     * sond_index_ctx_set_node_source), NULL: Geschwister werden nicht erfasst */
    gboolean    (*node_list)(gpointer, gchar const*, GPtrArray*, GError**);
    gpointer      node_list_data;
} SondIndexCtx;

/**
 * sond_index_ctx_set_node_source:
 *
 * Legt fest, wie sond_index_nodes_mark() die Kinder eines Pfads auflistet (Verzeichnis,
 * Container-Inhalt), um die Geschwister im Knotenstatus zu erfassen (sond_index_nodes.h). list
 * trägt SondNodeChild-Strukturen in das GPtrArray ein. list NULL: keine Auflistung.
 */
void sond_index_ctx_set_node_source(SondIndexCtx *ctx,
        gboolean (*list)(gpointer, gchar const*, GPtrArray*, GError**), gpointer data);

/* =======================================================================
 * SondIndexCtx - Lebenszyklus
 * ======================================================================= */

/**
 * sond_index_ctx_new:
 * @db_path:       Pfad zur lokalen SQLite-Datei (wird erstellt falls nicht vorhanden)
 * @model_path:    Pfad zum GGUF-Embedding-Modell (NULL: kein Embedding)
 * @chunk_size:    Maximale Chunk-Größe in Byte (0: Standardwert 1000)
 * @chunk_overlap: Überlappung in Byte (0: Standardwert 100)
 * @error:         GError
 *
 * Öffnet/erstellt SQLite-DB, legt Tabellen an, lädt das llama-Modell.
 *
 * Returns: (transfer full) neuer SondIndexCtx, oder NULL bei Fehler.
 */
SondIndexCtx* sond_index_ctx_new(gchar const *db_path,
                                  gchar const *model_path,
                                  gint         chunk_size,
                                  gint         chunk_overlap,
                                  GError     **error);

/**
 * sond_index_ctx_new_readonly:
 * @db_path: Pfad zu einer vorhandenen Index-DB
 * @error:   GError
 *
 * Öffnet die DB nur zum Lesen (Abfragen des Indizierungsstatus, z.B. im Client): legt
 * nichts an und ändert weder Schema noch Journal-Modus. Mit sond_index_ctx_free()
 * freigeben. Für Schreibfunktionen ungeeignet.
 *
 * Returns: (transfer full) neuer SondIndexCtx, oder NULL, wenn die Datei fehlt, keine
 *          Index-DB ist oder gerade nicht lesbar ist.
 */
SondIndexCtx* sond_index_ctx_new_readonly(gchar const *db_path, GError **error);

/**
 * sond_index_ctx_free:
 * @ctx: SondIndexCtx
 *
 * Schließt DB und llama-Kontext und gibt alle Ressourcen frei.
 */
void sond_index_ctx_free(SondIndexCtx *ctx);

/**
 * sond_index_ctx_init_attached:
 * @out: (out): Kontext, der auf der Connection @db arbeitet
 * @src: Index-Kontext mit eigener Connection
 * @db: Connection, an die die Index-DB als Schema "idx" gehängt ist
 *
 * Kopie von @src für Schreibzugriffe innerhalb einer Dual-Write-Transaktion
 * (dbase_zond_attach_index(), project.c). Die Index-Funktionen laufen damit
 * unverändert, aber über @db. Nicht mit sond_index_ctx_free() freigeben; nur
 * für die Funktionen benutzen, die ausschließlich ->db brauchen (Löschen,
 * Umbenennen, Coverage, Seitenzahlen), nicht fürs Einfügen von Chunks.
 */
void sond_index_ctx_init_attached(SondIndexCtx *out, SondIndexCtx const *src,
		sqlite3 *db);

/**
 * sond_index_ctx_embedding_model_changed:
 * @ctx: SondIndexCtx
 *
 * Siehe @embedding_model_changed in SondIndexCtx. Aufrufer sollten bei TRUE
 * ein Re-Embedding der vorhandenen Chunks anstoßen (bestehende Embeddings
 * stammen von einem anderen Modell und dürfen nicht mit neu berechneten
 * verglichen werden), statt sie unverändert weiterzubenutzen.
 *
 * Returns: FALSE, wenn ctx NULL ist oder kein Modellwechsel festgestellt
 *          wurde.
 */
gboolean sond_index_ctx_embedding_model_changed(SondIndexCtx *ctx);

/**
 * sond_index_ctx_has_embeddings:
 * @ctx: SondIndexCtx
 *
 * Ein fehlendes/nicht ladbares Embedding-Modell (Datei fehlt, da bewußt
 * nicht mit dem Release ausgeliefert - der Nutzer lädt sie sich selbst
 * herunter) läßt sond_index_ctx_new() nicht scheitern, sondern deaktiviert
 * nur die Embedding-Funktion für diese Sitzung. Aufrufer, die eine
 * semantische Suche/Chat-Funktion anbieten, sollten dies hiermit prüfen und
 * dem Nutzer eine klare Meldung zeigen (welche Datei fehlt, woher zu
 * bekommen), statt die Funktion kommentarlos verschwinden zu lassen.
 *
 * Returns: TRUE, wenn ein Embedding-Modell erfolgreich geladen ist.
 */
gboolean sond_index_ctx_has_embeddings(SondIndexCtx *ctx);

/**
 * sond_index_ctx_clear_file:
 * @ctx:      SondIndexCtx
 * @filename: Dateiname (wie in dispatch_buffer)
 * @error:    GError
 *
 * Löscht alle vorhandenen Chunks und pages-Einträge für filename und alles
 * darunter (Dateien in einem Verzeichnis "filename/...", eingebettete Teile
 * "filename//...") sowie die zugehörigen Seiten-/Eintragszahlen.
 * Erwartet eine bereits laufende Transaktion (kein eigenes BEGIN/COMMIT).
 *
 * Returns: TRUE bei Erfolg.
 */
gboolean sond_index_ctx_clear_file(SondIndexCtx *ctx,
                                    gchar const  *filename,
                                    GError      **error);

/**
 * sond_index_ctx_set_page_count:
 * @ctx:         SondIndexCtx
 * @filename:    Dateiname
 * @total_pages: aktuelle GESAMTE Seitenzahl der PDF-Datei (aus
 *               sond_text_extract_pdf()'s out_n_pages, NICHT die Anzahl
 *               indizierter Segmente - Seiten ohne extrahierbaren Text
 *               liefern kein Segment, zählen aber mit)
 * @error:       GError
 *
 * Setzt/überschreibt die in file_pagecount gemerkte Seitenzahl
 * (INSERT OR REPLACE). Aufzurufen bei jeder vollständigen Indizierung
 * sowie nach Seiten-Einfügen/-Löschen im Viewer (dort mit der Anzahl
 * noch existierender, nicht als gelöscht markierter Seiten).
 *
 * Returns: FALSE bei Datenbankfehler (kein Fehler, wenn ctx/filename
 *          fehlen - dann No-Op).
 */
gboolean sond_index_ctx_set_page_count(SondIndexCtx *ctx,
                                        gchar const  *filename,
                                        gint          total_pages,
                                        GError      **error);

/**
 * sond_index_ctx_get_page_count:
 * @ctx:      SondIndexCtx
 * @filename: Dateiname
 *
 * Returns: zuletzt bekannte Gesamtseitenzahl, oder -1 wenn unbekannt
 *          (nie gesetzt - z.B. Datei noch nie vollständig indiziert,
 *          oder vor Einführung dieser Tabelle).
 */
gint sond_index_ctx_get_page_count(SondIndexCtx *ctx, gchar const *filename);

/**
 * sond_index_ctx_clear_page_count:
 * @ctx:      SondIndexCtx
 * @filename: Datei- oder Verzeichnispfad
 * @error:    GError
 *
 * Entfernt den Eintrag für filename sowie alles darunter (LIKE
 * 'filename/%', deckt sowohl Unterverzeichnisse als auch eingebettete
 * ("//") Teile ab).
 * Aufzurufen, wenn eine Datei komplett aus dem Index entfernt wird
 * (sond_index_ctx_clear_file(), sond_index_ctx_delete_index() bei
 * ganzer Datei).
 *
 * Returns: FALSE bei Datenbankfehler.
 */
gboolean sond_index_ctx_clear_page_count(SondIndexCtx *ctx,
                                          gchar const  *filename,
                                          GError      **error);

/**
 * sond_index_ctx_clear_page:
 * @ctx:      SondIndexCtx
 * @filename: Dateiname
 * @page_nr:  Seite (0-basiert)
 * @error:    GError
 *
 * Löscht Chunks und pages-Eintrag nur für genau diese eine Seite (z.B.
 * nach OCR einer einzelnen Seite - die Seitenzahl selbst ändert sich
 * dabei nicht, nur ihr Inhalt). Erwartet eine bereits laufende
 * Transaktion (kein eigenes BEGIN/COMMIT).
 *
 * Returns: TRUE bei Erfolg.
 */
gboolean sond_index_ctx_clear_page(SondIndexCtx *ctx,
                                    gchar const  *filename,
                                    gint          page_nr,
                                    GError      **error);

/**
 * sond_index_ctx_renumber_page:
 * @ctx:         SondIndexCtx
 * @filename:    Dateiname
 * @old_page_nr: bisherige Seitenzahl
 * @new_page_nr: neue Seitenzahl (nach Seiten-Löschen/-Einfügen)
 * @error:       GError
 *
 * Bequemlichkeitswrapper um sond_index_ctx_renumber_pages() für genau
 * eine Seite. ACHTUNG: werden in einem Rutsch MEHRERE Seiten derselben
 * Datei umnummeriert, sond_index_ctx_renumber_pages() (Plural) benutzen,
 * nicht mehrere Einzelaufrufe hiervon - sonst können Zwischenzustände
 * kollidieren (siehe dort).
 *
 * Returns: TRUE bei Erfolg.
 */
gboolean sond_index_ctx_renumber_page(SondIndexCtx *ctx,
                                       gchar const  *filename,
                                       gint          old_page_nr,
                                       gint          new_page_nr,
                                       GError      **error);

/**
 * sond_index_ctx_renumber_pages:
 * @ctx:          SondIndexCtx
 * @filename:     Dateiname
 * @old_page_nrs: bisherige Seitenzahlen
 * @new_page_nrs: zugehörige neue Seitenzahlen (gleiche Länge/Reihenfolge
 *                wie old_page_nrs)
 * @n:            Anzahl Einträge
 * @error:        GError
 *
 * Setzt page_nr in chunks und pages für mehrere Seiten auf einen Schlag
 * um (Inhalt/Chunks bleiben erhalten - nur die Seitenzahl wird
 * korrigiert), z.B. nach Seiten-Löschen/-Einfügen im Viewer, wenn sich
 * mehrere Seitenzahlen gleichzeitig verschieben. Kollisionssicher
 * UNABHÄNGIG von der Reihenfolge der Einträge (zwei komplett getrennte
 * Durchgänge über alle Seiten, mit Zwischenwert). Erwartet eine bereits
 * laufende Transaktion (kein eigenes BEGIN/COMMIT).
 *
 * Returns: TRUE bei Erfolg.
 */
gboolean sond_index_ctx_renumber_pages(SondIndexCtx *ctx,
                                        gchar const  *filename,
                                        gint const   *old_page_nrs,
                                        gint const   *new_page_nrs,
                                        guint         n,
                                        GError      **error);

/**
 * sond_index_ctx_get_pages_for_file:
 * @ctx:      SondIndexCtx
 * @filename: Dateiname
 *
 * Liefert alle Seiten (page_nr), für die diese Datei aktuell Einträge in
 * der pages-Tabelle hat - z.B. um sie beim Speichern eines im Viewer
 * bearbeiteten PDF (Seiten gelöscht/eingefügt) gezielt umzunummerieren
 * oder zu verwerfen (siehe sond_index_ctx_renumber_page/_clear_page).
 *
 * Returns: (transfer full) neu alloziertes GArray von gint, mit
 *          g_array_unref() freizugeben. Leer (nicht NULL), wenn die Datei
 *          nicht (seitenweise) indiziert ist.
 */
GArray* sond_index_ctx_get_pages_for_file(SondIndexCtx *ctx,
                                           gchar const  *filename);

/**
 * sond_index_ctx_get_page_ocr_mode:
 * @ctx:      SondIndexCtx
 * @filename: Dateiname
 * @page_nr:  Seite (0-basiert; -1 für Nicht-PDF-Formate)
 *
 * Returns: zuletzt für diese Seite angewandter OCR-Modus (SondOcrMode-Wert),
 *          oder -1, wenn die Seite noch nie indiziert wurde.
 */
gint sond_index_ctx_get_page_ocr_mode(SondIndexCtx *ctx,
                                       gchar const  *filename,
                                       gint          page_nr);

/**
 * sond_index_ctx_should_process_page:
 * @ctx:            SondIndexCtx
 * @filename:        Dateiname
 * @page_nr:         Seite (0-basiert; -1 für Nicht-PDF-Formate)
 * @requested_mode:  gewünschter OCR-Modus für den aktuellen Lauf (SondOcrMode)
 *
 * Entscheidet, ob eine Seite (neu) verarbeitet werden muss, um doppelte
 * Arbeit zu vermeiden (z.B. wenn mehrere ausgewählte Punkte sich
 * überschneidende Seiten derselben Datei referenzieren, oder die Seite in
 * einem früheren Lauf schon ausreichend behandelt wurde):
 *   - erzwingen (SOND_OCR_MODE_FORCE): immer TRUE.
 *   - sonst: TRUE nur, wenn die Seite noch nie oder mit einem niedrigeren
 *     Modus als @requested_mode behandelt wurde.
 *
 * Returns: TRUE, wenn die Seite (neu) verarbeitet werden soll.
 */
gboolean sond_index_ctx_should_process_page(SondIndexCtx *ctx,
                                             gchar const  *filename,
                                             gint          page_nr,
                                             gint          requested_mode);

/**
 * SondIndexStatus:
 *
 * Ternärer Indizierungs-Status eines "Punkts" (Datei, Verzeichnis, oder
 * Anbindung mit Seitenbereich innerhalb einer Datei) für die Overlay-Icons
 * in den Bäumen (BAUM_FS und ggf. weitere).
 */
typedef enum {
    SOND_INDEX_STATUS_NONE = 0,   /* nicht indiziert */
    SOND_INDEX_STATUS_PARTIAL,    /* teilweise indiziert */
    SOND_INDEX_STATUS_FULL        /* vollständig indiziert */
} SondIndexStatus;

/**
 * sond_index_ctx_record_gmessage_structure:
 *
 * Hält die Struktur einer Mail fest (container_entrycount, gmessage_inline),
 * aus ihren Rohdaten @buf. Aufgerufen, sobald eine Mail oder ein Teil davon
 * verarbeitet wird, und nach Änderungen an ihren Mimeparts.
 */
gboolean sond_index_ctx_record_gmessage_structure(SondIndexCtx *ctx,
        gchar const *filename, guchar const *buf, gsize size, GError **error);

/**
 * sond_index_ctx_batch_begin:
 * sond_index_ctx_batch_end:
 *
 * Bündelt mehrere Schreibvorgänge in einer Transaktion (ein Commit statt
 * einem je Schritt): batch_begin eröffnet einen Savepoint, batch_end gibt ihn
 * frei (@ok TRUE, bei äußerster Ebene Commit) oder rollt ihn zurück. Nur
 * aufrufen, wenn batch_begin TRUE lieferte; verschachtelbar. ctx NULL: nichts
 * zu tun, TRUE.
 */
gboolean sond_index_ctx_batch_begin(SondIndexCtx *ctx, GError **error);
void sond_index_ctx_batch_end(SondIndexCtx *ctx, gboolean ok);

/**
 * sond_index_ctx_record_pdf_structure:
 *
 * Legt Seiten ("x.pdf//") und eingebettete Dateien einer PDF (Adressen, s.
 * pdf_emb_addresses_new()) im Knotenstatus an. Ist die PDF schon FULL, gelten auch sie als FULL.
 */
gboolean sond_index_ctx_record_pdf_structure(SondIndexCtx *ctx,
        gchar const *filename, GPtrArray *addresses, GError **error);

/**
 * sond_index_ctx_update_gmessage_index:
 *
 * Gegenstück zu dbase_zond_update_gmessage_index() (project.c) für die
 * Index-DB: in allen Pfad-Tabellen wird die Mimepart-Nummer direkt hinter
 * @prefix (z.B. "x.eml//" oder "x.eml//0/") um 1 erhöht (@into) bzw.
 * verringert, sofern sie >= @index ist. Nur rein numerische Segmente
 * ("header" bleibt).
 */
gboolean sond_index_ctx_update_gmessage_index(SondIndexCtx *ctx,
        gchar const *prefix, gint index, gboolean into, GError **error);

/**
 * sond_index_ctx_delete_index:
 * @ctx:       SondIndexCtx
 * @path:      Datei- oder Verzeichnispfad (filepart-Konvention, projektrelativ)
 * @von_seite: erste zu löschende Seite (0-basiert), oder -1 für "ganze
 *             Datei/ganzes Verzeichnis" (dann wird @bis_seite ignoriert)
 * @bis_seite: letzte zu löschende Seite (0-basiert), nur relevant wenn
 *             @von_seite >= 0
 * @error:     GError
 *
 * Löscht Index-Daten (chunks/pages, NICHT die Datei selbst). Der Knoten
 * von path samt allem darunter wird offen (sond_index_nodes_invalidated()),
 * bei einem Seitenbereich nur dann, wenn keine Seite mehr indiziert ist,
 * sonst teilweise (sond_index_nodes_partial()).
 *
 * Returns: FALSE bei Datenbankfehler.
 */
gboolean sond_index_ctx_delete_index(SondIndexCtx *ctx,
                                      gchar const *path,
                                      gint von_seite,
                                      gint bis_seite,
                                      GError **error);

/**
 * sond_index_ctx_delete_all:
 * @ctx:   SondIndexCtx
 * @error: GError
 *
 * Löscht den GESAMTEN Index (chunks, pages, node_status) - "Index löschen"
 * für "Gesamtes Projekt". Einfacher/schneller Sonderfall von
 * sond_index_ctx_delete_index() (dort müsste man dafür den kompletten
 * Baum ablaufen, um alle Top-Level-Pfade einzeln zu invalidieren): hier
 * ist von vornherein klar, dass NICHTS mehr abgedeckt sein wird, ein
 * schlichtes Leeren aller drei Tabellen reicht.
 *
 * Returns: FALSE bei Datenbankfehler.
 */
gboolean sond_index_ctx_delete_all(SondIndexCtx *ctx, GError **error);

/**
 * sond_index_ctx_rename_file:
 * @ctx:        SondIndexCtx
 * @prefix_old: Alter Pfad-Präfix
 * @prefix_new: Neuer Pfad-Präfix
 * @error:      GError
 *
 * Benennt in chunks und pages alle Einträge um, deren filename gleich
 * prefix_old ist oder mit prefix_old// beginnt.
 * Erwartet eine bereits laufende Transaktion (kein eigenes BEGIN/COMMIT).
 *
 * Returns: TRUE bei Erfolg.
 */
gboolean sond_index_ctx_rename_file(SondIndexCtx *ctx,
                                     gchar const  *prefix_old,
                                     gchar const  *prefix_new,
                                     GError      **error);

/* =======================================================================
 * Volltextsuche
 * ======================================================================= */

/**
 * SondIndexHit:
 *
 * Ein einzelner Suchtreffer aus sond_index_search().
 * Alle Felder sind neu alloziert und müssen mit sond_index_hit_free()
 * bzw. über das GPtrArray-free_func freigegeben werden.
 */
typedef struct _SondIndexHit {
    gchar  *filename;         /* filepart-Pfad, wie in chunks gespeichert          */
    gint    page_nr;          /* Seitennummer (-1 wenn nicht zutreffend)           */
    gint    char_pos;         /* Zeichenposition im Dokument                       */
    gint    char_pos_in_page; /* Byte-Offset des Treffers innerhalb der Seite      */
    gchar  *snippet;          /* Kontextausschnitt mit markierten Treffern         */
    gdouble score;            /* nur bei sond_index_semantic_search(): Cosine-
                                * Ähnlichkeit (-1..1, höher = ähnlicher). Bei
                                * sond_index_search() immer 0 (unbenutzt). */
} SondIndexHit;

/**
 * sond_index_hit_free:
 * Gibt einen einzelnen SondIndexHit frei.
 */
void sond_index_hit_free(gpointer p);

/**
 * SondIndexHitFilter:
 * @filename:    filepart-Pfad des Treffers
 * @page_nr:     Seite (-1 bei Nicht-PDF)
 * @data:        Zeiger des Aufrufers
 *
 * Entscheidet VOR dem Aufbau des Kontextausschnitts, ob ein Treffer
 * übernommen wird (Einschränkung auf eine Auswahl).
 *
 * Returns: TRUE = übernehmen
 */
typedef gboolean (*SondIndexHitFilter)(gchar const *filename, gint page_nr,
        gpointer data);

/**
 * sond_index_search:
 * @ctx:        SondIndexCtx
 * @term:       Hauptsuchbegriff (ein oder mehrere Wörter → Phrasensuche)
 * @context:    Optionaler Kontext-Begriff (AND-Verknüpfung auf Chunk-Ebene),
 *              oder NULL für reine Begriffssuche
 * @whole_word: FALSE (Default/empfohlen): zusätzlich Präfix-Treffer, z.B.
 *              findet "Vertrag" auch "Vertragspartner" - bei einer Phrase
 *              gilt der Präfix nur für deren letztes Wort (FTS5-Grenze).
 *              TRUE: nur exakte, ganze Wörter (bisheriges Verhalten).
 * @max_hits:   höchstens so viele Treffer (nach dem Filter); <= 0: keine
 *              Begrenzung
 * @filter:     (optional) Filter, s. SondIndexHitFilter
 * @filter_data: Zeiger für @filter
 * @truncated:  (optional) wird TRUE, wenn die Suche wegen @max_hits
 *              abgebrochen wurde (es gäbe weitere Treffer)
 * @error:      GError
 *
 * Durchsucht chunks_fts nach @term. Wenn @context angegeben ist, müssen
 * beide Begriffe im selben Chunk vorkommen (AND-Semantik).
 * Mehrere Wörter in @term werden als Phrase gesucht.
 *
 * Returns: (transfer full) GPtrArray* von SondIndexHit*, nach filename
 *          und page_nr sortiert. NULL bei Fehler.
 *          Leeres Array wenn keine Treffer.
 */
GPtrArray* sond_index_search(SondIndexCtx *ctx,
                              gchar const  *term,
                              gchar const  *context,
                              gboolean      whole_word,
                              gint          max_hits,
                              SondIndexHitFilter filter,
                              gpointer      filter_data,
                              gboolean     *truncated,
                              GError      **error);

/* =======================================================================
 * Semantische Suche (Embeddings)
 * ======================================================================= */

/**
 * sond_index_semantic_search:
 * @ctx:     SondIndexCtx
 * @query:   Anfragetext in natürlicher Sprache (wird mit dem konfigurierten
 *           Embedding-Modell embedded)
 * @top_k:   maximale Anzahl Treffer (<=0: Standardwert 15)
 * @error:   GError
 *
 * Embedded @query und vergleicht das Ergebnis per Cosine-Similarity
 * (brute-force in C, keine sqlite-vec/vec0-Abhängigkeit) gegen alle in
 * chunks gespeicherten Embeddings. Liefert die @top_k ähnlichsten Treffer,
 * absteigend nach SondIndexHit::score sortiert.
 *
 * Einschränkung auf eine Auswahl/Anbindung (wie bei sond_index_search()
 * durch den Aufrufer anhand von filename/page_nr) ist hier bewußt NICHT
 * eingebaut - der Aufrufer filtert das Ergebnis nach denselben Regeln wie
 * bei der Volltextsuche (siehe zond_indexsuche.c).
 *
 * Voraussetzung: sond_index_ctx_has_embeddings(ctx) - sonst wird ein
 * GError gesetzt und NULL zurückgegeben (kein stiller Leerlauf).
 *
 * Returns: (transfer full) GPtrArray* von SondIndexHit*, NULL bei Fehler.
 */
GPtrArray* sond_index_semantic_search(SondIndexCtx *ctx,
                                       gchar const  *query,
                                       gint          top_k,
                                       GError      **error);

/* =======================================================================
 * Einstiegspunkt aus dispatch_buffer
 * ======================================================================= */

/**
 * sond_index:
 * @ctx:       SondIndexCtx (NULL → sofortiger Rücksprung)
 * @filename:  Dateiname/Pfad der Datei
 * @buf:       Rohdaten (bei PDF: bereits OCR-ter Buffer)
 * @size:      Größe von buf
 * @mime_type: MIME-Typ (entscheidet ob und wie indiziert wird)
 * @seite_von: erste zu indizierende Seite (0-basiert), -1 = ganze Datei
 *             (nur für PDF relevant; bei anderen MIME-Typen ignoriert)
 * @seite_bis: letzte zu indizierende Seite (0-basiert, inklusive),
 *             -1 = ganze Datei
 * @ocr_mode:  angewandter OCR-Modus (SondOcrMode-Wert), wird pro indizierter
 *             Seite in der pages-Tabelle vermerkt, um künftige Läufe
 *             doppelte Arbeit sparen zu lassen (siehe
 *             sond_index_ctx_should_process_page())
 * @gmessage_header_only: nur für mime_type "message/rfc822" relevant. TRUE:
 *             es wird NICHT die ganze Mail (Header + Textteile), sondern
 *             NUR der Header indiziert (sond_text_extract_gmessage_header()
 *             statt sond_text_extract_gmessage()) - für die gezielte
 *             Indizierung des "Message"-Knotens im Baum. Intern wird dafür
 *             ein eigener, von @filename abgeleiteter Pfad
 *             ("@filename//header") für should_process_page/clear_page/
 *             Chunks/coverage_mark verwendet, damit dieser Teil-Index
 *             unabhängig vom (möglicherweise unvollständigen) Rest der
 *             Mail als abgedeckt gilt.
 * @pdf_pagetree_only: nur für mime_type "application/pdf" relevant. TRUE:
 *             es wurden nur die Seiten verarbeitet, nicht die eingebetteten
 *             Dateien. Chunks/pages bleiben unter @filename, abgedeckt wird
 *             aber nur "@filename//" (Coverage-Schlüssel der Seiten) statt
 *             @filename selbst - ein Eintrag @filename hieße "Seiten und
 *             alle Einbettungen".
 *
 * Indiziert wird für:
 *   application/pdf   – Text aus OCR-tem PDF (MuPDF stext)
 *   message/rfc822    – nur der Header (s. @gmessage_header_only); ohne
 *                        das kein Text, nur Struktur und Coverage - die
 *                        Textteile einer Mail werden einzeln als "x.eml//N"
 *                        indiziert (sond_process_file.c)
 *   text*             – Rohtext direkt
 * Alle anderen MIME-Typen: sofortiger Rücksprung.
 */
void sond_index(fz_context* ctx,
		void (*log_func)(void*, gchar const*, ...),
		gpointer log_func_data, SondIndexCtx  *sond_index_ctx,
                        gchar const   *filename,
                        guchar const  *buf,
                        gsize          size,
                        gchar const   *mime_type,
                        gint           seite_von,
                        gint           seite_bis,
                        gint           ocr_mode,
                        gint const    *cancel,
                        gboolean       gmessage_header_only,
                        gboolean       pdf_pagetree_only);

/**
 * sond_index_mime_type_supported:
 * @mime_type: zu prüfender MIME-Typ (kann NULL sein)
 *
 * Ja/Nein-Entsprechung zur Dispatch-Logik in sond_index() (s.o.) - welche
 * MIME-Typen dort überhaupt zu einer Extraktion führen, ohne selbst etwas
 * zu tun. Gedacht für Stellen, die VOR dem eigentlichen Indizieren wissen
 * müssen, ob eine Datei überhaupt in Frage kommt (z.B. der Abdeckungs-
 * Check in zond_indexsuche.c: Dateien, die ohnehin nie indiziert werden
 * - .db, .znd, Bilder, Archive außer docx/odt, ... - sollen dort nicht
 * als "fehlt noch" auftauchen).
 *
 * Returns: TRUE, wenn sond_index() für diesen MIME-Typ tatsächlich Text
 *          extrahiert; FALSE sonst (auch bei NULL).
 */
gboolean sond_index_mime_type_supported(gchar const *mime_type);

G_END_DECLS

#endif /* SRC_SOND_INDEX_H_ */
