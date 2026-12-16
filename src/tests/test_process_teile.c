/*
 sond (test_process_teile.c) - Akten, Beweisstücke, Unterlagen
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
 * Teile in Containern indizieren, wie es der Server tut: die Teile werden mit sond_file_part_from_filepart()
 * aufgelöst (die Container auf dem Weg brauchen ihren echten Typ) und mit sond_process_fileparts()
 * verarbeitet. Die Wurzel gilt nur für den Thread (sond_file_part_set_thread_root), nicht klassenweit.
 */

#include <glib.h>
#include <mupdf/fitz.h>

#include "../sond_index.h"
#include "../sond_index_nodes.h"
#include "../sond_fileparts.h"
#include "../sond_process_file.h"
#include "tvfm_test_support.h"

static void teile_indizieren(gchar const *const *namen) {
	Fix *f = fix_new();
	GError *error = NULL;
	gchar *idx = g_build_filename(f->dir, "index.db", NULL);
	SondIndexCtx *ictx = sond_index_ctx_new(idx, NULL, 0, 0, &error);
	fz_context *fzc = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
	SondProcessFileCtx wctx = { .ctx = fzc, .index_ctx = ictx, .ocr_mode = 1, .project_dir = f->dir };
	GHashTable *ht = g_hash_table_new_full(NULL, NULL, g_object_unref, sond_page_range_free);
	SondFilePartClass *klass = g_type_class_ref(SOND_TYPE_FILE_PART);

	g_assert_no_error(error);
	schreibe_zip(f, "x.zip", "a.txt", "Alpha Text ist hier lang genug", "b.txt", "Beta Text", NULL);
	schreibe(f, "p.txt", "Plain text im Verzeichnis");
	schreibe_eml(f, "m.eml", "Betreff", "Mailtext", "an.txt", "Anhangtext");
	schreibe_pdf(f, "e.pdf", "n.txt", "Notiz", NULL);

	//wie der Server: Wurzel nur für diesen Thread, keine klassenweite
	g_free(klass->path_root);
	klass->path_root = NULL;
	sond_file_part_set_thread_root(f->dir);

	for (gchar const *const *n = namen; *n; n++) {
		SondFilePart *sfp = sond_file_part_from_filepart(*n, &error);

		g_assert_no_error(error);
		g_assert_nonnull(sfp);
		g_hash_table_insert(ht, sfp, NULL);
	}

	sond_process_fileparts(&wctx, ht);

	for (gchar const *const *n = namen; *n; n++)
		g_assert_cmpint(sond_index_nodes_covered_mode(ictx, *n), >=, 1);

	g_hash_table_destroy(ht);
	sond_file_part_set_thread_root(NULL);
	sond_index_ctx_free(ictx);
	fz_drop_context(fzc);
	g_free(idx);
	g_type_class_unref(klass);
	fix_free(f);
}

static void test_zip_eintraege(void) {
	teile_indizieren((gchar const*[]) { "x.zip//a.txt", "x.zip//b.txt", NULL });
}

static void test_mail_teile(void) {
	teile_indizieren((gchar const*[]) { "m.eml//an.txt", NULL });
}

static void test_pdf_anhang(void) {
	teile_indizieren((gchar const*[]) { "e.pdf//n.txt", NULL });
}

static void test_gemischt(void) {
	teile_indizieren((gchar const*[]) { "x.zip//a.txt", "m.eml//an.txt", "e.pdf//n.txt", "p.txt", NULL });
}

//Auswahl aus Strings wie im zond-Baum: aufgelöst werden die Objekte erst vor dem Lauf
static void test_auswahl_aufloesen(void) {
	Fix *f = fix_new();
	GError *error = NULL;
	gchar *idx = g_build_filename(f->dir, "index.db", NULL);
	SondIndexCtx *ictx = sond_index_ctx_new(idx, NULL, 0, 0, &error);
	fz_context *fzc = fz_new_context(NULL, NULL, FZ_STORE_DEFAULT);
	SondProcessFileCtx wctx = { .ctx = fzc, .index_ctx = ictx, .ocr_mode = 1, .project_dir = f->dir };
	GHashTable *auswahl = sond_auswahl_new();
	GHashTable *ht = NULL;
	GPtrArray *roots = NULL;
	SondFilePartClass *klass = g_type_class_ref(SOND_TYPE_FILE_PART);

	g_assert_no_error(error);
	schreibe_zip(f, "x.zip", "a.txt", "Alpha Text ist hier lang genug", "b.txt", "Beta Text", NULL);
	schreibe(f, "p.txt", "Plain text im Verzeichnis");

	g_free(klass->path_root);
	klass->path_root = NULL;
	sond_file_part_set_thread_root(f->dir);

	sond_auswahl_merge(auswahl, g_strdup("x.zip//a.txt"), NULL);
	sond_auswahl_merge(auswahl, g_strdup("x.zip//b.txt"), NULL);
	sond_auswahl_merge(auswahl, g_strdup("p.txt"), NULL);

	//zu lesen sind die äußeren Dateien, einmal je Datei
	roots = sond_auswahl_roots_to_read(&wctx, auswahl);
	g_assert_cmpuint(roots->len, ==, 2);
	g_ptr_array_unref(roots);

	//der ZIP-Eintrag hat einen echten ZIP als Elternteil, kein Leaf
	ht = sond_auswahl_aufloesen(&wctx, auswahl);
	g_assert_cmpuint(g_hash_table_size(ht), ==, 3);
	{
		GHashTableIter it;
		gpointer key = NULL;

		g_hash_table_iter_init(&it, ht);
		while (g_hash_table_iter_next(&it, &key, NULL)) {
			SondFilePart *eltern = sond_file_part_get_parent(key);

			if (eltern)
				g_assert_true(SOND_IS_FILE_PART_ZIP(eltern));
		}
	}

	sond_process_fileparts(&wctx, ht);
	g_assert_cmpint(sond_index_nodes_covered_mode(ictx, "x.zip//a.txt"), >=, 1);
	g_assert_cmpint(sond_index_nodes_covered_mode(ictx, "x.zip//b.txt"), >=, 1);
	g_assert_cmpint(sond_index_nodes_covered_mode(ictx, "p.txt"), >=, 1);

	//danach ist nichts mehr zu lesen
	roots = sond_auswahl_roots_to_read(&wctx, auswahl);
	g_assert_cmpuint(roots->len, ==, 0);
	g_ptr_array_unref(roots);

	g_hash_table_destroy(ht);
	g_hash_table_destroy(auswahl);
	sond_file_part_set_thread_root(NULL);
	sond_index_ctx_free(ictx);
	fz_drop_context(fzc);
	g_free(idx);
	g_type_class_unref(klass);
	fix_free(f);
}

void test_process_teile_register(void) {
	g_test_add_func("/process_teile/zip_eintraege", test_zip_eintraege);
	g_test_add_func("/process_teile/mail_teile", test_mail_teile);
	g_test_add_func("/process_teile/pdf_anhang", test_pdf_anhang);
	g_test_add_func("/process_teile/gemischt", test_gemischt);
	g_test_add_func("/process_teile/auswahl_aufloesen", test_auswahl_aufloesen);
}
