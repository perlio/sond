#ifndef VIEWER_PDF_DOCUMENT_H_INCLUDED
#define VIEWER_PDF_DOCUMENT_H_INCLUDED

#include <glib-object.h>

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

typedef struct _Anbindung Anbindung;
typedef struct _Displayed_Document DisplayedDocument;
typedef struct _SondFilePartPDF SondFilePartPDF;
typedef struct _ViewerPdfPart ViewerPdfPart;
typedef struct fz_context fz_context;

G_BEGIN_DECLS

#define VIEWER_TYPE_PDF_DOCUMENT viewer_pdf_document_get_type( )
G_DECLARE_DERIVABLE_TYPE(ViewerPdfDocument, viewer_pdf_document, VIEWER, PDF_DOCUMENT,
		GObject)


typedef struct _Pdf_Document_Page {
	ViewerPdfDocument *document; //erhält keine ref - muß das mal mit dem const kapieren...
	fz_rect rect;
	gint rotate;
	pdf_page *page;
	fz_display_list *display_list;
	fz_stext_page *stext_page;
	gint thread;
	gpointer thread_pv; //PdfViewer, der gerade rendert (nur Viewer)
	GPtrArray *arr_annots;
	gint page_akt;
	/* Seite ist eingefügt und noch nicht gespeichert (steht noch nicht in der Datei). inserted_in:
	 * der Abschnitt, in dem sie eingefügt wurde, ohne Referenz; wird NULL, wenn der Abschnitt
	 * freigegeben wird (dann gilt die Seite an der Grenze nicht mehr als zu ihm gehörend). */
	gboolean inserted;
	ViewerPdfPart* inserted_in;
	gboolean deleted;
	/* Nur relevant, wenn deleted == TRUE: ob diese Seite beim letzten
	 * physischen Speichern bereits aus der Datei ausgeschlossen wurde
	 * (auf der Platte also definitiv nicht mehr existiert) - unabhängig
	 * davon, ob sie live/im Speicher (arr_pages) noch als "Karteileiche"
	 * herumliegt (das Live-Aufräumen ist reines Best-Effort und nicht
	 * mehr korrektheitsrelevant). Wird von anbindung_get_orig() gebraucht,
	 * um die Live-Numerierung (page_akt) korrekt auf die Numerierung der
	 * jeweils frisch von der Platte geöffneten Speicher-Kopie
	 * abzubilden - s. dort. */
	gboolean on_disk_deleted;
} PdfDocumentPage;

/* Abschnitt eines Dokuments (von mehreren Viewern geteilt). Ein GObject, damit Viewer die Signale
 * ihrer Abschnitte abonnieren können; die Felder sind öffentlich. */
#define VIEWER_TYPE_PDF_PART viewer_pdf_part_get_type( )
GType viewer_pdf_part_get_type(void);

typedef struct _ViewerPdfPartClass {
	GObjectClass parent_class;
} ViewerPdfPartClass;

struct _ViewerPdfPart {
	GObject parent;
	ViewerPdfDocument *viewer_pdf_document;
	gboolean has_anbindung;
	PdfDocumentPage* first_page;
	gint first_index;
	PdfDocumentPage* last_page;
	gint last_index;
	gboolean dirty;
};

/* Art der Änderung für das Signal "page-changed" */
typedef enum _ViewerPdfPartChange {
	VIEWER_PDF_PART_CHANGE_ROTATED,
	VIEWER_PDF_PART_CHANGE_DELETED,
	VIEWER_PDF_PART_CHANGE_INSERTED,
	VIEWER_PDF_PART_CHANGE_OCR
} ViewerPdfPartChange;

typedef struct _Annot_Text_Markup {
	GArray *arr_quads;
} AnnotTextMarkup;

typedef struct _Annot_Text {
	fz_rect rect;
	gboolean open;
	gchar* content;
} AnnotText;

typedef struct _Annot {
	enum pdf_annot_type type;
	union {
		AnnotTextMarkup annot_text_markup;
		AnnotText annot_text;
	};
}Annot;

typedef struct _Pdf_Document_Page_Annot {
	PdfDocumentPage *pdf_document_page; //keine ref!
	gboolean inserted;
	gboolean deleted;
	gboolean on_disk_deleted; //wie PdfDocumentPage->on_disk_deleted, s. dort
	gboolean changed;
	Annot annot;
} PdfDocumentPageAnnot;

struct PagesInserted {
	gint count;
};
struct AnnotChanged {
	PdfDocumentPageAnnot* pdf_document_page_annot;
	Annot annot_before;
	Annot annot_after;
};
struct Rotate {
	gint winkel;
};
struct OCR {
	fz_buffer* buf_old;
	fz_buffer* buf_new;
};

typedef enum _Journal_Type {
	JOURNAL_TYPE_PAGES_INSERTED,
	JOURNAL_TYPE_PAGE_DELETED,
	JOURNAL_TYPE_ANNOT_CREATED,
	JOURNAL_TYPE_ANNOT_DELETED,
	JOURNAL_TYPE_ANNOT_CHANGED,
	JOURNAL_TYPE_ROTATE,
	JOURNAL_TYPE_OCR
} JournalType;

typedef struct _Journal_Entry {
	PdfDocumentPage* pdf_document_page;
	JournalType type;
	union {
		struct PagesInserted pages_inserted;
		struct AnnotChanged annot_changed;
		struct Rotate rotate;
		struct OCR ocr;
	};
} JournalEntry;

typedef struct _SondFilePart SondFilePart;

struct _ViewerPdfDocumentClass {
	GObjectClass parent_class;

	GPtrArray* arr_pdf_documents;
};

gint pdf_document_page_annot_get_index(PdfDocumentPageAnnot*);

pdf_annot* pdf_document_page_annot_get_pdf_annot(PdfDocumentPageAnnot*);

pdf_obj* pdf_document_page_get_page_obj(PdfDocumentPage*, GError**);

Annot annot_deep_copy(Annot);

void annot_free(Annot*);

gint viewer_pdf_document_page_load_annots(PdfDocumentPage*, GError**);

gint viewer_pdf_document_load_page(PdfDocumentPage*, fz_context*, GError**);

//Gibt Zeiger auf geöffnetes document mit gchar* == path zurück; keine neue ref!
ViewerPdfDocument* viewer_pdf_document_is_open(SondFilePartPDF*);

//Wie oben, aber Suche über Dateiname statt SondFilePartPDF*; keine neue ref!
ViewerPdfDocument* viewer_pdf_document_find_by_filename(const gchar*);

/* Dateiteil-Strings (sond_file_part_get_filepart()) aller geöffneten Dokumente.
 * Aufrufer: g_ptr_array_unref() (Elemente g_free). */
GPtrArray* viewer_pdf_document_get_open_fileparts(void);

void viewer_pdf_document_close(ViewerPdfDocument*);

pdf_document* viewer_pdf_document_get_pdf_doc(ViewerPdfDocument*);

GPtrArray* viewer_pdf_document_get_arr_pages(ViewerPdfDocument const*);

GArray* viewer_pdf_document_get_arr_journal(ViewerPdfDocument const*);

//Alle Abschnitte (ViewerPdfPart*) des Dokuments, auch die in fremden Viewern; keine neue ref
GPtrArray* viewer_pdf_document_get_arr_parts(ViewerPdfDocument const*);

PdfDocumentPage* viewer_pdf_document_get_pdf_document_page(ViewerPdfDocument*, gint);

gint viewer_pdf_document_get_number_of_pages(ViewerPdfDocument*);

fz_context* viewer_pdf_document_get_ctx(ViewerPdfDocument*);

SondFilePartPDF* viewer_pdf_document_get_sfp_pdf(ViewerPdfDocument*);

void viewer_pdf_document_mutex_lock(const ViewerPdfDocument*);

void viewer_pdf_document_mutex_unlock(const ViewerPdfDocument*);

gint viewer_pdf_document_insert_pages(ViewerPdfDocument*, gint, ViewerPdfPart*,
		pdf_document*, GError**);

/* Öffnet das Dokument (oder liefert das schon offene) mit einer neuen Referenz; initialisiert
 * die Seiten von bis (bis == -1: alle). Für zpdfd_part_peek(). */
ViewerPdfDocument* viewer_pdf_document_open(SondFilePartPDF*, gint von, gint bis, GError**);

gint viewer_pdf_document_get_ocr_num(ViewerPdfDocument*);

void viewer_pdf_document_set_ocr_num(ViewerPdfDocument*, gint );

/* Signale eines Abschnitts (ViewerPdfPart):
 *   "page-changed" (PdfDocumentPage*, ViewerPdfPartChange, gpointer data): Seite des Abschnitts gedreht
 *                  (data: Winkel), gelöscht, eingefügt oder per OCR verändert
 *   "annot-changed" (PdfDocumentPage*, Annot*): Annotation einer Seite des Abschnitts geändert
 *   "dirty-changed": dirty hat sich geändert
 * Gesendet werden sie vom Dokument über die viewer_pdf_document_notify_*-Funktionen an alle
 * Abschnitte, die die Seite umfassen. */

//Liegt die Seite im Seitenbereich des Abschnitts (Randseiten eingeschlossen)?
gboolean zpdfd_part_umfasst_seite(ViewerPdfPart*, PdfDocumentPage*);

//Hat ein Viewer den Abschnitt abonniert (zeigt ihn also an)?
gboolean zpdfd_part_wird_angezeigt(ViewerPdfPart*);

//Setzt dirty; sendet "dirty-changed" nur bei einer Änderung
void zpdfd_part_set_dirty(ViewerPdfPart*, gboolean);

void viewer_pdf_document_notify_page_changed(ViewerPdfDocument*, PdfDocumentPage*, ViewerPdfPartChange,
		gpointer data);

void viewer_pdf_document_notify_annot_changed(ViewerPdfDocument*, PdfDocumentPage*, Annot*);

void zpdfd_part_drop(ViewerPdfPart*);

void zpdfd_part_get_anbindung(ViewerPdfPart*, Anbindung*);

ViewerPdfPart* zpdfd_part_ref(ViewerPdfPart*);

ViewerPdfPart* zpdfd_part_peek(SondFilePartPDF*, Anbindung*, GError** );

G_END_DECLS

#endif // VIEWER_PDF_DOCUMENT_H_INCLUDED

