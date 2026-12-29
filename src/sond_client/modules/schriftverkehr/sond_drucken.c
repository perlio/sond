/*
 sond (sond_drucken.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_drucken.h"

#include <mupdf/fitz.h>

/* Auflösung, in der die Seiten zum Drucker gehen */
#define DRUCK_DPI 300.0f

typedef struct {
	guint datei;
	gint seite;
} Seite;

typedef struct {
	fz_context *ctx;
	GPtrArray *dokumente;   /* fz_document* */
	GArray *seiten;         /* Seite */
	gchar *fehler;          /* erste Seite, die nicht ging */
} Druck;

static void seite_zeichnen(GtkPrintOperation *op, GtkPrintContext *context, gint nr,
		gpointer user_data) {
	Druck *druck = user_data;
	const Seite *s = &g_array_index(druck->seiten, Seite, nr);
	fz_context *ctx = druck->ctx;
	fz_document *doc = g_ptr_array_index(druck->dokumente, s->datei);
	cairo_t *cr = gtk_print_context_get_cairo_context(context);
	gdouble breite = gtk_print_context_get_width(context);
	gdouble hoehe = gtk_print_context_get_height(context);
	fz_page *page = NULL;
	fz_pixmap *pix = NULL;
	fz_device *dev = NULL;

	fz_var(page);
	fz_var(pix);
	fz_var(dev);
	fz_try(ctx) {
		fz_matrix ctm = fz_scale(DRUCK_DPI / 72.0f, DRUCK_DPI / 72.0f);
		fz_rect rect;
		fz_irect bbox;
		cairo_surface_t *flaeche = NULL;
		gdouble w = 0, h = 0, mass = 1.0;

		page = fz_load_page(ctx, doc, s->seite);
		rect = fz_bound_page(ctx, page);
		bbox = fz_round_rect(fz_transform_rect(rect, ctm));
		/* BGR mit Alpha entspricht CAIRO_FORMAT_ARGB32 */
		pix = fz_new_pixmap_with_bbox(ctx, fz_device_bgr(ctx), bbox, NULL, 1);
		fz_clear_pixmap_with_value(ctx, pix, 0xff);
		dev = fz_new_draw_device(ctx, fz_identity, pix);
		fz_run_page(ctx, page, dev, ctm, NULL);
		fz_close_device(ctx, dev);

		/* Seitengröße in Punkt; was nicht passt, wird verkleinert */
		w = rect.x1 - rect.x0;
		h = rect.y1 - rect.y0;
		if (w > breite)
			mass = breite / w;
		if (h * mass > hoehe)
			mass = hoehe / h;

		flaeche = cairo_image_surface_create_for_data(fz_pixmap_samples(ctx, pix),
				CAIRO_FORMAT_ARGB32, fz_pixmap_width(ctx, pix), fz_pixmap_height(ctx, pix),
				(int) fz_pixmap_stride(ctx, pix));
		cairo_save(cr);
		cairo_scale(cr, mass * 72.0 / DRUCK_DPI, mass * 72.0 / DRUCK_DPI);
		cairo_set_source_surface(cr, flaeche, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
		cairo_surface_finish(flaeche);
		cairo_surface_destroy(flaeche);
	}
	fz_always(ctx) {
		fz_drop_device(ctx, dev);
		fz_drop_pixmap(ctx, pix);
		fz_drop_page(ctx, page);
	}
	fz_catch(ctx) {
		if (!druck->fehler)
			druck->fehler = g_strdup(fz_caught_message(ctx));
		gtk_print_operation_cancel(op);
	}
}

static gboolean laden(Druck *druck, const gchar *datei, GError **error) {
	fz_context *ctx = druck->ctx;
	fz_document *doc = NULL;
	gint seiten = 0;

	fz_var(doc);
	fz_try(ctx) {
		doc = fz_open_document(ctx, datei);
		seiten = fz_count_pages(ctx, doc);
	}
	fz_catch(ctx) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s nicht lesbar: %s", datei,
				fz_caught_message(ctx));
		fz_drop_document(ctx, doc);

		return FALSE;
	}
	g_ptr_array_add(druck->dokumente, doc);
	for (gint i = 0; i < seiten; i++) {
		Seite s = { druck->dokumente->len - 1, i };

		g_array_append_val(druck->seiten, s);
	}

	return TRUE;
}

gboolean sond_drucken(GtkWindow *parent, const gchar *const *dateien, GError **error) {
	Druck druck = { 0 };
	gboolean ok = FALSE;

	druck.ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
	if (!druck.ctx) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "MuPDF nicht verfügbar");

		return FALSE;
	}
	druck.dokumente = g_ptr_array_new();
	druck.seiten = g_array_new(FALSE, FALSE, sizeof(Seite));
	fz_try(druck.ctx) {
		fz_register_document_handlers(druck.ctx);
	}
	fz_catch(druck.ctx) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				fz_caught_message(druck.ctx));
		goto ende;
	}
	for (guint i = 0; dateien[i]; i++)
		if (!laden(&druck, dateien[i], error))
			goto ende;
	if (!druck.seiten->len) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Nichts zu drucken");
		goto ende;
	}

	{
		g_autoptr(GtkPrintOperation) op = gtk_print_operation_new();
		GtkPrintOperationResult ergebnis;

		gtk_print_operation_set_n_pages(op, (gint) druck.seiten->len);
		gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
		gtk_print_operation_set_use_full_page(op, TRUE);
		g_signal_connect(op, "draw-page", G_CALLBACK(seite_zeichnen), &druck);
		ergebnis = gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent,
				error);
		if (druck.fehler) {
			g_clear_error(error);
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Nicht gedruckt: %s",
					druck.fehler);
		} else
			ok = ergebnis == GTK_PRINT_OPERATION_RESULT_APPLY;
	}

ende:
	for (guint i = 0; i < druck.dokumente->len; i++)
		fz_drop_document(druck.ctx, g_ptr_array_index(druck.dokumente, i));
	g_ptr_array_unref(druck.dokumente);
	g_array_unref(druck.seiten);
	g_free(druck.fehler);
	fz_drop_context(druck.ctx);

	return ok;
}
