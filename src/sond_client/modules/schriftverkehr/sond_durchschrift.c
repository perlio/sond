/*
 sond (sond_durchschrift.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_durchschrift.h"

#include <string.h>

#include "sond_ausfertigen.h"
#include "sond_mail_fenster.h"
#include "sond_email_fenster.h"
#include "sond_schriftverkehr_server.h"
#include "../vorrat/sond_aufgabe_server.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../../../sond_file_helper.h"

#define VORLAGE_EMAIL_DURCHSCHRIFT "E-Mail Durchschrift.txt"

static const gchar *MAILTEXT =
		"{{anrede}}\n\nanbei erhalten Sie zur Kenntnisnahme eine Durchschrift {{schreiben}}.\n\n"
		"Mit freundlichen Grüßen\n";

static void melden(GtkWindow *parent, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s: %s", was, grund);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
	g_clear_error(error);
}

/* "des hier am ... eingegangenen Schreibens (Absender)" bzw. "unseres Schreibens an ..." */
static gchar* schreiben_nennen(const SondDokument *o) {
	g_autofree gchar *tag = o->datum ? sond_zeitpunkt_anzeige(o->datum) : g_strdup("");
	const gchar *an = o->empfaenger && o->empfaenger->len ?
			((SondEmpfaenger*) g_ptr_array_index(o->empfaenger, 0))->name : NULL;

	if (strlen(tag) > 10)   /* ohne Uhrzeit */
		tag[10] = '\0';
	if (g_strcmp0(o->richtung, "eingang") == 0)
		return g_strdup_printf("des hier am %s eingegangenen Schreibens%s%s%s", tag,
				o->von_name ? " (" : "", o->von_name ? o->von_name : "",
				o->von_name ? ")" : "");

	return g_strdup_printf("unseres Schreibens%s%s vom %s", an ? " an " : "", an ? an : "", tag);
}

/* Vorlage für den Mailtext; fehlt sie, wird sie angelegt (g_free) */
static gchar* mail_vorlage(const gchar *vorlagen_dir) {
	g_autofree gchar *pfad = NULL;
	gchar *text = NULL;

	if (!vorlagen_dir)
		return g_strdup(MAILTEXT);
	pfad = g_build_filename(vorlagen_dir, VORLAGE_EMAIL_DURCHSCHRIFT, NULL);
	if (g_file_get_contents(pfad, &text, NULL, NULL) && g_utf8_validate(text, -1, NULL))
		return text;
	g_free(text);
	if (!sond_exists(pfad) && sond_mkdir_with_parents(vorlagen_dir, NULL))
		g_file_set_contents(pfad, MAILTEXT, -1, NULL);

	return g_strdup(MAILTEXT);
}

gchar* sond_durchschrift_mailtext(const gchar *vorlagen_dir, const gchar *anrede,
		const SondDokument *original) {
	g_autofree gchar *vorlage = mail_vorlage(vorlagen_dir);
	g_autofree gchar *was = schreiben_nennen(original);
	GString *text = g_string_new(vorlage);

	g_string_replace(text, "{{anrede}}",
			anrede && anrede[0] ? anrede : "Sehr geehrte Damen und Herren,", 0);
	g_string_replace(text, "{{schreiben}}", was, 0);

	return g_string_free(text, FALSE);
}

/* ---- unversandtes Ergebnis verwerfen ------------------------------------------------------- */

typedef struct {
	SondClient *client;
	GtkWindow *parent;
	gint64 akte_id;
	SondDokument *brief;
	gboolean abbrechbar;
	void (*weiter)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
} Verwerfen;

static void verwerfen_ende(Verwerfen *v) {
	if (v->frei)
		v->frei(v->user_data);
	g_clear_object(&v->client);
	g_clear_object(&v->parent);
	sond_dokument_free(v->brief);
	g_free(v);
}

/* erst der Knoten, dann die Dateien: scheitert es, bleibt eher eine Datei als eine Lücke */
static gboolean verwerfen(Verwerfen *v, GError **error) {
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *odt = NULL;
	g_autoptr(SondGraphNode) node = NULL;

	if (!sond_mail_verzeichnisse(v->client, v->akte_id, &akte_dir, &vorlagen_dir, error))
		return FALSE;
	if (sond_dokument_entwurf(v->brief))
		odt = g_build_filename(akte_dir, sond_dokument_entwurf(v->brief), NULL);
	if (odt && sond_exists(odt) && sond_ausfertigen_offen(odt)) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_BUSY,
				"Der Entwurf ist noch geöffnet.");

		return FALSE;
	}
	if (!sond_client_lock_node(v->client, v->brief->id, "Verwerfen", error))
		return FALSE;
	node = sond_client_load_node(v->client, v->brief->id, error);
	if (!node || !sond_client_delete_node(v->client, node, error)) {
		sond_client_unlock_node(v->client, v->brief->id, NULL);

		return FALSE;
	}
	for (guint i = 0; v->brief->dateien && v->brief->dateien[i]; i++) {
		g_autofree gchar *pfad = g_build_filename(akte_dir, v->brief->dateien[i], NULL);

		if (sond_exists(pfad) && !sond_remove(pfad, error)) {
			g_prefix_error(error, "%s nicht gelöscht: ", v->brief->dateien[i]);

			return FALSE;
		}
	}

	return TRUE;
}

static void on_verwerfen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Verwerfen *v = user_data;
	gint knopf = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL);
	GError *error = NULL;

	/* Knöpfe: "Abbrechen" (nur wenn abbrechbar), "Behalten", "Verwerfen" */
	if (!v->abbrechbar)
		knopf++;
	if (knopf != 0) {
		if (knopf == 2 && !verwerfen(v, &error))
			melden(v->parent, "Nicht (vollständig) verworfen", &error);
		v->weiter(v->user_data);
	}
	verwerfen_ende(v);
}

void sond_durchschrift_aufraeumen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, gboolean abbrechbar, void (*weiter)(gpointer), gpointer user_data,
		GDestroyNotify frei) {
	Verwerfen *v = g_new0(Verwerfen, 1);
	SondAufgabe *a = sond_aufgabe_server_laden(client, aufgabe_id, NULL);
	const gchar *mit_abbrechen[] = { "Abbrechen", "Behalten", "Verwerfen", NULL };
	g_autoptr(GtkAlertDialog) frage = NULL;

	v->client = g_object_ref(client);
	v->parent = parent ? g_object_ref(parent) : NULL;
	v->akte_id = akte_id;
	v->abbrechbar = abbrechbar;
	v->weiter = weiter;
	v->user_data = user_data;
	v->frei = frei;
	for (guint i = 0; a && !v->brief && a->ergebnisse && a->ergebnisse[i]; i++) {
		SondDokument *brief = sond_schriftverkehr_laden_dokument(client,
				g_ascii_strtoll(a->ergebnisse[i], NULL, 10), NULL);

		if (brief && (sond_dokument_unversandt(brief) || sond_email_ist_entwurf(brief)))
			v->brief = brief;
		else
			sond_dokument_free(brief);
	}
	sond_aufgabe_free(a);
	if (!v->brief || akte_id <= 0) {
		weiter(user_data);
		verwerfen_ende(v);

		return;
	}
	frage = gtk_alert_dialog_new("Unversandte Durchschrift verwerfen?");
	{
		g_autofree gchar *text = g_strdup_printf("\"%s\" ist nicht versandt worden. Verwerfen "
				"löscht das Dokument und seine Dateien.", sond_dokument_titel(v->brief));

		gtk_alert_dialog_set_detail(frage, text);
	}
	gtk_alert_dialog_set_buttons(frage, abbrechbar ? mit_abbrechen : mit_abbrechen + 1);
	gtk_alert_dialog_set_cancel_button(frage, 0);
	gtk_alert_dialog_choose(frage, parent, NULL, on_verwerfen_antwort, v);
}
