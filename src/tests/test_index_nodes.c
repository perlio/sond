/*
 zond (test_index_nodes.c) - Akten, Beweisstücke, Unterlagen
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
 * Tests der Index-Abdeckung pro Knoten (sond_index_nodes, TODO.md #287): Zustände,
 * Aggregation nach oben, Entwerten, Hinzufügen und Entfernen. Der Baum kommt aus einer
 * Testquelle, es gibt keine Dateien.
 */

#include <glib.h>
#include <glib/gstdio.h>

#include "../sond_index_nodes.h"
#include "../sond_process_file.h"

typedef struct {
	gchar *dir;
	gchar *pfad;
	SondIndexCtx *ctx;
	GHashTable *kids; //Elternpfad -> GPtrArray von SondNodeChild
	SondNodeSource src;
} Fx;

static gboolean fx_list(gpointer data, gchar const *path, GPtrArray *out, GError **error) {
	Fx *fx = data;
	GPtrArray *kids = g_hash_table_lookup(fx->kids, path);

	(void) error;

	for (guint i = 0; kids && i < kids->len; i++) {
		SondNodeChild *kid = g_ptr_array_index(kids, i);
		SondNodeChild *copy = g_new0(SondNodeChild, 1);

		*copy = *kid;
		copy->path = g_strdup(kid->path);
		g_ptr_array_add(out, copy);
	}

	return TRUE;
}

static Fx* fx_new(void) {
	Fx *fx = g_new0(Fx, 1);
	GError *error = NULL;

	fx->dir = g_dir_make_tmp("index-nodes-XXXXXX", NULL);
	g_assert_nonnull(fx->dir);
	fx->pfad = g_build_filename(fx->dir, "index.db", NULL);
	fx->ctx = sond_index_ctx_new(fx->pfad, NULL, 0, 0, &error);
	g_assert_no_error(error);
	g_assert_nonnull(fx->ctx);
	fx->kids = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
			(GDestroyNotify) g_ptr_array_unref);
	fx->src.list = fx_list;
	fx->src.data = fx;

	return fx;
}

static void fx_free(Fx *fx) {
	gchar *wal = g_strconcat(fx->pfad, "-wal", NULL);
	gchar *shm = g_strconcat(fx->pfad, "-shm", NULL);

	sond_index_ctx_free(fx->ctx);
	g_remove(fx->pfad);
	g_remove(wal);
	g_remove(shm);
	g_rmdir(fx->dir);
	g_hash_table_destroy(fx->kids);
	g_free(wal);
	g_free(shm);
	g_free(fx->pfad);
	g_free(fx->dir);
	g_free(fx);
}

static void fx_add(Fx *fx, gchar const *parent, gchar const *path, SondNodeKind kind,
		gboolean indexable) {
	GPtrArray *kids = g_hash_table_lookup(fx->kids, parent);
	SondNodeChild *kid = g_new0(SondNodeChild, 1);

	if (!kids) {
		kids = g_ptr_array_new_with_free_func(sond_node_child_free);
		g_hash_table_insert(fx->kids, g_strdup(parent), kids);
	}

	kid->path = g_strdup(path);
	kid->kind = kind;
	kid->indexable = indexable;
	g_ptr_array_add(kids, kid);
}

static SondNodeState state_of(Fx *fx, gchar const *path) {
	SondNodeState state = 0;

	return sond_index_nodes_get(fx->ctx, path, &state, NULL, NULL) ? state : 0;
}

static gint rows(Fx *fx) {
	sqlite3_stmt *stmt = NULL;
	gint n = -1;

	g_assert_cmpint(sqlite3_prepare_v2(fx->ctx->db, "SELECT COUNT(*) FROM node_status", -1,
			&stmt, NULL), ==, SQLITE_OK);
	if (sqlite3_step(stmt) == SQLITE_ROW)
		n = sqlite3_column_int(stmt, 0);
	sqlite3_finalize(stmt);

	return n;
}

static void done(Fx *fx, gchar const *path, gint mode) {
	GError *error = NULL;

	g_assert_true(sond_index_nodes_done(fx->ctx, path, mode, &fx->src, &error));
	g_assert_no_error(error);
}

//Verzeichnis d mit zwei indizierbaren Dateien und einem Bild
static void test_verzeichnis(void) {
	Fx *fx = fx_new();
	gint mode = -1;

	fx_add(fx, "d", "d/a.pdf", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "d", "d/b.pdf", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "d", "d/c.png", SOND_NODE_KIND_FILE, FALSE);

	done(fx, "d/a.pdf", 1);
	g_assert_cmpint(state_of(fx, "d/a.pdf"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "d/b.pdf"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "d/c.png"), ==, 0); //am Namen nicht indizierbar: keine Zeile
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_PARTIAL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "d/a.pdf", -1, -1), ==,
			SOND_INDEX_STATUS_FULL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "d/b.pdf", -1, -1), ==,
			SOND_INDEX_STATUS_NONE);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "d", -1, -1), ==,
			SOND_INDEX_STATUS_PARTIAL);
	g_assert_cmpint(sond_index_nodes_covered_mode(fx->ctx, "d/a.pdf"), ==, 1);
	g_assert_cmpint(sond_index_nodes_covered_mode(fx->ctx, "d/b.pdf"), ==, -1);

	//das letzte offene Geschwister: Verzeichnis FULL, Modus = Minimum
	done(fx, "d/b.pdf", 2);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_FULL);
	g_assert_true(sond_index_nodes_get(fx->ctx, "d", NULL, &mode, NULL));
	g_assert_cmpint(mode, ==, 1);

	//erneut mit höherem Modus: das Minimum zieht nach
	done(fx, "d/a.pdf", 2);
	g_assert_cmpint(sond_index_nodes_covered_mode(fx->ctx, "d"), ==, 2);

	fx_free(fx);
}

static void test_verschachtelt(void) {
	Fx *fx = fx_new();

	fx_add(fx, "x", "x/d", SOND_NODE_KIND_DIR, FALSE);
	fx_add(fx, "x", "x/e", SOND_NODE_KIND_DIR, FALSE);
	fx_add(fx, "x", "x/f.txt", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "x/d", "x/d/a.pdf", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "x/e", "x/e/p.png", SOND_NODE_KIND_FILE, FALSE);

	done(fx, "x/d/a.pdf", 1);
	g_assert_cmpint(state_of(fx, "x/d"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "x/e"), ==, SOND_NODE_STATE_IRRELEVANT); //nur ein Bild
	g_assert_cmpint(state_of(fx, "x/f.txt"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x"), ==, SOND_NODE_STATE_PARTIAL);

	done(fx, "x/f.txt", 1);
	g_assert_cmpint(state_of(fx, "x"), ==, SOND_NODE_STATE_FULL);

	fx_free(fx);
}

static void test_oberste_ebene(void) {
	Fx *fx = fx_new();

	//über der obersten Ebene gibt es nichts: nur die eigene Zeile, kein Verzeichnis-Eintrag
	done(fx, "a.pdf", 1);
	g_assert_cmpint(rows(fx), ==, 1);
	g_assert_cmpint(state_of(fx, "a.pdf"), ==, SOND_NODE_STATE_FULL);

	fx_free(fx);
}

//ZIP mit Datei, Bild und virtuellem Ordner
static void zip_aufbauen(Fx *fx) {
	fx_add(fx, "x.zip", "x.zip//a.pdf", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "x.zip", "x.zip//foto.png", SOND_NODE_KIND_FILE, FALSE);
	fx_add(fx, "x.zip", "x.zip//ordner", SOND_NODE_KIND_DIR, FALSE);
	fx_add(fx, "x.zip//ordner", "x.zip//ordner/b.txt", SOND_NODE_KIND_FILE, TRUE);
}

static void zip_voll(Fx *fx) {
	zip_aufbauen(fx);
	done(fx, "x.zip//a.pdf", 1);
	done(fx, "x.zip//ordner/b.txt", 1);
}

static void test_container(void) {
	Fx *fx = fx_new();

	zip_aufbauen(fx);

	done(fx, "x.zip//a.pdf", 1);
	g_assert_cmpint(state_of(fx, "x.zip//ordner"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_PARTIAL);

	done(fx, "x.zip//ordner/b.txt", 1);
	g_assert_cmpint(state_of(fx, "x.zip//ordner"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_FULL);

	//das Bild im vollständig indizierten ZIP hat keinen eigenen Status: kein Badge
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip//foto.png", -1, -1), ==,
			SOND_INDEX_STATUS_NONE);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip//a.pdf", -1, -1), ==,
			SOND_INDEX_STATUS_FULL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip", -1, -1), ==,
			SOND_INDEX_STATUS_FULL);

	fx_free(fx);
}

//Mail-Struktur anlegen: die Mail bekommt eine Zeile und leitet sich aus Header und Teilen ab
static void test_mail_struktur_zeile(void) {
	Fx *fx = fx_new();
	GError *error = NULL;
	gchar const *eml = "From: a@b.de\r\nTo: c@d.de\r\nSubject: t\r\nMIME-Version: 1.0\r\n"
			"Content-Type: multipart/mixed; boundary=\"B\"\r\n\r\n--B\r\nContent-Type: text/plain\r\n\r\nHallo\r\n--B\r\n"
			"Content-Type: text/plain; name=\"a.txt\"\r\nContent-Disposition: attachment; filename=\"a.txt\"\r\n\r\nAnhang\r\n--B--\r\n";
	SondNodeState state = SOND_NODE_STATE_OFFEN;

	g_assert_true(sond_index_ctx_record_gmessage_structure(fx->ctx, "d/m.eml",
			(guchar const*) eml, strlen(eml), &error));
	g_assert_no_error(error);
	g_assert_true(sond_index_nodes_get(fx->ctx, "d/m.eml", &state, NULL, NULL));
	g_assert_cmpint(state, ==, SOND_NODE_STATE_OFFEN);

	//nur der Header fertig: die Mail ist teilweise
	done(fx, "d/m.eml//header", 1);
	g_assert_true(sond_index_nodes_get(fx->ctx, "d/m.eml", &state, NULL, NULL));
	g_assert_cmpint(state, ==, SOND_NODE_STATE_PARTIAL);

	//Index der ganzen Mail löschen: alles darunter wieder offen
	g_assert_true(sond_index_nodes_invalidated(fx->ctx, "d/m.eml", &error));
	g_assert_no_error(error);
	g_assert_true(sond_index_nodes_get(fx->ctx, "d/m.eml//header", &state, NULL, NULL));
	g_assert_cmpint(state, ==, SOND_NODE_STATE_OFFEN);
	g_assert_true(sond_index_nodes_get(fx->ctx, "d/m.eml", &state, NULL, NULL));
	g_assert_cmpint(state, ==, SOND_NODE_STATE_OFFEN);

	fx_free(fx);
}

//Mail mit Multipart: ist die Mail fertig, ist alles darunter fertig
static void test_abwaerts(void) {
	Fx *fx = fx_new();
	GError *error = NULL;

	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml", SOND_NODE_STATE_OFFEN, 0, 0, &error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//header", SOND_NODE_STATE_OFFEN, 0, 0,
			&error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//0", SOND_NODE_STATE_OFFEN, 0, 0, &error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//1", SOND_NODE_STATE_OFFEN, 0, 0, &error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//1/0", SOND_NODE_STATE_OFFEN, 0, 0,
			&error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//1/1", SOND_NODE_STATE_IRRELEVANT, 0, 0,
			&error));

	//verschachtelter Multipart: erst ein Kind fertig, der Zwischenknoten ist noch offen
	done(fx, "m.eml//0", 1);
	g_assert_cmpint(state_of(fx, "m.eml"), ==, SOND_NODE_STATE_PARTIAL);
	done(fx, "m.eml//1/0", 1);
	g_assert_cmpint(state_of(fx, "m.eml//1"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "m.eml"), ==, SOND_NODE_STATE_PARTIAL); //Header fehlt noch
	done(fx, "m.eml//header", 1);
	g_assert_cmpint(state_of(fx, "m.eml"), ==, SOND_NODE_STATE_FULL);

	//ganze Mail neu mit höherem Modus: alles darunter zieht mit
	done(fx, "m.eml", 2);
	g_assert_cmpint(sond_index_nodes_covered_mode(fx->ctx, "m.eml//1/0"), ==, 2);
	g_assert_cmpint(sond_index_nodes_covered_mode(fx->ctx, "m.eml//header"), ==, 2);
	g_assert_cmpint(state_of(fx, "m.eml//1/1"), ==, SOND_NODE_STATE_IRRELEVANT);

	fx_free(fx);
}

static void test_entwerten(void) {
	Fx *fx = fx_new();
	GError *error = NULL;

	zip_voll(fx);

	g_assert_true(sond_index_nodes_invalidated(fx->ctx, "x.zip//a.pdf", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.zip//a.pdf"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_PARTIAL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip//ordner/b.txt", -1, -1), ==,
			SOND_INDEX_STATUS_FULL);

	//der letzte indizierte Eintrag: nichts mehr indiziert, also nicht PARTIAL
	g_assert_true(sond_index_nodes_invalidated(fx->ctx, "x.zip//ordner/b.txt", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.zip//ordner"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip", -1, -1), ==,
			SOND_INDEX_STATUS_NONE);

	//ein Knoten ohne Zeile bleibt ohne Zeile
	g_assert_true(sond_index_nodes_invalidated(fx->ctx, "x.zip//foto.png", &error));
	g_assert_cmpint(state_of(fx, "x.zip//foto.png"), ==, 0);

	fx_free(fx);
}

static void test_hinzufuegen_entfernen(void) {
	Fx *fx = fx_new();
	GError *error = NULL;

	zip_voll(fx);

	//eine neue indizierbare Datei im vollständigen Container: PARTIAL
	g_assert_true(sond_index_nodes_added(fx->ctx, "x.zip//neu.txt", SOND_NODE_KIND_FILE, TRUE,
			&fx->src, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.zip//neu.txt"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_PARTIAL);

	//wieder weg: der Container ist wieder vollständig
	g_assert_true(sond_index_nodes_removed(fx->ctx, "x.zip//neu.txt", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.zip//neu.txt"), ==, 0);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_FULL);

	//ein ganzer Ordner weg (samt Inhalt): der Rest bleibt vollständig
	g_assert_true(sond_index_nodes_removed(fx->ctx, "x.zip//ordner", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.zip//ordner"), ==, 0);
	g_assert_cmpint(state_of(fx, "x.zip//ordner/b.txt"), ==, 0);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_FULL);

	//ein Bild im Container neu: keine Zeile, Zustand bleibt
	g_assert_true(sond_index_nodes_added(fx->ctx, "x.zip//neu.png", SOND_NODE_KIND_FILE, FALSE,
			&fx->src, &error));
	g_assert_cmpint(state_of(fx, "x.zip//neu.png"), ==, 0);
	g_assert_cmpint(state_of(fx, "x.zip"), ==, SOND_NODE_STATE_FULL);

	fx_free(fx);
}

static void test_seitenstand(void) {
	Fx *fx = fx_new();
	gchar *errmsg = NULL;

	g_assert_cmpint(sqlite3_exec(fx->ctx->db,
			"INSERT INTO pages(filename, page_nr, ocr_mode) VALUES('p.pdf', 0, 1), ('p.pdf', 1, 1)",
			NULL, NULL, &errmsg), ==, SQLITE_OK);

	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "p.pdf", -1, -1), ==,
			SOND_INDEX_STATUS_PARTIAL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "p.pdf", 0, 1), ==, SOND_INDEX_STATUS_FULL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "p.pdf", 0, 2), ==,
			SOND_INDEX_STATUS_PARTIAL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "p.pdf", 5, 6), ==, SOND_INDEX_STATUS_NONE);

	//der Seiten-Eintrag "p.pdf//" steht für alle Seiten
	g_assert_true(sond_index_nodes_set(fx->ctx, "p.pdf//", SOND_NODE_STATE_FULL, 1, -1, NULL));
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "p.pdf", 5, 6), ==, SOND_INDEX_STATUS_FULL);

	fx_free(fx);
}

//Rolle bleibt beim Ändern des Zustands erhalten
static void test_rolle(void) {
	Fx *fx = fx_new();
	gint role = -1;

	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//0", SOND_NODE_STATE_OFFEN, 0,
			SOND_NODE_ROLE_ATTACHMENT, NULL));
	g_assert_true(sond_index_nodes_set(fx->ctx, "m.eml//0", SOND_NODE_STATE_FULL, 1, -1, NULL));
	g_assert_true(sond_index_nodes_get(fx->ctx, "m.eml//0", NULL, NULL, &role));
	g_assert_cmpint(role, ==, SOND_NODE_ROLE_ATTACHMENT);

	//ensure überschreibt nichts, legt aber Fehlendes an
	g_assert_true(sond_index_nodes_ensure(fx->ctx, "m.eml//0", SOND_NODE_STATE_OFFEN, 0, 0, NULL));
	g_assert_cmpint(state_of(fx, "m.eml//0"), ==, SOND_NODE_STATE_FULL);
	g_assert_true(sond_index_nodes_ensure(fx->ctx, "m.eml//1", SOND_NODE_STATE_OFFEN, 0, 0, NULL));
	g_assert_cmpint(state_of(fx, "m.eml//1"), ==, SOND_NODE_STATE_OFFEN);

	fx_free(fx);
}

//Quelle, die nichts auflisten kann (FALSE ohne Fehler)
static gboolean liste_unbekannt(gpointer data, gchar const *path, GPtrArray *kids, GError **error) {
	(void) data; (void) path; (void) kids; (void) error;

	return FALSE;
}

//Ein Eintrag eines Containers, dessen Inhalt nicht aufgelistet werden kann: der Container
//bekommt keine Zeile und damit kein falsches FULL
static void test_unbekannter_container(void) {
	Fx *fx = fx_new();
	GError *error = NULL;
	SondNodeSource src = { liste_unbekannt, NULL };

	g_assert_true(sond_index_nodes_done(fx->ctx, "x.zip//a.pdf", 1, &src, &error));
	g_assert_no_error(error);
	g_assert_false(sond_index_nodes_get(fx->ctx, "x.zip", NULL, NULL, NULL));
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "x.zip", -1, -1), ==, SOND_INDEX_STATUS_NONE);
	fx_free(fx);
}

//Seitenbereich einer Datei, die als Ganzes nur teilweise indiziert ist
static void test_bereich_bei_teilweiser_datei(void) {
	Fx *fx = fx_new();
	GError *error = NULL;

	g_assert_true(sond_index_nodes_set(fx->ctx, "a.pdf", SOND_NODE_STATE_PARTIAL, 0, 0, &error));
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "a.pdf", -1, -1), ==, SOND_INDEX_STATUS_PARTIAL);
	g_assert_cmpint(sond_index_nodes_status(fx->ctx, "a.pdf", 0, 3), ==, SOND_INDEX_STATUS_NONE);
	fx_free(fx);
}

//Seiten einer PDF mit Anhängen löschen: die Anhänge bleiben vollständig
static void test_seiten_loeschen_mit_anhang(void) {
	Fx *fx = fx_new();
	GError *error = NULL;

	g_assert_true(sond_index_nodes_set(fx->ctx, "x.pdf", SOND_NODE_STATE_OFFEN, 0, 0, &error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "x.pdf//", SOND_NODE_STATE_OFFEN, 0, 0, &error));
	g_assert_true(sond_index_nodes_set(fx->ctx, "x.pdf//a.txt", SOND_NODE_STATE_OFFEN, 0, 1,
			&error));
	done(fx, "x.pdf", 1);
	g_assert_cmpint(state_of(fx, "x.pdf"), ==, SOND_NODE_STATE_FULL);

	g_assert_true(sond_index_nodes_pages_changed(fx->ctx, "x.pdf", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "x.pdf//"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "x.pdf//a.txt"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "x.pdf"), ==, SOND_NODE_STATE_PARTIAL);
	fx_free(fx);
}

//Die Kopie des Index-Kontexts für die Transaktion (Viewer, Pflege) erbt die Knotenquelle: wird
//eine Datei darüber als erledigt markiert, entstehen die Zeilen der Geschwister
static void test_quelle_in_transaktionskopie(void) {
	Fx *fx = fx_new();
	gchar *proj = g_dir_make_tmp("index-nodes-proj-XXXXXX", NULL);
	gchar *dir_d = g_build_filename(proj, "d", NULL);
	SondProcessFileCtx wctx = { .index_ctx = fx->ctx, .project_dir = proj };
	SondIndexCtx kopie = { 0 };
	GError *error = NULL;
	gchar const *namen[] = { "a.pdf", "b.pdf", "c.png" };

	g_assert_cmpint(g_mkdir(dir_d, 0700), ==, 0);
	for (guint i = 0; i < G_N_ELEMENTS(namen); i++) {
		gchar *datei = g_build_filename(dir_d, namen[i], NULL);

		g_assert_true(g_file_set_contents(datei, "x", 1, NULL));
		g_free(datei);
	}

	//ohne Quelle werden die Geschwister nicht erfasst
	sond_index_ctx_init_attached(&kopie, fx->ctx, fx->ctx->db);
	g_assert_true(sond_index_nodes_mark(&kopie, "d/a.pdf", 1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/b.pdf"), ==, 0);

	//mit installierter Quelle gehört sie zur Kopie
	g_assert_true(sond_index_nodes_remove(fx->ctx, "d/a.pdf", &error));
	sond_process_file_install_node_source(&wctx);
	sond_index_ctx_init_attached(&kopie, fx->ctx, fx->ctx->db);
	g_assert_true(sond_index_nodes_mark(&kopie, "d/a.pdf", 1, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/a.pdf"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(state_of(fx, "d/b.pdf"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "d/c.png"), ==, 0);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_PARTIAL);

	for (guint i = 0; i < G_N_ELEMENTS(namen); i++) {
		gchar *datei = g_build_filename(dir_d, namen[i], NULL);

		g_remove(datei);
		g_free(datei);
	}
	g_rmdir(dir_d);
	g_rmdir(proj);
	g_free(dir_d);
	g_free(proj);
	fx_free(fx);
}

//Die gemeinsamen Schritte von Pflege und Dateibaum: Einfügen, Verschieben (mit und ohne
//Ersetzen des Ziels) und Löschen eines Pfads
static void test_pfadschritte(void) {
	Fx *fx = fx_new();
	GError *error = NULL;
	gint vorher = 0;

	fx_add(fx, "d", "d/a.pdf", SOND_NODE_KIND_FILE, TRUE);
	fx_add(fx, "d", "d/b.pdf", SOND_NODE_KIND_FILE, TRUE);
	done(fx, "d/a.pdf", 1);
	done(fx, "d/b.pdf", 1);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_FULL);

	//neuer Inhalt: OFFEN, das Verzeichnis nur noch teilweise; ein Bild bekommt keine Zeile
	g_assert_true(sond_index_nodes_insert_path(fx->ctx, "d/neu.pdf", NULL, &error));
	g_assert_true(sond_index_nodes_insert_path(fx->ctx, "d/neu.png", NULL, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/neu.pdf"), ==, SOND_NODE_STATE_OFFEN);
	g_assert_cmpint(state_of(fx, "d/neu.png"), ==, 0);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_PARTIAL);

	//löschen: Zeile weg, das Verzeichnis wieder vollständig
	g_assert_true(sond_index_nodes_delete_path(fx->ctx, "d/neu.pdf", &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/neu.pdf"), ==, 0);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_FULL);

	//verschieben an einen freien Pfad
	g_assert_true(sond_index_nodes_move_path(fx->ctx, "d/a.pdf", "d/c.pdf", FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/a.pdf"), ==, 0);
	g_assert_cmpint(state_of(fx, "d/c.pdf"), ==, SOND_NODE_STATE_FULL);

	//verschieben auf einen besetzten Pfad: dessen Zeile wird ersetzt
	vorher = rows(fx);
	g_assert_true(sond_index_nodes_move_path(fx->ctx, "d/c.pdf", "d/b.pdf", TRUE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(state_of(fx, "d/c.pdf"), ==, 0);
	g_assert_cmpint(state_of(fx, "d/b.pdf"), ==, SOND_NODE_STATE_FULL);
	g_assert_cmpint(rows(fx), ==, vorher - 1);
	g_assert_cmpint(state_of(fx, "d"), ==, SOND_NODE_STATE_FULL);

	fx_free(fx);
}

void test_index_nodes_register(void) {
	g_test_add_func("/index_nodes/verzeichnis", test_verzeichnis);
	g_test_add_func("/index_nodes/verschachtelt", test_verschachtelt);
	g_test_add_func("/index_nodes/oberste_ebene", test_oberste_ebene);
	g_test_add_func("/index_nodes/container", test_container);
	g_test_add_func("/index_nodes/mail_struktur_zeile", test_mail_struktur_zeile);
	g_test_add_func("/index_nodes/abwaerts", test_abwaerts);
	g_test_add_func("/index_nodes/entwerten", test_entwerten);
	g_test_add_func("/index_nodes/hinzufuegen_entfernen", test_hinzufuegen_entfernen);
	g_test_add_func("/index_nodes/seitenstand", test_seitenstand);
	g_test_add_func("/index_nodes/rolle", test_rolle);
	g_test_add_func("/index_nodes/seiten_loeschen_mit_anhang", test_seiten_loeschen_mit_anhang);
	g_test_add_func("/index_nodes/unbekannter_container", test_unbekannter_container);
	g_test_add_func("/index_nodes/bereich_bei_teilweiser_datei", test_bereich_bei_teilweiser_datei);
	g_test_add_func("/index_nodes/quelle_in_transaktionskopie", test_quelle_in_transaktionskopie);
	g_test_add_func("/index_nodes/pfadschritte", test_pfadschritte);
}
