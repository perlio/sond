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
#ifdef G_OS_WIN32
#include <windows.h>
#include <winspool.h>
#endif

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

/* ---- Direktdruck ---------------------------------------------------------------------------- */

typedef struct {
	gchar *drucker;
	gint brief, normal;     /* Behälter, wie der Treiber sie zählt */
} Einstellung;

static gchar* einstellung_datei(void) {
	return g_build_filename(g_get_user_config_dir(), "sond", "drucken.conf", NULL);
}

static Einstellung einstellung_lesen(void) {
	Einstellung e = { 0 };
	g_autofree gchar *datei = einstellung_datei();
	g_autoptr(GKeyFile) kf = g_key_file_new();

	if (g_key_file_load_from_file(kf, datei, G_KEY_FILE_NONE, NULL)) {
		e.drucker = g_key_file_get_string(kf, "Drucken", "drucker", NULL);
		e.brief = g_key_file_get_integer(kf, "Drucken", "briefbogen", NULL);
		e.normal = g_key_file_get_integer(kf, "Drucken", "normal", NULL);
	}

	return e;
}

gboolean sond_drucken_eingerichtet(void) {
	Einstellung e = einstellung_lesen();
	gboolean da = e.drucker && e.drucker[0];

	g_free(e.drucker);

	return da;
}

#ifdef G_OS_WIN32

typedef struct {
	HANDLE drucker;
	HDC dc;
	DEVMODEW *dm;
	wchar_t *name;
	gint behaelter;         /* eingestellt */
} Ziel;

static gboolean win_fehler(GError **error, const gchar *was) {
	g_autofree gchar *grund = g_win32_error_message(GetLastError());

	g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s: %s", was, grund);

	return FALSE;
}

static void ziel_schliessen(Ziel *z) {
	if (z->dc)
		DeleteDC(z->dc);
	if (z->drucker)
		ClosePrinter(z->drucker);
	g_free(z->dm);
	g_free(z->name);
}

/* Behälter @nr einstellen; zwischen zwei Seiten erlaubt */
static gboolean behaelter_waehlen(Ziel *z, gint nr, GError **error) {
	if (z->dc && z->behaelter == nr)
		return TRUE;
	z->dm->dmFields |= DM_DEFAULTSOURCE | DM_DUPLEX;
	z->dm->dmDefaultSource = (short) nr;
	z->dm->dmDuplex = DMDUP_SIMPLEX;
	if (DocumentPropertiesW(NULL, z->drucker, z->name, z->dm, z->dm,
			DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK)
		return win_fehler(error, "Der Behälter ist nicht einstellbar");
	if (z->dc) {
		if (!ResetDCW(z->dc, z->dm))
			return win_fehler(error, "Der Behälter ist nicht wechselbar");
	} else if (!(z->dc = CreateDCW(L"WINSPOOL", z->name, NULL, z->dm)))
		return win_fehler(error, "Der Drucker ist nicht erreichbar");
	z->behaelter = nr;

	return TRUE;
}

static gboolean ziel_oeffnen(Ziel *z, const gchar *drucker, GError **error) {
	LONG groesse = 0;

	z->name = g_utf8_to_utf16(drucker, -1, NULL, NULL, NULL);
	if (!OpenPrinterW(z->name, &z->drucker, NULL))
		return win_fehler(error, "Der Drucker ist nicht erreichbar");
	groesse = DocumentPropertiesW(NULL, z->drucker, z->name, NULL, NULL, 0);
	if (groesse <= 0)
		return win_fehler(error, "Der Drucker meldet keine Einstellungen");
	z->dm = g_malloc0(groesse);
	if (DocumentPropertiesW(NULL, z->drucker, z->name, z->dm, NULL, DM_OUT_BUFFER) != IDOK)
		return win_fehler(error, "Der Drucker meldet keine Einstellungen");

	return TRUE;
}

static gboolean auftrag_beginnen(Ziel *z, GError **error) {
	DOCINFOW info = { sizeof(info), L"sond" };

	return StartDocW(z->dc, &info) > 0 ? TRUE : win_fehler(error, "Kein Druckauftrag");
}

/* eine Seite in Originalgröße auf das Blatt; was nicht passt, wird verkleinert */
static gboolean seite_drucken(Ziel *z, fz_context *ctx, fz_document *doc, gint nr,
		GError **error) {
	fz_page *page = NULL;
	fz_pixmap *pix = NULL;
	fz_device *dev = NULL;
	gboolean ok = FALSE;

	fz_var(page);
	fz_var(pix);
	fz_var(dev);
	fz_var(ok);
	fz_try(ctx) {
		fz_matrix ctm = fz_scale(DRUCK_DPI / 72.0f, DRUCK_DPI / 72.0f);
		fz_rect rect;
		gint dpi_x = GetDeviceCaps(z->dc, LOGPIXELSX), dpi_y = GetDeviceCaps(z->dc, LOGPIXELSY);
		gdouble w = 0, h = 0, mass = 1.0;
		BITMAPINFO bi = { 0 };

		page = fz_load_page(ctx, doc, nr);
		rect = fz_bound_page(ctx, page);
		pix = fz_new_pixmap_with_bbox(ctx, fz_device_bgr(ctx),
				fz_round_rect(fz_transform_rect(rect, ctm)), NULL, 1);
		fz_clear_pixmap_with_value(ctx, pix, 0xff);
		dev = fz_new_draw_device(ctx, fz_identity, pix);
		fz_run_page(ctx, page, dev, ctm, NULL);
		fz_close_device(ctx, dev);

		w = (rect.x1 - rect.x0) / 72.0 * dpi_x;
		h = (rect.y1 - rect.y0) / 72.0 * dpi_y;
		if (w > GetDeviceCaps(z->dc, PHYSICALWIDTH))
			mass = GetDeviceCaps(z->dc, PHYSICALWIDTH) / w;
		if (h * mass > GetDeviceCaps(z->dc, PHYSICALHEIGHT))
			mass = GetDeviceCaps(z->dc, PHYSICALHEIGHT) / h;

		bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
		bi.bmiHeader.biWidth = fz_pixmap_width(ctx, pix);
		bi.bmiHeader.biHeight = -fz_pixmap_height(ctx, pix);
		bi.bmiHeader.biPlanes = 1;
		bi.bmiHeader.biBitCount = 32;
		bi.bmiHeader.biCompression = BI_RGB;
		if (StartPage(z->dc) > 0) {
			SetStretchBltMode(z->dc, HALFTONE);
			/* der Ursprung liegt am bedruckbaren Rand, die Seite beginnt am Blattrand */
			ok = StretchDIBits(z->dc, -GetDeviceCaps(z->dc, PHYSICALOFFSETX),
					-GetDeviceCaps(z->dc, PHYSICALOFFSETY), (int) (w * mass), (int) (h * mass),
					0, 0, bi.bmiHeader.biWidth, fz_pixmap_height(ctx, pix),
					fz_pixmap_samples(ctx, pix), &bi, DIB_RGB_COLORS, SRCCOPY) > 0;
			ok = EndPage(z->dc) > 0 && ok;
		}
	}
	fz_always(ctx) {
		fz_drop_device(ctx, dev);
		fz_drop_pixmap(ctx, pix);
		fz_drop_page(ctx, page);
	}
	fz_catch(ctx) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Seite nicht lesbar: %s",
				fz_caught_message(ctx));

		return FALSE;
	}

	return ok ? TRUE : win_fehler(error, "Seite nicht gedruckt");
}

gboolean sond_drucken_direkt(const gchar *const *dateien, gboolean briefbogen, GError **error) {
	Einstellung e = einstellung_lesen();
	Druck druck = { 0 };
	Ziel ziel = { 0 };
	gboolean ok = FALSE, begonnen = FALSE;

	if (!e.drucker || !e.drucker[0]) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_INITIALIZED,
				"Es ist noch kein Drucker eingerichtet.");
		g_free(e.drucker);

		return FALSE;
	}
	druck.ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
	if (!druck.ctx) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "MuPDF nicht verfügbar");
		g_free(e.drucker);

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
	/* erst alles lesen: es soll nichts halb gedruckt werden */
	for (guint i = 0; dateien[i]; i++)
		if (!laden(&druck, dateien[i], error))
			goto ende;
	if (!ziel_oeffnen(&ziel, e.drucker, error))
		goto ende;
	ok = TRUE;
	for (guint i = 0; ok && i < druck.seiten->len; i++) {
		const Seite *s = &g_array_index(druck.seiten, Seite, i);

		ok = behaelter_waehlen(&ziel,
				briefbogen && !s->datei && !s->seite ? e.brief : e.normal, error);
		if (ok && !begonnen)
			ok = begonnen = auftrag_beginnen(&ziel, error);
		if (ok)
			ok = seite_drucken(&ziel, druck.ctx, g_ptr_array_index(druck.dokumente, s->datei),
					s->seite, error);
	}
	if (begonnen) {
		if (ok)
			ok = EndDoc(ziel.dc) > 0;
		else
			AbortDoc(ziel.dc);
	}

ende:
	ziel_schliessen(&ziel);
	for (guint i = 0; i < druck.dokumente->len; i++)
		fz_drop_document(druck.ctx, g_ptr_array_index(druck.dokumente, i));
	g_ptr_array_unref(druck.dokumente);
	g_array_unref(druck.seiten);
	fz_drop_context(druck.ctx);
	g_free(e.drucker);

	return ok;
}

/* zwei beschriftete Blätter, je eines aus den gewählten Behältern */
static gboolean probedruck(const gchar *drucker, gint brief, gint normal, GError **error) {
	static const wchar_t *const texte[] = { L"Probedruck Seite 1: Beh\u00e4lter Briefbogen",
			L"Probedruck Seite 2: Beh\u00e4lter normales Papier" };
	Ziel ziel = { 0 };
	gboolean ok = ziel_oeffnen(&ziel, drucker, error), begonnen = FALSE;

	for (guint i = 0; ok && i < 2; i++) {
		ok = behaelter_waehlen(&ziel, i ? normal : brief, error);
		if (ok && !begonnen)
			ok = begonnen = auftrag_beginnen(&ziel, error);
		if (ok && StartPage(ziel.dc) > 0) {
			gint dpi = GetDeviceCaps(ziel.dc, LOGPIXELSY);

			TextOutW(ziel.dc, dpi, 4 * dpi, texte[i], (int) wcslen(texte[i]));
			ok = EndPage(ziel.dc) > 0;
		}
	}
	if (begonnen) {
		if (ok)
			ok = EndDoc(ziel.dc) > 0;
		else
			AbortDoc(ziel.dc);
	}
	ziel_schliessen(&ziel);

	return ok;
}

static GtkStringList* drucker_liste(void) {
	GtkStringList *liste = gtk_string_list_new(NULL);
	DWORD noetig = 0, n = 0;
	const DWORD arten = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;

	EnumPrintersW(arten, NULL, 4, NULL, 0, &noetig, &n);
	{
		g_autofree BYTE *puffer = g_malloc0(noetig ? noetig : 1);

		if (EnumPrintersW(arten, NULL, 4, puffer, noetig, &noetig, &n))
			for (DWORD i = 0; i < n; i++) {
				g_autofree gchar *name = g_utf16_to_utf8(
						((PRINTER_INFO_4W*) puffer)[i].pPrinterName, -1, NULL, NULL, NULL);

				gtk_string_list_append(liste, name);
			}
	}

	return liste;
}

/* die Behälter von @drucker; @nummern bekommt ihre Zahlen */
static GtkStringList* behaelter_liste(const gchar *drucker, GArray *nummern) {
	GtkStringList *liste = gtk_string_list_new(NULL);
	g_autofree wchar_t *name = g_utf8_to_utf16(drucker, -1, NULL, NULL, NULL);
	int n = DeviceCapabilitiesW(name, NULL, DC_BINS, NULL, NULL);

	g_array_set_size(nummern, 0);
	if (n <= 0)
		return liste;
	{
		g_autofree WORD *bins = g_new0(WORD, n);
		g_autofree wchar_t *namen = g_new0(wchar_t, (gsize) n * 24);

		DeviceCapabilitiesW(name, NULL, DC_BINS, (LPWSTR) bins, NULL);
		DeviceCapabilitiesW(name, NULL, DC_BINNAMES, namen, NULL);
		for (int i = 0; i < n; i++) {
			g_autofree gchar *text = g_utf16_to_utf8(namen + i * 24,
					(glong) wcsnlen(namen + i * 24, 24), NULL, NULL, NULL);
			gint nr = bins[i];

			gtk_string_list_append(liste, text);
			g_array_append_val(nummern, nr);
		}
	}

	return liste;
}

typedef struct {
	GtkWidget *fenster, *dd_drucker, *dd_brief, *dd_normal, *status;
	GArray *nummern;
} Fenster;

static void fenster_free(gpointer data) {
	Fenster *f = data;

	g_array_unref(f->nummern);
	g_free(f);
}

static const gchar* gewaehlter_drucker(Fenster *f) {
	GtkStringObject *o = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(f->dd_drucker));

	return o ? gtk_string_object_get_string(o) : NULL;
}

static gint gewaehlt_nr(Fenster *f, GtkWidget *dd) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));

	return i < f->nummern->len ? g_array_index(f->nummern, gint, i) : 0;
}

/* die Behälter zum gewählten Drucker, die gespeicherten vorgewählt */
static void behaelter_zeigen(Fenster *f) {
	const gchar *drucker = gewaehlter_drucker(f);
	Einstellung e = einstellung_lesen();
	g_autoptr(GtkStringList) liste = behaelter_liste(drucker ? drucker : "", f->nummern);

	gtk_drop_down_set_model(GTK_DROP_DOWN(f->dd_brief), G_LIST_MODEL(liste));
	gtk_drop_down_set_model(GTK_DROP_DOWN(f->dd_normal), G_LIST_MODEL(liste));
	for (guint i = 0; g_strcmp0(e.drucker, drucker) == 0 && i < f->nummern->len; i++) {
		if (g_array_index(f->nummern, gint, i) == e.brief)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(f->dd_brief), i);
		if (g_array_index(f->nummern, gint, i) == e.normal)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(f->dd_normal), i);
	}
	g_free(e.drucker);
}

static void on_drucker(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	behaelter_zeigen(user_data);
}

static void on_probe(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	const gchar *drucker = gewaehlter_drucker(f);
	GError *error = NULL;

	if (!drucker)
		return;
	if (probedruck(drucker, gewaehlt_nr(f, f->dd_brief), gewaehlt_nr(f, f->dd_normal), &error))
		gtk_label_set_text(GTK_LABEL(f->status), "Zwei Seiten sind beim Drucker.");
	else
		gtk_label_set_text(GTK_LABEL(f->status), error ? error->message : "Nicht gedruckt");
	g_clear_error(&error);
}

static void on_speichern(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	const gchar *drucker = gewaehlter_drucker(f);
	g_autofree gchar *datei = einstellung_datei();
	g_autofree gchar *dir = g_path_get_dirname(datei);
	g_autoptr(GKeyFile) kf = g_key_file_new();
	GError *error = NULL;

	if (!drucker)
		return;
	g_key_file_set_string(kf, "Drucken", "drucker", drucker);
	g_key_file_set_integer(kf, "Drucken", "briefbogen", gewaehlt_nr(f, f->dd_brief));
	g_key_file_set_integer(kf, "Drucken", "normal", gewaehlt_nr(f, f->dd_normal));
	g_mkdir_with_parents(dir, 0700);
	if (!g_key_file_save_to_file(kf, datei, &error)) {
		gtk_label_set_text(GTK_LABEL(f->status), error->message);
		g_clear_error(&error);

		return;
	}
	gtk_window_destroy(GTK_WINDOW(f->fenster));
}

static void on_zu(GtkButton *button, gpointer fenster) {
	gtk_window_destroy(GTK_WINDOW(fenster));
}

void sond_drucken_einstellungen(GtkWindow *parent) {
	static const gchar *const namen[] = { "Drucker", "Behälter Briefbogen",
			"Behälter normales Papier" };
	Fenster *f = g_new0(Fenster, 1);
	Einstellung e = einstellung_lesen();
	g_autoptr(GtkStringList) drucker = drucker_liste();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *probe = gtk_button_new_with_label("Probedruck");
	GtkWidget *nein = gtk_button_new_with_label("Abbrechen");
	GtkWidget *ja = gtk_button_new_with_label("Speichern");

	f->nummern = g_array_new(FALSE, FALSE, sizeof(gint));
	f->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(f->fenster), "Drucker einrichten");
	gtk_window_set_default_size(GTK_WINDOW(f->fenster), 460, -1);
	gtk_window_set_transient_for(GTK_WINDOW(f->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(f->fenster), TRUE);
	g_object_set_data_full(G_OBJECT(f->fenster), "daten", f, fenster_free);

	f->dd_drucker = gtk_drop_down_new(G_LIST_MODEL(g_object_ref(drucker)), NULL);
	f->dd_brief = gtk_drop_down_new(NULL, NULL);
	f->dd_normal = gtk_drop_down_new(NULL, NULL);
	{
		GtkWidget *felder[] = { f->dd_drucker, f->dd_brief, f->dd_normal };

		gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
		gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
		for (guint i = 0; i < 3; i++) {
			GtkWidget *label = gtk_label_new(namen[i]);

			gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
			gtk_grid_attach(GTK_GRID(grid), label, 0, i, 1, 1);
			gtk_widget_set_hexpand(felder[i], TRUE);
			gtk_grid_attach(GTK_GRID(grid), felder[i], 1, i, 1, 1);
		}
	}
	for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(drucker)); i++)
		if (g_strcmp0(gtk_string_list_get_string(drucker, i), e.drucker) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(f->dd_drucker), i);
	g_free(e.drucker);
	behaelter_zeigen(f);
	g_signal_connect(f->dd_drucker, "notify::selected", G_CALLBACK(on_drucker), f);

	f->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->status), TRUE);
	gtk_widget_add_css_class(ja, "suggested-action");
	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	gtk_box_append(GTK_BOX(fuss), probe);
	gtk_box_append(GTK_BOX(fuss), nein);
	gtk_box_append(GTK_BOX(fuss), ja);
	g_signal_connect(probe, "clicked", G_CALLBACK(on_probe), f);
	g_signal_connect(nein, "clicked", G_CALLBACK(on_zu), f->fenster);
	g_signal_connect(ja, "clicked", G_CALLBACK(on_speichern), f);
	gtk_box_append(GTK_BOX(box), grid);
	gtk_box_append(GTK_BOX(box), f->status);
	gtk_box_append(GTK_BOX(box), fuss);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	gtk_window_set_child(GTK_WINDOW(f->fenster), box);
	gtk_window_present(GTK_WINDOW(f->fenster));
}

#else

gboolean sond_drucken_direkt(const gchar *const *dateien, gboolean briefbogen, GError **error) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
			"Direktdruck gibt es nur unter Windows.");

	return FALSE;
}

void sond_drucken_einstellungen(GtkWindow *parent) {
}

#endif
