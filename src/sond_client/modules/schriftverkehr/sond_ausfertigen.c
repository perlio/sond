/*
 sond (sond_ausfertigen.c) - Akten, Beweisstücke, Unterlagen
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

#include <mupdf/fitz.h>
#include <mupdf/pdf.h>

#include "sond_ausfertigen.h"

#include <string.h>
#include <gio/gio.h>
#include <glib/gstdio.h>

#include "../sond_odt.h"

gchar* sond_ausfertigen_soffice(void) {
#ifdef G_OS_WIN32
	/* feste Pfade als Rückfall: eine MSYS2-Shell reicht die Variablen nicht weiter */
	const gchar *wurzeln[] = { g_getenv("ProgramFiles"), g_getenv("ProgramFiles(x86)"),
			"C:\\Program Files", "C:\\Program Files (x86)" };

	for (guint i = 0; i < G_N_ELEMENTS(wurzeln); i++) {
		const gchar *wurzel = wurzeln[i];
		gchar *pfad = NULL;

		if (!wurzel)
			continue;
		pfad = g_build_filename(wurzel, "LibreOffice", "program", "soffice.exe", NULL);
		if (g_file_test(pfad, G_FILE_TEST_IS_REGULAR))
			return pfad;
		g_free(pfad);
	}
#endif

	return g_find_program_in_path("soffice");
}

gboolean sond_ausfertigen_offen(const gchar *odt) {
	g_autofree gchar *dir = g_path_get_dirname(odt);
	g_autofree gchar *name = g_path_get_basename(odt);
	g_autofree gchar *sperre = g_strconcat(".~lock.", name, "#", NULL);
	g_autofree gchar *pfad = g_build_filename(dir, sperre, NULL);

	return g_file_test(pfad, G_FILE_TEST_EXISTS);
}

typedef struct {
	const gchar *datum, *vermerk, *nummer;
} Ausfuellen;

static gchar* datum_wert(const gchar *name, gpointer data) {
	const Ausfuellen *a = data;

	if (strcmp(name, "datum") == 0)
		return g_strdup(a->datum);
	if (strcmp(name, "vermerk") == 0)
		return g_strdup(a->vermerk ? a->vermerk : "");
	if (strcmp(name, "rechnungsnummer") == 0 && a->nummer)
		return g_strdup(a->nummer);

	return NULL;
}

typedef struct {
	const gchar *name;
	gboolean da;
} Suche;

static gchar* merken(const gchar *name, gpointer data) {
	Suche *s = data;

	if (strcmp(name, s->name) == 0)
		s->da = TRUE;

	return NULL;            /* alles bleibt stehen */
}

static gboolean kopieren(const gchar *von, const gchar *nach, GError **error) {
	g_autoptr(GFile) a = g_file_new_for_path(von);
	g_autoptr(GFile) b = g_file_new_for_path(nach);

	return g_file_copy(a, b, G_FILE_COPY_NONE, NULL, NULL, NULL, error);
}

/* eigenes Profil: ein geöffnetes LibreOffice stört sonst die Umwandlung */
static gchar* profil_argument(void) {
	g_autofree gchar *dir = g_build_filename(g_get_user_cache_dir(), "sond", "soffice", NULL);
	g_autofree gchar *uri = g_filename_to_uri(dir, NULL, NULL);

	return g_strconcat("-env:UserInstallation=", uri, NULL);
}

static gboolean umwandeln(const gchar *soffice, const gchar *dir, const gchar *odt,
		GError **error) {
	g_autofree gchar *profil = profil_argument();
	const gchar *argv[] = { soffice, profil, "--headless", "--norestore", "--convert-to", "pdf",
			"--outdir", dir, odt, NULL };
	gint status = 0;

	if (!g_spawn_sync(NULL, (gchar**) argv, NULL,
			G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL,
			&status, error))
		return FALSE;

	return g_spawn_check_wait_status(status, error);
}

/* den Arbeitsordner samt Inhalt entfernen */
static void aufraeumen(const gchar *dir) {
	GDir *d = g_dir_open(dir, 0, NULL);
	const gchar *name = NULL;

	while (d && (name = g_dir_read_name(d))) {
		g_autofree gchar *pfad = g_build_filename(dir, name, NULL);

		g_remove(pfad);
	}
	if (d)
		g_dir_close(d);
	g_rmdir(dir);
}

gboolean sond_ausfertigen_hat_feld(const gchar *odt, const gchar *name) {
	Suche suche = { name, FALSE };
	SondOdtFuellung fuellung = { merken, NULL, NULL, NULL, &suche };
	g_autofree gchar *dir = g_dir_make_tmp("sond-feld-XXXXXX", NULL);
	g_autofree gchar *kopie = dir ? g_build_filename(dir, "f.odt", NULL) : NULL;

	if (!dir)
		return FALSE;
	sond_odt_erstellen(odt, kopie, &fuellung, NULL);
	aufraeumen(dir);

	return suche.da;
}

gboolean sond_ausfertigen_pdf(const gchar *odt, const gchar *datum, const gchar *vermerk,
		const gchar *nummer, const gchar *ziel, GError **error) {
	g_autofree gchar *soffice = sond_ausfertigen_soffice();
	g_autofree gchar *dir = NULL, *arbeit = NULL, *pdf = NULL;
	Ausfuellen werte = { datum, vermerk, nummer };
	SondOdtFuellung fuellung = { datum_wert, NULL, NULL, NULL, &werte };
	gboolean ok = FALSE;

	if (!soffice) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
				"LibreOffice ist nicht gefunden worden.");

		return FALSE;
	}
	if (g_file_test(ziel, G_FILE_TEST_EXISTS)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "'%s' ist schon vorhanden.", ziel);

		return FALSE;
	}
	dir = g_dir_make_tmp("sond-pdf-XXXXXX", error);
	if (!dir)
		return FALSE;
	/* schlichte Namen, unabhängig vom Namen des Schreibens */
	arbeit = g_build_filename(dir, "schreiben.odt", NULL);
	pdf = g_build_filename(dir, "schreiben.pdf", NULL);
	if (sond_odt_erstellen(odt, arbeit, &fuellung, error)
			&& umwandeln(soffice, dir, arbeit, error)) {
		if (!g_file_test(pdf, G_FILE_TEST_IS_REGULAR))
			g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
					"LibreOffice hat keine PDF-Datei erzeugt.");
		else
			ok = kopieren(pdf, ziel, error);
	}
	aufraeumen(dir);

	return ok;
}

/* die Inhalte von Seite 1 aus @bogen als Form-XObject in @doc */
static pdf_obj* bogen_xobject(fz_context *ctx, pdf_document *doc, pdf_document *bogen) {
	pdf_page *page = pdf_load_page(ctx, bogen, 0);
	fz_buffer *buf = NULL;
	pdf_obj *res = NULL, *xobj = NULL;

	fz_var(buf);
	fz_var(res);
	fz_try(ctx) {
		pdf_obj *inhalt = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
		gint n = pdf_is_array(ctx, inhalt) ? pdf_array_len(ctx, inhalt) : 1;

		buf = fz_new_buffer(ctx, 1024);
		for (gint i = 0; i < n; i++) {
			fz_buffer *teil = pdf_load_stream(ctx,
					pdf_is_array(ctx, inhalt) ? pdf_array_get(ctx, inhalt, i) : inhalt);

			fz_append_buffer(ctx, buf, teil);
			fz_append_byte(ctx, buf, '\n');
			fz_drop_buffer(ctx, teil);
		}
		res = pdf_graft_object(ctx, doc, pdf_page_resources(ctx, page));
		xobj = pdf_new_xobject(ctx, doc,
				pdf_dict_get_inheritable_rect(ctx, page->obj, PDF_NAME(MediaBox)), fz_identity,
				res, buf);
	}
	fz_always(ctx) {
		pdf_drop_obj(ctx, res);
		fz_drop_buffer(ctx, buf);
		fz_drop_page(ctx, &page->super);
	}
	fz_catch(ctx)
		fz_rethrow(ctx);

	return xobj;
}

/* @xobj unter den Inhalt von @page legen */
static void unterlegen(fz_context *ctx, pdf_document *doc, pdf_page *page, pdf_obj *xobj) {
	pdf_obj *alt_res = pdf_page_resources(ctx, page);
	/* Kopien: die Ressourcen können mit anderen Seiten geteilt sein */
	pdf_obj *res = alt_res ? pdf_copy_dict(ctx, alt_res) : pdf_new_dict(ctx, doc, 4);
	pdf_obj *alt_xo = pdf_dict_get(ctx, res, PDF_NAME(XObject));
	pdf_obj *xo = alt_xo ? pdf_copy_dict(ctx, alt_xo) : pdf_new_dict(ctx, doc, 1);
	pdf_obj *inhalt = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
	pdf_obj *neu = pdf_new_array(ctx, doc, 4);
	fz_buffer *buf = fz_new_buffer(ctx, 32);

	pdf_dict_puts(ctx, xo, "SondBogen", xobj);
	pdf_dict_put_drop(ctx, res, PDF_NAME(XObject), xo);
	pdf_dict_put_drop(ctx, page->obj, PDF_NAME(Resources), res);
	fz_append_string(ctx, buf, "q /SondBogen Do Q\n");
	pdf_array_push_drop(ctx, neu, pdf_add_stream(ctx, doc, buf, NULL, 0));
	fz_drop_buffer(ctx, buf);
	if (pdf_is_array(ctx, inhalt))
		for (gint i = 0; i < pdf_array_len(ctx, inhalt); i++)
			pdf_array_push(ctx, neu, pdf_array_get(ctx, inhalt, i));
	else if (inhalt)
		pdf_array_push(ctx, neu, inhalt);
	pdf_dict_put_drop(ctx, page->obj, PDF_NAME(Contents), neu);
}

gboolean sond_ausfertigen_briefkopf(const gchar *pdf, const gchar *briefbogen,
		const gchar *ziel, GError **error) {
	fz_context *ctx = NULL;
	pdf_document *doc = NULL, *bogen = NULL;
	pdf_page *page = NULL;
	pdf_obj *xobj = NULL;
	gboolean ok = FALSE;

	if (g_file_test(ziel, G_FILE_TEST_EXISTS)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "%s gibt es schon", ziel);

		return FALSE;
	}
	ctx = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
	if (!ctx) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "MuPDF nicht verfügbar");

		return FALSE;
	}
	fz_var(doc);
	fz_var(bogen);
	fz_var(page);
	fz_var(xobj);
	fz_var(ok);
	fz_try(ctx) {
		bogen = pdf_open_document(ctx, briefbogen);
		doc = pdf_open_document(ctx, pdf);
		xobj = bogen_xobject(ctx, doc, bogen);
		page = pdf_load_page(ctx, doc, 0);
		unterlegen(ctx, doc, page, xobj);
		pdf_save_document(ctx, doc, ziel, NULL);
		ok = TRUE;
	}
	fz_always(ctx) {
		pdf_drop_obj(ctx, xobj);
		if (page)
			fz_drop_page(ctx, &page->super);
		pdf_drop_document(ctx, doc);
		pdf_drop_document(ctx, bogen);
	}
	fz_catch(ctx)
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Briefkopf nicht eingesetzt: %s",
				fz_caught_message(ctx));
	fz_drop_context(ctx);

	return ok;
}

gboolean sond_ausfertigen_vorlage_anlegen(const gchar *pfad, GError **error) {
	/* Rechnungen setzen ihren Text hinter {{anrede}} */
	static const gchar *absaetze[] = { "Kanzlei – Briefkopf in dieser Vorlage anpassen", "",
			"{{vermerk}}", "{{anschrift}}", "", "{{datum}}", "Unser Zeichen: {{unser_zeichen}}",
			"Akte: {{regnr}}", "{{kurzbez}}", "", "{{betreffzeilen}}", "", "{{anrede}}", "", "", "",
			"Mit freundlichen Grüßen", "", "", "Rechtsanwalt" };

	return g_file_test(pfad, G_FILE_TEST_EXISTS)
			|| sond_odt_vorlage_schreiben(pfad, absaetze, G_N_ELEMENTS(absaetze), error);
}
