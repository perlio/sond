/*
 zond (viewer_pdf_document.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2021  pelo america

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

#include "viewer_pdf_document.h"

#include <glib/gstdio.h>
#include <glib-object.h>

#include "../sond_fileparts.h"
#include "../sond_log_and_error.h"
#include "../sond_pdf_helper.h"
#include "../sond_file_helper.h"
#include "../sond_tmpfiles.h"

#include "../znd/anbindung.h"
#include "../znd/zond_error.h"

typedef struct {
	GMutex mutex_doc;
	fz_context *ctx;
	pdf_document *doc;
	SondFilePartPDF* sfp_pdf;
	gboolean read_only;
	gchar *working_copy;
	GPtrArray *pages; //array von PdfDocumentPage*
	GPtrArray* arr_zpdf_parts; //array von zpdf-parts
	GArray *arr_journal;
	gint ocr_num;
} ViewerPdfDocumentPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(ViewerPdfDocument, viewer_pdf_document, G_TYPE_OBJECT)

gint pdf_document_page_annot_get_index(PdfDocumentPageAnnot* pdpa) {
	GPtrArray* arr_annots = NULL;
	guint index = 0;

	arr_annots = pdpa->pdf_document_page->arr_annots;

	if (!arr_annots || !g_ptr_array_find(arr_annots, pdpa, &index))
		return -1;

	return (gint) index;
}

pdf_annot* pdf_document_page_annot_get_pdf_annot(PdfDocumentPageAnnot* pdpa) {
	pdf_annot* pdf_annot = NULL;
	fz_context* ctx = NULL;
	gint index = 0;

	index = pdf_document_page_annot_get_index(pdpa);
	if (index < 0) //nicht in der Liste der Seite: nicht die erste Annotation nehmen
		return NULL;

	ctx = viewer_pdf_document_get_ctx(pdpa->pdf_document_page->document);

	pdf_annot = pdf_first_annot(ctx, pdpa->pdf_document_page->page);

	for (gint i = 0; i < index; i++)
		if (pdf_annot)
			pdf_annot = pdf_next_annot(ctx, pdf_annot);

	return pdf_annot;
}

pdf_obj* pdf_document_page_get_page_obj(PdfDocumentPage* pdf_document_page, GError** error) {
	pdf_obj* obj = NULL;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			pdf_document_page->document);

	if (pdf_document_page->page)
		return pdf_document_page->page->obj;

	fz_try(priv->ctx)
		obj = pdf_lookup_page_obj(priv->ctx, priv->doc, pdf_document_page->page_akt);
	fz_catch(priv->ctx) {
		if (error) *error = g_error_new(g_quark_from_static_string("mupdf"),
				fz_caught(priv->ctx), "%s\n%s", __func__, fz_caught_message(priv->ctx));

		return NULL;
	}

	return obj;
}

static void viewer_pdf_document_close_context(fz_context *ctx) {
	GMutex *mutex = (GMutex*) ctx->locks.user;

	fz_drop_context(ctx);

	for (gint i = 0; i < FZ_LOCK_MAX; i++)
		g_mutex_clear(&mutex[i]);

	g_free(mutex);

	return;
}

static void viewer_pdf_document_finalize(GObject *self) {
	gchar *path = NULL;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			VIEWER_PDF_DOCUMENT(self));

	g_array_unref(priv->arr_journal);

	g_ptr_array_unref(priv->pages);
	g_ptr_array_unref(priv->arr_zpdf_parts);
	g_object_unref(priv->sfp_pdf);

	if (priv->doc) {
		path = g_strdup(fz_stream_filename(priv->ctx, priv->doc->file));
		pdf_drop_document(priv->ctx, priv->doc);

		if (!priv->read_only) {
			GError* error_rem = NULL;

			if (!sond_tmp_remove(path, &error_rem)) {
				LOG_WARN("Arbeitskopie %s konnte nicht gelöscht werden: %s",
						path, error_rem->message);
				g_error_free(error_rem);
			}
		}

		g_free(path);
	}

	//priv->ctx kann NULL sein, wenn viewer_pdf_document_open() schon beim
	//Erzeugen des fz_context gescheitert ist (viewer_pdf_document_init_context()
	//liefert dann NULL, z.B. bei "incompatible header/library version" -
	//s. dortigen Fehlerzweig) und das frisch erzeugte, noch nicht vollständig
	//initialisierte Objekt daraufhin per g_object_unref() gleich wieder
	//abgeräumt wird.
	if (priv->ctx)
		viewer_pdf_document_close_context(priv->ctx); //drop_context reicht nicht aus!

	g_mutex_clear(&priv->mutex_doc);

	ViewerPdfDocumentClass *klass = VIEWER_PDF_DOCUMENT_GET_CLASS(self);

	g_ptr_array_remove_fast(klass->arr_pdf_documents, self);

	G_OBJECT_CLASS(viewer_pdf_document_parent_class)->finalize(self);

	return;
}

static void viewer_pdf_document_page_free(PdfDocumentPage *pdf_document_page) {
	if (!pdf_document_page)
		return;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			pdf_document_page->document);

	pdf_drop_page(priv->ctx, pdf_document_page->page); //greift gar nicht auf doc zu
	fz_drop_stext_page(priv->ctx, pdf_document_page->stext_page);
	fz_drop_display_list(priv->ctx, pdf_document_page->display_list);
	if (pdf_document_page->arr_annots)
		g_ptr_array_unref(pdf_document_page->arr_annots);

	g_free(pdf_document_page);

	return;
}

Annot annot_deep_copy(Annot annot) {
	Annot copy = { 0 };

	copy = annot;

	if (annot.type == PDF_ANNOT_HIGHLIGHT
			|| annot.type == PDF_ANNOT_UNDERLINE
			|| annot.type == PDF_ANNOT_STRIKE_OUT
			|| annot.type == PDF_ANNOT_SQUIGGLY)
		copy.annot_text_markup.arr_quads = g_array_ref(annot.annot_text_markup.arr_quads);
	else if (annot.type == PDF_ANNOT_TEXT)
		copy.annot_text.content = g_strdup(annot.annot_text.content);

	return copy;
}

void annot_free(Annot* annot) {
	if (!annot)
		return;

	if (annot->type == PDF_ANNOT_HIGHLIGHT
			|| annot->type == PDF_ANNOT_UNDERLINE
			|| annot->type == PDF_ANNOT_STRIKE_OUT
			|| annot->type == PDF_ANNOT_SQUIGGLY)
		g_array_unref(annot->annot_text_markup.arr_quads);
	else if (annot->type == PDF_ANNOT_TEXT)
		g_free(annot->annot_text.content);

	return;
}

static void pdf_document_page_annot_free(gpointer data) {
	PdfDocumentPageAnnot *pdf_document_page_annot = (PdfDocumentPageAnnot*) data;

	annot_free(&(pdf_document_page_annot->annot));

	g_free(pdf_document_page_annot);

	return;
}

static gboolean get_annot(fz_context* ctx, pdf_annot* pdf_annot,
		Annot* annot, GError** error) {
	assert(annot != NULL);
	assert(pdf_annot != NULL);
	assert(ctx != NULL);

	fz_try(ctx) annot->type = pdf_annot_type(ctx, pdf_annot);
	fz_catch(ctx) {
		if (error) *error = g_error_new(g_quark_from_static_string("mupdf"),
				fz_caught(ctx), "%s\n%s", __func__,
				fz_caught_message(ctx));

		return FALSE;
	}

	//Text-Markup-annots
	if (annot->type == PDF_ANNOT_HIGHLIGHT
			|| annot->type == PDF_ANNOT_UNDERLINE
			|| annot->type == PDF_ANNOT_STRIKE_OUT
			|| annot->type == PDF_ANNOT_SQUIGGLY) {
		gint n_quad = 0;

		fz_try(ctx) n_quad = pdf_annot_quad_point_count(ctx, pdf_annot);
		fz_catch(ctx) {
			if (error) *error = g_error_new(g_quark_from_static_string("mupdf"),
						fz_caught(ctx), "%s\n%s", __func__,
						fz_caught_message(ctx));

			return FALSE;
		}

		annot->annot_text_markup.arr_quads =
				g_array_new(FALSE, FALSE, sizeof( fz_quad ));

		for ( gint i = 0; i < n_quad; i++ )
		{
			fz_quad quad = pdf_annot_quad_point(ctx, pdf_annot, i);
			g_array_append_val(annot->annot_text_markup.arr_quads, quad);
		}

	}
	else if (annot->type == PDF_ANNOT_TEXT)
	{
		annot->annot_text.rect = pdf_bound_annot(ctx, pdf_annot);
		annot->annot_text.open = pdf_annot_is_open(ctx, pdf_annot);
		annot->annot_text.content = g_strdup(pdf_annot_contents(ctx, pdf_annot));
	}

	return TRUE;
}

static gint viewer_pdf_document_page_annot_load(PdfDocumentPage *pdf_document_page,
		pdf_annot *pdf_annot, GError **error) {
	PdfDocumentPageAnnot *pdf_document_page_annot = NULL;
	gboolean ret = FALSE;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			pdf_document_page->document);

	pdf_document_page_annot = g_malloc0(sizeof(PdfDocumentPageAnnot));

	pdf_document_page_annot->pdf_document_page = pdf_document_page;

	ret = get_annot(priv->ctx,
			pdf_annot, &pdf_document_page_annot->annot, error);
	if (!ret) {
		g_free(pdf_document_page_annot);
		return -1;
	}

	g_ptr_array_add(pdf_document_page->arr_annots, pdf_document_page_annot);

	return 0;
}

gint viewer_pdf_document_page_load_annots(PdfDocumentPage *pdf_document_page, GError** error) {
	pdf_annot *annot = NULL;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			pdf_document_page->document);

	annot = pdf_first_annot(priv->ctx, pdf_document_page->page);

	if (!annot)
		return 0;

	do{
		gint rc = 0;

		rc = viewer_pdf_document_page_annot_load(pdf_document_page, annot, error);
		if (rc)
			return -1;
	} while ((annot = pdf_next_annot(priv->ctx, annot)));

	return 0;
}

gint viewer_pdf_document_load_page(PdfDocumentPage *pdf_document_page,
		fz_context* ctx, GError **error) {
	gint rc = 0;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			pdf_document_page->document);

	if (pdf_document_page->page) {
		pdf_drop_page(ctx, pdf_document_page->page);
		pdf_document_page->page = NULL;
	}

	fz_try(ctx)
		pdf_document_page->page = pdf_load_page(ctx, priv->doc,
				pdf_document_page->page_akt);
	fz_catch(ctx)
		ERROR_PDF_VAL(-1)

	pdf_document_page->arr_annots = g_ptr_array_new_with_free_func(
			pdf_document_page_annot_free);

	rc = viewer_pdf_document_page_load_annots(pdf_document_page, error);
	if (rc)
		return -1;

	return 0;
}

static gint viewer_pdf_document_init_page(ViewerPdfDocument *self,
		PdfDocumentPage *pdf_document_page, gint index, GError **error) {
	fz_context *ctx = NULL;
	pdf_obj *rotate_obj = NULL;
	fz_rect mediabox = { 0 };
	fz_matrix page_ctm = { 0 };

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			VIEWER_PDF_DOCUMENT(self));

	pdf_document_page->document = self; //keine ref!
	pdf_document_page->page_akt = index;

	ctx = priv->ctx;

	fz_try(ctx) {
		pdf_obj* obj = NULL;

		viewer_pdf_document_mutex_lock(self);
		obj = pdf_lookup_page_obj(ctx, priv->doc, index);

		pdf_page_obj_transform(ctx, obj, &mediabox,
				&page_ctm);
		pdf_document_page->rect = fz_transform_rect(mediabox, page_ctm);

		rotate_obj = pdf_dict_get(ctx, obj, PDF_NAME(Rotate));
		if (rotate_obj)
			pdf_document_page->rotate = pdf_to_int(ctx, rotate_obj);
		//else: 0
	}
	fz_always(ctx)
		viewer_pdf_document_mutex_unlock(self);
	fz_catch(ctx) {
		if (error) *error = g_error_new(g_quark_from_static_string("mupdf"),
				fz_caught(ctx), "%s\n%s", __func__, fz_caught_message(ctx));

		return -1;
	}

	return 0;
}

static gint viewer_pdf_document_init_pages(ViewerPdfDocument *self, gint von,
		gint bis, GError **error) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	if (bis == -1)
		bis = priv->pages->len - 1;

	if (von < 0 || von > bis || bis > priv->pages->len - 1) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0,
					"%s\nSeitengrenzen nicht eingehalten", __func__);
		return -1;
	}

	for (gint i = von; i <= bis; i++) {
		gint rc = 0;
		PdfDocumentPage *pdf_document_page = NULL;

		//wenn schon initialisiert -> weiter
		if (g_ptr_array_index(priv->pages, i))
			continue;

		pdf_document_page = g_malloc0(sizeof(PdfDocumentPage));
		((priv->pages)->pdata)[i] = pdf_document_page;

		rc = viewer_pdf_document_init_page(self, pdf_document_page, i, error);
		if (rc) {
			g_free(pdf_document_page);
			((priv->pages)->pdata)[i] = NULL;
			return -1;
		}
	}

	return 0;
}

static void viewer_pdf_document_class_init(ViewerPdfDocumentClass *klass) {
	klass->arr_pdf_documents = g_ptr_array_new();

	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->finalize = viewer_pdf_document_finalize;

	return;
}

static void mupdf_unlock(void *user, gint lock) {
	GMutex *mutex = (GMutex*) user;

	g_mutex_unlock(&(mutex[lock]));

	return;
}

static void mupdf_lock(void *user, gint lock) {
	GMutex *mutex = (GMutex*) user;

	g_mutex_lock(&(mutex[lock]));

	return;
}

static void*
mupdf_malloc(void *user, size_t size) {
	return g_malloc(size);
}

static void*
mupdf_realloc(void *user, void *old, size_t size) {
	return g_realloc(old, size);
}

static void mupdf_free(void *user, void *ptr) {
	g_free(ptr);

	return;
}

/** Wenn NULL, dann Fehler und *errmsg gesetzt **/
static fz_context*
viewer_pdf_document_init_context(void) {
	GMutex *mutex = NULL;
	fz_context *ctx = NULL;
	fz_locks_context locks_context = { 0, };
	fz_alloc_context alloc_context = { 0, };

	//mutex für document
	mutex = g_malloc0(sizeof(GMutex) * FZ_LOCK_MAX);
	for (gint i = 0; i < FZ_LOCK_MAX; i++)
		g_mutex_init(&(mutex[i]));

	locks_context.user = mutex;
	locks_context.lock = mupdf_lock;
	locks_context.unlock = mupdf_unlock;

	alloc_context.user = NULL;
	alloc_context.malloc = mupdf_malloc;
	alloc_context.realloc = mupdf_realloc;
	alloc_context.free = mupdf_free;

	/* Create a context to hold the exception stack and various caches. */
	ctx = fz_new_context(&alloc_context, &locks_context, FZ_STORE_UNLIMITED);
	if (!ctx) {
		for (gint i = 0; i < FZ_LOCK_MAX; i++)
			g_mutex_clear(&mutex[i]);
		g_free(mutex);
	}

	return ctx;
}

void viewer_pdf_document_free_journal_entry(JournalEntry *entry) {
	if (entry->type >= JOURNAL_TYPE_ANNOT_CREATED &&
			entry->type <= JOURNAL_TYPE_ANNOT_CHANGED) {
		annot_free(&(entry->annot_changed.annot_before));
		annot_free(&(entry->annot_changed.annot_after));
	} else if (entry->type == JOURNAL_TYPE_OCR) {
		ViewerPdfDocumentPrivate *priv =
				viewer_pdf_document_get_instance_private(entry->pdf_document_page->document);

		fz_drop_buffer(priv->ctx, entry->ocr.buf_old);
		fz_drop_buffer(priv->ctx, entry->ocr.buf_new);
	}

	return;
}

static void viewer_pdf_document_init(ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	g_mutex_init(&priv->mutex_doc);

	priv->pages = g_ptr_array_new_with_free_func(
			(GDestroyNotify) viewer_pdf_document_page_free);
	priv->arr_zpdf_parts = g_ptr_array_new();
	priv->arr_journal = g_array_new( FALSE, FALSE, sizeof(JournalEntry));
	g_array_set_clear_func(priv->arr_journal,
			(GDestroyNotify) viewer_pdf_document_free_journal_entry);

	return;
}

ViewerPdfDocument* viewer_pdf_document_is_open(SondFilePartPDF* sfp_pdf) {
	ViewerPdfDocumentClass *klass = g_type_class_peek(
			viewer_pdf_document_get_type());

	if (!klass)
		return NULL;

	for (gint i = 0; i < klass->arr_pdf_documents->len; i++) {
		ViewerPdfDocumentPrivate *priv = NULL;
		ViewerPdfDocument *viewer_pdf_document = NULL;

		viewer_pdf_document = g_ptr_array_index(klass->arr_pdf_documents, i);
		priv = viewer_pdf_document_get_instance_private(viewer_pdf_document);

		if (priv->sfp_pdf == sfp_pdf)
			return viewer_pdf_document;
	}

	return NULL;
}

/* Wie viewer_pdf_document_is_open(), aber Suche über den Dateinamen statt
 * über einen bereits vorliegenden SondFilePartPDF*. Wird gebraucht, wenn
 * (wie bei der Indexsuche) nur der Dateiname bekannt ist und ein teurer
 * Baum-Lookup zur Ermittlung des SondFilePart vermieden werden soll. */
ViewerPdfDocument* viewer_pdf_document_find_by_filename(const gchar* filename) {
	ViewerPdfDocumentClass *klass = g_type_class_peek(
			viewer_pdf_document_get_type());

	if (!klass || !filename)
		return NULL;

	for (gint i = 0; i < klass->arr_pdf_documents->len; i++) {
		ViewerPdfDocument *viewer_pdf_document = NULL;
		SondFilePartPDF *sfp_pdf = NULL;
		gchar *fp = NULL;

		viewer_pdf_document = g_ptr_array_index(klass->arr_pdf_documents, i);
		sfp_pdf = viewer_pdf_document_get_sfp_pdf(viewer_pdf_document);
		fp = sfp_pdf ? sond_file_part_get_filepart(SOND_FILE_PART(sfp_pdf)) : NULL;

		if (fp && !g_strcmp0(fp, filename)) {
			g_free(fp);
			return viewer_pdf_document;
		}
		g_free(fp);
	}

	return NULL;
}

GPtrArray* viewer_pdf_document_get_open_fileparts(void) {
	GPtrArray *arr = g_ptr_array_new_with_free_func(g_free);
	ViewerPdfDocumentClass *klass = g_type_class_peek(
			viewer_pdf_document_get_type());

	if (!klass)
		return arr;

	for (guint i = 0; i < klass->arr_pdf_documents->len; i++) {
		SondFilePartPDF *sfp_pdf = viewer_pdf_document_get_sfp_pdf(
				g_ptr_array_index(klass->arr_pdf_documents, i));

		if (sfp_pdf)
			g_ptr_array_add(arr, sond_file_part_get_filepart(SOND_FILE_PART(sfp_pdf)));
	}

	return arr;
}

ViewerPdfDocument*
viewer_pdf_document_open(SondFilePartPDF* sfp_pdf, gint von, gint bis,
		GError **error) {
	gint rc = 0;
	ViewerPdfDocument *viewer_pdf_document = NULL;
	ViewerPdfDocumentPrivate *priv = NULL;
	ViewerPdfDocumentClass *klass = NULL;
	gint number_of_pages = 0;
	gchar* filename = NULL;

	viewer_pdf_document = viewer_pdf_document_is_open(sfp_pdf);
	if (viewer_pdf_document) {
		gint rc = 0;

		rc = viewer_pdf_document_init_pages(viewer_pdf_document, von, bis, error);
		if (rc)
			return NULL;

		return g_object_ref(viewer_pdf_document);
	}

	viewer_pdf_document = g_object_new(VIEWER_TYPE_PDF_DOCUMENT, NULL);
	priv = viewer_pdf_document_get_instance_private(viewer_pdf_document);

	priv->sfp_pdf = g_object_ref(sfp_pdf);

	priv->ctx = viewer_pdf_document_init_context();
	if (!priv->ctx) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0,
					"%s\nfz_context konnte nicht erzeugt werden", __func__);
		g_object_unref(viewer_pdf_document);

		return NULL;
	}

	filename = sond_file_part_write_to_tmp_file(SOND_FILE_PART(sfp_pdf), FALSE, error);
	if (!filename) {
		g_object_unref(viewer_pdf_document);

		return NULL;
	}

	fz_try(priv->ctx)
		priv->doc = pdf_open_document(priv->ctx, filename);
	fz_catch(priv->ctx) {
		GError* error_rem = NULL;

		if (error)
			*error = g_error_new(ZOND_ERROR, 0, "%s\nPDF konnte nicht geöffnet werden:\n%s",
					__func__, fz_caught_message(priv->ctx));

		if (!sond_tmp_remove(filename, &error_rem)) {
			LOG_WARN("Datei '%s' konnte nicht gelöscht werden: %s",
					filename, error_rem->message);
			g_error_free(error_rem);
		}
		g_free(filename);
		g_object_unref(viewer_pdf_document);

		return NULL;
	}

	//geschützte PDF: ohne Authentifizierung liefert MuPDF Datenmüll
	{
		gint needs_pw = 0;

		fz_try(priv->ctx)
			needs_pw = pdf_needs_password(priv->ctx, priv->doc);
		fz_catch(priv->ctx) {
			if (error)
				*error = g_error_new(ZOND_ERROR, 0,
						"%s\nPasswortprüfung fehlgeschlagen:\n%s", __func__,
						fz_caught_message(priv->ctx));
			needs_pw = -1;
		}

		if (needs_pw > 0) {
			rc = sond_file_part_pdf_authenticate(sfp_pdf, priv->ctx, priv->doc,
					TRUE, error);
			if (rc == 1) {
				if (error)
					*error = g_error_new(G_IO_ERROR, G_IO_ERROR_CANCELLED,
							"%s\nabgebrochen", __func__);
				needs_pw = -1;
			}
			else if (rc == -1)
				needs_pw = -1;
		}

		if (needs_pw == -1) {
			GError* error_rem = NULL;

			pdf_drop_document(priv->ctx, priv->doc);
			priv->doc = NULL;
			if (!sond_tmp_remove(filename, &error_rem)) {
				LOG_WARN("Datei '%s' konnte nicht gelöscht werden: %s",
						filename, error_rem->message);
				g_error_free(error_rem);
			}
			g_free(filename);
			g_object_unref(viewer_pdf_document);

			return NULL;
		}
	}

	//die Arbeitskopie wird über den Namen im Stream wieder entfernt (finalize)
	g_free(filename);

	fz_try(priv->ctx)
		number_of_pages = pdf_count_pages(priv->ctx, priv->doc);
	fz_catch(priv->ctx) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0, "%s\nSeitenzahl nicht ermittelbar:\n%s",
					__func__, fz_caught_message(priv->ctx));
		g_object_unref(viewer_pdf_document);

		return NULL;
	}

	if (number_of_pages == 0) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0, "%s\nDokument enthält keine Seiten",
					__func__);
		g_object_unref(viewer_pdf_document);

		return NULL;
	}

	g_ptr_array_set_size(priv->pages, number_of_pages);

	rc = viewer_pdf_document_init_pages(viewer_pdf_document, von, bis, error);
	if (rc) {
		g_object_unref(viewer_pdf_document);
		return NULL;
	}

	klass = VIEWER_PDF_DOCUMENT_GET_CLASS(viewer_pdf_document);
	g_ptr_array_add(klass->arr_pdf_documents, viewer_pdf_document);

	return viewer_pdf_document;
}
/*
gint viewer_pdf_document_save(ViewerPdfDocument *self, GError **error) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	gint rc = 0;

	if (priv->read_only) {
		if (error)
			*error = g_error_new(ZOND_ERROR, 0,
					"%s\nDokument wurde schreibgeschützt geöffnet", __func__);

		return -1;
	}

	priv->ocr_num = 0;

	rc = sond_file_part_pdf_save_and_close(priv->ctx, priv->doc, priv->sfp_pdf, error);
	if (rc)
		return -1;

	g_array_remove_range(priv->arr_journal, 0, priv->arr_journal->len);

	return 0;
}
*/
void viewer_pdf_document_close(ViewerPdfDocument *viewer_pdf_document) {
	g_object_unref(viewer_pdf_document);

	return;
}

pdf_document*
viewer_pdf_document_get_pdf_doc(ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return priv->doc;
}

GPtrArray*
viewer_pdf_document_get_arr_pages(ViewerPdfDocument const *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			(ViewerPdfDocument*) self);

	return priv->pages;
}

GArray*
viewer_pdf_document_get_arr_journal(ViewerPdfDocument const *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			(ViewerPdfDocument*) self);

	return priv->arr_journal;
}

GPtrArray*
viewer_pdf_document_get_arr_parts(ViewerPdfDocument const *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			(ViewerPdfDocument*) self);

	return priv->arr_zpdf_parts;
}

PdfDocumentPage*
viewer_pdf_document_get_pdf_document_page(ViewerPdfDocument *self, gint page_doc) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return g_ptr_array_index(priv->pages, page_doc);
}

gint viewer_pdf_document_get_number_of_pages(ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return priv->pages->len;
}

fz_context*
viewer_pdf_document_get_ctx(ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return priv->ctx;
}

SondFilePartPDF*
viewer_pdf_document_get_sfp_pdf(ViewerPdfDocument *self) {
	if (!VIEWER_IS_PDF_DOCUMENT(self))
		return NULL;
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return priv->sfp_pdf;
}

void viewer_pdf_document_mutex_lock(const ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			(ViewerPdfDocument*) self);

	g_mutex_lock(&priv->mutex_doc);

	return;
}

void viewer_pdf_document_mutex_unlock(const ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			(ViewerPdfDocument*) self);

	g_mutex_unlock(&priv->mutex_doc);

	return;
}

/* Fügt die Seiten von pdf_doc ab pos ein. Das Dokument und die Seitennummern ändern sich unter dem
 * Dokument-Mutex; die Viewer, deren Seitenliste sich dadurch ändert, halten ihre Render-Threads
 * selbst an (seiten_viewer_einfuegen). */
gint viewer_pdf_document_insert_pages(ViewerPdfDocument *viewer_pdf_document,
		gint pos, ViewerPdfPart* zpdfd_part, pdf_document *pdf_doc, GError **error) {
	gint rc = 0;
	gint count = 0;

	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(
			viewer_pdf_document);

	viewer_pdf_document_mutex_lock(viewer_pdf_document);
	fz_try(priv->ctx)
		count = pdf_count_pages(priv->ctx, pdf_doc);
	fz_catch(priv->ctx) {
		viewer_pdf_document_mutex_unlock(viewer_pdf_document);
		if (error)
			*error = g_error_new(ZOND_ERROR, 0, "%s\nSeitenzahl nicht ermittelbar:\n%s",
					__func__, fz_caught_message(priv->ctx));

		return -1;
	}
	if (count == 0) {
		viewer_pdf_document_mutex_unlock(viewer_pdf_document);

		return 0;
	}

	//einfügen in doc, Annotationen kommen mit, gelöschte (versteckte) nicht
	rc = pdf_copy_page(priv->ctx, pdf_doc, 0, count - 1,
			priv->doc, pos, FALSE, error);
	if (rc) {
		viewer_pdf_document_mutex_unlock(viewer_pdf_document);

		return -1;
	}

	/* Platz im Seiten-Array schaffen und die Nummern der nachfolgenden Seiten anpassen, noch
	 * unter dem Mutex: Render-Threads lesen page_akt beim Laden einer Seite unter demselben
	 * Mutex und sehen so den Seitenbaum und die Nummern immer im gleichen Stand. Danach stimmt
	 * die Numerierung auch dann, wenn das Initiieren einer Seite scheitert. */
	for (gint i = pos; i < pos + count; i++) {
		PdfDocumentPage *pdf_document_page = g_malloc0(sizeof(PdfDocumentPage));

		pdf_document_page->document = viewer_pdf_document;
		pdf_document_page->page_akt = i;
		pdf_document_page->inserted = TRUE;
		pdf_document_page->inserted_in = zpdfd_part;
		g_ptr_array_insert(priv->pages, i, pdf_document_page);
	}

	for (gint i = pos + count; i < priv->pages->len; i++) {
		PdfDocumentPage* pdfp_loop = g_ptr_array_index(priv->pages, i);

		if (pdfp_loop) //noch nicht initialisierte Seiten (Dokument nur über Abschnitte geöffnet)
			pdfp_loop->page_akt += count;
	}
	viewer_pdf_document_mutex_unlock(viewer_pdf_document);

	//eingefügte Seiten initiieren (nimmt den Mutex selbst)
	for (gint i = pos; i < pos + count; i++) {
		rc = viewer_pdf_document_init_page(viewer_pdf_document,
				g_ptr_array_index(priv->pages, i), i, error);
		if (rc == -1)
			return -1;
	}

	return 0;
}

gint viewer_pdf_document_get_ocr_num(ViewerPdfDocument *self) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	return priv->ocr_num;
}

void viewer_pdf_document_set_ocr_num(ViewerPdfDocument *self, gint ocr_num) {
	ViewerPdfDocumentPrivate *priv = viewer_pdf_document_get_instance_private(self);

	priv->ocr_num = ocr_num;

	return;
}
