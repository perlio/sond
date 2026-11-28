/*
 sond (sond_ocr.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2025  peloamerica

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

#include "sond_ocr.h"

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>
#include <tesseract/capi.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "sond_log_and_error.h"
#include "sond_pdf_helper.h"

/* Seitenzahl fuer Meldungen: MuPDF zaehlt Seiten ab 0, angezeigt wird ab 1 */
#define SOND_OCR_SEITE(task) ((guint) ((task)->page->super.number + 1))

/* Auflösungen (DPI/72, s. TessBaseAPISetSourceResolution) der bis zu drei
 * OCR-Durchgänge - Index = task->durchgang. Von sond_ocr_do_tasks() (Auswahl
 * der Auflösung fürs Rendern) und ocr_pixmap() (Log-Meldung, mit welcher
 * Auflösung der nächste Durchgang erfolgt) gemeinsam genutzt. */
static const float ocr_scales[] = {4.3, 6.4, 8.6};

/* Ein weiterer Durchgang mit hoeherer Aufloesung lohnt nur, wenn
 * 1. die Stufe nicht deutlich ueber der nativen Aufloesung des Scans liegt (OCR_MAX_UPSCALE:
 *    hoechstes Vielfaches der nativen Aufloesung) - darueber wird nur interpoliert, es entsteht
 *    keine neue Information, nur Rechenzeit und Speicher (Pixelzahl waechst quadratisch), und
 * 2. der vorige Durchgang die Konfidenz spuerbar verbessert hat (OCR_MIN_GAIN Prozentpunkte). */
#define OCR_MAX_UPSCALE 1.25f
#define OCR_MIN_GAIN 3.0f

/* Native Aufloesung einer Seite: Pixel je PDF-Punkt des flaechenmaessig groessten Bildes
 * (Bildbreite in Pixeln / Breite auf der Seite in Punkten). Der Content-Stream wird mit einem
 * eigenen Prozessor durchlaufen, der die Matrix (q/Q/cm) mitfuehrt. */
typedef struct {
	pdf_processor super;
	GArray* arr_ctm; //fz_matrix-Stapel
	float best_area; //Flaeche des bisher groessten Bildes (PDF-Punkte^2)
	float native_scale;
} ocr_native_processor;

static fz_matrix ocr_native_top(ocr_native_processor* p) {
	return g_array_index(p->arr_ctm, fz_matrix, p->arr_ctm->len - 1);
}

static void ocr_native_op_q(fz_context* ctx, pdf_processor* proc) {
	ocr_native_processor* p = (ocr_native_processor*) proc;
	fz_matrix m = ocr_native_top(p);

	g_array_append_val(p->arr_ctm, m);
}

static void ocr_native_op_Q(fz_context* ctx, pdf_processor* proc) {
	ocr_native_processor* p = (ocr_native_processor*) proc;

	if (p->arr_ctm->len > 1)
		g_array_remove_index(p->arr_ctm, p->arr_ctm->len - 1);
}

static void ocr_native_op_cm(fz_context* ctx, pdf_processor* proc,
		float a, float b, float c, float d, float e, float f) {
	ocr_native_processor* p = (ocr_native_processor*) proc;
	fz_matrix* m = &g_array_index(p->arr_ctm, fz_matrix, p->arr_ctm->len - 1);
	fz_matrix n = { a, b, c, d, e, f };

	*m = fz_concat(n, *m);
}

static void ocr_native_op_Do_image(fz_context* ctx, pdf_processor* proc,
		const char* name, fz_image* image) {
	ocr_native_processor* p = (ocr_native_processor*) proc;
	fz_matrix m = ocr_native_top(p);
	float breite = hypotf(m.a, m.b); //Breite des Bildes auf der Seite in Punkten
	float flaeche = fabsf(m.a * m.d - m.b * m.c);

	if (image && image->w > 0 && breite > 0.01f && flaeche > p->best_area) {
		p->best_area = flaeche;
		p->native_scale = (float) image->w / breite;
	}
}

static void ocr_native_reset(fz_context* ctx, pdf_processor* proc) {
	ocr_native_processor* p = (ocr_native_processor*) proc;
	fz_matrix id = fz_identity;

	g_array_remove_range(p->arr_ctm, 0, p->arr_ctm->len);
	g_array_append_val(p->arr_ctm, id);
	p->best_area = 0;
	p->native_scale = 0;
}

static void ocr_native_drop(fz_context* ctx, pdf_processor* proc) {
	ocr_native_processor* p = (ocr_native_processor*) proc;

	if (p->arr_ctm)
		g_array_unref(p->arr_ctm);
}

/* 0 = nicht zu ermitteln (kein Bild, Fehler) - dann gilt keine Begrenzung. *diag (kann NULL sein):
 * nur bei einer Ausnahme der Fehlertext (der Aufrufer gibt ihn frei), sonst NULL. */
static float ocr_native_scale(fz_context* ctx, pdf_page* page, gchar** diag) {
	pdf_processor* proc = NULL;
	ocr_native_processor* p = NULL;
	fz_matrix id = fz_identity;
	float result = 0;
	gchar* diag_txt = NULL;

	fz_var(proc);
	fz_var(p);
	fz_var(result);
	fz_var(diag_txt);

	fz_try(ctx) {
		proc = pdf_new_processor(ctx, sizeof(ocr_native_processor));
		p = (ocr_native_processor*) proc;
		p->arr_ctm = g_array_new(FALSE, FALSE, sizeof(fz_matrix));
		g_array_append_val(p->arr_ctm, id);

		proc->drop_processor = ocr_native_drop;
		proc->reset_processor = ocr_native_reset;
		proc->op_q = ocr_native_op_q;
		proc->op_Q = ocr_native_op_Q;
		proc->op_cm = ocr_native_op_cm;
		proc->op_Do_image = ocr_native_op_Do_image;
		//ohne dieses Flag uebergibt MuPDF an op_Do_image image == NULL (Bild wird nicht geladen)
		proc->requirements = PDF_PROCESSOR_REQUIRES_DECODED_IMAGES;

		pdf_process_contents(ctx, proc, page->doc, pdf_page_resources(ctx, page),
				pdf_page_contents(ctx, page), NULL, NULL);
		pdf_close_processor(ctx, proc);

		result = p->native_scale;
	}
	fz_always(ctx)
		pdf_drop_processor(ctx, proc);
	fz_catch(ctx) {
		g_free(diag_txt);
		diag_txt = g_strdup_printf("Ausnahme: %s", fz_caught_message(ctx));
		result = 0;
	}

	if (diag)
		*diag = diag_txt;
	else
		g_free(diag_txt);

	return result;
}

static gint add_ocr_layer_to_page(fz_context *ctx,
		GString* content, pdf_page *page, pdf_obj* font_ref,
		OcrTransform* ocr_transform, fz_buffer** buf_content_new,
		GError** error) {
	pdf_obj* resources = NULL;
	pdf_obj* fonts = NULL;
	pdf_obj* font_name = NULL;
	fz_buffer* buf_new = NULL;
	gint rc = 0;

	fz_try(ctx) {
		// Resources-Dictionary erstellen, falls nicht vorhanden
		resources = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Resources));

		if (!resources) {
			resources = pdf_new_dict(ctx, page->doc, 1);
			pdf_dict_put_drop(ctx, page->obj, PDF_NAME(Resources), resources);
		}
	}
	fz_catch(ctx) //resources muß nicht gedropt werden:
		ERROR_PDF //entweder exception bei _new_ -> nicht erzeugt
					//oder bei _put_drop -> da aber _always drop

	fz_try(ctx) {
		fonts = pdf_dict_get(ctx, resources, PDF_NAME(Font));
		if (!fonts) {
			fonts = pdf_new_dict(ctx, page->doc, 1);
			pdf_dict_put_drop(ctx, resources, PDF_NAME(Font), fonts);
		}
	}
	fz_catch(ctx)
		ERROR_PDF

	fz_try(ctx) {
		font_name = pdf_new_name(ctx, "FSond");
		if (!pdf_dict_get(ctx, fonts, font_name))
			pdf_dict_put(ctx, fonts, font_name, font_ref);
	}
	fz_always(ctx)
		pdf_drop_obj(ctx, font_name);
	fz_catch(ctx)
		ERROR_PDF

	//alten content stream holen und in buffer
	buf_new = pdf_get_content_stream_as_buffer(ctx, page->obj, error);
	if (!buf_new)
		return -1;

	// OCR-Block voranstellen: zuerst OCR, dann alter Stream
	// So ist garantiert, daß keine aktive cm-Matrix aus dem alten Stream
	// unsere Koordinaten verfälscht.
	fz_buffer* buf_ocr = NULL;
	fz_try(ctx) {
		buf_ocr = fz_new_buffer(ctx, content->len + buf_new->len);
		fz_append_data(ctx, buf_ocr, content->str, content->len);
		fz_append_buffer(ctx, buf_ocr, buf_new);
	}
	fz_always(ctx)
		fz_drop_buffer(ctx, buf_new);
	fz_catch(ctx)
		ERROR_PDF
	buf_new = buf_ocr;

	//Wir müssen ein neues Contents-Objekt erstellen, weil es sein kann,
	//daß das alte auf ein indirektes Objekt verweist
	//und der sanitize-processor beim letzten Speichern
	//alle indirekten Objekte - sofern identisch - zusammengefaßt hat
	//Dann würde ändern des val alle Seiten betreffen
	rc = pdf_set_content_stream(ctx, page, buf_new, error);
	if (rc) {
		/* buf_new wird von pdf_set_content_stream()/pdf_update_stream()
		 * NICHT übernommen (kein _drop-Suffix, vgl. Aufrufstelle in
		 * viewer_save.c, wo entry.ocr.buf_new nach demselben Aufruf
		 * weiterhin vom Journal gehalten und erst später gedroppt wird) -
		 * bei Fehlschlag also selbst droppen, sonst Leck. */
		fz_drop_buffer(ctx, buf_new);
		return -1;
	}

	/* buf_new ist der fertige neue Content-Stream (OCR-Block + alter
	 * Stream) - genau das, was der Aufrufer als "neuer Zustand der Seite"
	 * für den Journal-Eintrag braucht. Statt buf_new hier zu droppen und
	 * den Aufrufer den Content-Stream später noch einmal (fehleranfällig)
	 * aus der Seite neu einlesen zu lassen, geben wir ihn direkt zurück -
	 * Ownership geht an den Aufrufer über. */
	*buf_content_new = buf_new;

	return 0;
}

static gint calculate_ocr_transform(fz_context *ctx,
                                               pdf_page *page,
											   fz_pixmap *pixmap,
											   float scale,
											   OcrTransform *t,
											   GError **error) {
	fz_rect mediabox = { 0 };
	fz_rect cropbox = { 0 };
    // MediaBox der Seite (tatsächliche Seitengröße in PDF-Punkten)
	fz_try(ctx) {
		mediabox = pdf_dict_get_rect(ctx, page->obj, PDF_NAME(MediaBox));

		// Oder CropBox falls vorhanden, sonst MediaBox
		cropbox = pdf_dict_get_rect(ctx, page->obj, PDF_NAME(CropBox));
		if (fz_is_empty_rect(cropbox))
		    cropbox = mediabox;
	}
	fz_catch(ctx)
		ERROR_PDF

	t->page_width = cropbox.x1 - cropbox.x0;
	t->page_height = cropbox.y1 - cropbox.y0;

    // Rotation holen (wird noch für append_text_matrix_gs benötigt)
    fz_try(ctx) {
    	pdf_obj *rotate_obj = pdf_dict_get_inheritable(ctx, page->obj, PDF_NAME(Rotate));
    	t->rotation = rotate_obj ? pdf_to_int(ctx, rotate_obj) : 0;
    }
	fz_catch(ctx)
    	ERROR_PDF

    t->rotation = t->rotation % 360;
    if (t->rotation < 0) t->rotation += 360;

    t->scale_x = scale;
    t->scale_y = scale;

    // Pixmap-Ursprung speichern
    t->pixmap_x = pixmap->x;
    t->pixmap_y = pixmap->y;

    // CTM direkt berechnen (identisch zu pdf_render_pixmap) und invertieren
    fz_rect r = { 0 };
    fz_matrix ctm = { 0 };
    fz_try(ctx)
        pdf_page_transform(ctx, page, &r, &ctm);
    fz_catch(ctx)
        ERROR_PDF
    ctm = fz_pre_scale(ctm, scale, scale);
    t->ctm_inv = fz_invert_matrix(ctm);

    return 0;
}

static gint sond_ocr_osd(SondOcrTask* task, SondOcrPool* pool, GError** error) {
	int orient_deg;
	float orient_conf;

	if (task->durchgang == 0 && pool->osd_api) {
		// OSD - Orientierung erkennen (schnell!)
		TessBaseAPISetImage(pool->osd_api, task->pixmap->samples, task->pixmap->w,
				task->pixmap->h, task->pixmap->n, task->pixmap->stride);

		gboolean suc = TessBaseAPIDetectOrientationScript(pool->osd_api, &orient_deg,
				&orient_conf, NULL, NULL);
		TessBaseAPIClear(pool->osd_api);
		if (suc) {
			if (orient_deg && orient_conf > 1.7f) {
				gint rc = 0;

				fz_drop_pixmap(task->ctx, task->pixmap);
				task->pixmap = NULL; //nie dangling stehen lassen - Aufrufer verläßt sich darauf

				rc = pdf_page_rotate(task->ctx, task->page->obj, 360 - orient_deg, error);
				if (rc)
					return -1;

				if (task->log_func)
					task->log_func(task->log_func_data,
							"Tesseract OSD: Seite %u um %d° rotiert (Konfidenz %.2f)",
							SOND_OCR_SEITE(task), (360 - orient_deg), orient_conf);

				task->pixmap = pdf_render_pixmap(task->ctx, task->page, task->scale, error);
				if (!task->pixmap)
					return -1;
			}
			else if (orient_deg && task->log_func)
				task->log_func(task->log_func_data,
						"OSD Seite %u: conf < 1.7 - keine Rotation angewendet",
						SOND_OCR_SEITE(task));
		}
		else {
			g_set_error(error, SOND_ERROR, 0,
					"TessBaseAPIDetectOrientationScript failed");

			return -1;
		}
	}

	return 0;
}

/* Gerenderte Seite (Pixmap) freigeben, sobald der Worker mit ihr fertig ist. Sonst hält jede
 * bearbeitete Seite ihren Pixmap bis zum Ende des Dokuments: bei einem Dokument mit tausend Seiten
 * sind das viele Gigabyte. */
static void task_release_pixmap(SondOcrTask* task) {
	if (task->pixmap) {
		fz_drop_pixmap(task->ctx, task->pixmap);
		task->pixmap = NULL;
	}
}

/* Höchstzahl gleichzeitig gerenderter, noch nicht fertiger Seiten je Worker-Thread: die
 * Warteschlange soll die Worker auslasten, aber nicht alle Seiten des Dokuments vorab rendern. */
#define OCR_PENDING_PER_THREAD 2

/* Entfernt den versteckten Text aus dem Content-Stream der Seite. *buf_orig bekommt den Stream vor
 * der Aenderung (eigene Referenz, der Aufrufer gibt sie frei) - damit kann der Aufrufer die Seite
 * zuruecksetzen, falls das anschliessende Einfuegen der OCR-Ebene scheitert. Bei Fehler (-1) ist die
 * Seite unveraendert und *buf_orig NULL. */
static gint ocr_hidden_text_entfernen(SondOcrTask* task, fz_buffer** buf_orig, GError** error) {
	fz_buffer* buf_filtered = NULL;
	gint rc = 0;

	*buf_orig = pdf_get_content_stream_as_buffer(task->ctx, task->page->obj, error);
	if (!*buf_orig)
		return -1;

	buf_filtered = pdf_text_filter_page(task->ctx, task->page,
			2 /* versteckten Text entfernen */, error);
	if (!buf_filtered) {
		fz_drop_buffer(task->ctx, *buf_orig);
		*buf_orig = NULL;

		return -1;
	}

	rc = pdf_set_content_stream(task->ctx, task->page, buf_filtered, error);
	fz_drop_buffer(task->ctx, buf_filtered);
	if (rc) {
		fz_drop_buffer(task->ctx, *buf_orig);
		*buf_orig = NULL;

		return -1;
	}

	return 0;
}

static void ocr_lock(SondOcrTask* task) {
	if (task->lock_func)
		task->lock_func(task->lock_data);
}

static void ocr_unlock(SondOcrTask* task) {
	if (task->unlock_func)
		task->unlock_func(task->lock_data);
}

/* Status 0: bereitet die Seite fuer den Worker vor (Textpruefung, native Aufloesung, Rendern, OSD,
 * Transformation). Faesst Seite und Dokument an - der Aufrufer sperrt (ocr_lock()). Hier wird nie die
 * Hauptschleife bedient, die Meldungen gehen ueber g_idle_add.
 * Rueckgabe 0: bereit, der Aufrufer setzt Status 1 und uebergibt den Task dem Thread-Pool;
 * -1: Seite erledigt (uebersprungen oder Fehler, Meldung ist ausgegeben), der Aufrufer setzt Status 4. */
static gint ocr_task_vorbereiten(SondOcrTask* task, SondOcrPool* pool,
		SondOcrMode mode, GError** error) {
	gint rc = 0;
	gboolean has_text = FALSE;
	gboolean has_hidden_text = FALSE;

	rc = pdf_page_has_text(task->ctx, task->page, &has_text,
			&has_hidden_text, error);
	if (rc) {
		if (task->log_func)
			task->log_func(task->log_func_data,
					"Seite %u konnte nicht auf vorhandenen Text geprüft werden: %s",
				SOND_OCR_SEITE(task), (*error)->message);
		g_clear_error(error);

		return -1;
	}

	/* has_text (sichtbar ODER unsichtbar/Tr 3) entscheidet, ob die
	 * Seite im Modus "prüfen" übersprungen wird - ein elektronisch
	 * erzeugtes PDF mit normal (sichtbar) gedrucktem Text hat
	 * ebenso schon eine nutzbare Textebene wie eine frühere
	 * OCR-Seite mit unsichtbarem Text, auch wenn nur Letzteres
	 * als has_hidden_text zählt. */
	if (has_text) {
		if (mode == SOND_OCR_MODE_FORCE) {
			/* Nur entfernen, was tatsächlich unsichtbar ist - eine
			 * vorhandene sichtbare Textebene (z.B. original
			 * gedruckter Text) darf hier nicht angetastet werden;
			 * ist has_hidden_text FALSE, gibt es nichts zu
			 * entfernen und die Seite fällt direkt unten durch,
			 * um trotzdem neu gerendert und OCRt zu werden.
			 * Entfernt wird erst im Status 2, wenn die neue OCR-Ebene
			 * vorliegt: unsichtbarer Text wird nicht gerendert und stoert die
			 * Erkennung nicht, und bei Fehler oder Abbruch bleibt die Seite so
			 * unveraendert (sonst fehlt der Text in der Live-Seite, bzw. wird
			 * im Stapelweg mit gespeichert). */
			if (has_hidden_text) {
				task->remove_hidden = TRUE;

				if (task->log_func)
					task->log_func(task->log_func_data,
							"Seite %u: versteckter Text wird nach erfolgreicher OCR ersetzt", SOND_OCR_SEITE(task));
			}
			/* weiter unten: Seite normal rendern und OCRen */
		}
		else {
			if (task->log_func)
				task->log_func(task->log_func_data,
						"Seite %u enthält bereits Text - OCR übersprungen", SOND_OCR_SEITE(task));

			return -1;
		}
	}

	/* Bei einem Retry mit höherer Auflösung (durchgang > 0) hängt
	 * hier noch der Pixmap des vorigen Durchgangs an task->pixmap -
	 * der Worker-Thread ist damit fertig (er hat ihn nur gelesen
	 * und task->status auf 0 zurückgesetzt, bevor er zurückkehrt;
	 * status==0 hier zu sehen heißt also "Worker ist fertig damit"),
	 * aber niemand hat ihn gedroppt. Vor dem Überschreiben also
	 * erst freigeben - beim allerersten Durchgang ist task->pixmap
	 * NULL (aus g_new0() in sond_ocr_task_new()), da ist das ein
	 * No-Op. */
	if (task->pixmap) {
		fz_drop_pixmap(task->ctx, task->pixmap);
		task->pixmap = NULL;
	}

	if (task->durchgang == 0) { //nur einmal je Seite - gilt auch fuer die Retries
		gchar* diag = NULL;

		task->t_start = g_get_monotonic_time();
		task->native_scale = ocr_native_scale(task->ctx, task->page, &diag);
		if (task->log_func) {
			if (task->native_scale > 0)
				task->log_func(task->log_func_data,
						"Seite %u: native Aufloesung %.0f dpi",
						SOND_OCR_SEITE(task), task->native_scale * 72.0f);
			else
				task->log_func(task->log_func_data,
						"Seite %u: native Aufloesung nicht ermittelbar (%s)",
						SOND_OCR_SEITE(task), diag ? diag : "kein Bild auf der Seite");
		}
		g_free(diag);
	}

	task->scale = ocr_scales[task->durchgang];
	task->pixmap = pdf_render_pixmap(task->ctx, task->page, task->scale, error);
	if (!task->pixmap) {
		if (task->log_func)
			task->log_func(task->log_func_data,
					"Seite %u konnte nicht gerendert werden: %s",
					SOND_OCR_SEITE(task), (*error)->message);
		g_clear_error(error);

		return -1;
	}

	rc = sond_ocr_osd(task, pool, error);
	if (rc) {
		if (task->log_func)
			task->log_func(task->log_func_data, "OSD Seite %u gescheitert: %s",
					SOND_OCR_SEITE(task), (*error)->message);
		g_clear_error(error);

		/* sond_ocr_osd() kann auf drei Arten scheitern: (a) Rotation
		 * fehlgeschlagen - task->pixmap wurde dort bereits gedroppt
		 * und auf NULL gesetzt; (b) Rerender nach Rotation
		 * fehlgeschlagen - task->pixmap ist NULL; (c)
		 * TessBaseAPIDetectOrientationScript selbst fehlgeschlagen -
		 * task->pixmap wurde in sond_ocr_osd() gar nicht angefaßt,
		 * ist also noch ein gültiger, ungedroppter Pixmap. Nicht
		 * pauschal auf NULL setzen (das würde Fall (c) leaken),
		 * sondern nur droppen, falls noch vorhanden - danach ist der
		 * Zustand in allen drei Fällen einheitlich NULL, und die
		 * Seite wird aufgegeben statt mit ungültigem/fehlendem
		 * Pixmap in calculate_ocr_transform() weiterzumachen. */
		if (task->pixmap) {
			fz_drop_pixmap(task->ctx, task->pixmap);
			task->pixmap = NULL;
		}

		return -1;
	}

	rc = calculate_ocr_transform(task->ctx, task->page,
			task->pixmap, task->scale, &task->ocr_transform, error);
	if (rc) {
		if (task->log_func)
			task->log_func(task->log_func_data,
					"Seite %u: Transform-Matrix konnte nicht berechnet werden: %s",
					SOND_OCR_SEITE(task), (*error)->message);
		g_clear_error(error);

		return -1;
	}

	return 0;
}

gboolean sond_ocr_poll(GPtrArray* arr_tasks, SondOcrPool* pool,
		SondOcrMode mode, SondOcrRun* run, GError** error) {
	gint pages_done = run->pages_done;
	gboolean cancelled = run->cancelled;
	gint max_pending = MAX(1, g_thread_pool_get_max_threads(pool->pool)) * OCR_PENDING_PER_THREAD;
	gint pending = 0;

	for (gint i = 0; i < arr_tasks->len; i++)
		if (g_atomic_int_get(&((SondOcrTask*) g_ptr_array_index(arr_tasks, i))->status) == 1)
			pending++;

	for (gint i = 0; i < arr_tasks->len; i++) {
		SondOcrTask* task = NULL;
		gint rc = 0;
		gint status = 0;

		if (g_atomic_int_get(pool->cancel_all))
			cancelled = TRUE;

		task = g_ptr_array_index(arr_tasks, i);

		status = g_atomic_int_get(&task->status);

		/* Bei Abbruch keine neuen Tasks mehr starten - aber bereits im
		 * Thread-Pool laufende (status 1) müssen hier fertig abgewartet
		 * werden. arr_tasks wird nach Rückkehr von hier freigegeben
		 * (sond_ocr_task_free droppt task->page) und das PDF-Dokument
		 * geschlossen; würde das passieren, während ein Worker-Thread
		 * noch mit genau diesem task arbeitet, wäre das ein
		 * Use-after-free im Hintergrund-Thread. */
		if (cancelled && status == 0) {
			pages_done++;
			g_atomic_int_set(&task->status, 4);
			continue;
		}

		//genug Seiten in Arbeit: diese bleibt für den nächsten Durchgang liegen
		if (status == 0 && pending >= max_pending)
			continue;

		if (status == 0) {
			//Dokumentzugriffe nur unter der Sperre des Dokuments, nie ueber die Wartezeit hinweg
			ocr_lock(task);
			rc = ocr_task_vorbereiten(task, pool, mode, error);
			ocr_unlock(task);
			if (rc) {
				pages_done++;
				g_atomic_int_set(&task->status, 4);
				continue;
			}

			g_atomic_int_set(&task->status, 1); //started
			pending++;
			gboolean suc = g_thread_pool_push(pool->pool, task, error);
			if (!suc) {
				if (task->log_func)
					task->log_func(task->log_func_data,
							"Seite %u: Thread konnte nicht gepusht werden: %s",
							SOND_OCR_SEITE(task), (*error)->message);
				g_clear_error(error);
				pages_done++;
				g_atomic_int_set(&task->status, 4);
				continue;
			}
		}
		else if (status == 1) //läuft gerade - nix machen
			continue;
		else if (status == 2) { //fertig und in Ordnung
			gint rc = 0;
			fz_buffer* buf_orig = NULL; //Stream vor dem Entfernen des versteckten Textes

			ocr_lock(task); //Einpflegen aendert die Seite im Dokument

			//erst jetzt (OCR liegt vor) den alten versteckten Text entfernen
			if (task->remove_hidden) {
				rc = ocr_hidden_text_entfernen(task, &buf_orig, error);
				if (rc) {
					if (task->log_func)
						task->log_func(task->log_func_data,
								"Seite %u: versteckter Text konnte nicht entfernt werden: %s - Seite bleibt unverändert",
								SOND_OCR_SEITE(task), (*error)->message);
					g_clear_error(error);
				}
			}

			//content einfügen
			if (!rc)
				rc = add_ocr_layer_to_page(task->ctx, task->content, task->page,
						task->font_ref, &task->ocr_transform,
						&task->buf_content_new, error);
			if (rc && buf_orig) {
				//Einfügen gescheitert: Meldung, dann die Seite auf den Stand vor dem Entfernen zurücksetzen
				GError* error_reset = NULL;

				if (task->log_func && *error)
					task->log_func(task->log_func_data,
							"Einfügen der OCR-Daten in PDF-Page %u fehlgeschlagen: %s - alter Text bleibt erhalten",
							SOND_OCR_SEITE(task), (*error)->message);
				g_clear_error(error);

				if (pdf_set_content_stream(task->ctx, task->page, buf_orig, &error_reset)) {
					if (task->log_func)
						task->log_func(task->log_func_data,
								"Seite %u: ursprünglicher Content-Stream konnte nicht wiederhergestellt werden: %s",
								SOND_OCR_SEITE(task), error_reset->message);
					g_clear_error(&error_reset);
				}
			}
			else if (rc) {
				if (task->log_func && *error)
					task->log_func(task->log_func_data,
							"Einfügen der OCR-Daten in PDF-Page %u fehlgeschlagen: %s",
							SOND_OCR_SEITE(task), (*error)->message);
				g_clear_error(error);
			}
			else {
				task->content_changed = TRUE;

				if (task->log_func)
					task->log_func(task->log_func_data,
							"Seite %u: OCR abgeschlossen, Konfidenz %.1f%% (%d/%d erledigt) - %.1f s",
							SOND_OCR_SEITE(task), task->confidence,
							pages_done + 1, arr_tasks->len,
							(g_get_monotonic_time() - task->t_start) / 1e6);
			}

			if (buf_orig)
				fz_drop_buffer(task->ctx, buf_orig);

			ocr_unlock(task);

			task_release_pixmap(task);
			pages_done++;
			g_atomic_int_set(&task->status, 4);
			continue;
		}
		else if (status == 3) { //Fehler aber geht nicht besser
			task_release_pixmap(task);
			pages_done++;
			g_atomic_int_set(&task->status, 4);
			continue;
		}
		else if (status == 4) //Abstellgleis
			continue;
	}

	run->pages_done = pages_done;
	run->cancelled = cancelled;

	return pages_done >= (gint) arr_tasks->len;
}

gint sond_ocr_do_tasks(GPtrArray* arr_tasks, SondOcrPool* pool,
		SondOcrMode mode, GError** error) {
	SondOcrRun run = { 0 };

	/* Kurze Pause statt sofort erneut zu pollen: ohne dies ist diese
	 * Schleife ein reines Busy-Spin, das dauerhaft einen ganzen
	 * CPU-Kern belegt und damit direkt mit den eigentlichen
	 * Tesseract-Worker-Threads um Rechenzeit konkurriert (vgl.
	 * dieselbe Problematik/Lösung in headerbar.c,
	 * zond_index_erstellen_ht). Macht sich besonders beim Warten auf
	 * noch laufende Seiten nach einem Abbruch bemerkbar - der Poll-Thread
	 * blockiert dann unnötig einen Kern, der den Worker-Threads beim
	 * Fertigwerden fehlt. 2ms ist gegenüber der Dauer einer
	 * Seiten-OCR (typischerweise deutlich über 100ms) vernachlässigbar. */
	while (!sond_ocr_poll(arr_tasks, pool, mode, &run, error))
		g_usleep(2000);

	return run.cancelled ? 1 : 0;
}

void sond_ocr_task_free(SondOcrTask* task) {
	//Seite und Font-Objekt gehoeren zum Dokument - Referenzen nur unter dessen Sperre abgeben
	ocr_lock(task);
	if (task->page)
		pdf_drop_page(task->ctx, task->page);
	if (task->font_ref) //Gegenstück zu pdf_keep_obj() in sond_ocr_task_new()
		pdf_drop_obj(task->ctx, task->font_ref);
	ocr_unlock(task);
	if (task->pixmap) //letzter Pixmap des Tasks - wird sonst nirgends mehr gedroppt
		fz_drop_pixmap(task->ctx, task->pixmap);
	if (task->content)
		g_string_free(task->content, TRUE);
	if (task->buf_content_new) //nicht vom Aufrufer abgeholt (z.B. sond_ocr_pdf_doc()) - hier droppen
		fz_drop_buffer(task->ctx, task->buf_content_new);

	g_free(task);

	return;
}

SondOcrTask* sond_ocr_task_new(fz_context* ctx,
		pdf_document* doc, gint page_num, pdf_obj* font_ref,
		void (*log_func)(void*, gchar const*, ...), gpointer log_func_data,
		GError** error) {
	SondOcrTask* task = g_new0(SondOcrTask, 1);

	task->ctx = ctx;
	task->log_func = log_func;
	task->log_func_data = log_func_data;

	fz_try(ctx)
		task->page = pdf_load_page(ctx, doc, page_num);
	fz_catch(ctx) {
		/* Der Aufrufer meldet den Fehler (und liest error->message) */
		g_set_error(error, SOND_ERROR, 0,
				"pdf_page %u konnte nicht geladen werden: %s",
				page_num + 1, fz_caught_message(ctx));
		g_free(task);

		return NULL;
	}

	task->font_ref = pdf_keep_obj(ctx, font_ref);

	return task;
}

gint sond_ocr_pdf_doc(fz_context* ctx, SondOcrPool* ocr_pool, pdf_document* doc,
		SondOcrMode mode, gint seite_von, gint seite_bis,
		void(*log_func)(void*, gchar const*, ...), gpointer log_func_data,
		gboolean* out_changed, GError** error) {
	gint num_pages = 0;
	pdf_obj* font_ref = NULL;
	gint rc = 0;

	if (out_changed)
		*out_changed = FALSE;

	if (mode == SOND_OCR_MODE_NONE)
		return 0;

	fz_try(ctx)
		num_pages = pdf_count_pages(ctx, doc);
	fz_catch(ctx)
		ERROR_PDF

	gint i_von = (seite_von >= 0) ? seite_von : 0;
	gint i_bis = (seite_bis >= 0) ? MIN(seite_bis, num_pages - 1) : num_pages - 1;

	rc = pdf_get_or_put_sond_font(ctx, doc, &font_ref, error); //eigene Referenz, s. pdf_drop_obj() unten
	if (rc)
		return -1;

	GPtrArray* arr_tasks =
			g_ptr_array_new_with_free_func((GDestroyNotify) sond_ocr_task_free);

	for (gint i = i_von; i <= i_bis; i++) {
		SondOcrTask* task =
				sond_ocr_task_new(ctx, doc, i, font_ref,
						log_func, log_func_data, error);
		if (!task) {
			if (log_func)
				log_func(log_func_data,
						"Seite %u: Task konnte nicht erzeugt werden: %s",
						i + 1, (*error)->message);
			g_clear_error(error);
			continue;
		}

		g_ptr_array_add(arr_tasks, task);
	}

	pdf_drop_obj(ctx, font_ref);

	rc = sond_ocr_do_tasks(arr_tasks, ocr_pool, mode, error);

	if (out_changed) {
		/* Vor dem unref auslesen - danach ist arr_tasks (und jeder
		 * einzelne task) freigegeben, s. dasselbe Muster in seiten.c. */
		for (guint i = 0; i < arr_tasks->len; i++) {
			SondOcrTask* task = g_ptr_array_index(arr_tasks, i);
			if (task->content_changed) {
				*out_changed = TRUE;
				break;
			}
		}
	}

	g_ptr_array_unref(arr_tasks);
	if (rc == -1)
		return -1;
	else if (rc == 1)
		return 1;

	return 0;
}

// Transformation berechnen: Tesseract-Pixmap-Koordinaten -> PDF-Koordinaten
static void transform_coordinates(const OcrTransform *t,
                                   int img_x, int img_y,
                                   float *pdf_x, float *pdf_y) {
    // Tesseract liefert (img_x, img_y) relativ zum Pixmap-Ursprung.
    // Der Pixmap liegt im Screen-System bei (pixmap_x, pixmap_y).
    // Also: screen_absolute = (img_x + pixmap_x, img_y + pixmap_y)
    // PDF-Punkt = ctm_inv * screen_absolute
    fz_point screen = { (float)(img_x + t->pixmap_x), (float)(img_y + t->pixmap_y) };
    fz_point pdf = fz_transform_point(screen, t->ctm_inv);
    *pdf_x = pdf.x;
    *pdf_y = pdf.y;

    return;
}

/* Helvetica Zeichenbreiten (WinAnsi, PDF-Standard, in 1/1000 em)
 * Quelle: PDF Reference, Appendix D
 * Index = WinAnsi-Zeichencode (0-255) */
static const gint helvetica_widths[256] = {
    /*   0- 31 */ 278,278,278,278,278,278,278,278,278,278,278,278,278,278,278,278,
                  278,278,278,278,278,278,278,278,278,278,278,278,278,278,278,278,
    /*  32- 63 */ 278,278,355,556,556,889,667,191,333,333,389,584,278,333,278,278,
                  556,556,556,556,556,556,556,556,556,556,278,278,584,584,584,556,
    /*  64- 95 */ 1015,667,667,722,722,667,611,778,722,278,500,667,556,833,722,778,
                  667,778,722,667,611,722,667,944,667,667,611,278,278,278,469,556,
    /*  96-127 */ 333,556,556,500,556,556,278,556,556,222,222,500,222,833,556,556,
                  556,556,333,500,278,556,500,722,500,500,500,334,260,334,584,278,
    /* 128-159 */ 556,350,556,556,167,556,556,556,556,556,556,556,556,556,556,556,
                  556,556,556,556,556,556,556,556,556,556,556,556,556,556,556,556,
    /* 160-191 */ 278,333,556,556,556,556,260,556,333,737,370,556,584,278,737,333,
                  400,584,333,333,333,556,537,278,333,333,365,556,834,834,834,611,
    /* 192-223 */ 667,667,667,667,667,667,1000,722,667,667,667,667,278,278,278,278,
                  722,722,778,778,778,778,778,584,778,722,722,722,722,667,667,611,
    /* 224-255 */ 556,556,556,556,556,556,889,500,556,556,556,556,278,278,278,278,
                  556,556,556,556,556,556,556,584,611,556,556,556,556,500,556,500
};

/* Berechnet Textbreite in Helvetica ohne fz_context.
 * Verwendet dieselbe UTF-8 -> WinAnsi Konvertierung wie append_winansi_text_gs.
 * Rückgabe: Breite in PDF-Punkten */
static float helvetica_text_width(const char *utf8_text, float font_size) {
    float width = 0.0f;

    for (const unsigned char *p = (unsigned char*)utf8_text; *p; p++) {
        guint winansi = 0;

        if (*p < 128) {
            winansi = *p;
        } else if (*p == 0xC3 && *(p+1)) {
            p++;
            winansi = *p + 0x40;
        } else if (*p == 0xC2 && *(p+1)) {
            p++;
            winansi = *p;
        } else {
            winansi = 32;  /* Nicht darstellbar -> Leerzeichen */
            while (*(p+1) && (*(p+1) & 0xC0) == 0x80)
                p++;
        }

        if (winansi < 256)
            width += helvetica_widths[winansi];
    }

    return (width / 1000.0f) * font_size;
}

static gint append_winansi_text_gs(GString *buf,
		const char *utf8_text, GError **error) {
    g_string_append_c(buf, '(');

    for (const unsigned char *p = (unsigned char*)utf8_text; *p; p++) {
        if (*p < 128) {
            if (*p == '(' || *p == ')' || *p == '\\')
                g_string_append_c(buf, '\\');
            g_string_append_c(buf, (gchar)*p);
        } else if (*p == 0xC3 && *(p+1)) {
            p++;
            unsigned char c = *p + 0x40;
            char tmp[8];
            sprintf(tmp, "\\%03o", c);
            g_string_append(buf, tmp);
        } else if (*p == 0xC2 && *(p+1)) {
            p++;
            char tmp[8];
            sprintf(tmp, "\\%03o", *p);
            g_string_append(buf, tmp);
        } else {
			g_string_append_c(buf, ' ');
			/* führendes Byte überspringen, dann Fortsetzungsbytes */
			while (*(p+1) && (*(p+1) & 0xC0) == 0x80)
				p++;
		}
	}

    g_string_append_c(buf, ')');

    return 0;
}

static void append_text_matrix_gs(GString *buf,
            const OcrTransform *t,
            float scale_word_x,
            float pdf_x, float pdf_y) {
    // d=+1: Koordinaten kommen bereits korrekt aus ctm_inv im PDF-System
    // (Y=0 unten). MuPDF berechnet Text-Quads direkt aus der Textmatrix
    // ohne zusätzliche Spiegelung. d=+1 = aufrechter Text.
    switch (t->rotation) {
        case 0:
            g_string_append_printf(buf, "%.4f 0 0 1 %.2f %.2f Tm\n",
                    scale_word_x, pdf_x, pdf_y);
            break;
        case 90:
            g_string_append_printf(buf, "0 %.4f 1 0 %.2f %.2f Tm\n",
                    scale_word_x, pdf_x, pdf_y);
            break;
        case 180:
            g_string_append_printf(buf, "%.4f 0 0 -1 %.2f %.2f Tm\n",
                    -scale_word_x, pdf_x, pdf_y);
            break;
        case 270:
            g_string_append_printf(buf, "0 %.4f -1 0 %.2f %.2f Tm\n",
                    -scale_word_x, pdf_x, pdf_y);
            break;
        default:
            g_string_append_printf(buf, "%.4f 0 0 1 %.2f %.2f Tm\n",
                    scale_word_x, pdf_x, pdf_y);
            break;
    }
}

static gboolean is_garbage_word(const char *word) {
    if (!word || !*word) return TRUE;

    gboolean has_valid_char = FALSE;

    for (const unsigned char *p = (unsigned char*)word; *p; p++) {
        // Gültiges Zeichen: Buchstabe, Ziffer oder typische Interpunktion
        if (g_ascii_isalnum(*p) ||          // a-z, A-Z, 0-9
            *p == '-' || *p == '.' ||       // Bindestrich, Punkt
            *p == ',' || *p == ';' ||       // Komma, Semikolon
            *p == ':' || *p == '!' ||       // Doppelpunkt, Ausrufezeichen
            *p == '?' || *p == '\'' ||      // Fragezeichen, Apostroph
            *p == '"' || *p == '(' ||       // Anführungszeichen, Klammer
            *p == ')' || *p == '/' ||       // Klammer, Slash
            (*p >= 0x80 && *p <= 0xFF)) {   // Umlaute/Unicode (UTF-8 Start)
            has_valid_char = TRUE;
            break;  // Mindestens ein gültiges Zeichen gefunden
        }
        // Leerzeichen ignorieren, aber zählen nicht als gültig
    }

    return !has_valid_char;  // Müll wenn kein gültiges Zeichen gefunden
}

/* Ein erkanntes Wort mit seinem Rahmen (Pixel der gerenderten Seite) und der laufenden Nummer der
 * Tesseract-Textzeile, zu der es gehört. */
typedef struct {
	gchar *text;
	gint x1, y1, x2, y2;
	gint zeile;
} OcrWort;

/* Eine Textzeile von Tesseract: Rahmen und die Wörter (zusammenhängend ab first, in der Reihenfolge,
 * in der Tesseract sie liefert). */
typedef struct {
	gint x1, y1, x2, y2;
	guint first;
	guint n;
} OcrZeile;

static gint ocr_zeile_cy(OcrZeile const *z) {
	return (z->y1 + z->y2) / 2;
}

static gint ocr_zeile_cmp_y(gconstpointer a, gconstpointer b, gpointer data) {
	OcrZeile const *z = data;
	OcrZeile const *za = &z[*(guint const*) a];
	OcrZeile const *zb = &z[*(guint const*) b];
	gint ya = ocr_zeile_cy(za);
	gint yb = ocr_zeile_cy(zb);

	if (ya != yb)
		return ya < yb ? -1 : 1;

	return za->x1 < zb->x1 ? -1 : (za->x1 > zb->x1 ? 1 : 0);
}

static gint ocr_zeile_cmp_x(gconstpointer a, gconstpointer b, gpointer data) {
	OcrZeile const *z = data;
	gint xa = z[*(guint const*) a].x1;
	gint xb = z[*(guint const*) b].x1;

	return xa < xb ? -1 : (xa > xb ? 1 : 0);
}

/* Stabiles Einfügesortieren von Zeilennummern (es sind nur einige Dutzend bis wenige hundert) */
static void ocr_sortieren(guint *feld, guint n, GCompareDataFunc cmp, gpointer data) {
	for (guint i = 1; i < n; i++) {
		guint wert = feld[i];
		guint j = i;

		while (j > 0 && cmp(&feld[j - 1], &wert, data) > 0) {
			feld[j] = feld[j - 1];
			j--;
		}
		feld[j] = wert;
	}
}

static gint ocr_intervall_cmp(gconstpointer a, gconstpointer b) {
	gint const *ia = a;
	gint const *ib = b;

	return ia[0] < ib[0] ? -1 : (ia[0] > ib[0] ? 1 : 0);
}

/* Hat die Seite mehrere Spalten? Dann steht zwischen den Zeilen ein Streifen, den keine Zeile
 * kreuzt (breiter als ein paar Zeilenhöhen), und links wie rechts davon stehen mehrere Zeilen, die
 * sich in der Höhe überschneiden. Eine Tabelle zählt dabei auch als mehrspaltig; dann bleibt die
 * Reihenfolge von Tesseract, wie sie vorher war. */
static gboolean ocr_mehrspaltig(OcrZeile const *z, guint n) {
	gboolean mehrspaltig = FALSE;
	gint (*iv)[2] = NULL;
	guint n_merged = 0;
	gint breite_min = G_MAXINT, breite_max = 0;
	gint h_summe = 0;
	gint schwelle = 0;

	if (n < 8)
		return FALSE;

	for (guint i = 0; i < n; i++) {
		if (z[i].x1 < breite_min)
			breite_min = z[i].x1;
		if (z[i].x2 > breite_max)
			breite_max = z[i].x2;
		h_summe += z[i].y2 - z[i].y1;
	}

	//ein Streifen ab vier Zeilenhöhen und mindestens 4 % der Textbreite
	schwelle = MAX(4 * h_summe / (gint) n, (breite_max - breite_min) / 25);

	iv = g_malloc_n(n, sizeof(gint[2]));
	for (guint i = 0; i < n; i++) {
		iv[i][0] = z[i].x1;
		iv[i][1] = z[i].x2;
	}
	qsort(iv, n, sizeof(gint[2]), ocr_intervall_cmp);

	//überlappende Intervalle zusammenfassen
	for (guint i = 1; i < n; i++) {
		if (iv[i][0] <= iv[n_merged][1]) {
			if (iv[i][1] > iv[n_merged][1])
				iv[n_merged][1] = iv[i][1];
		}
		else {
			n_merged++;
			iv[n_merged][0] = iv[i][0];
			iv[n_merged][1] = iv[i][1];
		}
	}
	n_merged++;

	for (guint k = 0; k + 1 < n_merged && !mehrspaltig; k++) {
		gint g1 = iv[k][1];
		gint g2 = iv[k + 1][0];
		guint links = 0, rechts = 0;
		gint l_y1 = G_MAXINT, l_y2 = 0, r_y1 = G_MAXINT, r_y2 = 0;
		gint ueberlapp = 0;

		if (g2 - g1 < schwelle)
			continue;

		for (guint i = 0; i < n; i++) {
			if (z[i].x2 <= g1) {
				links++;
				l_y1 = MIN(l_y1, z[i].y1);
				l_y2 = MAX(l_y2, z[i].y2);
			}
			else if (z[i].x1 >= g2) {
				rechts++;
				r_y1 = MIN(r_y1, z[i].y1);
				r_y2 = MAX(r_y2, z[i].y2);
			}
		}

		if (links < 4 || rechts < 4)
			continue;

		//beide Seiten müssen sich über einen größeren Teil der Höhe überschneiden
		ueberlapp = MIN(l_y2, r_y2) - MAX(l_y1, r_y1);
		if (ueberlapp > 0 && ueberlapp * 10 >= MIN(l_y2 - l_y1, r_y2 - r_y1) * 3)
			mehrspaltig = TRUE;
	}

	g_free(iv);

	return mehrspaltig;
}

/* Bringt die Zeilen in Leserichtung (order enthält die Zeilennummern): bei einer mehrspaltigen Seite
 * bleibt die Reihenfolge von Tesseract, sonst von oben nach unten und nebeneinander stehende
 * Zeilen (gleiche Höhe) von links nach rechts. Die Reihenfolge von Tesseract ist nicht immer von
 * oben nach unten: die automatische Seitenanalyse ordnet ihre Blöcke nach eigener Schätzung. Der
 * Textlayer steht im Stream in dieser Reihenfolge, Markieren und Kopieren folgen ihr. */
/* Typische Zeilenhöhe der Seite (Median). Zeilen, die deutlich höher sind (gedrehter Randtext,
 * Grafik, ein zusammengefasster Bereich), werden beim Bilden der Reihen nicht mit anderen
 * zusammengefasst, sonst risse ihr Rahmen alle Zeilen darin mit. */
static gint ocr_median_hoehe(OcrZeile const *z, guint n) {
	g_autofree guint *hoehen = g_new(guint, n);
	gint median = 0;

	for (guint i = 0; i < n; i++) {
		hoehen[i] = z[i].y2 - z[i].y1;
	}
	//Einfügesortieren der Höhen
	for (guint i = 1; i < n; i++) {
		guint wert = hoehen[i];
		guint j = i;

		while (j > 0 && hoehen[j - 1] > wert) {
			hoehen[j] = hoehen[j - 1];
			j--;
		}
		hoehen[j] = wert;
	}
	median = (gint) hoehen[n / 2];

	return MAX(median, 1);
}

static void ocr_zeilen_ordnen(OcrZeile *z, guint n, guint *order) {
	guint start = 0;
	gint median = 0;
	gint max_h = 0;

	for (guint i = 0; i < n; i++)
		order[i] = i;

	if (n < 2 || ocr_mehrspaltig(z, n))
		return;

	median = ocr_median_hoehe(z, n);
	max_h = 3 * median;

	ocr_sortieren(order, n, ocr_zeile_cmp_y, z);

	//Reihen bilden: Zeilen, deren Mitte innerhalb der halben Höhe der ersten Zeile der Reihe liegt;
	//auffällig hohe Zeilen stehen allein in ihrer Reihe
	while (start < n) {
		gint reihe_cy = ocr_zeile_cy(&z[order[start]]);
		gint reihe_h = MIN(z[order[start]].y2 - z[order[start]].y1, max_h);
		guint ende = start + 1;

		if (z[order[start]].y2 - z[order[start]].y1 <= max_h) {
			while (ende < n) {
				OcrZeile const *zz = &z[order[ende]];

				if (zz->y2 - zz->y1 > max_h || ocr_zeile_cy(zz) - reihe_cy > reihe_h / 2)
					break;
				if (zz->y2 - zz->y1 > reihe_h)
					reihe_h = zz->y2 - zz->y1;
				ende++;
			}
		}

		if (ende - start > 1)
			ocr_sortieren(&order[start], ende - start, ocr_zeile_cmp_x, z);

		start = ende;
	}
}

static void ocr_woerter_free(GArray *woerter) {
	for (guint i = 0; i < woerter->len; i++)
		g_free(g_array_index(woerter, OcrWort, i).text);
	g_array_unref(woerter);
}

static GString* tesseract_to_content_stream(
                                        TessResultIterator *iter,
                                        const OcrTransform *transform,
                                        GError **error) {
    GString *content = NULL;
    TessPageIteratorLevel level = RIL_WORD;
    GArray *woerter = NULL;
    GArray *zeilen = NULL;
    g_autofree guint *order = NULL;
    gint zeile_nr = -1;

    content = g_string_sized_new(4096);
    if (!content) {
        g_set_error(error, SOND_ERROR, 0,
                "%s\ng_string_sized_new fehlgeschlagen", __func__);
        return NULL;
    }

    g_string_append(content, "\nq\nBT\n3 Tr\n");

    float last_font_size = -1;

    woerter = g_array_new(FALSE, FALSE, sizeof(OcrWort));
    zeilen = g_array_new(FALSE, FALSE, sizeof(OcrZeile));

    /* Erst alle brauchbaren Wörter einsammeln, dann in Leserichtung ordnen und schreiben. */
    do {
        char *word = NULL;
        int x1, y1, x2, y2;
        gint base_x1, base_y1, base_x2, base_y2;
        OcrWort w = { 0 };

        //Beginn einer neuen Textzeile zählt auch, wenn ihr erstes Wort übersprungen wird
        if (TessPageIteratorIsAtBeginningOf((TessPageIterator*)iter, RIL_TEXTLINE))
            zeile_nr++;

        word = TessResultIteratorGetUTF8Text(iter, level);
        if (!word || !*word) {
            if (word) TessDeleteText(word);
            continue;
        }

        if (is_garbage_word(word)) {
            TessDeleteText(word);
            continue;
        }

        if (!TessPageIteratorBoundingBox((TessPageIterator*)iter, level,
                &x1, &y1, &x2, &y2)) {
            TessDeleteText(word);
            continue;
        }

        if (!TessPageIteratorBaseline((TessPageIterator*)iter, RIL_WORD,
                &base_x1, &base_y1, &base_x2, &base_y2)) {
            TessDeleteText(word);
            continue;
        }

        w.text = g_strdup(word);
        w.x1 = x1;
        w.y1 = y1;
        w.x2 = x2;
        w.y2 = y2;
        w.zeile = zeile_nr;
        g_array_append_val(woerter, w);
        TessDeleteText(word);
    } while (TessResultIteratorNext(iter, level));

    //Zeilen aus den Wörtern bilden (Wörter einer Textzeile stehen zusammenhängend)
    for (guint i = 0; i < woerter->len; i++) {
        OcrWort *w = &g_array_index(woerter, OcrWort, i);

        if (i == 0 || w->zeile != g_array_index(woerter, OcrWort, i - 1).zeile) {
            OcrZeile z = { w->x1, w->y1, w->x2, w->y2, i, 1 };

            g_array_append_val(zeilen, z);
        }
        else {
            OcrZeile *z = &g_array_index(zeilen, OcrZeile, zeilen->len - 1);

            z->x1 = MIN(z->x1, w->x1);
            z->y1 = MIN(z->y1, w->y1);
            z->x2 = MAX(z->x2, w->x2);
            z->y2 = MAX(z->y2, w->y2);
            z->n++;
        }
    }

    order = g_new(guint, zeilen->len ? zeilen->len : 1);
    ocr_zeilen_ordnen((OcrZeile*) zeilen->data, zeilen->len, order);

    for (guint o = 0; o < zeilen->len; o++) {
        OcrZeile *z = &g_array_index(zeilen, OcrZeile, order[o]);

        for (guint k = z->first; k < z->first + z->n; k++) {
            OcrWort *w = &g_array_index(woerter, OcrWort, k);
            gint rc = 0;

            float word_width_pdf = (w->x2 - w->x1) / transform->scale_x;

            // Schriftgröße aus voller Bounding-Box-Höhe (inkl. Descender),
            // nicht nur Ascender-Anteil bis Baseline
            float word_height = (w->y2 - w->y1) / transform->scale_y;
            float font_size = word_height * 0.85f;  // ~85% der Box-Höhe = em-Größe
            if (font_size < 1.0f) font_size = 1.0f;

            if (fabsf(font_size - last_font_size) > 0.5f) {
                g_string_append_printf(content, "/FSond %.2f Tf\n", font_size);
                last_font_size = font_size;
            }

            float actual_width = helvetica_text_width(w->text, font_size);
            float scale_word_x = (actual_width > 0.01f)
                    ? (word_width_pdf / actual_width) : 1.0f;

            float pdf_x, pdf_y;
            transform_coordinates(transform, w->x1, w->y2, &pdf_x, &pdf_y);

            append_text_matrix_gs(content, transform, scale_word_x, pdf_x, pdf_y);

            rc = append_winansi_text_gs(content, w->text, error);
            if (rc) {
                g_string_free(content, TRUE);
                ocr_woerter_free(woerter);
                g_array_unref(zeilen);

                return NULL;
            }

            g_string_append(content, " Tj\n");
        }
    }

    g_string_append(content, "ET\nQ\n");

    ocr_woerter_free(woerter);
    g_array_unref(zeilen);

    return content;
}

// Private Struktur für Thread-lokale Tesseract-Instanz
typedef struct {
	gint* cancel_this;
	ETEXT_DESC* monitor;
	gint last_progress;
	gint* global_progress;
} CancelData;

typedef struct {
    TessBaseAPI *api;
    CancelData* cancel_data;
} TesseractThreadData;

static gboolean ocr_cancel(void *data, int words) {
	gint progress = 0;
	gint last_progress = 0;

	CancelData* cancel_data = (CancelData*) data;

	if (!cancel_data)
		return FALSE;

	progress = TessMonitorGetProgress(cancel_data->monitor);
	last_progress = g_atomic_int_get(&cancel_data->last_progress);

	if (progress != last_progress) {
		if (progress > last_progress)
			g_atomic_int_add(cancel_data->global_progress, progress - last_progress);
		g_atomic_int_set(&cancel_data->last_progress, progress);
	}

	/* Absichtlich NICHT mehr TRUE zurückgeben, wenn cancel_this gesetzt ist:
	 * ein bereits laufender TessBaseAPIRecognize()-Aufruf mitten in der
	 * Erkennung über diesen Callback abzubrechen, hat sich als Ursache eines
	 * echten Hängers erwiesen (bestätigt per Test: ohne Abbrechen ist eine
	 * Seite/das ganze Dokument nach wenigen Minuten fertig, mit Abbrechen
	 * mitten in einer laufenden Seite kommt danach überhaupt keine
	 * Meldung mehr, auch nach mehreren Minuten nicht - offenbar ein
	 * bekanntes Problem der Tesseract-LSTM-Engine mit dem
	 * monitor-basierten Cancel-Callback). Bereits gestartete Seiten laufen
	 * jetzt stattdessen einfach ganz normal zu Ende (wenige Sekunden bis
	 * ~1-2 Minuten, je nach Anzahl nötiger Auflösungs-Durchgänge) - der
	 * eigentliche Abbruch wirkt weiterhin dadurch, dass
	 * sond_ocr_do_tasks() für noch nicht gestartete Seiten (status 0) bei
	 * gesetztem cancel_all keine neuen Tasks mehr an den Thread-Pool
	 * übergibt. Die Fortschritts-Zählung oben bleibt unverändert aktiv. */
	return FALSE;
}

static gint ocr_pixmap(SondOcrTask* task, SondOcrPool* pool,
		TesseractThreadData* thread_data) {
	gint rc = 0;

	//jetzt richtige OCR
	TessBaseAPISetImage(thread_data->api, task->pixmap->samples, task->pixmap->w, task->pixmap->h,
			task->pixmap->n, task->pixmap->stride);
	TessBaseAPISetSourceResolution(thread_data->api, (gint) (task->scale * 72.0));

	rc = TessBaseAPIRecognize(thread_data->api, thread_data->cancel_data->monitor);
	if (rc) {
		if (!g_atomic_int_get(pool->cancel_all)) { //muß sorum abgefragt werden, weil Abbruch auch rc = 1 macht
			if (task->log_func)
				task->log_func(task->log_func_data,
					"Seite %u: OCR gescheitert",
					SOND_OCR_SEITE(task));
		}

		return -1;
	}

	float prev_conf = task->confidence; //Konfidenz des vorigen Durchgangs (nur fuer durchgang > 0 gueltig)
	float conf = TessBaseAPIMeanTextConf(thread_data->api);
	task->confidence = conf;
	if (conf >= 80 || task->durchgang == 2)
		return 0;
	else if (conf < 20) {
		if (task->log_func)
			task->log_func(task->log_func_data,
				"Seite %u: OCR-Konfidenz %f%%, OCR-Ergebnis wahrscheinlich unbrauchbar - kein weiterer Versuch",
				SOND_OCR_SEITE(task), conf);
		return -1;
	}

	//lohnt sich ein weiterer Durchgang? (s. OCR_MAX_UPSCALE / OCR_MIN_GAIN)
	{
		float next_scale = ocr_scales[task->durchgang + 1];

		if (task->native_scale > 0 && next_scale > task->native_scale * OCR_MAX_UPSCALE) {
			if (task->log_func)
				task->log_func(task->log_func_data,
					"Seite %u: OCR-Konfidenz %.0f%% - kein weiterer Versuch, der Scan hat nur %.0f dpi (hoehere Aufloesung braechte nichts)",
					SOND_OCR_SEITE(task), conf, task->native_scale * 72.0f);
			return 0;
		}

		if (task->durchgang > 0 && conf - prev_conf < OCR_MIN_GAIN) {
			if (task->log_func)
				task->log_func(task->log_func_data,
					"Seite %u: OCR-Konfidenz %.0f%% (vorher %.0f%%) - kein weiterer Versuch, keine spuerbare Besserung",
					SOND_OCR_SEITE(task), conf, prev_conf);
			return 0;
		}
	}

	//wenn nicht:
	task->durchgang++;
	if (task->log_func)
		task->log_func(task->log_func_data,
			"Seite %u: OCR-Konfidenz %f%%, neuer Versuch mit höherer Auflösung (%.1f statt %.1f)",
			SOND_OCR_SEITE(task), conf,
			ocr_scales[task->durchgang], ocr_scales[task->durchgang - 1]);

	return 1;
}

static gint init_api(TessBaseAPI **handle,
		gchar const* datadir, GError** error) {
	gint rc = 0;

	*handle = TessBaseAPICreate();
	if (!(*handle)) {
		g_set_error(error, SOND_ERROR, 0, "%s\nTessBaseAPICreate fehlgeschlagen", __func__);

		return -1;
	}

	rc = TessBaseAPIInit4(*handle, datadir, "deu", OEM_LSTM_ONLY,
            NULL, 0,
            NULL, NULL, 0,
            FALSE);
	if (rc) {
		TessBaseAPIEnd(*handle);
		TessBaseAPIDelete(*handle);
		g_set_error(error, SOND_ERROR, 0, "%s\nTessBaseAPIInit3 fehlgeschlagen", __func__);

		return -1;
	}
	TessBaseAPISetPageSegMode(*handle, PSM_AUTO);

    return 0;
}

static TesseractThreadData* get_or_create_thread_data(GPrivate *thread_data_key,
                                                       const gchar *tessdata_path,
                                                       const gchar *language,
													   gint* cancel_all,
													   gint* global_progress,
                                                       GError **error) {
    TesseractThreadData *data = g_private_get(thread_data_key);

    if (data == NULL) {
    	gint rc = 0;

        data = g_new0(TesseractThreadData, 1);

        rc = init_api(&data->api,
        		tessdata_path ? tessdata_path : "/usr/share/tesseract-ocr/5/tessdata/",
        				error);
        if (rc) {
			g_set_error(error, SOND_ERROR, 0,
					   "Tesseract Initialisierung fehlgeschlagen für Thread");
			g_free(data);
			return NULL;
		}

		data->cancel_data = g_new0(CancelData, 1);

		data->cancel_data->monitor = TessMonitorCreate();
		if (global_progress)
			data->cancel_data->global_progress = global_progress;

		if (cancel_all) {
			data->cancel_data->cancel_this = cancel_all;
			TessMonitorSetCancelFunc(data->cancel_data->monitor, (TessCancelFunc) ocr_cancel);
			TessMonitorSetCancelThis(data->cancel_data->monitor, data->cancel_data);
        }

        g_private_set(thread_data_key, data);
    }

    return data;
}

static void ocr_worker(gpointer task_data, gpointer user_data) {
    GError *error = NULL;
    gint rc = 0;

    SondOcrTask *task = (SondOcrTask *)task_data;
    SondOcrPool *pool = (SondOcrPool *)user_data;

    /* Task wurde zwar schon in den Thread-Pool gepusht (Status 1 "läuft"),
     * aber der Worker-Thread hat ihn noch nicht wirklich abgeholt/gestartet,
     * als der Abbruch kam - hier also nichts mehr tun. Wichtig: status MUSS
     * trotzdem noch auf einen Endzustand gesetzt werden (3 = "Fehler/nicht
     * fertig geworden", zählt in sond_ocr_do_tasks() als erledigt). Ohne
     * dies blieb der Task für immer auf Status 1 stehen - sond_ocr_do_tasks()
     * wartet dort ewig auf einen Statuswechsel, der nie kommt: der
     * eigentliche Hänger nach "Abbrechen", unabhängig vom
     * Tesseract-Cancel-Callback. */
    if (g_atomic_int_get(pool->cancel_all)) {
    	g_atomic_int_set(&task->status, 3);
    	return;
    }

    // Hole oder erstelle Thread-lokale Tesseract-Instanz
    TesseractThreadData *thread_data = g_private_get(&pool->thread_data_key);

    if (thread_data == NULL) {
        thread_data = get_or_create_thread_data(&pool->thread_data_key,
        		pool->tessdata_path, pool->language, pool->cancel_all,
				pool->global_progress, &error);
        if (!thread_data) {
        	if (task->log_func)
        		task->log_func(task->log_func_data, "Thread-Data konnte nicht geladen werden: %s",
        				error->message);
        	g_error_free(error);
        	g_atomic_int_set(&task->status, 3);

        	return;
        }
    }

    //Thread-Daten im Pool vermerken: sond_ocr_pool_free() gibt sie frei
    g_mutex_lock(&pool->mutex);
    if (!g_ptr_array_find(pool->thread_datas, thread_data, NULL))
        g_ptr_array_add(pool->thread_datas, thread_data);
    g_mutex_unlock(&pool->mutex);

    rc = ocr_pixmap(task, pool, thread_data);
    if (rc == -1) {
    	g_atomic_int_set(&task->status, 3);
    	return;
    }
    else if (rc == 1) {
		//neuer Versuch mit höherer Auflösung - zurück in die Warteschlange
		g_atomic_int_set(&task->status, 0);
		return;
    }

	TessResultIterator* iter = TessBaseAPIGetIterator(thread_data->api);
	if (!iter) {
		if (task->log_func)
			task->log_func(task->log_func_data, "Couldn't get ResultIter");
		g_atomic_int_set(&task->status, 3);
		return;
	}

	// Content Stream mit korrekten Koordinaten erstellen
	task->content = tesseract_to_content_stream(iter,
			&task->ocr_transform, &error);
	TessResultIteratorDelete(iter);
	if (!task->content) {
		if (task->log_func)
			task->log_func(task->log_func_data,
					"Umwandlung Results in content stream fehlgeschlagen: %s",
					error->message);
		g_error_free(error);
		g_atomic_int_set(&task->status, 3);
		return;
	}

	g_atomic_int_set(&task->status, 2);

    return;
}

// Initialisiert Tesseract für den aktuellen Thread
// Cleanup-Funktion für Thread-Daten
static void cleanup_thread_data(TesseractThreadData *data) {
    if (data) {
        if (data->api) {
            TessBaseAPIEnd(data->api);
            TessBaseAPIDelete(data->api);
        }

        TessMonitorDelete(data->cancel_data->monitor);

        g_free(data->cancel_data);
        g_free(data);
    }
}

static gint sond_ocr_init_osd_api(TessBaseAPI** osd_api,
		gchar const* datadir, GError** error) {
	gint rc = 0;

	*osd_api = TessBaseAPICreate();
	if (!(*osd_api)) {
		g_set_error(error, SOND_ERROR, 0, "Create Tesseract OSD API failed");

		return -1;
	}

	rc = TessBaseAPIInit4(*osd_api, datadir, "osd", OEM_DEFAULT,
            NULL, 0,
            NULL, NULL, 0,
            FALSE);
	if (rc) {
		TessBaseAPIEnd(*osd_api);
		TessBaseAPIDelete(*osd_api);
		g_set_error(error, SOND_ERROR, 0, "TessBaseAPIInit4 OSD fehlgeschlagen");
		return -1;
	}

	TessBaseAPISetPageSegMode(*osd_api, PSM_OSD_ONLY);

    return 0;
}

// Worker-Funktion die im Thread-Pool ausgeführt wird
SondOcrPool* sond_ocr_pool_new(const gchar *tessdata_path,
                                   const gchar *language,
                                   gint num_threads,
								   gint* cancel_all,
								   gint* global_progress,
                                   GError **error) {
	gint rc = 0;

    g_return_val_if_fail(tessdata_path != NULL, NULL);
    g_return_val_if_fail(language != NULL, NULL);
    g_return_val_if_fail(num_threads > 0, NULL);
    g_return_val_if_fail(cancel_all, NULL); //sonst komplizierte Abfrage in threads...
    g_return_val_if_fail(global_progress, NULL);

    SondOcrPool *pool = g_new0(SondOcrPool, 1);

    // Erstelle Thread-Pool
    // Die Threads werden beim ersten Task automatisch initialisiert
    pool->pool = g_thread_pool_new(ocr_worker,
                                   pool,
                                   num_threads,
                                   TRUE,
                                   error);
    if (!pool->pool) {
    	g_free(pool);
    	return NULL;
    }

    rc = sond_ocr_init_osd_api(&pool->osd_api,
    		tessdata_path ? tessdata_path : "/usr/share/tesseract-ocr/5/tessdata/",
    				error);
    if (rc) {
    	g_thread_pool_free(pool->pool, TRUE, TRUE);
    	g_free(pool);
    	return NULL;
    }

    g_mutex_init(&pool->mutex);
    pool->thread_datas = g_ptr_array_new();
    pool->tessdata_path = g_strdup(tessdata_path);
    pool->language = g_strdup(language);
    pool->cancel_all = cancel_all;
    pool->global_progress = global_progress;


    // Initialisiere GPrivate ohne DestroyNotify (s. pool->thread_datas)
    // Die Thread-Daten gibt sond_ocr_pool_free() frei
    pool->thread_data_key = (GPrivate)G_PRIVATE_INIT(NULL);

    return pool;
}

void sond_ocr_pool_free(SondOcrPool *pool) {
    if (pool == NULL) return;

    // Warte auf alle ausstehenden Tasks und beende Thread-Pool
    // Die thread-lokalen Daten (pool->thread_datas) werden nach dem Ende der Worker
    // unten ausdruecklich freigegeben (kein GPrivate-DestroyNotify mehr)
    g_thread_pool_free(pool->pool, FALSE, TRUE);

    for (guint i = 0; i < pool->thread_datas->len; i++)
        cleanup_thread_data(g_ptr_array_index(pool->thread_datas, i));
    g_ptr_array_unref(pool->thread_datas);

    TessBaseAPIEnd(pool->osd_api);
    TessBaseAPIDelete(pool->osd_api);

    // Cleanup Pool-Struktur
    g_free(pool->tessdata_path);
    g_free(pool->language);
    g_mutex_clear(&pool->mutex);
    g_free(pool);
}

