/*
 sond (sond_fileparts.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_fileparts.h"

#ifdef __WIN32
#include <windows.h>
#include <shellapi.h>
#endif // __WIN32

#include <glib-object.h>
#include <glib/gstdio.h>
#include <gmime/gmime.h>
#include <zip.h>
#include <mupdf/pdf.h>
#include <mupdf/fitz.h>

#include "sond_log_and_error.h"
#include "sond_pdf_helper.h"
#include "sond_gmessage_helper.h"
#include "sond_file_helper.h"
#include "sond_tmpfiles.h"
#include "sond_mime.h"
#include "sond_password.h"

//Grundlegendes Object, welches file_parts beschreibt
/*
 * parent: Objekt des Elternelements
 * 	NULL, wenn Datei in Filesystem
 * 	sfp_zip/sfp_pdf, wenn Objekt in zip-Archiv oder pdf-Datei gespeichert
 *
 * path: Pfad zum Elternelement
 */
typedef struct {
	gchar *path; //rel_path zum root-Element
	SondFilePart* parent; //NULL, wenn Datei in fs
	GPtrArray* arr_opened_files; //Kinder, wenn sfp Kinder haben kann (pdf, zip, GMessage)
	gboolean has_children;
	/* s. Doc-Kommentar an sond_file_part_get_is_attachment() (sond_fileparts.h) */
	gboolean is_attachment;
	/* s. Doc-Kommentar an SondLock (sond_fileparts.h) */
	SondLock lock_entry;
	SondLock lock_content;
	/* Platzhalter: als Leaf nach Endung angelegt, weil der Inhalt nicht lesbar
	 * war; der echte Typ steht erst nach dem Entsperren fest
	 * (sond_file_part_unlock()) */
	gboolean placeholder;
} SondFilePartPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(SondFilePart, sond_file_part, G_TYPE_OBJECT)

/* Die Klasse (Liste der geöffneten Dateien, Wurzel des Dateisystems) gibt es erst, wenn ein
 * Dateiteil angelegt wurde; g_type_class_peek() lieferte davor NULL (Absturz beim ersten Auflösen
 * eines Pfads, z. B. im Server). Die Referenz bleibt bis zum Programmende. */
static SondFilePartClass* sond_file_part_class(void) {
	static gsize klass = 0;

	if (g_once_init_enter(&klass)) {
		gsize k = (gsize) g_type_class_ref(SOND_TYPE_FILE_PART);

		g_once_init_leave(&klass, k);
	}

	return (SondFilePartClass*) klass;
}

static void sond_file_part_finalize(GObject* self) {
	SondFilePartPrivate *sfp_priv =
			sond_file_part_get_instance_private(SOND_FILE_PART(self));

	if (!sfp_priv->parent)  //ist "normale" Datei
		g_ptr_array_remove_fast(sond_file_part_class()->arr_opened_files, self);
	//falls in parent notiert, rauslöschen
	else {
		SondFilePartPrivate* sfp_parent_priv =
				sond_file_part_get_instance_private(sfp_priv->parent);

		if (sfp_parent_priv->arr_opened_files)
			g_ptr_array_remove_fast(sfp_parent_priv->arr_opened_files, self);
	}

	//array_opened_files löschen
	if (sfp_priv->arr_opened_files)
		g_ptr_array_unref(sfp_priv->arr_opened_files);

	g_free(sfp_priv->path);
	if (sfp_priv->parent)
		g_object_unref(sfp_priv->parent);

	G_OBJECT_CLASS(sond_file_part_parent_class)->finalize(self);

	return;
}

static void sond_file_part_class_init(SondFilePartClass *klass) {
	G_OBJECT_CLASS(klass)->finalize = sond_file_part_finalize;

	/* Tracking bereits geöffneter Top-Level-Dateien (parent == NULL) -
	 * analog zu arr_opened_files der Instanzen von Zip/PDF/GMessage, das in
	 * deren jeweiliger _init() belegt wird. Fehlte diese Zuweisung, liefe
	 * sond_file_part_is_open()/_do_create() für Dateien im Filesystem ins
	 * Leere (g_ptr_array_add/_remove_fast auf NULL). */
	klass->arr_opened_files = g_ptr_array_new( );

	return;
}

static void sond_file_part_init(SondFilePart* self) {

	return;
}

static SondFilePart* sond_file_part_do_create(GType sfp_type, const gchar *path,
		SondFilePart* parent) {
	SondFilePart *sfp = NULL;
	SondFilePartPrivate *sfp_priv = NULL;
	GPtrArray* arr_opened_files = NULL;

	//sonst neu machen
	sfp = g_object_new(sfp_type, NULL);
	sfp_priv = sond_file_part_get_instance_private(sfp);

	sfp_priv->path = g_strdup(path);
	if (parent)
		sfp_priv->parent = SOND_FILE_PART(g_object_ref(parent));

	//Und ggf. im Elternobekt notieren
	arr_opened_files = sond_file_part_get_arr_opened_files(parent);
	g_ptr_array_add(arr_opened_files, sfp);

	return sfp;
}

static gint sond_file_part_pdf_test_for_embedded_files(SondFilePartPDF*, GError**);
static gint sond_file_part_gmessage_test_for_multipart(SondFilePartGMessage*, GError**);

static gint sond_file_part_test_for_children(SondFilePart* sfp, GError** error) {
	gint rc = 0;

	if (SOND_IS_FILE_PART_PDF(sfp))
		rc = sond_file_part_pdf_test_for_embedded_files(SOND_FILE_PART_PDF(sfp), error);
	else if (SOND_IS_FILE_PART_ZIP(sfp)) {
		/* Das Öffnen eines ZIP-Archivs (zip_open_from_source(), libzip) parst
		 * IMMER das komplette Central Directory und ist damit selbst die
		 * teure Operation. Bei jedem bloßen ENTDECKEN einer ZIP-Datei
		 * (jedes Auflisten eines sie enthaltenden Verzeichnisses, z.B.
		 * Auf-/Zuklappen in BAUM_FS) soll das Archiv deshalb nicht geöffnet
		 * werden: has_children wird optimistisch TRUE gesetzt (leere ZIPs
		 * sind selten und harmlos, wenn sie mit einem Aufklapp-Pfeil
		 * gezeigt werden, der dann nichts enthält). Echtes Öffnen passiert
		 * erst beim tatsächlichen Bedarf (Aufklappen der ZIP-Datei selbst:
		 * sond_tvfm_item_load_zip_dir(); Anbinden). */
		sond_file_part_set_has_children(sfp, TRUE);
	}
	else if (SOND_IS_FILE_PART_GMESSAGE(sfp))
		rc = sond_file_part_gmessage_test_for_multipart(SOND_FILE_PART_GMESSAGE(sfp), error);

	if (rc)
		return -1;

	return 0;
}

SondFilePart* sond_file_part_is_open(SondFilePart* sfp, const gchar* path) {
	GPtrArray *arr_opened_files = NULL;

	if (!sfp)
		arr_opened_files = sond_file_part_class()->arr_opened_files;
	else {
		SondFilePartPrivate* sfp_priv = sond_file_part_get_instance_private(sfp);
		arr_opened_files = sfp_priv->arr_opened_files;
	}

	if (arr_opened_files)
		//suchen, ob schon geöffnet
		for (guint i = 0; i < arr_opened_files->len; i++) {
			SondFilePart *sfp_tmp = g_ptr_array_index(arr_opened_files, i);
			//bereits geöffnet
			if (g_strcmp0(sond_file_part_get_path(sfp_tmp), path) == 0) {
				return g_object_ref(sfp_tmp); //ref zurückgeben
			}
		}

	return NULL;
}

SondFilePart* sond_file_part_create_from_mime_type(gchar const* path,
		SondFilePart* sfp_parent, gchar const* mime_type) {
	SondFilePart* sfp_child = NULL;
	GType type = 0;

	g_return_val_if_fail(path, NULL);

	//NULL ist erlaubt (z.B. leere Datei ohne erkennbaren Typ) und wird wie
	//sond_file_part_create_leaf() auf application/octet-stream abgebildet
	mime_type = mime_type ? mime_type : "application/octet-stream";

	//von Mailprogrammen gesetzte Aliasse auf den Standardtyp abbilden
	if (!g_strcmp0(mime_type, "application/x-zip-compressed") ||
			!g_strcmp0(mime_type, "application/x-zip"))
		mime_type = "application/zip";
	else if (!g_strcmp0(mime_type, "application/x-pdf"))
		mime_type = "application/pdf";

	if (!g_strcmp0(mime_type, "application/pdf"))
		type = SOND_TYPE_FILE_PART_PDF;
	else if (!g_strcmp0(mime_type, "application/zip"))
		type = SOND_TYPE_FILE_PART_ZIP;
	else if (!g_strcmp0(mime_type, "message/rfc822"))
		type = SOND_TYPE_FILE_PART_GMESSAGE;
	else
		type = SOND_TYPE_FILE_PART_LEAF;

	sfp_child = sond_file_part_do_create(type, path, sfp_parent);

	//Nachbehandlung
	//häßlich, aber geht nicht in sond_file_part_..._init,
	//weil da versch. member (path, mime_type) noch nicht bekannt sind
	if (type == SOND_TYPE_FILE_PART_LEAF)
		sond_file_part_leaf_set_mime_type(SOND_FILE_PART_LEAF(sfp_child), mime_type);
	else {
		gint rc = 0;
		GError* error = NULL;

		rc = sond_file_part_test_for_children(sfp_child, &error);
		if (rc) {
			LOG_WARN("%s\n", error ? error->message : "(kein Fehler gesetzt)");
			g_clear_error(&error);
		}
	}

	return sfp_child;
}

static GBytes* sond_file_part_read_bytes_internal(SondFilePart* sfp_parent,
		gchar const* path, gssize max_len, gint const* cancel, gboolean prompt,
		GError** error);

//TRUE, wenn der Fehler von einem fehlenden oder falschen ZIP-Passwort stammt
static gboolean zip_error_is_locked(zip_error_t* ze) {
	gint code = zip_error_code_zip(ze);

	return code == ZIP_ER_NOPASSWD || code == ZIP_ER_WRONGPASSWD;
}

/* Verschlüsselte ZIP-Einträge bis zu dieser Größe werden beim Anlegen still
 * mit bekannten Passwörtern entsperrt (vollständiges Lesen, s.
 * sond_file_part_create()), größere bleiben bis zum ausdrücklichen Öffnen
 * gesperrt. */
#define SOND_UNLOCK_SILENT_MAX ((guint64) 64 << 20)

static gboolean zip_entry_info(SondFilePart* sfp_zip, gchar const* path,
		gboolean* encrypted, guint64* size);

/* Legt das SondFilePart anhand der ersten Bytes (Typerkennung) an. */
static SondFilePart* sond_file_part_create_from_data(SondFilePart* sfp_parent,
		gchar const* path, gconstpointer data, gsize len, GError** error) {
	SondFilePart* sfp = NULL;
	gchar* content_type = NULL;

	if (len > 0)
		content_type = mime_guess_content_type(data, MIN(len, (gsize) 2048),
				path, error);
	if (!content_type && len > 0) /* mime_guess_content_type hat Fehler gesetzt */
		return NULL;
	//bei leerer Datei bleibt content_type NULL - den Fallback auf
	//application/octet-stream übernimmt sond_file_part_create_from_mime_type()

	sfp = sond_file_part_create_from_mime_type(path, sfp_parent, content_type);
	g_free(content_type);

	return sfp;
}

SondFilePart* sond_file_part_create(SondFilePart* sfp_parent, const gchar* path,
		GError** error) {
	SondFilePart* sfp = NULL;
	gboolean encrypted = FALSE;
	guint64 size = 0;

	g_return_val_if_fail(path, NULL);

	sfp = sond_file_part_is_open(sfp_parent, path);
	if (sfp)
		return sfp;

	//verschlüsselter ZIP-Eintrag: mit bekannten Passwörtern still entsperren
	//(vollständig lesen, nur so ist ein ZipCrypto-Passwort bestätigt), sonst
	//ein gesperrtes Leaf nach Endung
	if (sfp_parent && zip_entry_info(sfp_parent, path, &encrypted, &size) &&
			encrypted) {
		GBytes* bytes = NULL;

		if (size <= SOND_UNLOCK_SILENT_MAX) {
			GError* error_silent = NULL;

			bytes = sond_file_part_read_bytes_internal(sfp_parent, path, -1,
					NULL, FALSE, &error_silent);
			g_clear_error(&error_silent);
		}

		if (bytes) {
			gsize len = 0;
			gconstpointer data = g_bytes_get_data(bytes, &len);

			sfp = sond_file_part_create_from_data(sfp_parent, path, data, len,
					error);
			g_bytes_unref(bytes);
			if (sfp)
				sond_file_part_set_lock_entry(sfp, SOND_LOCK_UNLOCKED);

			return sfp;
		}

		sfp = sond_file_part_create_leaf(path, sfp_parent,
				mime_from_extension(path));
		sond_file_part_set_lock_entry(sfp, SOND_LOCK_LOCKED);
		((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->placeholder = TRUE;

		return sfp;
	}

	{
		GBytes* bytes = sond_file_part_read_bytes_internal(sfp_parent, path,
				2048, NULL, FALSE, error);
		gsize len = 0;
		gconstpointer data = NULL;

		if (!bytes)
			return NULL;

		data = g_bytes_get_data(bytes, &len);
		sfp = sond_file_part_create_from_data(sfp_parent, path, data, len,
				error);
		g_bytes_unref(bytes);
	}

	return sfp;
}

/* Entsperrt ein gesperrtes Element, mit Dialog (nur im Hauptthread). Rückgabe
 * ein SondFilePart mit echtem Typ (Freigabe durch den Aufrufer): bei einem
 * verschlüsselten ZIP-Eintrag ein neues Objekt (Typerkennung am entschlüsselten
 * Inhalt), bei einer PDF mit Dokumentpasswort dasselbe Objekt mit nun
 * bekannten Anhängen. NULL: Nutzer hat abgebrochen (error ist dann
 * G_IO_ERROR_CANCELLED) oder es ist ein Fehler aufgetreten. */
SondFilePart* sond_file_part_unlock(SondFilePart* sfp, GError** error) {
	SondFilePart* result = NULL;

	g_return_val_if_fail(sfp, NULL);

	if (!sond_file_part_needs_unlock(sfp))
		return g_object_ref(sfp);

	result = g_object_ref(sfp);

	if (((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->placeholder) {
		SondFilePart* sfp_parent = sond_file_part_get_parent(sfp);
		g_autofree gchar* path = g_strdup(sond_file_part_get_path(sfp));
		GPtrArray* arr_opened = NULL;
		GBytes* bytes = NULL;
		SondFilePart* sfp_new = NULL;
		gsize len = 0;
		gconstpointer data = NULL;

		if (!sfp_parent || !SOND_IS_FILE_PART_ZIP(sfp_parent)) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nGesperrter Eintrag liegt in keinem ZIP-Archiv", __func__);
			g_object_unref(result);

			return NULL;
		}

		bytes = sond_file_part_read_bytes_internal(sfp_parent, path, -1, NULL,
				TRUE, error);
		if (!bytes) {
			g_object_unref(result);

			return NULL;
		}

		//das gesperrte Leaf aus der Liste nehmen, sonst gibt create() es zurück
		arr_opened = sond_file_part_get_arr_opened_files(sfp_parent);
		if (arr_opened)
			g_ptr_array_remove_fast(arr_opened, sfp);

		data = g_bytes_get_data(bytes, &len);
		sfp_new = sond_file_part_create_from_data(sfp_parent, path, data, len,
				error);
		g_bytes_unref(bytes);
		if (!sfp_new) {
			if (arr_opened)
				g_ptr_array_add(arr_opened, sfp);
			g_object_unref(result);

			return NULL;
		}

		sond_file_part_set_lock_entry(sfp_new, SOND_LOCK_UNLOCKED);
		g_object_unref(result);
		result = sfp_new;
	}

	//PDF mit Dokumentpasswort: Passwort holen und Anhänge neu ermitteln
	if (SOND_IS_FILE_PART_PDF(result) &&
			sond_file_part_get_lock_content(result) == SOND_LOCK_LOCKED) {
		fz_context* ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
		pdf_document* doc = NULL;
		GError* error_open = NULL;

		if (!ctx) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nfz_new_context fehlgeschlagen", __func__);
			g_object_unref(result);

			return NULL;
		}

		doc = sond_file_part_pdf_open_document(ctx, SOND_FILE_PART_PDF(result),
				TRUE, &error_open);
		if (!doc) {
			fz_drop_context(ctx);
			if (g_error_matches(error_open, g_quark_from_static_string("sond"), 1)) {
				g_clear_error(&error_open);
				g_set_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED,
						"%s\nabgebrochen", __func__);
			}
			else
				g_propagate_error(error, error_open);
			g_object_unref(result);

			return NULL;
		}
		pdf_drop_document(ctx, doc);
		fz_drop_context(ctx);

		{
			GError* error_children = NULL;

			if (sond_file_part_test_for_children(result, &error_children)) {
				LOG_WARN("%s\n%s", __func__, error_children ?
						error_children->message : "(kein Fehler gesetzt)");
				g_clear_error(&error_children);
			}
		}
	}

	return result;
}

SondFilePart* sond_file_part_create_leaf(gchar const* path,
		SondFilePart* parent, gchar const* mime_type) {
	SondFilePart* sfp = NULL;

	g_return_val_if_fail(path, NULL);

	sfp = sond_file_part_do_create(SOND_TYPE_FILE_PART_LEAF, path, parent);
	sond_file_part_leaf_set_mime_type(SOND_FILE_PART_LEAF(sfp),
			mime_type ? mime_type : "application/octet-stream");
	return sfp;
}

SondFilePart* sond_file_part_create_unread(gchar const* path,
		SondFilePart* parent, gchar const* mime_type) {
	SondFilePart* sfp = NULL;
	GType type = 0;

	g_return_val_if_fail(path, NULL);

	if (!g_strcmp0(mime_type, "application/zip"))
		type = SOND_TYPE_FILE_PART_ZIP;
	else if (!g_strcmp0(mime_type, "message/rfc822"))
		type = SOND_TYPE_FILE_PART_GMESSAGE;
	else
		return NULL;

	sfp = sond_file_part_do_create(type, path, parent);
	sond_file_part_set_has_children(sfp, TRUE);

	return sfp;
}

SondFilePart* sond_file_part_get_parent(SondFilePart *sfp) {
	SondFilePartPrivate *sfp_priv = NULL;

	if (!sfp)
		return NULL;

	sfp_priv = sond_file_part_get_instance_private(sfp);

	return sfp_priv->parent;
}

void sond_file_part_set_parent(SondFilePart *sfp, SondFilePart* parent) {
	SondFilePartPrivate *sfp_priv = NULL;

	g_return_if_fail(sfp);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	if (sond_file_part_get_arr_opened_files(sfp_priv->parent))
		g_ptr_array_remove_fast(sond_file_part_get_arr_opened_files(sfp_priv->parent), sfp);

	if (sfp_priv->parent)
			g_object_unref(sfp_priv->parent);

	if (parent)
		sfp_priv->parent = SOND_FILE_PART(g_object_ref(parent));
	else
		sfp_priv->parent = NULL;

	if (sond_file_part_get_arr_opened_files(parent))
		g_ptr_array_add(sond_file_part_get_arr_opened_files(parent), sfp);

	return;
}

gchar const* sond_file_part_get_path(SondFilePart *sfp) {
	SondFilePartPrivate *sfp_priv = NULL;

	if (!sfp)
		return NULL;

	sfp_priv = sond_file_part_get_instance_private(sfp);

	return sfp_priv->path;
}

void sond_file_part_set_path(SondFilePart *sfp, const gchar *path) {
	SondFilePartPrivate *sfp_priv = NULL;

	g_return_if_fail(sfp);
	g_return_if_fail(path);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	g_free(sfp_priv->path);
	sfp_priv->path = g_strdup(path);

	return;
}

gboolean sond_file_part_get_has_children(SondFilePart *sfp) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_val_if_fail(sfp, FALSE);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	return sfp_priv->has_children;
}

void sond_file_part_set_has_children(SondFilePart *sfp, gboolean children) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_if_fail(sfp);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	sfp_priv->has_children = children;

	return;
}

gboolean sond_file_part_get_is_attachment(SondFilePart *sfp) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_val_if_fail(sfp, FALSE);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	return sfp_priv->is_attachment;
}

void sond_file_part_set_is_attachment(SondFilePart *sfp, gboolean is_attachment) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_if_fail(sfp);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	sfp_priv->is_attachment = is_attachment;

	return;
}

SondLock sond_file_part_get_lock_entry(SondFilePart *sfp) {
	g_return_val_if_fail(sfp, SOND_LOCK_NONE);

	return ((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->lock_entry;
}

void sond_file_part_set_lock_entry(SondFilePart *sfp, SondLock lock) {
	g_return_if_fail(sfp);

	((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->lock_entry = lock;

	return;
}

SondLock sond_file_part_get_lock_content(SondFilePart *sfp) {
	g_return_val_if_fail(sfp, SOND_LOCK_NONE);

	return ((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->lock_content;
}

void sond_file_part_set_lock_content(SondFilePart *sfp, SondLock lock) {
	g_return_if_fail(sfp);

	((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->lock_content = lock;

	return;
}

gboolean sond_file_part_is_placeholder(SondFilePart *sfp) {
	g_return_val_if_fail(sfp, FALSE);

	return ((SondFilePartPrivate*) sond_file_part_get_instance_private(sfp))->placeholder;
}

gboolean sond_file_part_needs_unlock(SondFilePart *sfp) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_val_if_fail(sfp, FALSE);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	return sfp_priv->placeholder || sfp_priv->lock_entry == SOND_LOCK_LOCKED ||
			sfp_priv->lock_content == SOND_LOCK_LOCKED;
}

SondLock sond_file_part_get_lock(SondFilePart *sfp) {
	SondFilePartPrivate* sfp_priv = NULL;

	g_return_val_if_fail(sfp, SOND_LOCK_NONE);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	if (sfp_priv->lock_entry == SOND_LOCK_LOCKED ||
			sfp_priv->lock_content == SOND_LOCK_LOCKED)
		return SOND_LOCK_LOCKED;

	if (sfp_priv->lock_entry == SOND_LOCK_UNLOCKED ||
			sfp_priv->lock_content == SOND_LOCK_UNLOCKED)
		return SOND_LOCK_UNLOCKED;

	return SOND_LOCK_NONE;
}

GPtrArray* sond_file_part_get_arr_opened_files(SondFilePart* sfp) {
	GPtrArray* arr_opened_files = NULL;

	if (!sfp) //NULL = Filesystem
		arr_opened_files = sond_file_part_class()->arr_opened_files;
	else {
		SondFilePartPrivate* sfp_priv =
				sond_file_part_get_instance_private(sfp);

		arr_opened_files = sfp_priv->arr_opened_files;
	}

	//gibt NULL zurück, wenn sfp gar keine haben kann; sonst ggf. leeres Array
	return arr_opened_files;
}

gchar* sond_file_part_get_filepart(SondFilePart* sfp) {
	SondFilePart* parent = NULL;
	gchar const* path = NULL;
	gchar* prefix = NULL;
	gchar* filepart = NULL;

	g_return_val_if_fail(sfp, NULL);

	path = sond_file_part_get_path(sfp);
	parent = sond_file_part_get_parent(sfp);
	if (!parent)
		return g_strdup(path);

	prefix = sond_file_part_get_filepart(parent);
	if (!prefix)
		return g_strdup(path);

	filepart = g_strconcat(prefix, "//", path ? path : "", NULL);
	g_free(prefix);

	return filepart;
}

zip_t* sond_file_part_zip_open_archive(SondFilePartZip*,
		gboolean, zip_source_t**, GError**);
static void sond_file_part_zip_release_archive(SondFilePartZip*, zip_t*);

static GMimeObject* sond_file_part_gmessage_lookup_part_by_path(SondFilePartGMessage*,
		gchar const*, GError**);

static fz_stream* sond_file_part_pdf_lookup_embedded_file(fz_context*,
		SondFilePartPDF*, gchar const*, GError**);

typedef enum {
	ZIP_READ_OK,
	ZIP_READ_NEEDPW,  //Eintrag verlangt ein Passwort, keines angegeben
	ZIP_READ_WRONGPW, //Passwort passt nicht
	ZIP_READ_ERROR    //anderer Fehler, error ist gesetzt
} ZipReadResult;

/* Verschlüsselung und Größe eines Eintrags laut Central Directory (kein
 * Zugriff auf den Inhalt). FALSE, wenn der Eintrag nicht gefunden wird. */
static gboolean zip_entry_info(SondFilePart* sfp_zip, gchar const* path,
		gboolean* encrypted, guint64* size) {
	zip_t* archive = NULL;
	zip_stat_t zstat = { 0 };
	gboolean ok = FALSE;

	if (!sfp_zip || !SOND_IS_FILE_PART_ZIP(sfp_zip))
		return FALSE;

	archive = sond_file_part_zip_open_archive(SOND_FILE_PART_ZIP(sfp_zip),
			FALSE, NULL, NULL);
	if (!archive)
		return FALSE;

	ok = (zip_stat(archive, path, 0, &zstat) == 0);
	if (ok) {
		*encrypted = (zstat.valid & ZIP_STAT_ENCRYPTION_METHOD) &&
				zstat.encryption_method != ZIP_EM_NONE;
		*size = (zstat.valid & ZIP_STAT_SIZE) ? zstat.size : 0;
	}

	sond_file_part_zip_release_archive(SOND_FILE_PART_ZIP(sfp_zip), archive);

	return ok;
}

/* Ein Leseversuch eines ZIP-Eintrags, mit password oder ohne (NULL). Bei
 * max_len == -1 wird der ganze Eintrag gelesen (size Byte). Mit Passwort gilt
 * ein Lesefehler oder eine falsche Prüfsumme als falsches Passwort - nur so ist
 * ein ZipCrypto-Passwort (Prüfbyte nur 1 von 256) bestätigt. */
static ZipReadResult zip_read_attempt(zip_t* archive, gchar const* path,
		guint64 size, gssize max_len, gint const* cancel,
		gchar const* password, GBytes** out, GError** error) {
	zip_file_t* zf = NULL;
	guchar* data = NULL;
	zip_uint64_t done = 0;

	zf = password ? zip_fopen_encrypted(archive, path, 0, password) :
			zip_fopen(archive, path, 0);
	if (!zf) {
		if (zip_error_is_locked(zip_get_error(archive)))
			return password ? ZIP_READ_WRONGPW : ZIP_READ_NEEDPW;

		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_fopen('%s'): %s", __func__, path,
				zip_error_strerror(zip_get_error(archive)));

		return ZIP_READ_ERROR;
	}

	if (max_len == -1) {
		/* Größe steht im Archiv und kann beschädigt oder gefälscht sein:
		 * g_malloc() würde das Programm beenden */
		data = g_try_malloc(size);
		if (!data && size > 0) {
			zip_fclose(zf);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nDatei '%s' (%" G_GUINT64_FORMAT " Byte): nicht "
					"genug Speicher", __func__, path, size);

			return ZIP_READ_ERROR;
		}

		/* blockweise, damit ein Abbruch bald wirkt */
		while (done < size) {
			zip_uint64_t want = MIN(size - done, (zip_uint64_t) 4 << 20);
			zip_int64_t n = 0;

			if (cancel && g_atomic_int_get(cancel)) {
				zip_fclose(zf);
				g_free(data);
				g_set_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED,
						"%s\nabgebrochen", __func__);

				return ZIP_READ_ERROR;
			}
			n = zip_fread(zf, data + done, want);
			if (n <= 0)
				break;
			done += (zip_uint64_t) n;
		}

		{
			gint close_rc = zip_fclose(zf);

			if (done != size || (password && close_rc != 0)) {
				g_free(data);
				if (password)
					return ZIP_READ_WRONGPW;

				g_set_error(error, SOND_ERROR, 0,
						"%s\nzip_fread('%s'): unvollständig gelesen", __func__,
						path);

				return ZIP_READ_ERROR;
			}
		}

		*out = g_bytes_new_take(data, (gsize) size);

		return ZIP_READ_OK;
	}
	else {
		zip_int64_t n = 0;

		data = g_malloc((gsize) max_len);
		n = zip_fread(zf, data, (zip_uint64_t) max_len);
		zip_fclose(zf);
		if (n < 0) {
			g_free(data);
			if (password)
				return ZIP_READ_WRONGPW;

			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_fread('%s') fehlgeschlagen", __func__, path);

			return ZIP_READ_ERROR;
		}
		*out = g_bytes_new_take(data, (gsize) n);

		return ZIP_READ_OK;
	}
}

/* Ein bestätigtes Passwort merken: das erste eines Archivs wird dessen
 * Standardpasswort, ein abweichendes gehört nur zu diesem Eintrag. Der
 * Eintrag gilt danach als entsperrt. */
static void zip_commit_password(SondFilePartZip* sfp_zip, gchar const* path,
		gchar const* password) {
	g_autofree gchar* archive_fp = NULL;
	g_autofree gchar* entry_fp = NULL;
	gchar* standard = NULL;
	SondFilePart* sfp_entry = NULL;

	archive_fp = sond_file_part_get_filepart(SOND_FILE_PART(sfp_zip));
	entry_fp = g_strconcat(archive_fp, "//", path, NULL);

	standard = sond_password_get(archive_fp, SOND_PASSWORD_CONTENT);
	if (!standard)
		sond_password_set(archive_fp, SOND_PASSWORD_CONTENT, password);
	else if (g_strcmp0(standard, password))
		sond_password_set(entry_fp, SOND_PASSWORD_ENTRY, password);
	sond_password_free(standard);

	sfp_entry = sond_file_part_is_open(SOND_FILE_PART(sfp_zip), path);
	if (sfp_entry) {
		sond_file_part_set_lock_entry(sfp_entry, SOND_LOCK_UNLOCKED);
		g_object_unref(sfp_entry);
	}
}

/* Liest einen Eintrag eines ZIP-Archivs, auch einen verschlüsselten:
 * erst ohne Passwort, dann mit den bekannten (sond_password.h), dann - wenn
 * prompt gesetzt ist und gefragt werden darf (nur Hauptthread) - mit Dialog,
 * bis das Passwort passt oder der Nutzer abbricht. Ein bestätigtes Passwort
 * wird gemerkt. Fehler: SOND_ERROR_LOCKED (Passwort fehlt), G_IO_ERROR_
 * CANCELLED (Nutzer hat abgebrochen), sonst Lese-/Archivfehler. */
static GBytes* sond_file_part_zip_read_entry(SondFilePartZip* sfp_zip,
		gchar const* path, gssize max_len, gint const* cancel, gboolean prompt,
		GError** error) {
	zip_t* archive = NULL;
	zip_stat_t zstat = { 0 };
	gboolean encrypted = FALSE;
	gboolean aes = FALSE;
	guint64 size = 0;
	GBytes* bytes = NULL;
	ZipReadResult res = ZIP_READ_ERROR;
	g_autofree gchar* entry_fp = NULL;
	GPtrArray* candidates = NULL;
	gchar* pw_ok = NULL;

	archive = sond_file_part_zip_open_archive(sfp_zip, FALSE, NULL, error);
	if (!archive)
		return NULL;

	if (zip_stat(archive, path, 0, &zstat) != 0 ||
			!(zstat.valid & ZIP_STAT_SIZE)) {
		sond_file_part_zip_release_archive(sfp_zip, archive);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nDatei '%s' nicht im ZIP oder Größe unbekannt",
				__func__, path);

		return NULL;
	}
	size = zstat.size;
	encrypted = (zstat.valid & ZIP_STAT_ENCRYPTION_METHOD) &&
			zstat.encryption_method != ZIP_EM_NONE;
	aes = encrypted && zstat.encryption_method != ZIP_EM_TRAD_PKWARE;

	if (!encrypted) {
		res = zip_read_attempt(archive, path, size, max_len, cancel, NULL,
				&bytes, error);
		sond_file_part_zip_release_archive(sfp_zip, archive);
		if (res == ZIP_READ_OK)
			return bytes;

		if (res != ZIP_READ_ERROR)
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_fopen('%s') fehlgeschlagen", __func__, path);

		return NULL;
	}

	{
		g_autofree gchar* archive_fp = sond_file_part_get_filepart(
				SOND_FILE_PART(sfp_zip));

		entry_fp = g_strconcat(archive_fp, "//", path, NULL);
	}

	//bekannte Passwörter, still
	candidates = sond_password_candidates_entry(entry_fp);
	for (guint i = 0; i < candidates->len && !bytes; i++) {
		res = zip_read_attempt(archive, path, size, max_len, cancel,
				g_ptr_array_index(candidates, i), &bytes, error);
		if (res == ZIP_READ_OK)
			pw_ok = g_strdup(g_ptr_array_index(candidates, i));
		else if (res == ZIP_READ_ERROR) {
			sond_password_array_free(candidates);
			sond_file_part_zip_release_archive(sfp_zip, archive);

			return NULL;
		}
	}
	sond_password_array_free(candidates);

	//Nutzer fragen
	if (!bytes && prompt && sond_password_can_prompt()) {
		gboolean wrong = FALSE;
		g_autofree gchar* base_entry = g_path_get_basename(path);
		g_autofree gchar* base_zip = g_path_get_basename(
				sond_file_part_get_path(SOND_FILE_PART(sfp_zip)));
		g_autofree gchar* what = g_strdup_printf(
				"Passwort für den Eintrag '%s' im Archiv '%s'",
				base_entry, base_zip);

		while (!bytes) {
			gchar* pw = sond_password_prompt(what, wrong);

			if (!pw) {
				sond_file_part_zip_release_archive(sfp_zip, archive);
				g_set_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED,
						"%s\nabgebrochen", __func__);

				return NULL;
			}

			res = zip_read_attempt(archive, path, size, max_len, cancel, pw,
					&bytes, error);
			if (res == ZIP_READ_OK)
				pw_ok = pw;
			else {
				sond_password_free(pw);
				if (res == ZIP_READ_ERROR) {
					sond_file_part_zip_release_archive(sfp_zip, archive);

					return NULL;
				}
				wrong = TRUE;
			}
		}
	}

	sond_file_part_zip_release_archive(sfp_zip, archive);

	if (!bytes) {
		g_set_error(error, SOND_ERROR, SOND_ERROR_LOCKED,
				"%s\nEintrag '%s' ist passwortgeschützt", __func__, path);

		return NULL;
	}

	//bestätigt: vollständig gelesen (CRC), bei AES schon durch den Prüfwert
	if (max_len == -1 || aes)
		zip_commit_password(sfp_zip, path, pw_ok);
	sond_password_free(pw_ok);

	return bytes;
}

/* Wurzel des Dateisystems für den aufrufenden Thread (z.B. ein Server-Job mit einem temporären
 * Verzeichnis); sie geht der Wurzel der Klasse (path_root) vor und stört andere Threads nicht. */
static GPrivate thread_root_private = G_PRIVATE_INIT(g_free);

void sond_file_part_set_thread_root(gchar const *root) {
	g_private_replace(&thread_root_private, (root && *root) ? g_strdup(root) : NULL);
}

/* Voller Pfad einer Datei im Dateisystem: ist eine Wurzel gesetzt (für den Thread, sonst path_root
 * der Klasse: Dateibaum in zond), sind die Pfade root-relativ, sonst (z.B. eigenständiger Viewer)
 * stehen sie schon vollständig da. Ein absoluter Pfad (Datei außerhalb des Projekts, z.B. die
 * Quelle beim Einfügen von Seiten) bekommt das Projektverzeichnis nie davor: Projektpfade sind
 * immer relativ. */
static gchar* sond_file_part_fs_path(gchar const *path) {
	gchar const *root = g_private_get(&thread_root_private);

	if (!root)
		root = sond_file_part_class()->path_root;

	if (root && !g_path_is_absolute(path))
		return g_strconcat(root, "/", path, NULL);

	return g_strdup(path);
}

/*
 * Liest Bytes aus dem Quell-Kontext von 'path' in 'sfp_parent'.
 * sfp_parent == NULL: Filesystem
 * sfp_parent == SondFilePartZip: ZIP
 * sfp_parent == SondFilePartPDF: embedded file (MuPDF intern)
 * sfp_parent == SondFilePartGMessage: MIME-Part
 * max_len == -1: gesamten Inhalt lesen
 * max_len >  0: höchstens max_len Bytes lesen
 * Gibt GBytes* zurück, oder NULL bei Fehler.
 */
static GBytes* sond_file_part_read_bytes_internal(SondFilePart* sfp_parent,
		gchar const* path, gssize max_len, gint const* cancel, gboolean prompt,
		GError** error) {
	if (!sfp_parent) {
		/* Filesystem */
		gchar* full_path = sond_file_part_fs_path(path);

		if (max_len == -1) {
			guchar* data = NULL;
			gsize len = 0;
			gboolean ok = sond_file_get_contents_cancellable(full_path, (gchar**)&data, &len, cancel, error);
			g_free(full_path);
			if (!ok)
				return NULL;
			return g_bytes_new_take(data, len);
		} else {
			FILE* f = sond_fopen(full_path, "rb", error);
			g_free(full_path);
			if (!f)
				return NULL;
			guchar* buf = g_malloc((gsize)max_len);
			gssize n = (gssize) fread(buf, 1, (gsize)max_len, f);
			fclose(f);
			if (n <= 0) {
				g_free(buf);
				return g_bytes_new(NULL, 0);
			}
			return g_bytes_new_take(buf, (gsize)n);
		}
	}
	else if (SOND_IS_FILE_PART_ZIP(sfp_parent)) {
		/* ZIP, ggf. mit Passwort */
		return sond_file_part_zip_read_entry(SOND_FILE_PART_ZIP(sfp_parent),
				path, max_len, cancel, prompt, error);
	}
	else if (SOND_IS_FILE_PART_PDF(sfp_parent)) {
		/* PDF embedded file: MuPDF */
		fz_context* ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
		if (!ctx) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nfz_new_context fehlgeschlagen", __func__);
			return NULL;
		}
		fz_stream* stream = sond_file_part_pdf_lookup_embedded_file(
				ctx, SOND_FILE_PART_PDF(sfp_parent), path, error);
		if (!stream) {
			fz_drop_context(ctx);
			return NULL;
		}
		GBytes* result = NULL;
		if (max_len == -1) {
			fz_buffer* buf = NULL;
			fz_try(ctx)
				buf = fz_read_all(ctx, stream, 0);
			fz_always(ctx)
				fz_drop_stream(ctx, stream);
			fz_catch(ctx) {
				g_set_error(error, g_quark_from_static_string("mupdf"),
						fz_caught(ctx), "%s\n%s", __func__, fz_caught_message(ctx));
				fz_drop_context(ctx);
				return NULL;
			}
			result = g_bytes_new(buf->data, buf->len);
			fz_drop_buffer(ctx, buf);
		} else {
			guchar* buf = g_malloc((gsize)max_len);
			gssize n = -1;
			fz_try(ctx)
				n = (gssize) fz_read(ctx, stream, buf, (gsize)max_len);
			fz_always(ctx)
				fz_drop_stream(ctx, stream);
			fz_catch(ctx) {
				g_free(buf);
				g_set_error(error, g_quark_from_static_string("mupdf"),
						fz_caught(ctx), "%s\n%s", __func__, fz_caught_message(ctx));
				fz_drop_context(ctx);
				return NULL;
			}
			result = (n > 0) ? g_bytes_new_take(buf, (gsize)n) :
					(g_free(buf), g_bytes_new(NULL, 0));
		}
		fz_drop_context(ctx);
		return result;
	}
	else if (SOND_IS_FILE_PART_GMESSAGE(sfp_parent)) {
		/* GMessage: Part über GMimeObject lesen */
		GMimeObject* object = sond_file_part_gmessage_lookup_part_by_path(
				SOND_FILE_PART_GMESSAGE(sfp_parent), path, error);
		if (!object)
			return NULL;

		GBytes* result = NULL;
		GMimeStream* mem_stream = NULL;
		gssize length = 0;

		if (GMIME_IS_MESSAGE_PART(object)) {
			GMimeObject* part =
					GMIME_OBJECT(g_mime_message_part_get_message(GMIME_MESSAGE_PART(object)));
			if (!part) {
				g_object_unref(object);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nGMimeMessagePart hat keine Nachricht", __func__);
				return NULL;
			}
			mem_stream = g_mime_stream_mem_new();
			length = g_mime_object_write_to_stream(part, NULL, mem_stream);
		}
		else if (GMIME_IS_PART(object)) {
			GMimeDataWrapper* wrapper = g_mime_part_get_content(GMIME_PART(object));
			if (!wrapper) {
				g_object_unref(object);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nGMimePart hat keinen Content", __func__);
				return NULL;
			}

			mem_stream = g_mime_stream_mem_new();
			length = g_mime_data_wrapper_write_to_stream(wrapper, mem_stream);
		}
		else {
			g_object_unref(object);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nGMimeObject ist kein zulässiger MimePart", __func__);
			return NULL;
		}

		if (length < 0) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\n%s nicht lesbar", __func__,
					GMIME_IS_MESSAGE_PART(object) ? "GMimeMessagePart" : "GMimePart");
			g_object_unref(object);
			g_object_unref(mem_stream);

			return NULL;
		}

		GByteArray* ba = g_mime_stream_mem_get_byte_array(GMIME_STREAM_MEM(mem_stream));
		gsize result_len = (max_len == -1) ? ba->len : MIN((gsize)max_len, ba->len);
		result = g_bytes_new(ba->data, result_len);
		g_object_unref(mem_stream);

		g_object_unref(object);
		return result;
	}

	g_set_error(error, SOND_ERROR, 0,
			"%s\nUnbekannter Parent-Typ", __func__);
	return NULL;
}

SondFilePart* sond_file_part_from_filepart(gchar const* filepart, GError** error) {
	g_autoptr(SondFilePart) sfp = NULL;
	gchar** v_string = NULL;
	gint zaehler = 0;

	if (!filepart) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"%s\nfilepart ist NULL", __func__);
		return NULL;
	}

	v_string = g_strsplit(filepart, "//", -1);

	while (v_string[zaehler]) {
		SondFilePart* sfp_child = NULL;

		sfp_child = sond_file_part_create(sfp, v_string[zaehler], error);
		if (!sfp_child) {
			g_strfreev(v_string);

			return NULL;
		}

		//Das nächste Segment liegt IN diesem Element: ein gesperrtes (PDF mit
		//Passwort, verschlüsselter ZIP-Eintrag) zuerst entsperren - Dialog im
		//Hauptthread, sonst Fehler
		if (v_string[zaehler + 1] && sond_file_part_needs_unlock(sfp_child)) {
			SondFilePart* sfp_unlocked = sond_file_part_unlock(sfp_child, error);

			g_object_unref(sfp_child);
			sfp_child = sfp_unlocked;
			if (!sfp_child) {
				g_strfreev(v_string);

				return NULL;
			}
		}

		if (sfp)
			g_object_unref(sfp);
		sfp = sfp_child;
		zaehler++;
	}
	g_strfreev(v_string);

	return (sfp) ? g_object_ref(sfp) : NULL;
}

/* Wie sond_file_part_from_filepart() - baut dieselbe verschachtelte
 * Eltern-Kind-Kette (ein SondFilePart pro "//"-Segment, gebraucht z.B. für
 * eine Anbindung INNERHALB eines Containers wie "archiv.zip//eintrag.pdf",
 * damit sond_file_part_get_bytes() den Eintrag später über die
 * Eltern-Kette korrekt extrahieren kann) - aber ganz ohne Dateizugriff:
 * pro Segment sond_file_part_create_leaf() mit rein endungsbasiertem
 * MIME-Typ (mime_from_extension()) statt sond_file_part_create(), das
 * für jedes Segment tatsächlich die ersten 2048 Bytes liest (SeaDrive-
 * Hydrierung). Nur für den Indizierungs-Sammelpfad gedacht
 * (zond_treeview_get_selected_fileparts_foreach(), zond_treeview.c) -
 * an allen anderen Aufrufstellen von sond_file_part_from_filepart() wird
 * die Datei ohnehin gleich darauf geöffnet (Viewer/PDF-Stapelfunktionen),
 * dort bleibt die echte Inhaltserkennung sinnvoll und unangetastet. */
SondFilePart* sond_file_part_from_filepart_leaf(gchar const* filepart,
		GError** error) {
	g_autoptr(SondFilePart) sfp = NULL;
	gchar** v_string = NULL;
	gint zaehler = 0;

	if (!filepart) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"%s\nfilepart ist NULL", __func__);
		return NULL;
	}

	v_string = g_strsplit(filepart, "//", -1);

	while (v_string[zaehler]) {
		/* Wie sond_file_part_create(): erst nachsehen, ob dieser Pfad
		 * unter diesem Elternteil (bzw. global, wenn sfp NULL ist)
		 * schon offen ist, statt blind ein neues Objekt anzulegen -
		 * sonst würden zwei Anbindungen auf dieselbe Datei zwei
		 * verschiedene SondFilePart-Objekte erzeugen und die
		 * Identitäts-basierte Vereinigung ihrer Seitenbereiche
		 * (zond_treeview_get_selected_fileparts_foreach(),
		 * zond_treeview.c) sowie das Interning im Rest des Programms
		 * unterlaufen. */
		SondFilePart* sfp_child = sond_file_part_is_open(sfp, v_string[zaehler]);

		if (!sfp_child)
			sfp_child = sond_file_part_create_leaf(v_string[zaehler], sfp,
					mime_from_extension(v_string[zaehler]));

		if (sfp)
			g_object_unref(sfp);
		sfp = sfp_child;
		zaehler++;
	}
	g_strfreev(v_string);

	return (sfp) ? g_object_ref(sfp) : NULL;
}

GBytes* sond_file_part_get_bytes_cancellable(SondFilePart* sfp,
		gint const* cancel, GError** error) {
	g_return_val_if_fail(sfp, NULL);

	return sond_file_part_read_bytes_internal(
			sond_file_part_get_parent(sfp),
			sond_file_part_get_path(sfp),
			-1, cancel, TRUE, error);
}

GBytes* sond_file_part_get_bytes(SondFilePart* sfp, GError** error) {
	return sond_file_part_get_bytes_cancellable(sfp, NULL, error);
}

static gboolean
save_bytes_longpath(GBytes* bytes, const gchar *filename, GError **error)
{
    FILE *file = NULL;
    gconstpointer data = NULL;
    gsize len = 0;

    file = sond_fopen(filename, "wb", error);
    if (!file)
        return FALSE;

    data = g_bytes_get_data(bytes, &len);
    if (len > 0 && fwrite(data, 1, len, file) != len) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "%s\nfwrite fehlgeschlagen", __func__);
        fclose(file);
        return FALSE;
    }

    fclose(file);
    return TRUE;
}

//Hat der Name eine übliche Endung (Punkt nicht am Anfang, höchstens 8 Zeichen)?
static gboolean tmp_name_has_extension(gchar const *name) {
	gchar const *dot = strrchr(name, '.');

	if (!dot || dot == name || !dot[1] || strlen(dot + 1) > 8)
		return FALSE;

	for (gchar const *c = dot + 1; *c; c++)
		if (!g_ascii_isalnum(*c))
			return FALSE;

	return TRUE;
}

gchar* sond_file_part_write_to_tmp_file(SondFilePart* sfp, gboolean read_only,
		GError **error) {
	gchar *name = NULL;
	gchar *filename = NULL;
	GBytes *bytes = NULL;
	gchar const *path = NULL;
	gchar const *base = NULL;

	g_return_val_if_fail(sfp, NULL);

	bytes = sond_file_part_get_bytes(sfp, error);
	if (!bytes)
		return NULL;

	//Name: letzte Komponente der Adresse im Container, ohne Endung ergänzt
	//aus dem MIME-Typ (Mimeparts und Anhänge heißen oft nur "0" oder "bild")
	path = sond_file_part_get_path(sfp);
	base = path ? strrchr(path, '/') : NULL;
	base = base ? base + 1 : path;
	name = (base && *base) ? g_strdup(base) : g_strdup("datei");

	if (!tmp_name_has_extension(name)) {
		gsize len = 0;
		gconstpointer data = g_bytes_get_data(bytes, &len);
		gchar* mime = mime_guess_content_type((const guchar*)data,
				MIN(len, (gsize)2048), path, error);
		gchar const* ext = NULL;

		if (!mime) {
			g_bytes_unref(bytes);
			g_free(name);
			return NULL;
		}
		ext = mime_to_extension(mime);
		g_free(mime);
		if (ext) {
			gchar* name_ext = g_strconcat(name, ext, NULL);

			g_free(name);
			name = name_ext;
		}
	}

	filename = sond_tmp_new_path(name, error);
	g_free(name);
	if (!filename) {
		g_bytes_unref(bytes);
		return NULL;
	}

	if (!save_bytes_longpath(bytes, filename, error)) {
		sond_tmp_remove(filename, NULL);
		g_bytes_unref(bytes);
		g_free(filename);
		return NULL;
	}
	g_bytes_unref(bytes);

	if (read_only) {
		GError *error_ro = NULL;

		if (!sond_set_readonly(filename, TRUE, &error_ro)) {
			LOG_WARN("Schreibschutz für '%s' nicht gesetzt: %s", filename,
					error_ro ? error_ro->message : "?");
			g_clear_error(&error_ro);
		}
	}

	return filename;
}

static fz_buffer* sond_file_part_pdf_mod_emb_file(SondFilePartPDF*, fz_context*,
		gchar const*, fz_buffer*, GError**);

static GBytes* sond_file_part_zip_mod_zip_file(SondFilePartZip*,
		gchar const*, GBytes*, GError**);

static GBytes* sond_file_part_gmessage_mod_part(SondFilePartGMessage*,
		gchar const*, GBytes*, GError**);

gint sond_file_part_delete(SondFilePart* sfp, GError** error) {
	SondFilePart* sfp_parent = NULL;

	g_return_val_if_fail(sfp, -1);

	sfp_parent = sond_file_part_get_parent(sfp);

	if (!sfp_parent) { //Datei im Filesystem
		gboolean res = FALSE;
		gchar* path = NULL;
		SondFilePartPrivate* sfp_priv = sond_file_part_get_instance_private(sfp);

		path = sond_file_part_fs_path(sfp_priv->path);
		res = sond_remove(path, error);
		g_free(path);
		if (!res)
			return -1;
	}
	else {
		gint rc = 0;
		GBytes* bytes_out = NULL;

		if (SOND_IS_FILE_PART_ZIP(sfp_parent))
			bytes_out = sond_file_part_zip_mod_zip_file(SOND_FILE_PART_ZIP(sfp_parent),
					sond_file_part_get_path(sfp), NULL, error);
		else if (SOND_IS_FILE_PART_PDF(sfp_parent)) {
			/* PDF braucht ctx und fz_buffer */
			fz_context* ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
			if (!ctx) {
				g_set_error(error, SOND_ERROR, 0,
						"%s\nfz_new_context fehlgeschlagen", __func__);
				return -1;
			}
			fz_buffer* buf_pdf = sond_file_part_pdf_mod_emb_file(
					SOND_FILE_PART_PDF(sfp_parent), ctx,
					sond_file_part_get_path(sfp), NULL, error);
			if (buf_pdf) {
				bytes_out = g_bytes_new(buf_pdf->data, buf_pdf->len);
				fz_drop_buffer(ctx, buf_pdf);
			}
			fz_drop_context(ctx);
		}
		else if (SOND_IS_FILE_PART_GMESSAGE(sfp_parent))
			bytes_out = sond_file_part_gmessage_mod_part(SOND_FILE_PART_GMESSAGE(sfp_parent),
					sond_file_part_get_path(sfp), NULL, error);

		if (!bytes_out)
			return -1;

		rc = sond_file_part_replace(sfp_parent, bytes_out, error);
		g_bytes_unref(bytes_out);
		if (rc)
			return -1;

		//has_children wurde bereits von zip_mod_zip_file()/pdf_mod_emb_file()/
		//gmessage_mod_part() direkt aus dem beim Löschen ohnehin schon
		//offenen/geänderten Archiv bzw. Dokument aktualisiert - ein erneutes
		//komplettes Öffnen per test_for_children() ist dafür nicht mehr nötig.
	}

	return 0;
}

/**
 *	setzt bytes als neuen Inhalt von sfp in dessen parent
 */
gint sond_file_part_replace(SondFilePart* sfp, GBytes* bytes, GError** error) {
	SondFilePart* sfp_parent = NULL;

	g_return_val_if_fail(sfp, -1);
	g_return_val_if_fail(bytes, -1);

	sfp_parent = sond_file_part_get_parent(sfp);

	if (!sfp_parent) { //Datei im Filesystem
		gchar* filename = NULL;
		gchar* filename_tmp = NULL;
		gboolean suc = FALSE;

		filename = sond_file_part_fs_path(sond_file_part_get_path(sfp));

		/* Erst in eine temporäre Datei im selben Verzeichnis schreiben (garantiert
		 * dasselbe Volume für den abschließenden rename) und die Originaldatei
		 * erst danach löschen - sonst geht ihr Inhalt verloren, falls das
		 * Schreiben der neuen Daten fehlschlägt (volle Platte, Rechte, ...).
		 * sond_rename() überschreibt unter Windows kein existierendes Ziel
		 * (MoveFileW ohne MOVEFILE_REPLACE_EXISTING), daher muss die
		 * Originaldatei vor dem rename weg sein - das Restrisiko beschränkt
		 * sich damit auf das kurze Fenster zwischen dem delete und dem reinen
		 * Metadaten-rename. */
		filename_tmp = g_strdup_printf("%s.tmp%d", filename,
				g_random_int_range(10000, 99999));

		suc = save_bytes_longpath(bytes, filename_tmp, error);
		if (!suc) {
			g_free(filename_tmp);
			g_free(filename);
			return -1;
		}

		if (!sond_remove(filename, error)) {
			GError* error_rem = NULL;

			if (!sond_remove(filename_tmp, &error_rem)) {
				LOG_WARN("Temp-Datei '%s' konnte nicht gelöscht werden:\n%s",
						filename_tmp, error_rem ? error_rem->message : "(kein Fehler gesetzt)");
				g_clear_error(&error_rem);
			}
			g_free(filename_tmp);
			g_free(filename);
			return -1;
		}

		suc = sond_rename(filename_tmp, filename, error);
		if (!suc) {
			g_prefix_error(error,
					"Originaldatei bereits gelöscht - neuer Inhalt liegt "
					"stattdessen unter '%s' vor:\n", filename_tmp);
			g_free(filename_tmp);
			g_free(filename);
			return -1;
		}

		g_free(filename_tmp);
		g_free(filename);
	}
	else {
		gint rc = 0;
		GBytes* bytes_out = NULL;

		if (SOND_IS_FILE_PART_PDF(sfp_parent)) {
			/* PDF-Grenze: GBytes → fz_buffer → mod → fz_buffer → GBytes */
			fz_context* ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
			if (!ctx) {
				g_set_error(error, SOND_ERROR, 0,
						"%s\nfz_new_context fehlgeschlagen", __func__);
				return -1;
			}
			gsize len = 0;
			gconstpointer data = g_bytes_get_data(bytes, &len);
			fz_buffer* buf_in = NULL;
			fz_try(ctx)
				buf_in = fz_new_buffer_from_copied_data(ctx, data, len);
			fz_catch(ctx) {
				fz_drop_context(ctx);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nfz_new_buffer_from_copied_data fehlgeschlagen", __func__);
				return -1;
			}
			fz_buffer* buf_out = sond_file_part_pdf_mod_emb_file(
					SOND_FILE_PART_PDF(sfp_parent), ctx,
					sond_file_part_get_path(sfp), buf_in, error);
			fz_drop_buffer(ctx, buf_in);
			if (buf_out) {
				bytes_out = g_bytes_new(buf_out->data, buf_out->len);
				fz_drop_buffer(ctx, buf_out);
			}
			fz_drop_context(ctx);
		}
		else if (SOND_IS_FILE_PART_ZIP(sfp_parent))
			bytes_out = sond_file_part_zip_mod_zip_file(SOND_FILE_PART_ZIP(sfp_parent),
					sond_file_part_get_path(sfp), bytes, error);
		else if (SOND_IS_FILE_PART_GMESSAGE(sfp_parent))
			bytes_out = sond_file_part_gmessage_mod_part(SOND_FILE_PART_GMESSAGE(sfp_parent),
					sond_file_part_get_path(sfp), bytes, error);

		if (!bytes_out)
			return -1;

		rc = sond_file_part_replace(sfp_parent, bytes_out, error);
		g_bytes_unref(bytes_out);
		if (rc)
			return -1;
	}

	return 0;
}

static gint sond_file_part_pdf_rename_embedded_file(SondFilePartPDF*,
		gchar const*, gchar const*, GError**);

static gint sond_file_part_zip_rename_file(SondFilePartZip*,
		gchar const*, gchar const*, GError**);

static gint sond_file_part_gmessage_rename_file(SondFilePartGMessage*,
		gchar const*, gchar const*, GError**);

gint sond_file_part_rename(SondFilePart* sfp, gchar const* path_new,
		gchar const* base_new, GError** error) {
	SondFilePartPrivate* sfp_priv = NULL;
	gint rc = 0;

	g_return_val_if_fail(sfp, -1);

	sfp_priv = sond_file_part_get_instance_private(sfp);

	if (!sfp_priv->parent) {//sfp ist im fs gespeichert
		/* sfp_priv->path und path_new sind root-relative Pfade (s. Kommentar
		 * bei SondFilePartPrivate.path) - anders als bei den übrigen
		 * Dateisystem-Zugriffen in dieser Datei (delete/insert/zip/pdf/
		 * gmessage) fehlte hier bislang das Voranstellen von path_root. Ohne
		 * das "funktioniert" es nur, solange das Arbeitsverzeichnis zufällig
		 * mit path_root übereinstimmt (von sond_treeviewfm_set_root() per
		 * g_chdir() so gehalten) - und es unterläuft unter Windows den an
		 * anderer Stelle in dieser Datei extra vorgesehenen
		 * Long-Path-Support, der einen absoluten Pfad voraussetzt. */
		gchar* full_old = sond_file_part_fs_path(sfp_priv->path);
		gchar* full_new = sond_file_part_fs_path(path_new);

		//sond_rename() überschreibt ein vorhandenes Ziel: hier nie
		if (sond_rename_target_taken(full_old, full_new)) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"\"%s\" existiert bereits", path_new);
			rc = -1;
		}
		else if (!sond_rename(full_old, full_new, error))
			rc = -1;

		g_free(full_old);
		g_free(full_new);
	}
	else if (SOND_IS_FILE_PART_PDF(sfp_priv->parent))
		rc = sond_file_part_pdf_rename_embedded_file(SOND_FILE_PART_PDF(sfp_priv->parent),
				sfp_priv->path, path_new, error);
	else if (SOND_IS_FILE_PART_ZIP(sfp_priv->parent))
		rc = sond_file_part_zip_rename_file(SOND_FILE_PART_ZIP(sfp_priv->parent),
				sfp_priv->path, path_new, error);
	else if (SOND_IS_FILE_PART_GMESSAGE(sfp_priv->parent))
		rc = sond_file_part_gmessage_rename_file(SOND_FILE_PART_GMESSAGE(sfp_priv->parent),
				sfp_priv->path, base_new, error);
	else {
		g_set_error(error, g_quark_from_static_string("sond"), 0,
				"Derzeit nicht implementiert");

		rc = -1;
	}

	if (rc)
		return -1;

	//bei E-Mail nicht - da wird ja nur der Anzeigename geändert
	if (!SOND_IS_FILE_PART_GMESSAGE(sfp_priv->parent)) {
		g_free(sfp_priv->path);
		/* PDF: Adresse ist der (kodierte) Schlüssel, der beim Schreiben an
		 * den neuen Dateinamen angeglichen wurde */
		sfp_priv->path = SOND_IS_FILE_PART_PDF(sfp_priv->parent) ?
				pdf_emb_escape(path_new) : g_strdup(path_new);
	}
	
	return 0;
}

static gchar const* sond_file_part_get_mime_type(SondFilePart* sfp) {
	if (SOND_IS_FILE_PART_LEAF(sfp))
		return sond_file_part_leaf_get_mime_type(SOND_FILE_PART_LEAF(sfp));
	else if (SOND_IS_FILE_PART_PDF(sfp))
		return "application/pdf";
	else if (SOND_IS_FILE_PART_ZIP(sfp))
		return "application/zip";
	else if (SOND_IS_FILE_PART_GMESSAGE(sfp))
		return "message/rfc822";

	return "application/octet-stream";
}

static gint sond_file_part_pdf_insert_embedded_file(SondFilePartPDF*,
		fz_context*, fz_buffer*, gchar const*, gchar const*, GError**);
static gint sond_file_part_zip_insert_zip_file(SondFilePartZip*,
		GBytes*, gchar const*, GError**);

static gint sond_file_part_insert(SondFilePart* sfp, GBytes* bytes,
		gchar const* filename, gchar const* mime_type, GError** error) {
	if (!sfp) { //Datei im Filesystem
		gchar* path = NULL;

		path = sond_file_part_fs_path(filename);

		if (sond_exists(path)) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"%s\nDatei existiert", __func__);
			g_free(path);
			return -1;
		}

		gboolean suc = save_bytes_longpath(bytes, path, error);
		g_free(path);
		if (!suc)
			return -1;
	}
	else {
		gint rc = 0;

		if (SOND_IS_FILE_PART_PDF(sfp)) {
			/* PDF-Grenze: GBytes → fz_buffer */
			fz_context* ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
			if (!ctx) {
				g_set_error(error, SOND_ERROR, 0,
						"%s\nfz_new_context fehlgeschlagen", __func__);
				return -1;
			}
			gsize len = 0;
			gconstpointer data = g_bytes_get_data(bytes, &len);
			fz_buffer* buf = NULL;
			fz_try(ctx)
				buf = fz_new_buffer_from_copied_data(ctx, data, len);
			fz_catch(ctx) {
				fz_drop_context(ctx);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nfz_new_buffer_from_copied_data fehlgeschlagen", __func__);
				return -1;
			}
			rc = sond_file_part_pdf_insert_embedded_file(SOND_FILE_PART_PDF(sfp),
					ctx, buf, filename, mime_type, error);
			fz_drop_buffer(ctx, buf);
			fz_drop_context(ctx);
		}
		else if (SOND_IS_FILE_PART_ZIP(sfp))
			rc = sond_file_part_zip_insert_zip_file(SOND_FILE_PART_ZIP(sfp),
					bytes, filename, error);
		else if (SOND_IS_FILE_PART_GMESSAGE(sfp)) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nEinfügen in E-Mail noch nicht unterstützt", __func__);
			return -1;
		}

		if (rc)
			return -1;
	}

	return 0;
}

gint sond_file_part_copy(SondFilePart* sfp_src,
		SondFilePart* sfp_dst, gchar const* path, GError** error) {
	GBytes* bytes = NULL;
	gint rc = 0;

	g_return_val_if_fail(path, -1);

	bytes = sond_file_part_get_bytes(sfp_src, error);
	if (!bytes)
		return -1;

	rc = sond_file_part_insert(sfp_dst, bytes, path,
			sond_file_part_get_mime_type(sfp_src), error);
	g_bytes_unref(bytes);
	if (rc)
		return -1;

	return 0;
}

/*
 * ZIPs
 */
typedef struct {
	/* Verzeichnis-Index des Archivs, s. Doc-Kommentar an
	 * sond_file_part_zip_list_dir() (sond_fileparts.h). Key: Prefix ohne
	 * '/' ("" = Wurzel), Value: GPtrArray<SondZipDirEntry*>. NULL = noch
	 * nicht aufgebaut (lazy) oder invalidiert. */
	GHashTable* dir_index;
	/* Gecachter, read-only Archiv-Handle für den (häufigsten) Fall "Archiv
	 * ist eine normale Datei im Filesystem, nicht verschachtelt" (s.
	 * sond_file_part_zip_open_archive()). Der Cache erspart, bei jedem
	 * einzelnen Lesezugriff (insbes. dem MIME-Sniffing beim Anbinden,
	 * sond_file_part_create() -> sond_file_part_read_bytes_internal()) das
	 * komplette Archiv zu öffnen und dessen Central Directory neu zu parsen
	 * - bei ZIPs mit vielen Einträgen (und erst recht auf SeaDrive) spürbar.
	 * NULL = noch nicht geöffnet oder invalidiert. Analog zu dir_index: lazy
	 * aufgebaut, in sond_file_part_zip_invalidate_dir_index() (bei jeder
	 * Archiv-Änderung) und in sond_file_part_zip_finalize() geschlossen. */
	zip_t* cached_archive;
} SondFilePartZipPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(SondFilePartZip, sond_file_part_zip, SOND_TYPE_FILE_PART)

static void sond_zip_dir_entry_free(gpointer p) {
	SondZipDirEntry* e = (SondZipDirEntry*) p;
	g_free(e->path);
	g_free(e);
}

/* Invalidiert den ggf. gecachten Verzeichnis-Index UND den gecachten
 * read-only Archiv-Handle (s. Doc-Kommentar an cached_archive in
 * SondFilePartZipPrivate) - bei jeder Änderung am Archivinhalt aufzurufen
 * (s. sond_file_part_zip_mod_zip_file(), sond_file_part_zip_rename_file(),
 * sond_file_part_zip_insert_zip_file()). */
static void sond_file_part_zip_invalidate_dir_index(SondFilePartZip* sfp_zip) {
	SondFilePartZipPrivate* priv =
			sond_file_part_zip_get_instance_private(sfp_zip);

	if (priv->dir_index) {
		g_hash_table_destroy(priv->dir_index);
		priv->dir_index = NULL;
	}

	if (priv->cached_archive) {
		zip_discard(priv->cached_archive);
		priv->cached_archive = NULL;
	}

	return;
}

/* Gibt einen von sond_file_part_zip_open_archive() gelieferten Archiv-
 * Handle wieder frei - Gegenstück zum bisherigen direkten zip_discard()
 * an den Aufrufstellen. Ist archive der gecachte Handle (s.
 * cached_archive), bleibt er geöffnet (wird erst bei Archiv-Änderung oder
 * beim Zerstören des Objekts geschlossen); sonst (verschachteltes Archiv,
 * writeable-Fall) wird wie bisher sofort verworfen. */
static void sond_file_part_zip_release_archive(SondFilePartZip* sfp_zip,
		zip_t* archive) {
	SondFilePartZipPrivate* priv =
			sond_file_part_zip_get_instance_private(sfp_zip);

	if (archive != priv->cached_archive)
		zip_discard(archive);

	return;
}

/* Schließt den gecachten Archiv-Handle (offene Datei) einer ZIP; der
 * Verzeichnis-Index bleibt. Der nächste Lesezugriff öffnet neu. */
static void sond_file_part_zip_release_handle(SondFilePartZip* sfp_zip) {
	SondFilePartZipPrivate* priv =
			sond_file_part_zip_get_instance_private(sfp_zip);

	if (priv->cached_archive) {
		zip_discard(priv->cached_archive);
		priv->cached_archive = NULL;
	}

	return;
}

void sond_file_part_release_handles(gchar const* path, gboolean is_dir) {
	GPtrArray* arr_opened_files = sond_file_part_class()->arr_opened_files;
	gsize len = 0;

	g_return_if_fail(path);

	if (!arr_opened_files)
		return;

	len = strlen(path);
	for (guint i = 0; i < arr_opened_files->len; i++) {
		SondFilePart* sfp = g_ptr_array_index(arr_opened_files, i);
		gchar const* sfp_path = NULL;
		gboolean match = FALSE;

		if (!SOND_IS_FILE_PART_ZIP(sfp))
			continue;

		sfp_path = sond_file_part_get_path(sfp);
		if (!sfp_path)
			continue;

		//eine ZIP-Zeile im Dateibaum ist ein "Verzeichnis", deshalb zählt auch der Pfad selbst
		match = !g_strcmp0(sfp_path, path);
		if (is_dir && !match)
			match = (len == 0) || (g_str_has_prefix(sfp_path, path) &&
					sfp_path[len] == '/');

		if (match)
			sond_file_part_zip_release_handle(SOND_FILE_PART_ZIP(sfp));
	}

	return;
}

gboolean sond_file_part_zip_entry_is_encrypted(SondFilePart *sfp_zip,
		gchar const *path) {
	gboolean encrypted = FALSE;
	guint64 size = 0;

	g_return_val_if_fail(sfp_zip, FALSE);
	g_return_val_if_fail(path, FALSE);

	return zip_entry_info(sfp_zip, path, &encrypted, &size) && encrypted;
}

GPtrArray* sond_file_part_zip_locked_entries(SondFilePart *sfp_zip,
		gchar const *prefix) {
	GPtrArray *arr = g_ptr_array_new_with_free_func(g_free);
	zip_t *archive = NULL;
	zip_int64_t num_entries = 0;
	g_autofree gchar *prefix_slash = NULL;

	g_return_val_if_fail(sfp_zip, arr);

	if (!SOND_IS_FILE_PART_ZIP(sfp_zip))
		return arr;

	archive = sond_file_part_zip_open_archive(SOND_FILE_PART_ZIP(sfp_zip),
			FALSE, NULL, NULL);
	if (!archive)
		return arr;

	if (prefix)
		prefix_slash = g_strconcat(prefix, "/", NULL);

	num_entries = zip_get_num_entries(archive, 0);
	for (zip_int64_t i = 0; i < num_entries; i++) {
		gchar const *name = zip_get_name(archive, (zip_uint64_t) i,
				ZIP_FL_ENC_UTF_8);
		zip_stat_t zstat = { 0 };

		if (!name || !*name || name[strlen(name) - 1] == '/')
			continue;
		if (prefix_slash && !g_str_has_prefix(name, prefix_slash))
			continue;

		if (zip_stat_index(archive, (zip_uint64_t) i, 0, &zstat) == 0 &&
				(zstat.valid & ZIP_STAT_ENCRYPTION_METHOD) &&
				zstat.encryption_method != ZIP_EM_NONE)
			g_ptr_array_add(arr, g_strdup(name));
	}

	sond_file_part_zip_release_archive(SOND_FILE_PART_ZIP(sfp_zip), archive);

	return arr;
}

gboolean sond_file_part_zip_probe_entry(SondFilePart *sfp_zip,
		gchar const *path, GError **error) {
	GBytes *bytes = NULL;
	GError *error_silent = NULL;
	gboolean encrypted = FALSE;
	guint64 size = 0;

	g_return_val_if_fail(sfp_zip, FALSE);
	g_return_val_if_fail(path, FALSE);

	if (!zip_entry_info(sfp_zip, path, &encrypted, &size) || !encrypted)
		return TRUE;

	//still: nur ein Byte lesen - öffnet der Eintrag mit einem gemerkten
	//Passwort, genügt das (bei ZipCrypto nur ein Prüfbyte)
	bytes = sond_file_part_zip_read_entry(SOND_FILE_PART_ZIP(sfp_zip), path,
			1, NULL, FALSE, &error_silent);
	g_clear_error(&error_silent);
	if (bytes) {
		g_bytes_unref(bytes);

		return TRUE;
	}

	//Dialog; vollständiges Lesen bestätigt und merkt das eingegebene Passwort
	bytes = sond_file_part_zip_read_entry(SOND_FILE_PART_ZIP(sfp_zip), path,
			-1, NULL, TRUE, error);
	if (!bytes)
		return FALSE;
	g_bytes_unref(bytes);

	return TRUE;
}

static GBytes* sond_file_part_zip_archive_to_bytes_with_src(zip_t*,
		zip_source_t*, GError**);

gint sond_file_part_zip_decrypt_entries(SondFilePart *sfp_zip_base,
		GPtrArray *paths, GPtrArray **new_sfps, GError **error) {
	SondFilePartZip *sfp_zip = NULL;
	zip_t *archive = NULL;
	zip_source_t *src = NULL;
	g_autofree gchar *archive_fp = NULL;
	GPtrArray *done = NULL; //Pfade, die tatsächlich entschlüsselt wurden
	gint rc = 0;

	g_return_val_if_fail(sfp_zip_base && SOND_IS_FILE_PART_ZIP(sfp_zip_base), -1);
	g_return_val_if_fail(paths, -1);

	sfp_zip = SOND_FILE_PART_ZIP(sfp_zip_base);
	if (new_sfps)
		*new_sfps = NULL;

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &src, error);
	if (!archive)
		return -1;

	archive_fp = sond_file_part_get_filepart(sfp_zip_base);
	done = g_ptr_array_new_with_free_func(g_free);

	for (guint i = 0; i < paths->len; i++) {
		gchar const *path = g_ptr_array_index(paths, i);
		g_autofree gchar *entry_fp = NULL;
		zip_stat_t zstat = { 0 };
		GPtrArray *candidates = NULL;
		GBytes *bytes = NULL;
		zip_source_t *src_entry = NULL;
		zip_int64_t idx = 0;
		gsize len = 0;
		gconstpointer data = NULL;
		gpointer copy = NULL;

		if (zip_stat(archive, path, 0, &zstat) != 0 ||
				!(zstat.valid & ZIP_STAT_SIZE) ||
				!(zstat.valid & ZIP_STAT_ENCRYPTION_METHOD) ||
				zstat.encryption_method == ZIP_EM_NONE)
			continue; //nicht verschlüsselt: nichts zu tun

		entry_fp = g_strconcat(archive_fp, "//", path, NULL);
		candidates = sond_password_candidates_entry(entry_fp);
		for (guint k = 0; k < candidates->len && !bytes; k++) {
			GError *error_attempt = NULL;
			ZipReadResult res = zip_read_attempt(archive, path, zstat.size, -1,
					NULL, g_ptr_array_index(candidates, k), &bytes,
					&error_attempt);

			if (res == ZIP_READ_ERROR) {
				g_propagate_error(error, error_attempt);
				sond_password_array_free(candidates);
				rc = -1;

				goto fehler;
			}
			g_clear_error(&error_attempt);
		}
		sond_password_array_free(candidates);

		if (!bytes) {
			g_set_error(error, SOND_ERROR, SOND_ERROR_LOCKED,
					"%s\nEintrag '%s' ist passwortgeschützt, das Passwort ist "
					"nicht bekannt", __func__, path);
			rc = -1;

			goto fehler;
		}

		data = g_bytes_get_data(bytes, &len);
		copy = len ? g_memdup2(data, len) : NULL;
		g_bytes_unref(bytes);

		src_entry = zip_source_buffer(archive, copy, len, 1 /*freep*/);
		if (!src_entry) {
			g_free(copy);
			g_set_error(error, SOND_ERROR, 0, "%s\nzip_source_buffer: %s",
					__func__, zip_error_strerror(zip_get_error(archive)));
			rc = -1;

			goto fehler;
		}

		idx = zip_name_locate(archive, path, 0);
		if (idx < 0 || zip_file_replace(archive, (zip_uint64_t) idx, src_entry,
				ZIP_FL_ENC_UTF_8) != 0) {
			zip_source_free(src_entry);
			g_set_error(error, SOND_ERROR, 0, "%s\nzip_file_replace('%s'): %s",
					__func__, path,
					zip_error_strerror(zip_get_error(archive)));
			rc = -1;

			goto fehler;
		}

		if (zip_file_set_encryption(archive, (zip_uint64_t) idx, ZIP_EM_NONE,
				NULL) != 0) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_file_set_encryption('%s'): %s", __func__, path,
					zip_error_strerror(zip_get_error(archive)));
			rc = -1;

			goto fehler;
		}

		g_ptr_array_add(done, g_strdup(path));
	}

	if (done->len == 0) { //nichts verschlüsselt
		zip_source_free(src);
		zip_discard(archive);
		g_ptr_array_unref(done);

		return 0;
	}

	{
		GBytes *bytes_out = sond_file_part_zip_archive_to_bytes_with_src(archive,
				src, error);

		zip_source_free(src);

		//gecachten Datei-Handle vor dem Ersetzen der Datei schließen: unter
		//Windows bliebe sonst der Name nach dem Löschen belegt und das
		//Umbenennen scheiterte mit "Zugriff verweigert"
		//(s. Kommentar in sond_file_part_zip_mod_zip_file())
		sond_file_part_zip_invalidate_dir_index(sfp_zip);

		if (!bytes_out) {
			g_ptr_array_unref(done);

			return -1;
		}

		rc = sond_file_part_replace(sfp_zip_base, bytes_out, error);
		g_bytes_unref(bytes_out);
		if (rc) {
			g_ptr_array_unref(done);

			return -1;
		}
	}

	//Die Einträge sind jetzt lesbar: Platzhalter durch Elemente mit echtem Typ
	//ersetzen (Typerkennung am Inhalt)
	for (guint i = 0; i < done->len; i++) {
		gchar const *path = g_ptr_array_index(done, i);
		SondFilePart *sfp_old = sond_file_part_is_open(sfp_zip_base, path);
		SondFilePart *sfp_new = NULL;

		if (sfp_old) {
			GPtrArray *arr_opened = sond_file_part_get_arr_opened_files(sfp_zip_base);

			if (arr_opened)
				g_ptr_array_remove_fast(arr_opened, sfp_old);
			g_object_unref(sfp_old);
		}

		sfp_new = sond_file_part_create(sfp_zip_base, path, NULL);
		if (sfp_new) {
			if (new_sfps) {
				if (!*new_sfps)
					*new_sfps = g_ptr_array_new_with_free_func(g_object_unref);
				g_ptr_array_add(*new_sfps, sfp_new);
			}
			else
				g_object_unref(sfp_new);
		}
	}

	g_ptr_array_unref(done);

	return 0;

fehler:
	zip_source_free(src);
	zip_discard(archive);
	g_ptr_array_unref(done);

	return rc;
}

gint sond_file_part_pdf_decrypt(SondFilePart *sfp, GError **error) {
	fz_context *ctx = NULL;
	pdf_document *doc = NULL;
	fz_buffer *buf = NULL;
	GBytes *bytes = NULL;
	GError *error_open = NULL;
	gint rc = 0;

	g_return_val_if_fail(sfp && SOND_IS_FILE_PART_PDF(sfp), -1);

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, SOND_ERROR, 0, "%s\nfz_new_context fehlgeschlagen",
				__func__);

		return -1;
	}

	doc = sond_file_part_pdf_open_document(ctx, SOND_FILE_PART_PDF(sfp), TRUE,
			&error_open);
	if (!doc) {
		fz_drop_context(ctx);
		if (g_error_matches(error_open, g_quark_from_static_string("sond"), 1)) {
			g_clear_error(&error_open);
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED,
					"%s\nabgebrochen", __func__);
		}
		else
			g_propagate_error(error, error_open);

		return -1;
	}

	buf = pdf_doc_to_buf_decrypted(ctx, doc, error);
	pdf_drop_document(ctx, doc);
	if (!buf) {
		fz_drop_context(ctx);

		return -1;
	}

	bytes = g_bytes_new(buf->data, buf->len);
	fz_drop_buffer(ctx, buf);
	fz_drop_context(ctx);

	rc = sond_file_part_replace(sfp, bytes, error);
	g_bytes_unref(bytes);
	if (rc)
		return -1;

	sond_file_part_set_lock_content(sfp, SOND_LOCK_NONE);

	//Anhänge neu ermitteln: war die PDF bisher gesperrt, kannte sie keine
	{
		GError *error_children = NULL;

		if (sond_file_part_test_for_children(sfp, &error_children)) {
			LOG_WARN("%s\n%s", __func__, error_children ?
					error_children->message : "(kein Fehler gesetzt)");
			g_clear_error(&error_children);
		}
	}

	//Anhänge waren mit dem Schlüssel der PDF verschlüsselt (grünes Schloss)
	{
		GPtrArray *arr_opened = sond_file_part_get_arr_opened_files(sfp);

		for (guint i = 0; arr_opened && i < arr_opened->len; i++) {
			SondFilePart *child = g_ptr_array_index(arr_opened, i);

			if (sond_file_part_get_lock_entry(child) == SOND_LOCK_UNLOCKED)
				sond_file_part_set_lock_entry(child, SOND_LOCK_NONE);
		}
	}

	return 0;
}



static void sond_file_part_zip_finalize(GObject *self) {
	sond_file_part_zip_invalidate_dir_index(SOND_FILE_PART_ZIP(self));

	G_OBJECT_CLASS(sond_file_part_zip_parent_class)->finalize(self);

	return;
}

static void sond_file_part_zip_class_init(SondFilePartZipClass *klass) {
	G_OBJECT_CLASS(klass)->finalize = sond_file_part_zip_finalize;

	return;
}

static void sond_file_part_zip_init(SondFilePartZip* self) {
	SondFilePartPrivate* sfp_priv =
			sond_file_part_get_instance_private(SOND_FILE_PART(self));

	sfp_priv->arr_opened_files = g_ptr_array_new( );

	return;
}

/* Baut den vollständigen Verzeichnis-Index eines ZIP-Archivs in einem
 * einzigen Durchlauf über alle Einträge auf (s. Doc-Kommentar an
 * sond_file_part_zip_list_dir(), sond_fileparts.h). Für jeden Eintrag
 * werden sämtliche Verzeichnis-Ebenen, die er durchläuft, dedupliziert
 * (seen) unter dem jeweiligen unmittelbaren Eltern-Präfix einsortiert; der
 * Eintrag selbst (Datei oder expliziter Verzeichniseintrag) landet unter
 * dem Präfix seines unmittelbaren Elternverzeichnisses. Ergebnis:
 * GHashTable Präfix (ohne '/', "" = Wurzel) -> GPtrArray<SondZipDirEntry*>
 * für ALLE Ebenen gleichzeitig - ersetzt das frühere, je Verzeichnisknoten
 * erneut komplett scannende Vorgehen. */
static GHashTable* sfp_zip_build_dir_index(zip_t* archive) {
	GHashTable* index = NULL;
	GHashTable* seen = NULL;
	zip_int64_t num_entries = 0;

	index = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
			(GDestroyNotify) g_ptr_array_unref);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	num_entries = zip_get_num_entries(archive, 0);

	for (zip_int64_t i = 0; i < num_entries; i++) {
		gchar const* name = zip_get_name(archive, (zip_uint64_t) i, ZIP_FL_ENC_UTF_8);
		gboolean ends_with_slash = FALSE;
		gsize clean_len = 0;
		gsize pos = 0;

		if (!name || !*name)
			continue;

		ends_with_slash = (name[strlen(name) - 1] == '/');
		clean_len = ends_with_slash ? strlen(name) - 1 : strlen(name);

		while (pos < clean_len) {
			gchar const* rest = name + pos;
			gchar const* slash_in_rest = memchr(rest, '/', clean_len - pos);
			gsize comp_end = slash_in_rest ? (gsize) (slash_in_rest - name) : clean_len;
			gboolean is_last_component = (comp_end == clean_len);
			gchar* parent_prefix = NULL;
			gchar* child_path = NULL;
			gboolean child_is_dir = FALSE;

			parent_prefix = g_strndup(name, pos > 0 ? pos - 1 : 0);

			if (is_last_component) {
				child_is_dir = ends_with_slash;
				child_path = ends_with_slash ?
						g_strndup(name, clean_len + 1) : g_strdup(name);
			} else {
				child_is_dir = TRUE;
				child_path = g_strndup(name, comp_end + 1); //inkl. '/'
			}

			if (!g_hash_table_contains(seen, child_path)) {
				SondZipDirEntry* e = g_new0(SondZipDirEntry, 1);
				GPtrArray* bucket = NULL;

				e->path = g_strdup(child_path);
				e->is_dir = child_is_dir;

				bucket = g_hash_table_lookup(index, parent_prefix);
				if (!bucket) {
					bucket = g_ptr_array_new_with_free_func(sond_zip_dir_entry_free);
					g_hash_table_insert(index, g_strdup(parent_prefix), bucket);
				}
				g_ptr_array_add(bucket, e);

				g_hash_table_add(seen, g_strdup(child_path));
			}

			g_free(parent_prefix);
			g_free(child_path);

			pos = comp_end + 1; //hinter das '/'
		}
	}

	g_hash_table_destroy(seen);

	return index;
}

GPtrArray* sond_file_part_zip_list_dir(SondFilePartZip* sfp_zip,
		gchar const* prefix, GError** error) {
	SondFilePartZipPrivate* priv = NULL;
	GPtrArray* result = NULL;

	g_return_val_if_fail(sfp_zip, NULL);

	priv = sond_file_part_zip_get_instance_private(sfp_zip);

	if (!priv->dir_index) {
		zip_t* archive = sond_file_part_zip_open_archive(sfp_zip, FALSE, NULL, error);
		if (!archive)
			return NULL;

		priv->dir_index = sfp_zip_build_dir_index(archive);

		sond_file_part_zip_release_archive(sfp_zip, archive);
	}

	result = g_hash_table_lookup(priv->dir_index, prefix ? prefix : "");
	if (!result)
		return g_ptr_array_new_with_free_func(sond_zip_dir_entry_free);

	return g_ptr_array_ref(result);
}

/**
 * Öffnet das ZIP-Archiv aus dem Buffer des übergeordneten Elements.
 * Bei writeable=TRUE wird src_out (falls nicht NULL) mit der zip_source_t* befüllt,
 * die nach zip_close() die geänderten Daten hält (für sond_file_part_zip_archive_to_buf_with_src).
 *
 * Rückgabe: zip_t*. Freigabe je nach Fall unterschiedlich (s.
 * cached_archive in SondFilePartZipPrivate):
 * - writeable==TRUE: wie bisher mit zip_close() freigeben (Aufrufer
 *   unverändert).
 * - writeable==FALSE: MUSS mit sond_file_part_zip_release_archive()
 *   freigegeben werden, NICHT mehr mit direktem zip_discard()/zip_close().
 *   Im häufigsten Fall (normale Datei im Filesystem) ist die Rückgabe ein
 *   gecachter, für die Lebensdauer des SondFilePartZip-Objekts offen
 *   gehaltener Handle - release lässt ihn dann unangetastet; im
 *   verschachtelten Fall verwirft release ihn wie bisher sofort.
 */
zip_t* sond_file_part_zip_open_archive(SondFilePartZip* sfp_zip,
		gboolean writeable, zip_source_t** src_out, GError** error) {
	zip_error_t zip_error = { 0 };
	zip_source_t* src = NULL;
	zip_t* archive = NULL;
	void* data_copy = NULL;
	gsize data_len = 0;
	int flags = 0;
	SondFilePartZipPrivate* priv = NULL;

	g_return_val_if_fail(sfp_zip, NULL);

	priv = sond_file_part_zip_get_instance_private(sfp_zip);

	SondFilePart* sfp_parent = sond_file_part_get_parent(SOND_FILE_PART(sfp_zip));

	if (!sfp_parent && !writeable) {
		/* Dieser Fall (normale ZIP-Datei im Filesystem, nur lesend) ist bei
		 * Weitem der häufigste beim Anbinden/Durchsuchen - u.a. wird er für
		 * JEDEN einzelnen Eintrag beim MIME-Sniffing durchlaufen
		 * (sond_file_part_create() -> read_bytes_internal()). Deshalb hier
		 * gecacht (analog zum dir_index-Cache oben): einmal öffnen und für
		 * die Lebensdauer des Objekts wiederverwenden, statt bei jedem
		 * Aufruf das komplette Archiv (Central Directory) neu zu parsen.
		 * Freigabe über sond_file_part_zip_release_archive(), NICHT über
		 * direktes zip_discard()/zip_close() durch den Aufrufer. */
		if (priv->cached_archive)
			return priv->cached_archive;

		/* Filesystem, nur lesend: direkt über zip_open. Long-Path-Support
		 * kommt über sond_fopen() (s.u.), das ist bereits erledigt. */
		gchar* full_path = sond_file_part_fs_path(sond_file_part_get_path(SOND_FILE_PART(sfp_zip)));
		FILE* f = sond_fopen(full_path, "rb", error);
		g_free(full_path);
		if (!f)
			return NULL;
		zip_error_init(&zip_error);
		src = zip_source_filep_create(f, 0, -1, &zip_error);
		if (!src) {
			fclose(f);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_source_filep_create: %s", __func__,
					zip_error_strerror(&zip_error));
			zip_error_fini(&zip_error);
			return NULL;
		}
		archive = zip_open_from_source(src, ZIP_RDONLY, &zip_error);
		if (!archive) {
			zip_source_free(src);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_open_from_source: %s", __func__,
					zip_error_strerror(&zip_error));
			zip_error_fini(&zip_error);
			return NULL;
		}
		zip_error_fini(&zip_error);

		/* Für nachfolgende Aufrufe cachen - s. Kommentar oben. */
		priv->cached_archive = archive;
	}
	else {
		/* Alle anderen Fälle (verschachtelt oder writeable): vollständig in Puffer laden */
		GBytes* bytes = sond_file_part_get_bytes(SOND_FILE_PART(sfp_zip), error);
		if (!bytes)
			return NULL;

		/* libzip verwaltet den Puffer selbst (freep=1), daher eigene Kopie */
		gconstpointer raw = g_bytes_get_data(bytes, &data_len);
		data_copy = g_memdup2(raw, data_len);
		g_bytes_unref(bytes);
		if (!data_copy) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\ng_memdup2 fehlgeschlagen", __func__);
			return NULL;
		}

		zip_error_init(&zip_error);
		src = zip_source_buffer_create(data_copy, data_len, 1 /*freep*/, &zip_error);
		if (!src) {
			g_free(data_copy);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_source_buffer_create: %s", __func__,
					zip_error_strerror(&zip_error));
			zip_error_fini(&zip_error);
			return NULL;
		}

		flags = writeable ? 0 : ZIP_RDONLY;

		/* Bei writeable: ref erhöhen, damit src nach zip_close() noch verfügbar ist */
		if (writeable && src_out)
			zip_source_keep(src);

		archive = zip_open_from_source(src, flags, &zip_error);
		if (!archive) {
			if (writeable && src_out)
				zip_source_free(src); /* extra ref wieder freigeben */
			zip_source_free(src);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_open_from_source: %s", __func__,
					zip_error_strerror(&zip_error));
			zip_error_fini(&zip_error);
			return NULL;
		}
		zip_error_fini(&zip_error);

		if (writeable) {
			/* Ohne dieses Flag überspringt zip_close() bei 0 verbleibenden
			 * Einträgen (z.B. nach Löschen der letzten Datei) das Schreiben
			 * komplett und ruft stattdessen zip_source_remove(src) auf -
			 * ein danach folgendes zip_source_open(src) (in
			 * sond_file_part_zip_archive_to_bytes_with_src()) schlägt dann
			 * mit "entry has been deleted" fehl, obwohl zip_close() selbst
			 * Erfolg gemeldet hat. Mit dem Flag schreibt zip_close() auch
			 * ein leeres Archiv regulär in src. */
			zip_set_archive_flag(archive, ZIP_AFL_CREATE_OR_KEEP_FILE_FOR_EMPTY_ARCHIVE, 1);
		}

		if (writeable && src_out)
			*src_out = src;
	}

	return archive;
}

/**
 * Schreibt ein geändertes ZIP-Archiv in einen fz_buffer.
 * src muss die buffer-basierte Quelle sein, die beim Öffnen des Archivs
 * erzeugt wurde. Das Archiv wird mit zip_close() geschlossen.
 */
static GBytes* sond_file_part_zip_archive_to_bytes_with_src(zip_t* archive,
		zip_source_t* src, GError** error) {
	zip_int64_t len = 0;

	/* Archiv schreiben: zip_close() schreibt Änderungen in die source zurück */
	if (zip_close(archive) != 0) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_close: %s", __func__,
				zip_error_strerror(zip_source_error(src)));
		zip_discard(archive);
		return NULL;
	}

	/* Source öffnen und Länge bestimmen */
	if (zip_source_open(src) != 0) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_source_open: %s", __func__,
				zip_error_strerror(zip_source_error(src)));
		return NULL;
	}

	zip_source_seek(src, 0, SEEK_END);
	len = zip_source_tell(src);
	zip_source_seek(src, 0, SEEK_SET);

	if (len <= 0) {
		zip_source_close(src);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_source hat 0 Bytes", __func__);
		return NULL;
	}

	guchar* data = g_malloc((gsize)len);
	zip_int64_t bytes_read = zip_source_read(src, data, (zip_uint64_t)len);
	zip_source_close(src);

	if (bytes_read != len) {
		g_free(data);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_source_read: gelesen=%" G_GINT64_FORMAT
				" erwartet=%" G_GINT64_FORMAT, __func__,
				(gint64)bytes_read, (gint64)len);
		return NULL;
	}

	return g_bytes_new_take(data, (gsize)len);
}

static GBytes* sond_file_part_zip_mod_zip_file(SondFilePartZip* sfp_zip,
		gchar const* path, GBytes* bytes, GError** error) {
	zip_t* archive = NULL;
	zip_source_t* src = NULL;

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &src, error);
	if (!archive)
		return NULL;

	if (!bytes) {
		/* Löschen: Datei im Archiv suchen und entfernen */
		zip_int64_t idx = zip_name_locate(archive, path, 0);
		if (idx < 0) {
			zip_source_free(src);
			zip_discard(archive);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nDatei '%s' nicht im ZIP-Archiv gefunden", __func__, path);
			return NULL;
		}

		if (zip_delete(archive, idx) != 0) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_delete('%s'): %s", __func__, path,
					zip_error_strerror(zip_get_error(archive)));
			zip_source_free(src);
			zip_discard(archive);
			return NULL;
		}

		//has_children direkt aus dem noch offenen (aber schon geänderten)
		//archive ermitteln - erspart ein erneutes komplettes Öffnen/Parsen
		//des gerade erst geschriebenen Archivs nur für diese Prüfung
		{
			SondFilePartPrivate* sfp_priv =
					sond_file_part_get_instance_private(SOND_FILE_PART(sfp_zip));
			sfp_priv->has_children = (zip_get_num_entries(archive, 0) > 0);
		}
	} else {
		/* Ersetzen: Datei suchen und Inhalt aktualisieren */
		zip_source_t* entry_src = NULL;
		zip_error_t zip_error = { 0 };
		zip_int64_t idx = 0;
		gsize data_len = 0;
		gconstpointer data = g_bytes_get_data(bytes, &data_len);

		zip_error_init(&zip_error);
		entry_src = zip_source_buffer_create(data, data_len, 0 /*freep*/, &zip_error);
		if (!entry_src) {
			zip_source_free(src);
			zip_discard(archive);
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_source_buffer_create: %s", __func__,
					zip_error_strerror(&zip_error));
			zip_error_fini(&zip_error);
			return NULL;
		}
		zip_error_fini(&zip_error);

		idx = zip_name_locate(archive, path, 0);
		if (idx < 0) {
			/* Datei existiert nicht → neu hinzufügen */
			if (zip_file_add(archive, path, entry_src, ZIP_FL_ENC_UTF_8) < 0) {
				zip_source_free(entry_src);
				zip_source_free(src);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nzip_file_add('%s'): %s", __func__, path,
						zip_error_strerror(zip_get_error(archive)));
				zip_discard(archive);
				return NULL;
			}
		} else {
			/* Datei existiert → ersetzen */
			if (zip_file_replace(archive, (zip_uint64_t)idx, entry_src, ZIP_FL_ENC_UTF_8) != 0) {
				zip_source_free(entry_src);
				zip_source_free(src);
				g_set_error(error, SOND_ERROR, 0,
						"%s\nzip_file_replace('%s'): %s", __func__, path,
						zip_error_strerror(zip_get_error(archive)));
				zip_discard(archive);
				return NULL;
			}
		}
	}

	GBytes* result = sond_file_part_zip_archive_to_bytes_with_src(archive, src, error);
	zip_source_free(src); /* extra ref freigeben */

	//Archivinhalt hat sich geändert (Datei eingefügt/ersetzt/gelöscht) -
	//gecachten Verzeichnis-Index (s. sond_file_part_zip_list_dir())
	//verwerfen, sonst zeigt eine spätere Anzeige/Anbindung veraltete
	//Einträge
	sond_file_part_zip_invalidate_dir_index(sfp_zip);

	return result;
}

static gint sond_file_part_zip_rename_file(SondFilePartZip* sfp_zip,
		gchar const* path_old, gchar const* path_new, GError** error) {
	zip_t* archive = NULL;
	zip_int64_t idx = 0;
	gint rc = 0;
	zip_source_t* src = NULL;

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &src, error);
	if (!archive)
		return -1;

	/* Prüfen, ob Zieldatei schon existiert */
	if (zip_name_locate(archive, path_new, 0) >= 0) {
		zip_source_free(src);
		zip_discard(archive);
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
				"%s\nDatei '%s' existiert bereits im ZIP-Archiv", __func__, path_new);
		return -1;
	}

	idx = zip_name_locate(archive, path_old, 0);
	if (idx < 0) {
		zip_source_free(src);
		zip_discard(archive);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nDatei '%s' nicht im ZIP-Archiv gefunden", __func__, path_old);
		return -1;
	}

	if (zip_file_rename(archive, (zip_uint64_t)idx, path_new, ZIP_FL_ENC_UTF_8) != 0) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_file_rename: %s", __func__,
				zip_error_strerror(zip_get_error(archive)));
		zip_source_free(src);
		zip_discard(archive);
		return -1;
	}

	GBytes* bytes_out = sond_file_part_zip_archive_to_bytes_with_src(archive, src, error);
	zip_source_free(src); /* extra ref freigeben */
	if (!bytes_out)
		return -1;

	rc = sond_file_part_replace(SOND_FILE_PART(sfp_zip), bytes_out, error);
	g_bytes_unref(bytes_out);
	if (rc)
		return -1;

	//s. Kommentar in sond_file_part_zip_mod_zip_file()
	sond_file_part_zip_invalidate_dir_index(sfp_zip);

	return 0;
}

/* Benennt ein Verzeichnis im Archiv um (alle Einträge unterhalb samt dem
 * Verzeichniseintrag selbst). Nur die Namen ändern sich; verschlüsselte
 * Einträge werden dabei nicht gelesen. */
gint sond_file_part_zip_rename_dir(SondFilePartZip* sfp_zip,
		gchar const* path_old, gchar const* path_new, GError** error) {
	zip_t* archive = NULL;
	zip_source_t* src = NULL;
	zip_int64_t num_entries = 0;
	gsize len_old = 0;
	guint count = 0;
	gint rc = 0;
	g_autofree gchar* prefix_old = NULL;
	g_autofree gchar* prefix_new = NULL;

	g_return_val_if_fail(sfp_zip, -1);
	g_return_val_if_fail(path_old && path_new, -1);

	prefix_old = g_strconcat(path_old, "/", NULL);
	prefix_new = g_strconcat(path_new, "/", NULL);
	len_old = strlen(prefix_old);

	//Verschieben in sich selbst
	if (g_str_has_prefix(prefix_new, prefix_old)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
				"%s\nVerzeichnis kann nicht in sich selbst verschoben werden",
				__func__);
		return -1;
	}

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &src, error);
	if (!archive)
		return -1;

	num_entries = zip_get_num_entries(archive, 0);

	//Ziel darf noch nicht vorhanden sein (weder als Datei noch als Verzeichnis)
	for (zip_int64_t i = 0; i < num_entries; i++) {
		gchar const* name = zip_get_name(archive, (zip_uint64_t) i,
				ZIP_FL_ENC_UTF_8);

		if (name && (!g_strcmp0(name, path_new) ||
				g_str_has_prefix(name, prefix_new))) {
			zip_source_free(src);
			zip_discard(archive);
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"%s\n'%s' existiert bereits im ZIP-Archiv", __func__,
					path_new);
			return -1;
		}
	}

	for (zip_int64_t i = 0; i < num_entries; i++) {
		gchar const* name = zip_get_name(archive, (zip_uint64_t) i,
				ZIP_FL_ENC_UTF_8);
		g_autofree gchar* name_new = NULL;

		if (!name || !g_str_has_prefix(name, prefix_old))
			continue;

		name_new = g_strconcat(prefix_new, name + len_old, NULL);
		if (zip_file_rename(archive, (zip_uint64_t) i, name_new,
				ZIP_FL_ENC_UTF_8) != 0) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_file_rename('%s'): %s", __func__, name,
					zip_error_strerror(zip_get_error(archive)));
			zip_source_free(src);
			zip_discard(archive);
			return -1;
		}
		count++;
	}

	if (count == 0) {
		zip_source_free(src);
		zip_discard(archive);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nVerzeichnis '%s' nicht im ZIP-Archiv gefunden", __func__,
				path_old);
		return -1;
	}

	GBytes* bytes_out = sond_file_part_zip_archive_to_bytes_with_src(archive, src, error);
	zip_source_free(src); /* extra ref freigeben */
	if (!bytes_out)
		return -1;

	rc = sond_file_part_replace(SOND_FILE_PART(sfp_zip), bytes_out, error);
	g_bytes_unref(bytes_out);
	if (rc)
		return -1;

	//s. Kommentar in sond_file_part_zip_mod_zip_file()
	sond_file_part_zip_invalidate_dir_index(sfp_zip);

	return 0;
}

/* Legt im Archiv ein leeres Verzeichnis an: dir_parent/base (dir_parent NULL =
 * Archivwurzel), bei Namensgleichheit mit " (n)". Liefert den vollen Pfad des
 * neuen Verzeichnisses (ohne abschließendes '/'). */
gint sond_file_part_zip_mkdir(SondFilePartZip* sfp_zip, gchar const* dir_parent,
		gchar const* base, gchar** path_new, GError** error) {
	zip_t* archive = NULL;
	zip_source_t* src = NULL;
	zip_int64_t num_entries = 0;
	guint max_tries = 100;

	g_return_val_if_fail(sfp_zip, -1);
	g_return_val_if_fail(base && path_new, -1);

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &src, error);
	if (!archive)
		return -1;

	num_entries = zip_get_num_entries(archive, 0);

	for (guint n = 0; n <= max_tries; n++) {
		g_autofree gchar* trial_base = (n == 0) ? g_strdup(base) :
				g_strdup_printf("%s (%u)", base, n);
		g_autofree gchar* trial = dir_parent ?
				g_strconcat(dir_parent, "/", trial_base, NULL) :
				g_strdup(trial_base);
		g_autofree gchar* trial_prefix = g_strconcat(trial, "/", NULL);
		gboolean exists = FALSE;
		GBytes* bytes_out = NULL;
		gint rc = 0;

		//Name schon belegt - als Datei oder als (auch nur implizites) Verzeichnis
		for (zip_int64_t i = 0; i < num_entries && !exists; i++) {
			gchar const* name = zip_get_name(archive, (zip_uint64_t) i,
					ZIP_FL_ENC_UTF_8);

			exists = name && (!g_strcmp0(name, trial) ||
					g_str_has_prefix(name, trial_prefix));
		}
		if (exists)
			continue;

		if (zip_dir_add(archive, trial_prefix, ZIP_FL_ENC_UTF_8) < 0) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nzip_dir_add('%s'): %s", __func__, trial_prefix,
					zip_error_strerror(zip_get_error(archive)));
			zip_source_free(src);
			zip_discard(archive);
			return -1;
		}

		bytes_out = sond_file_part_zip_archive_to_bytes_with_src(archive, src, error);
		zip_source_free(src); /* extra ref freigeben */
		if (!bytes_out)
			return -1;

		rc = sond_file_part_replace(SOND_FILE_PART(sfp_zip), bytes_out, error);
		g_bytes_unref(bytes_out);
		if (rc)
			return -1;

		//Archiv hat jetzt in jedem Fall mindestens einen Eintrag
		sond_file_part_set_has_children(SOND_FILE_PART(sfp_zip), TRUE);

		//s. Kommentar in sond_file_part_zip_mod_zip_file()
		sond_file_part_zip_invalidate_dir_index(sfp_zip);

		*path_new = g_strdup(trial);

		return 0;
	}

	zip_source_free(src);
	zip_discard(archive);
	g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
			"%s\nKein eindeutiger Name nach %u Versuchen", __func__, max_tries);

	return -1;
}

static gint sond_file_part_zip_insert_zip_file(SondFilePartZip* sfp_zip,
		GBytes* bytes, gchar const* filename, GError** error) {
	zip_t* archive = NULL;
	zip_source_t* arch_src = NULL;
	zip_source_t* entry_src = NULL;
	zip_error_t zip_error = { 0 };
	gint rc = 0;

	archive = sond_file_part_zip_open_archive(sfp_zip, TRUE, &arch_src, error);
	if (!archive)
		return -1;

	/* Prüfen, ob Datei mit dem Namen schon existiert */
	if (zip_name_locate(archive, filename, 0) >= 0) {
		zip_source_free(arch_src);
		zip_discard(archive);
		/* G_IO_ERROR_EXISTS: s. sond_file_part_pdf_insert_embedded_file() */
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
				"%s\nDatei '%s' existiert bereits im ZIP-Archiv", __func__, filename);
		return -1;
	}

	gsize data_len = 0;
	gconstpointer data = g_bytes_get_data(bytes, &data_len);

	zip_error_init(&zip_error);
	entry_src = zip_source_buffer_create(data, data_len, 0 /*freep*/, &zip_error);
	if (!entry_src) {
		zip_source_free(arch_src);
		zip_discard(archive);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_source_buffer_create: %s", __func__,
				zip_error_strerror(&zip_error));
		zip_error_fini(&zip_error);
		return -1;
	}
	zip_error_fini(&zip_error);

	if (zip_file_add(archive, filename, entry_src, ZIP_FL_ENC_UTF_8) < 0) {
		zip_source_free(entry_src);
		zip_source_free(arch_src);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nzip_file_add('%s'): %s", __func__, filename,
				zip_error_strerror(zip_get_error(archive)));
		zip_discard(archive);
		return -1;
	}

	GBytes* bytes_out = sond_file_part_zip_archive_to_bytes_with_src(archive, arch_src, error);
	zip_source_free(arch_src);
	if (!bytes_out)
		return -1;

	rc = sond_file_part_replace(SOND_FILE_PART(sfp_zip), bytes_out, error);
	g_bytes_unref(bytes_out);
	if (rc)
		return -1;

	//erfolgreich eingefügt - Archiv hat jetzt in jedem Fall mindestens
	//dieses eine Kind, ein erneutes Prüfen/Öffnen ist dafür nicht nötig
	{
		SondFilePartPrivate* sfp_priv =
				sond_file_part_get_instance_private(SOND_FILE_PART(sfp_zip));
		sfp_priv->has_children = TRUE;
	}

	//s. Kommentar in sond_file_part_zip_mod_zip_file()
	sond_file_part_zip_invalidate_dir_index(sfp_zip);

	return 0;
}

/*
 * PDFs
 */
typedef struct {
	gint auth;
} SondFilePartPDFPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(SondFilePartPDF, sond_file_part_pdf, SOND_TYPE_FILE_PART)

/* Ein Authentifizierungsversuch; Rückgabe wie pdf_authenticate_password()
 * (0 = Passwort passt nicht), -1 bei MuPDF-Fehler. */
static gint pdf_try_password(fz_context* ctx, pdf_document* doc,
		gchar const* password, GError** error) {
	gint res = 0;

	fz_try(ctx)
		res = pdf_authenticate_password(ctx, doc, password);
	fz_catch(ctx) {
		g_set_error(error, g_quark_from_static_string("mupdf"), fz_caught(ctx),
				"%s\n%s", __func__, fz_caught_message(ctx));

		return -1;
	}

	return res;
}

/* Schaltet das Dokument frei: erst ohne Passwort (ein leeres Benutzerpasswort
 * probiert MuPDF schon beim Laden), dann mit dem gemerkten Dokumentpasswort
 * (sond_password.h), dann - wenn prompt gesetzt ist und gefragt werden darf
 * (nur Hauptthread) - mit Dialog, bis es passt oder der Nutzer abbricht.
 * Rückgabe: 0 freigeschaltet, 1 Passwort fehlt oder Nutzer hat abgebrochen,
 * -1 Fehler. Ein bewährtes Passwort wird gemerkt, der Inhalt gilt dann als
 * entsperrt. */
gint sond_file_part_pdf_authenticate(SondFilePartPDF* sfp_pdf, fz_context* ctx,
		pdf_document* doc, gboolean prompt, GError** error) {
	g_autofree gchar* filepart = NULL;
	gchar* password = NULL;
	gint res = 0;

	SondFilePartPDFPrivate* sfp_pdf_priv = sond_file_part_pdf_get_instance_private(sfp_pdf);

	res = pdf_try_password(ctx, doc, NULL, error);
	if (res == -1)
		return -1;
	if (res) {
		sfp_pdf_priv->auth = res;

		return 0;
	}

	filepart = sond_file_part_get_filepart(SOND_FILE_PART(sfp_pdf));

	//gemerktes Passwort
	password = sond_password_get(filepart, SOND_PASSWORD_CONTENT);
	if (password) {
		res = pdf_try_password(ctx, doc, password, error);
		sond_password_free(password);
		if (res == -1)
			return -1;
		if (res) {
			sfp_pdf_priv->auth = res;
			sond_file_part_set_lock_content(SOND_FILE_PART(sfp_pdf),
					SOND_LOCK_UNLOCKED);

			return 0;
		}
	}

	if (!prompt || !sond_password_can_prompt())
		return 1;

	{
		g_autofree gchar* base = g_path_get_basename(filepart);
		g_autofree gchar* what = g_strdup_printf("Passwort für das PDF '%s'",
				base);
		gboolean wrong = FALSE;

		while (1) {
			password = sond_password_prompt(what, wrong);
			if (!password)
				return 1;

			res = pdf_try_password(ctx, doc, password, error);
			if (res == -1) {
				sond_password_free(password);

				return -1;
			}
			if (res) {
				sond_password_set(filepart, SOND_PASSWORD_CONTENT, password);
				sond_password_free(password);
				sfp_pdf_priv->auth = res;
				sond_file_part_set_lock_content(SOND_FILE_PART(sfp_pdf),
						SOND_LOCK_UNLOCKED);

				return 0;
			}

			sond_password_free(password);
			wrong = TRUE;
		}
	}
}

/**
 * Öffnet sfp_pdf als pdf_document.
 *
 * Ob ein seekbarer Stream nötig/möglich ist, hängt nur von sfp_parent ab:
 * liegt sfp_pdf direkt im Filesystem (sfp_parent == NULL), ist der
 * Disk-Stream (sond_pdf_open_file(), Long-Path-Support) immer seekable und
 * damit für Lesen UND Verändern gleichermaßen geeignet und zusätzlich
 * günstiger als der Umweg über einen vollständig gepufferten Stream. Liegt
 * sfp_pdf verschachtelt in Zip/PDF/GMessage, ist der vom Parent gelieferte
 * Stream (entpackt/dekodiert) grundsätzlich nicht seekable - dort MUSS der
 * Inhalt zuerst vollständig gelesen und dann als seekbarer Buffer-Stream
 * übergeben werden (sond_gbytes_to_fz_stream()).
 */
pdf_document* sond_file_part_pdf_open_document(fz_context* ctx,
		SondFilePartPDF *sfp_pdf, gboolean prompt_for_passwd,
		GError **error) {
	gint rc = 0;
	pdf_document* doc = NULL;
	fz_stream* stream = NULL;
	SondFilePart* sfp_parent = NULL;

	g_return_val_if_fail(ctx, NULL);
	g_return_val_if_fail(sfp_pdf, NULL);

	sfp_parent = sond_file_part_get_parent(SOND_FILE_PART(sfp_pdf));
	gchar const* path = sond_file_part_get_path(SOND_FILE_PART(sfp_pdf));

	if (!sfp_parent) {
		/* Filesystem: Long-Path-Support via sond_pdf_open_file - seekable,
		 * daher unabhängig davon geeignet, ob doc verändert wird oder
		 * nicht (s. Doc-Kommentar oben) */
		gchar* full_path = sond_file_part_fs_path(path);
		stream = sond_pdf_open_file(ctx, full_path, error);
		g_free(full_path);
		if (!stream)
			return NULL;
	}
	else {
		/* ZIP, GMessage, PDF-embedded: vollständig laden, dann als Stream -
		 * hier zwingend, weil sonst kein seekbarer Stream verfügbar wäre */
		GBytes* bytes = sond_file_part_get_bytes(SOND_FILE_PART(sfp_pdf), error);
		if (!bytes)
			return NULL;
		stream = sond_gbytes_to_fz_stream(ctx, bytes, error);
		g_bytes_unref(bytes);
		if (!stream)
			return NULL;
	}

	if (!stream)
		return NULL;

	//PDF-Dokument öffnen
	fz_try(ctx)
		doc = pdf_open_document_with_stream(ctx, stream);
	fz_always(ctx)
		fz_drop_stream(ctx, stream);
	fz_catch(ctx) {
		g_set_error(error, g_quark_from_static_string("mupdf"),
				fz_caught(ctx),
				"%s\nPDF-Dokument '%s' konnte nicht geöffnet werden:\n%s", __func__,
				sond_file_part_get_path(SOND_FILE_PART(sfp_pdf)),
				fz_caught_message(ctx));

		return NULL; //Fehler beim Öffnen des PDF-Dokuments
	}

	rc = sond_file_part_pdf_authenticate(sfp_pdf, ctx, doc, prompt_for_passwd, error);
	if (rc) {
		if (rc == -1)
			g_prefix_error(error, "%s\n", __func__);
		else
			g_set_error(error, g_quark_from_static_string("sond"), 1,
					"%s\nEntschlüsselung gescheitert", __func__);
		pdf_drop_document(ctx, doc);

		return NULL;
	}

	return doc;
}

gint sond_file_part_pdf_save_and_close(fz_context *ctx, pdf_document *pdf_doc,
		SondFilePartPDF* sfp_pdf, GError **error) {
	gint rc = 0;
	fz_buffer* buf = NULL;
	GBytes* bytes = NULL;

	g_return_val_if_fail(ctx, -1);
	g_return_val_if_fail(pdf_doc, -1);
	g_return_val_if_fail(sfp_pdf, -1);

	buf = pdf_doc_to_buf(ctx, pdf_doc, error);
	//pdf_doc wird von pdf_doc_to_buf() nur gelesen, nie übernommen - Drop
	//deshalb unabhängig vom Ergebnis, sonst Leck im Fehlerfall
	pdf_drop_document(ctx, pdf_doc);
	if (!buf)
		return -1;

	bytes = g_bytes_new(buf->data, buf->len);
	fz_drop_buffer(ctx, buf);

	rc = sond_file_part_replace(SOND_FILE_PART(sfp_pdf), bytes, error);
	g_bytes_unref(bytes);
	if (rc)
		return -1;

	return 0;
}

typedef struct {
	SondFilePartPDF* sfp_pdf;
	GPtrArray* arr_embedded_files;
	GPtrArray* arr_display_names;
	GHashTable* addresses;
}Load;

static gint load_embedded_files(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	pdf_obj* EF_F = NULL;
	gchar const* path_embedded = NULL;
	gchar const* address = NULL;
	SondFilePart* sfp_embedded_file = NULL;
	Load* load = (Load*) data;

	EF_F = pdf_get_EF_F(ctx, val, &path_embedded, error);
	if (!EF_F)
		return -1;

	//Adresse s. pdf_emb_addresses_new(), angezeigt mit Dateinamen
	address = g_hash_table_lookup(load->addresses, val);
	if (!address) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nEingebettete Datei ohne Schlüssel und Namen", __func__);
		return -1;
	}

	sfp_embedded_file = sond_file_part_create(SOND_FILE_PART(load->sfp_pdf),
			address, error);
	if (!sfp_embedded_file)
		return -1;

	//Anhänge einer entsperrten PDF sind mit deren Schlüssel verschlüsselt
	if (sond_file_part_get_lock_content(SOND_FILE_PART(load->sfp_pdf)) ==
			SOND_LOCK_UNLOCKED)
		sond_file_part_set_lock_entry(sfp_embedded_file, SOND_LOCK_UNLOCKED);

	g_ptr_array_add(load->arr_embedded_files, sfp_embedded_file);
	g_ptr_array_add(load->arr_display_names,
			g_strdup(path_embedded ? path_embedded : address));

	return 0;
}

gint sond_file_part_pdf_load_embedded_files(SondFilePartPDF* sfp_pdf,
		GPtrArray** arr_children, GPtrArray** arr_display_names,
		GError **error) {
	gint rc = 0;
	fz_context* ctx = NULL;
	pdf_document* doc = NULL;
	Load load = { 0 };

	g_return_val_if_fail(sfp_pdf, -1);
	g_return_val_if_fail(arr_children, -1);

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nfz_new_context gibt NULL zurück", __func__);
		return -1;
	}

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, FALSE, error);
	if (!doc) {
		fz_drop_context(ctx);
		return -1;
	}

	load.sfp_pdf = SOND_FILE_PART_PDF(sfp_pdf);
	load.arr_embedded_files = g_ptr_array_new_with_free_func((GDestroyNotify)g_object_unref);
	load.arr_display_names = g_ptr_array_new_with_free_func(g_free);
	load.addresses = pdf_emb_addresses_new(ctx, doc, error);
	rc = load.addresses ?
			pdf_walk_embedded_files(ctx, doc, load_embedded_files, &load, error) : -1;
	if (load.addresses)
		g_hash_table_destroy(load.addresses);
	pdf_drop_document(ctx, doc);
	fz_drop_context(ctx);
	if (rc) {
		g_ptr_array_unref(load.arr_embedded_files);
		g_ptr_array_unref(load.arr_display_names);
		return -1;
	}

	if (load.arr_embedded_files->len == 0) { //darf ja nicht sein
		g_ptr_array_unref(load.arr_embedded_files);
		g_ptr_array_unref(load.arr_display_names);
		g_set_error(error, g_quark_from_static_string("sond"),
				0, "%s\nKein embedded file gefunden", __func__);

		return -1;
	}

	*arr_children = load.arr_embedded_files;
	if (arr_display_names)
		*arr_display_names = load.arr_display_names;
	else
		g_ptr_array_unref(load.arr_display_names);

	return 0;
}

GPtrArray* sond_file_part_pdf_get_emb_addresses(SondFilePartPDF* sfp_pdf,
		GError** error) {
	fz_context* ctx = NULL;
	pdf_document* doc = NULL;
	GHashTable* addresses = NULL;
	GPtrArray* list = NULL;
	GHashTableIter iter = { 0 };
	gpointer value = NULL;

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nfz_new_context gibt NULL zurück", __func__);
		return NULL;
	}

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, FALSE, error);
	if (!doc) {
		fz_drop_context(ctx);
		return NULL;
	}

	addresses = pdf_emb_addresses_new(ctx, doc, error);
	if (addresses) {
		list = g_ptr_array_new_with_free_func(g_free);
		g_hash_table_iter_init(&iter, addresses);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			g_ptr_array_add(list, g_strdup(value));
		g_hash_table_destroy(addresses);
	}

	pdf_drop_document(ctx, doc);
	fz_drop_context(ctx);

	return list;
}

gint sond_file_part_pdf_emb_address_changes(SondFilePartPDF* sfp_pdf,
		gchar const* address, gchar const* filename_new,
		GPtrArray** addresses_old, GPtrArray** addresses_new, GError** error) {
	gint rc = 0;
	fz_context* ctx = NULL;
	pdf_document* doc = NULL;

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nfz_new_context gibt NULL zurück", __func__);
		return -1;
	}

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, FALSE, error);
	if (!doc) {
		fz_drop_context(ctx);
		return -1;
	}

	rc = pdf_emb_address_changes(ctx, doc, address, filename_new,
			addresses_old, addresses_new, error);
	pdf_drop_document(ctx, doc);
	fz_drop_context(ctx);

	return rc;
}

static void sond_file_part_pdf_finalize(GObject *self) {
	G_OBJECT_CLASS(sond_file_part_pdf_parent_class)->finalize(self);

	return;
}

static void sond_file_part_pdf_class_init(SondFilePartPDFClass *klass) {
	G_OBJECT_CLASS(klass)->finalize = sond_file_part_pdf_finalize;

	return;
}

static gint test_for_emb_files(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	gboolean* has_emb_files = (gboolean*) data;

	*has_emb_files = TRUE;

	return 1; //kann sofort abgebrochen werden
}

static gint sond_file_part_pdf_test_for_embedded_files(
		SondFilePartPDF *sfp_pdf, GError **error) {
	gint rc = 0;
	fz_context* ctx = NULL;
	pdf_document* doc = NULL;
	SondFilePartPrivate* sfp_priv = NULL;
	gboolean has_emb_file = FALSE;
	GError* error_open = NULL;

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nfz_new_context gibt NULL zurück", __func__);

		return -1;
	}

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, FALSE, &error_open);
	if (!doc) {
		fz_drop_context(ctx);

		//Passwort nötig (Code 1, s. sond_file_part_pdf_open_document()):
		//kein Fehler, die PDF ist gesperrt und ihre Anhänge sind unbekannt
		if (g_error_matches(error_open, g_quark_from_static_string("sond"), 1)) {
			g_clear_error(&error_open);
			sond_file_part_set_lock_content(SOND_FILE_PART(sfp_pdf),
					SOND_LOCK_LOCKED);
			sfp_priv = sond_file_part_get_instance_private(SOND_FILE_PART(sfp_pdf));
			sfp_priv->has_children = FALSE;

			return 0;
		}

		g_propagate_error(error, error_open);

		return -1;
	}

	rc = pdf_walk_embedded_files(ctx, doc, test_for_emb_files, &has_emb_file, error);
	pdf_drop_document(ctx, doc);
	fz_drop_context(ctx);
	if (rc)
		return -1;

	sfp_priv = sond_file_part_get_instance_private(SOND_FILE_PART(sfp_pdf));
	if (has_emb_file)
		sfp_priv->has_children = TRUE;
	else
		sfp_priv->has_children = FALSE; //aktiv FALSE setzen - kann sich ja ändern

	return 0;
}

static void sond_file_part_pdf_init(SondFilePartPDF* self) {
	SondFilePartPrivate *sfp_priv =
			sond_file_part_get_instance_private(SOND_FILE_PART(self));

	sfp_priv->arr_opened_files = g_ptr_array_new( );

	return;
}

/* Trifft der Eintrag val die Adresse path (addresses aus
 * pdf_emb_addresses_new())? by_filename: Ersatzsuche über den Dateinamen
 * (/UF bzw. /F) für gespeicherte Adressen, die keine mehr sind - erster
 * Treffer wie früher. */
static gboolean emb_matches(GHashTable* addresses, pdf_obj* val,
		gchar const* path_embedded, gchar const* path, gboolean by_filename) {
	if (by_filename)
		return !g_strcmp0(path_embedded, path);

	return !g_strcmp0(g_hash_table_lookup(addresses, val), path);
}

typedef struct {
	gchar const* path_search;
	fz_stream* stream;
	gboolean by_filename;
	GHashTable* addresses;
} Lookup;

static gint lookup_embedded_file(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	pdf_obj* EF_F = NULL;
	gchar const* path_embedded = NULL;
	Lookup* lookup = (Lookup*) data;

	EF_F = pdf_get_EF_F(ctx, val, &path_embedded, error);
	if (!EF_F)
		return -1;

	if (emb_matches(lookup->addresses, val, path_embedded, lookup->path_search,
			lookup->by_filename)) {
		fz_stream* stream = NULL;

		fz_try(ctx)
			stream = pdf_open_stream(ctx, EF_F);
		fz_catch(ctx) {
			g_set_error(error, g_quark_from_static_string("mupdf"),
					fz_caught(ctx), "%s\n%s", __func__,
					fz_caught_message(ctx));

			return -1;
		}
		lookup->stream = stream;

		return 1;
	}

	return 0;
}

static fz_stream* sond_file_part_pdf_lookup_embedded_file(fz_context* ctx,
		SondFilePartPDF* sfp_pdf, gchar const* path, GError** error) {
	Lookup lookup = { 0 };
	gint rc = 0;
	pdf_document* doc = NULL;

	doc = sond_file_part_pdf_open_document(ctx,
			sfp_pdf, FALSE, error);
	if (!doc)
		return NULL;

	lookup.path_search = path;
	lookup.addresses = pdf_emb_addresses_new(ctx, doc, error);
	if (!lookup.addresses) {
		pdf_drop_document(ctx, doc);
		return NULL;
	}
	rc = pdf_walk_embedded_files(ctx, doc, lookup_embedded_file, &lookup, error);
	if (!rc && !lookup.stream) { //Ersatzsuche über den Dateinamen
		lookup.by_filename = TRUE;
		rc = pdf_walk_embedded_files(ctx, doc, lookup_embedded_file, &lookup, error);
	}
	g_hash_table_destroy(lookup.addresses);
	pdf_drop_document(ctx, doc);
	if (rc)
		return NULL;

	if (!lookup.stream) { //Datei nicht gefunden
		g_set_error(error, g_quark_from_static_string("sond"),
				0, "%s\nembedded file '%s' nicht gefunden", __func__, path);

		return NULL;
	}

	return lookup.stream;
}

typedef struct {
	gchar const* path;
	fz_buffer* buf;
	gboolean found;
	gboolean by_filename;
	GHashTable* addresses;
} Modify;

static gint delete_embedded_file(fz_context* ctx, pdf_obj*names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	pdf_obj* EF_F = NULL;
	gchar const* path_embedded = NULL;
	Modify* modify = (Modify*) data;

	EF_F = pdf_get_EF_F(ctx, val, &path_embedded, error);
	if (!EF_F)
		return -1;

	if (emb_matches(modify->addresses, val, path_embedded, modify->path,
			modify->by_filename)) {
		gint index = 0;

		fz_try(ctx)
			index = pdf_array_find(ctx, names, key);
		fz_catch(ctx)
			ERROR_PDF

		if (index == -1) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nkey nicht gefunden", __func__);

			return -1;
		}

		fz_try(ctx) {
			pdf_array_delete(ctx, names, index);
			pdf_array_delete(ctx, names, index);
		}
		fz_catch(ctx)
			ERROR_PDF

		modify->found = TRUE;

		return 1;
	}

	return 0;
}

static gint modify_embedded_file(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	pdf_obj* EF_F = NULL;
	gchar const* path_embedded = NULL;
	Modify* modify = (Modify*) data;

	EF_F = pdf_get_EF_F(ctx, val, &path_embedded, error);
	if (!EF_F)
		return -1;

	if (emb_matches(modify->addresses, val, path_embedded, modify->path,
			modify->by_filename)) {
		pdf_document* doc = NULL;

		doc = pdf_pin_document(ctx, EF_F);
		if (!doc) {
			g_set_error(error, g_quark_from_static_string("mupdf"),
					fz_caught(ctx), "%s\n%s", __func__,
					fz_caught_message(ctx));

			return -1;
		}
		fz_try(ctx)
			pdf_update_stream(ctx, doc, EF_F, modify->buf, 0);
		fz_always(ctx)
			pdf_drop_document(ctx, doc);
		fz_catch(ctx) {
			g_set_error(error, g_quark_from_static_string("mupdf"),
					fz_caught(ctx), "%s\n%s", __func__,
					fz_caught_message(ctx));

			return -1;
		}

		modify->found = TRUE;

		return 1;
	}

	return 0;
}

static fz_buffer* sond_file_part_pdf_mod_emb_file(SondFilePartPDF* sfp_pdf,
		fz_context* ctx, gchar const* path, fz_buffer* buf, GError** error) {
	pdf_document* doc = NULL;
	gint rc = 0;
	fz_buffer* buf_out = NULL;
	Modify modify = { path, buf, FALSE, FALSE, NULL };

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, TRUE, error);
	if (!doc)
		return NULL;

	modify.addresses = pdf_emb_addresses_new(ctx, doc, error);
	if (!modify.addresses) {
		pdf_drop_document(ctx, doc);
		return NULL;
	}

	//mod embedded file - erst über die Adresse, sonst über den Dateinamen
	rc = pdf_walk_embedded_files(ctx, doc,
			(buf) ? modify_embedded_file : delete_embedded_file, &modify, error);
	if (!rc && !modify.found) {
		modify.by_filename = TRUE;
		rc = pdf_walk_embedded_files(ctx, doc,
				(buf) ? modify_embedded_file : delete_embedded_file, &modify, error);
	}
	g_hash_table_destroy(modify.addresses);
	if (rc) {
		pdf_drop_document(ctx, doc);
		return NULL;
	}

	if (!modify.found) {
		pdf_drop_document(ctx, doc);
		g_set_error(error, g_quark_from_static_string("sond"),
				0, "%s\nembedded file '%s' nicht gefunden", __func__, path);

		return NULL;
	}

	if (!buf) {
		//Löschen: has_children direkt aus dem noch offenen (bereits
		//geänderten) doc ermitteln - billiger zweiter Walk über die schon
		//geparste Namens-Struktur, erspart ein komplettes Neu-Öffnen von
		//der Platte nur für diese Prüfung. Schlägt der Walk fehl, bleibt
		//has_children unverändert - das darf die eigentliche Löschung
		//(oben bereits erfolgreich) nicht als fehlgeschlagen erscheinen
		//lassen.
		gboolean has_emb_file = FALSE;
		GError* error_check = NULL;

		if (!pdf_walk_embedded_files(ctx, doc, test_for_emb_files,
				&has_emb_file, &error_check)) {
			SondFilePartPrivate* sfp_priv =
					sond_file_part_get_instance_private(SOND_FILE_PART(sfp_pdf));
			sfp_priv->has_children = has_emb_file;
		} else {
			LOG_WARN("%s\n", error_check ? error_check->message : "(kein Fehler gesetzt)");
			g_clear_error(&error_check);
		}
	}

	//write pdf to other buffer
	buf_out = pdf_doc_to_buf(ctx, doc, error);
	pdf_drop_document(ctx, doc);
	if (!buf_out)
		return NULL;

	return buf_out;
}

/* path_old: Adresse des umzubenennenden Eintrags (NULL beim Einfügen),
 * path_new: neuer Dateiname */
typedef struct {
	gchar const* path_old;
	gchar const* path_new;
	gboolean found;
	gboolean by_filename;
	GHashTable* addresses;
} Rename;

/* Ist path_new als Dateiname oder als Schlüssel schon vergeben (außer beim
 * Eintrag path_old selbst)? Beides muss frei sein, damit Schlüssel =
 * Dateiname gelten kann. */
static gint look_for_embedded_file(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	pdf_obj* EF_F = NULL;
	gchar const* path_embedded = NULL;
	gchar const* key_text = NULL;
	Rename* rename = (Rename*) data;

	EF_F = pdf_get_EF_F(ctx, val, &path_embedded, error);
	if (!EF_F)
		return -1;

	if (rename->path_old && (!g_strcmp0(path_embedded, rename->path_old) ||
			emb_matches(rename->addresses, val, path_embedded, rename->path_old, FALSE)))
		return 0; //der Eintrag selbst

	fz_try(ctx)
		key_text = pdf_to_text_string(ctx, key);
	fz_catch(ctx)
		key_text = NULL;

	if (!g_strcmp0(path_embedded, rename->path_new) ||
			!g_strcmp0(key_text, rename->path_new)) {
		rename->found = TRUE;
		return 1;
	}

	return 0;
}

static gint rename_embedded_file(fz_context* ctx, pdf_obj* names, pdf_obj* key,
		pdf_obj* val, gpointer data, GError** error) {
	gchar const* path_tmp = NULL;
	pdf_obj* F = NULL;
	pdf_obj* UF = NULL;
	Rename* rename = (Rename*) data;

	if (!pdf_is_dict(ctx, val)) {
		g_set_error(error, g_quark_from_static_string("sond"),
				0, "%s\nnamestree malformed", __func__);
		return -1;
	}

	fz_try(ctx) {
		F = pdf_dict_get(ctx, val, PDF_NAME(F));
		UF = pdf_dict_get(ctx, val, PDF_NAME(UF));

		if (pdf_is_string(ctx, UF))
			path_tmp = pdf_to_text_string(ctx, UF);
		else if (pdf_is_string(ctx, F))
			path_tmp = pdf_to_text_string(ctx, F);
	}
	fz_catch(ctx) {
		g_set_error(error, g_quark_from_static_string("mupdf"),
				fz_caught(ctx), "%s\n%s", __func__,
				fz_caught_message(ctx));

		return -1;
	}

	if (!path_tmp) {
		g_set_error(error, SOND_ERROR, 0, "%s\nEingebettete Datei hat keinen Pfad",
				__func__);
		return -1;
	}

	if (!emb_matches(rename->addresses, val, path_tmp, rename->path_old,
			rename->by_filename))
		return 0; //nächstes

	/* Nur /F und /UF - den Schlüssel gleicht pdf_doc_to_buf() beim
	 * Schreiben an den neuen Dateinamen an (pdf_emb_normalize_keys()) */
	fz_try(ctx) {
		pdf_dict_put_text_string(ctx, val, PDF_NAME(F), rename->path_new);
		pdf_dict_put_text_string(ctx, val, PDF_NAME(UF), rename->path_new);
	}
	fz_catch(ctx) {
		g_set_error(error, g_quark_from_static_string("mupdf"),
				fz_caught(ctx), "%s\n%s", __func__,
				fz_caught_message(ctx));

		return -1;
	}

	rename->found = TRUE;

	return 1;
}

static gint sond_file_part_pdf_rename_embedded_file(SondFilePartPDF* sfp_pdf,
		gchar const* path_old, gchar const* path_new, GError** error) {
	gint rc = 0;
	fz_context* ctx = NULL;
	pdf_document* doc = NULL;
	Rename rename = { path_old, path_new, FALSE, FALSE, NULL };

	ctx = fz_new_context(NULL, NULL, FZ_STORE_UNLIMITED);
	if (!ctx) {
		g_set_error(error, g_quark_from_static_string("mupdf"), 0,
				"%s\nfz_new_context gibt NULL zurück", __func__);
		return -1;
	}

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, TRUE, error);
	if (!doc) {
		fz_drop_context(ctx);
		return -1;
	}

	rename.addresses = pdf_emb_addresses_new(ctx, doc, error);
	if (!rename.addresses) {
		pdf_drop_document(ctx, doc);
		fz_drop_context(ctx);
		return -1;
	}

	//erster Durchgang: gibt's schon embFile mit Namen, in den umgenannt werden soll?
	rc = pdf_walk_embedded_files(ctx, doc, look_for_embedded_file,
			&rename, error);
	if (rc) {
		g_hash_table_destroy(rename.addresses);
		pdf_drop_document(ctx, doc);
		fz_drop_context(ctx);

		return -1;
	}

	if (rename.found) { //Ziel-Datei existiert schon!
		g_hash_table_destroy(rename.addresses);
		pdf_drop_document(ctx, doc);
		fz_drop_context(ctx);
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
				"%s\nDatei '%s' existiert bereits als embedded file",
				__func__, rename.path_new);

		return -1;
	}

	//erst über die Adresse, sonst über den Dateinamen
	rc = pdf_walk_embedded_files(ctx, doc, rename_embedded_file,
			&rename, error);
	if (!rc && !rename.found) {
		rename.by_filename = TRUE;
		rc = pdf_walk_embedded_files(ctx, doc, rename_embedded_file,
				&rename, error);
	}
	if (!rc && !rename.found) {
		g_set_error(error, SOND_ERROR, 0,
				"%s\nembedded file '%s' nicht gefunden", __func__, path_old);
		rc = -1;
	}
	g_hash_table_destroy(rename.addresses);
	if (rc) {
		pdf_drop_document(ctx, doc);
		fz_drop_context(ctx);
		return -1;
	}

	rc = sond_file_part_pdf_save_and_close(ctx, doc, sfp_pdf, error);
	fz_drop_context(ctx);
	if (rc)
		return -1;

	return 0;
}

static gint sond_file_part_pdf_insert_embedded_file(SondFilePartPDF* sfp_pdf,
		fz_context* ctx, fz_buffer* buf, gchar const* filename,
		gchar const* mime_type, GError** error) {
	gint rc = 0;
	pdf_document* doc = NULL;
	Rename look = { NULL, filename, FALSE, FALSE, NULL };

	doc = sond_file_part_pdf_open_document(ctx, sfp_pdf, TRUE, error);
	if (!doc)
		return -1;

	/* Name muss als Dateiname und als Schlüssel frei sein, damit Adresse =
	 * Dateiname gilt. G_IO_ERROR_EXISTS lässt die
	 * Suffix-Logik beim Einfügen (sond_treeviewfm.c) einen neuen Namen
	 * versuchen. look.path_old ist NULL, die Adresstabelle wird nicht
	 * gebraucht. */
	rc = pdf_walk_embedded_files(ctx, doc, look_for_embedded_file, &look, error);
	if (rc) {
		pdf_drop_document(ctx, doc);
		return -1;
	}
	if (look.found) {
		pdf_drop_document(ctx, doc);
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
				"%s\nDatei '%s' existiert bereits als embedded file",
				__func__, filename);
		return -1;
	}

	rc = pdf_insert_emb_file(ctx, doc, buf, filename, mime_type, error);
	if (rc) {
		pdf_drop_document(ctx, doc);
		return -1;
	}

	rc = sond_file_part_pdf_save_and_close(ctx, doc, sfp_pdf, error);
	if (rc)
		return -1;

	//erfolgreich eingefügt - PDF hat jetzt in jedem Fall mindestens dieses
	//eine embedded file, ein erneutes Prüfen/Öffnen ist dafür nicht nötig
	{
		SondFilePartPrivate* sfp_priv =
				sond_file_part_get_instance_private(SOND_FILE_PART(sfp_pdf));
		sfp_priv->has_children = TRUE;
	}

	return 0;
}

//GMessage
typedef struct {
	GMimeMessage* message;
} SondFilePartGMessagePrivate;

G_DEFINE_TYPE_WITH_PRIVATE(SondFilePartGMessage, sond_file_part_gmessage, SOND_TYPE_FILE_PART)

static void sond_file_part_gmessage_init(SondFilePartGMessage *self) {
	SondFilePartPrivate *sfp_priv =
			sond_file_part_get_instance_private(SOND_FILE_PART(self));

	sfp_priv->arr_opened_files = g_ptr_array_new( );

	return;
}

static void sond_file_part_gmessage_finalize(GObject* object) {
	SondFilePartGMessage* sfp_gmessage = SOND_FILE_PART_GMESSAGE(object);
	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	if (sfp_gmessage_priv->message)
		g_object_unref(sfp_gmessage_priv->message);

	G_OBJECT_CLASS(sond_file_part_gmessage_parent_class)->finalize(object);

	return;
}

static void sond_file_part_gmessage_class_init(SondFilePartGMessageClass *klass) {
	G_OBJECT_CLASS(klass)->finalize = sond_file_part_gmessage_finalize;

	return;
}

static gint sond_file_part_gmessage_open(SondFilePartGMessage* sfp_gmessage,
		gboolean persist, GError** error) {
	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	if (sfp_gmessage_priv->message) {
		if (persist)
			return 0;
		else
			return 1;
	}

	SondFilePart* sfp_parent = sond_file_part_get_parent(SOND_FILE_PART(sfp_gmessage));

	if (!sfp_parent && !persist) {
		/* Filesystem: direkt über GMimeStream, ohne Zwischenpuffer */
		gchar* full_path = sond_file_part_fs_path(sond_file_part_get_path(SOND_FILE_PART(sfp_gmessage)));
		FILE* f = sond_fopen(full_path, "rb", error);
		g_free(full_path);
		if (!f)
			return -1;
		/* g_mime_stream_file_new übernimmt Eigentümerschaft an f,
		 * schließt es beim Zerstören des Streams */
		GMimeStream* gmime_stream = g_mime_stream_file_new(f);
		if (!gmime_stream) {
			fclose(f);
			g_set_error(error, SOND_ERROR, 0,
					"%s\ng_mime_stream_file_new fehlgeschlagen", __func__);
			return -1;
		}
		GMimeParser* parser = g_mime_parser_new_with_stream(gmime_stream);
		g_object_unref(gmime_stream);
		if (!parser) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\ng_mime_parser_new_with_stream fehlgeschlagen", __func__);
			return -1;
		}
		sfp_gmessage_priv->message = g_mime_parser_construct_message(parser, NULL);
		g_object_unref(parser);
		if (!sfp_gmessage_priv->message) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\ng_mime_parser_construct_message fehlgeschlagen", __func__);
			return -1;
		}
	} else {
		/* Verschachtelt: über GBytes */
		GBytes* bytes = sond_file_part_get_bytes(SOND_FILE_PART(sfp_gmessage), error);
		if (!bytes)
			return -1;

		gsize len = 0;
		gconstpointer data = g_bytes_get_data(bytes, &len);
		sfp_gmessage_priv->message = gmessage_open((const guchar*)data, len);
		g_bytes_unref(bytes);

		if (!sfp_gmessage_priv->message) {
			g_set_error(error, SOND_ERROR, 0,
					"%s\nGMessage öffnen fehlgeschlagen", __func__);
			return -1;
		}
	}

    return 0;
}

static gint sond_file_part_gmessage_test_for_multipart(SondFilePartGMessage* sfp_gmessage,
		GError** error) {
	gint rc = 0;

	SondFilePartPrivate* sfp_priv =
			sond_file_part_get_instance_private(SOND_FILE_PART(sfp_gmessage));
	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	rc = sond_file_part_gmessage_open(sfp_gmessage, FALSE, error);
	if (rc == -1)
		return -1;

	//Auch wenn nur ein einziger part, ist es ein Kind von Message
	sfp_priv->has_children = (g_mime_message_get_mime_part(sfp_gmessage_priv->message) != NULL);

	if (rc == 0) { //nur zerstören, wenn diese Funktion Message geöffnet hat!
		g_object_unref(sfp_gmessage_priv->message);
		sfp_gmessage_priv->message = NULL;
	}

	return 0;
}

static GMimeObject* sond_file_part_gmessage_lookup_part_by_path(
		SondFilePartGMessage* sfp_gmessage, gchar const* path, GError** error) {
	gint rc = 0;
	GMimeObject* object = NULL;

	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	rc = sond_file_part_gmessage_open(sfp_gmessage, TRUE, error);
	if (rc)
		return NULL;

	object = gmessage_lookup_part_by_path(sfp_gmessage_priv->message, path, error);
	if (!object)
		return NULL;

	return object;
}

gint sond_file_part_gmessage_load_path(SondFilePartGMessage* sfp_gmessage,
		gchar const* path, GPtrArray** arr_mime_parts, GError** error) {
	GMimeObject* object = NULL;

	g_return_val_if_fail(sfp_gmessage, -1);
	/* path darf NULL sein - bedeutet "oberste Ebene der .eml" (Root-Mime-
	 * Objekt der Message), wird von lookup_path() (sond_gmessage_helper.c)
	 * bereits korrekt behandelt ("if (!path) return object;"). Jeder
	 * Top-Level-.eml-Tree-Knoten wird mit path_or_section==NULL angelegt
	 * (sond_treeviewfm.c, sond_tvfm_item_create() - Konvention wie bei PDF/
	 * "//"), eine Assertion hier hätte JEDE Expansion eines .eml auf
	 * oberster Ebene abgelehnt. */
	g_return_val_if_fail(arr_mime_parts, -1);

	object = sond_file_part_gmessage_lookup_part_by_path(
				sfp_gmessage, path, error);
	if (!object)
		return -1;

	*arr_mime_parts = g_ptr_array_new_with_free_func(g_object_unref);

	if (GMIME_IS_MESSAGE_PART(object) || GMIME_IS_PART(object)) {
		g_ptr_array_add(*arr_mime_parts, object);

		return 0;
	}

	if (GMIME_IS_MULTIPART(object)) {
		for (gint i = 0; i < g_mime_multipart_get_count(GMIME_MULTIPART(object)); i++) {
			GMimeObject* mime_part = g_mime_multipart_get_part(GMIME_MULTIPART(object), i);

			g_ptr_array_add(*arr_mime_parts, g_object_ref(mime_part));
		}

		g_object_unref(object);
	}
	else {
		g_ptr_array_unref(*arr_mime_parts);
		g_object_unref(object);
		g_set_error(error, SOND_ERROR, 0,
				"%s\nPart mit Pfad '%s' ist kein Multipart",
				__func__, path);
		return -1;
	}

	return 0;
}

static GBytes* sond_file_part_gmessage_to_bytes(SondFilePartGMessage* sfp_gmessage,
		GError** error) {
	gsize length = 0;

	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	if (!sfp_gmessage_priv->message) {
		g_set_error(error, SOND_ERROR, 0, "%s\nGMessage nicht geöffnet", __func__);
		return NULL;
	}

	GMimeStream* stream = g_mime_stream_mem_new();

	length = g_mime_object_write_to_stream(GMIME_OBJECT(sfp_gmessage_priv->message),
			NULL, stream);
	if (length < 0) {
		g_set_error(error, SOND_ERROR, 0, "%s\nFehler beim Schreiben der Message in stream",
				__func__);
		g_object_unref(stream);
		return NULL;
	}
	else if (length == 0) {
		g_set_error(error, SOND_ERROR, 0, "%s\n0 bytes in stream geschrieben", __func__);
		g_object_unref(stream);
		return NULL;
	}

	GByteArray* byte_array = g_mime_stream_mem_get_byte_array(GMIME_STREAM_MEM(stream));
	GBytes* result = g_bytes_new(byte_array->data, byte_array->len);
	g_object_unref(stream);

	return result;
}

static GBytes* sond_file_part_gmessage_mod_part(SondFilePartGMessage* sfp_gmessage,
		gchar const* path, GBytes* bytes, GError** error) {
	gint rc = 0;

	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	rc = sond_file_part_gmessage_open(sfp_gmessage, TRUE, error);
	if (rc)
		return NULL;

	gsize data_len = 0;
	gconstpointer data = bytes ? g_bytes_get_data(bytes, &data_len) : NULL;

	rc = gmessage_mod_part(sfp_gmessage_priv->message, path,
			(guchar*)data, data_len, error);
	if (rc)
		return NULL;

	if (!bytes) {
		//Löschen: has_children direkt aus der noch offenen (bereits
		//geänderten) message ermitteln, wie test_for_multipart() das für
		//den frisch geöffneten Fall auch tut - erspart ein erneutes
		//Öffnen/Parsen nur für diese Prüfung
		SondFilePartPrivate* sfp_priv =
				sond_file_part_get_instance_private(SOND_FILE_PART(sfp_gmessage));
		sfp_priv->has_children =
				(g_mime_message_get_mime_part(sfp_gmessage_priv->message) != NULL);
	}

	GBytes* result = sond_file_part_gmessage_to_bytes(sfp_gmessage, error);
	if (!result)
		return NULL;

	return result;
}


static gint sond_file_part_gmessage_save(SondFilePartGMessage* sfp_gmessage,
		GError** error) {
	GBytes* bytes = NULL;
	gint rc = 0;

	bytes = sond_file_part_gmessage_to_bytes(sfp_gmessage, error);
	if (!bytes)
		return -1;

	rc = sond_file_part_replace(SOND_FILE_PART(sfp_gmessage), bytes, error);
	g_bytes_unref(bytes);
	if (rc)
		return -1;

	return 0;
}

static gint sond_file_part_gmessage_rename_file(SondFilePartGMessage* sfp_gmessage,
		gchar const* path_old, gchar const* path_new, GError** error) {
	gint rc = 0;

	SondFilePartGMessagePrivate* sfp_gmessage_priv =
			sond_file_part_gmessage_get_instance_private(sfp_gmessage);

	rc = sond_file_part_gmessage_open(sfp_gmessage, TRUE, error);
	if (rc)
		return -1;

	rc = gmessage_set_filename(sfp_gmessage_priv->message, path_old, path_new, error);
	if (rc)
		return -1;

	rc = sond_file_part_gmessage_save(sfp_gmessage, error);
	if (rc)
		return -1;

	return 0;
}

/*
 * Leafs
 */
typedef struct {
	gchar* mime_type;
} SondFilePartLeafPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(SondFilePartLeaf, sond_file_part_leaf, SOND_TYPE_FILE_PART)

static void sond_file_part_leaf_finalize(GObject *self) {
	SondFilePartLeafPrivate *sfp_leaf_priv =
			sond_file_part_leaf_get_instance_private(SOND_FILE_PART_LEAF(self));

	g_free(sfp_leaf_priv->mime_type);

	G_OBJECT_CLASS(sond_file_part_leaf_parent_class)->finalize(self);

	return;
}

static void sond_file_part_leaf_class_init(SondFilePartLeafClass *klass) {
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->finalize = sond_file_part_leaf_finalize;

	return;
}

static void sond_file_part_leaf_init(SondFilePartLeaf* self) {

	return;
}

gchar const* sond_file_part_leaf_get_mime_type(SondFilePartLeaf *sfp_leaf) {
	SondFilePartLeafPrivate *sfp_leaf_priv = NULL;

	g_return_val_if_fail(sfp_leaf, NULL);

	sfp_leaf_priv = sond_file_part_leaf_get_instance_private(sfp_leaf);

	return sfp_leaf_priv->mime_type;
}

void sond_file_part_leaf_set_mime_type(SondFilePartLeaf* sfp_leaf, gchar const* mime_type) {
	SondFilePartLeafPrivate* sfp_leaf_priv = NULL;

	g_return_if_fail(sfp_leaf);

	sfp_leaf_priv = sond_file_part_leaf_get_instance_private(sfp_leaf);

	g_free(sfp_leaf_priv->mime_type);
	sfp_leaf_priv->mime_type = g_strdup(mime_type);

	return;
}

/* Öffnet mit dem Standardprogramm bzw. "Öffnen mit" des Betriebssystems, ohne eigenen Viewer
 * (GTK-frei). Teile in Containern über eine schreibgeschützte Temp-Datei. */
gint sond_file_part_open_external(SondFilePart* sfp, gboolean open_with,
		GError** error) {
	g_autofree gchar* path = NULL;

	g_return_val_if_fail(sfp, -1);

	if (!sond_file_part_get_parent(sfp)) //Datei im Filesystem
		path = sond_file_part_fs_path(sond_file_part_get_path(sfp));
	else { //Datei in zip/pdf/gmessage
		path = sond_file_part_write_to_tmp_file(sfp, TRUE, error);
		if (!path)
			return -1;
	}

	if (!sond_open(path, open_with, error)) {
		if (sond_file_part_get_parent(sfp)) { //tmp-Datei wurde erzeugt
			GError* error_rem = NULL;

			if (!sond_tmp_remove(path, &error_rem)) {
				LOG_WARN("Datei '%s' konnte nicht gelöscht werden: %s",
						path, error_rem ? error_rem->message : "(kein Fehler gesetzt)");
				g_clear_error(&error_rem);
			}
		}

		return -1;
	}

	//Kopie aus einem Container: löschen, sobald keine Anwendung sie mehr hält
	if (sond_file_part_get_parent(sfp))
		sond_tmp_register(path);

	return 0;
}
