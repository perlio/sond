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
#include "sond_dokument.h"
#include "sond_drucken.h"
#include "sond_mail_fenster.h"
#include "sond_ausgang_fenster.h"
#include "sond_schreiben_fenster.h"
#include "sond_schriftverkehr_server.h"
#include "../vorrat/sond_aufgabe_server.h"
#include "../akte/sond_akte_beteiligte_fenster.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../sond_import.h"
#include "../../../sond_file_helper.h"

#define VORLAGE_EMAIL_DURCHSCHRIFT "E-Mail Durchschrift.txt"

static const gchar *MAILTEXT =
		"{{anrede}}\n\nanbei erhalten Sie zur Kenntnisnahme eine Durchschrift {{schreiben}}.\n\n"
		"Mit freundlichen Grüßen\n";

typedef struct {
	SondClient *client;
	gint64 akte_id, an_id, aufgabe_id;
	SondDokument *original;
	gchar *email;               /* NULL: Kontakt ohne Adresse */
	gchar *akte_dir, *vorlagen_dir;
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
	GtkWidget *fenster, *weg, *status, *weiter, *abbrechen;
	/* Post: das Anschreiben, während es ausgefertigt wird */
	SondDokument *brief;
	gchar *odt, *pdf, *pdf_relativ, *iso, *deutsch;
} Durchschrift;

enum { WEG_EMAIL, WEG_POST };

static void melden(GtkWindow *parent, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s: %s", was, grund);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
	g_clear_error(error);
}

static void durchschrift_free(gpointer data) {
	Durchschrift *d = data;

	if (d->frei)
		d->frei(d->user_data);
	g_clear_object(&d->client);
	sond_dokument_free(d->original);
	sond_dokument_free(d->brief);
	g_free(d->email);
	g_free(d->akte_dir);
	g_free(d->vorlagen_dir);
	g_free(d->odt);
	g_free(d->pdf);
	g_free(d->pdf_relativ);
	g_free(d->iso);
	g_free(d->deutsch);
	g_free(d);
}

static void status(Durchschrift *d, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(d->status), text);
}

static void fehler(Durchschrift *d, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	status(d, text);
	g_clear_error(error);
}

static void gesperrt(Durchschrift *d, gboolean laeuft) {
	gtk_widget_set_sensitive(d->weiter, !laeuft);
	gtk_widget_set_sensitive(d->abbrechen, !laeuft);
	gtk_window_set_deletable(GTK_WINDOW(d->fenster), !laeuft);
}

static void schliessen(gpointer user_data) {
	Durchschrift *d = user_data;

	if (d->fertig)
		d->fertig(d->user_data);
	gtk_window_destroy(GTK_WINDOW(d->fenster));
}

/* versandt: der Auftrag ist erledigt (ggf. schon beim Versandvermerk), das Fenster zu */
static void abschliessen(Durchschrift *d) {
	GError *error = NULL;
	SondAufgabe *a = sond_aufgabe_server_laden(d->client, d->aufgabe_id, &error);

	if (!a || (sond_aufgabe_offen(a)
			&& !sond_aufgabe_server_ausfuehren(d->client, a, &error))) {
		fehler(d, "Versandt, aber der Auftrag ist noch offen", &error);
		sond_aufgabe_free(a);
		gtk_widget_set_sensitive(d->weiter, FALSE);

		return;
	}
	sond_aufgabe_free(a);
	gesperrt(d, TRUE);
	/* nach dem E-Mail-Versand kann ein angefangenes Anschreiben übrig sein */
	sond_durchschrift_aufraeumen(GTK_WINDOW(d->fenster), d->client, d->akte_id, d->aufgabe_id,
			FALSE, schliessen, d, NULL);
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

/* ---- per E-Mail ------------------------------------------------------------------------------ */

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

static gchar* mail_text(Durchschrift *d) {
	GPtrArray *kanten = sond_client_load_edges(d->client, d->akte_id, "Beteiligter", FALSE,
			NULL);
	g_autofree gchar *name = NULL, *block = NULL, *anrede = NULL;
	g_autofree gchar *vorlage = mail_vorlage(d->vorlagen_dir);
	g_autofree gchar *was = schreiben_nennen(d->original);
	GString *text = g_string_new(vorlage);

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);

		if (sond_graph_node_get_id(en->node) != d->an_id)
			continue;
		sond_akte_beteiligte_anschreiben(d->client, d->an_id, en->edge, &name, &block, &anrede,
				NULL);
		break;
	}
	g_clear_pointer(&kanten, g_ptr_array_unref);
	g_string_replace(text, "{{anrede}}",
			anrede ? anrede : "Sehr geehrte Damen und Herren,", 0);
	g_string_replace(text, "{{schreiben}}", was, 0);

	return g_string_free(text, FALSE);
}

static void on_versandt(gpointer user_data) {
	abschliessen(user_data);
}

/* "Jetzt senden?" für die erzeugte E-Mail @id; übernimmt nichts */
static void mail_senden_fragen(Durchschrift *d, gint64 id) {
	GError *error = NULL;
	SondDokument *mail = sond_schriftverkehr_laden_dokument(d->client, id, &error);

	if (!mail) {
		fehler(d, "E-Mail nicht geladen", &error);

		return;
	}
	status(d, "Die E-Mail ist erzeugt. Sie bleibt im Ausgang, bis sie gesendet ist.");
	sond_versand_fenster_zeigen(GTK_WINDOW(d->fenster), d->client, mail, d->akte_id, d->an_id,
			"E-Mail", on_versandt, d, NULL);
}

/* die erzeugte Mail ablegen und als ausgehendes Dokument eintragen */
static void on_erzeugt(GBytes *nachricht, gpointer user_data) {
	Durchschrift *d = user_data;
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *tag = g_date_time_format(jetzt, "%Y-%m-%d");
	g_autofree gchar *name = g_strdup_printf("%s Durchschrift", tag);
	g_autofree gchar *eml = NULL;
	g_autoptr(SondGraphNode) kontakt = NULL;
	SondDokument *mail = NULL;
	SondEmpfaenger *e = NULL;
	GError *error = NULL;

	if (!nachricht)
		return;
	if (!sond_mail_ablegen(d->akte_dir, SOND_ORDNER_AUSGANG, name, nachricht, &eml, &error)) {
		fehler(d, "E-Mail nicht abgelegt", &error);

		return;
	}
	mail = sond_dokument_new();
	mail->betreff = g_strconcat("Durchschrift: ", sond_dokument_titel(d->original), NULL);
	g_free(mail->stand);
	mail->stand = g_strdup(SOND_DOKUMENT_AUSGEFERTIGT);
	mail->datum = sond_zeitpunkt_jetzt();
	mail->ausgefertigt_am = sond_zeitpunkt_jetzt();
	mail->ausgefertigt_von = g_strdup(sond_client_get_user_id(d->client));
	sond_dokument_datei_anhaengen(mail, eml);
	mail->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	e = g_new0(SondEmpfaenger, 1);
	e->an_id = d->an_id;
	kontakt = sond_client_load_node(d->client, d->an_id, NULL);
	e->name = kontakt ? sond_graph_node_get_property_string(kontakt, "name") : NULL;
	e->weg = g_strdup("E-Mail");
	g_ptr_array_add(mail->empfaenger, e);

	if (!sond_schriftverkehr_eintragen(d->client, d->akte_id, mail, &error)
			|| !sond_aufgabe_server_ergebnis(d->client, d->aufgabe_id, mail->id, &error)) {
		fehler(d, "Die E-Mail ist nicht (vollständig) vermerkt", &error);
		sond_dokument_free(mail);

		return;
	}
	mail_senden_fragen(d, mail->id);
	sond_dokument_free(mail);
}

/* eine schon erzeugte, noch nicht gesendete E-Mail zum Auftrag, 0 = keine */
static gint64 wartende_mail(Durchschrift *d) {
	SondAufgabe *a = sond_aufgabe_server_laden(d->client, d->aufgabe_id, NULL);
	gint64 id = 0;

	for (guint i = 0; a && !id && a->ergebnisse && a->ergebnisse[i]; i++) {
		SondDokument *mail = sond_schriftverkehr_laden_dokument(d->client,
				g_ascii_strtoll(a->ergebnisse[i], NULL, 10), NULL);

		if (mail && sond_dokument_mail_offen(mail) && !sond_dokument_entwurf(mail))
			id = mail->id;
		sond_dokument_free(mail);
	}
	sond_aufgabe_free(a);

	return id;
}

static void per_mail(Durchschrift *d) {
	g_autofree gchar *betreff = g_strconcat("Durchschrift: ",
			sond_dokument_titel(d->original), NULL);
	g_autofree gchar *text = mail_text(d);
	g_autofree gchar *anhang = g_build_filename(d->akte_dir, sond_dokument_pdf(d->original),
			NULL);
	const gchar *dateien[] = { anhang, NULL };
	gint64 wartet = wartende_mail(d);

	if (wartet)
		mail_senden_fragen(d, wartet);
	else
		sond_mail_fenster(GTK_WINDOW(d->fenster), d->email, betreff, text, dateien,
				on_erzeugt, d);
}

/* ---- per Post -------------------------------------------------------------------------------- */

static SondEmpfaenger* post_offen(const SondDokument *brief) {
	for (guint i = 0; brief->empfaenger && i < brief->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(brief->empfaenger, i);

		if (sond_empfaenger_offen(e) && g_strcmp0(e->weg, "Post") == 0)
			return e;
	}

	return NULL;
}

static void on_gedruckt_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Durchschrift *d = user_data;
	gint knopf = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL);
	g_autoptr(GPtrArray) versand = g_ptr_array_new();
	SondEmpfaenger *e = NULL;
	GError *error = NULL;

	gesperrt(d, FALSE);
	if (knopf != 1) {
		status(d, "Nicht als versandt vermerkt. Mit \"Weiter\" wird erneut gedruckt.");

		return;
	}
	if (!d->brief->empfaenger || !d->brief->empfaenger->len) {
		status(d, "Das Anschreiben hat keinen Empfänger.");

		return;
	}
	e = post_offen(d->brief);
	if (!e) {
		status(d, "Am Anschreiben ist kein Versand per Post offen.");

		return;
	}
	e->datum = sond_zeitpunkt_jetzt();
	g_ptr_array_add(versand, e);
	if (!sond_schriftverkehr_versenden(d->client, d->brief, versand, &error)) {
		fehler(d, "Versand nicht vermerkt", &error);

		return;
	}
	abschliessen(d);
}

/* das Anschreiben und seine Anlagen drucken, dann nachfragen */
static void drucken(Durchschrift *d) {
	const gchar *brief = sond_dokument_pdf(d->brief);
	g_autoptr(GStrvBuilder) pfade = g_strv_builder_new();
	g_auto(GStrv) dateien = NULL;
	g_auto(GStrv) anlagen = NULL;
	const gchar *knoepfe[] = { "Noch nicht", "Ja", NULL };
	GError *error = NULL;
	g_autoptr(GtkAlertDialog) frage = NULL;

	if (!brief) {
		status(d, "Das Anschreiben ist nicht ausgefertigt.");

		return;
	}
	anlagen = sond_mail_anlagen(d->client, d->brief, &error);
	if (!anlagen) {
		fehler(d, "Anlage nicht erreichbar", &error);

		return;
	}
	{
		g_autofree gchar *erste = g_build_filename(d->akte_dir, brief, NULL);

		g_strv_builder_add(pfade, erste);
		g_strv_builder_addv(pfade, (const gchar**) anlagen);
		dateien = g_strv_builder_end(pfade);
	}
	if (!sond_drucken(GTK_WINDOW(d->fenster), (const gchar* const*) dateien, &error)) {
		if (error)
			fehler(d, "Nicht gedruckt", &error);
		else
			status(d, "Nicht gedruckt. Das Anschreiben ist ausgefertigt; mit \"Weiter\" wird "
					"erneut gedruckt.");

		return;
	}
	gesperrt(d, TRUE);
	frage = gtk_alert_dialog_new("Gedruckt und zur Post gegeben?");
	gtk_alert_dialog_set_buttons(frage, knoepfe);
	gtk_alert_dialog_set_cancel_button(frage, 0);
	gtk_alert_dialog_set_default_button(frage, 1);
	gtk_alert_dialog_choose(frage, GTK_WINDOW(d->fenster), NULL, on_gedruckt_antwort, d);
}

static void umwandeln_thread(GTask *task, gpointer source, gpointer data,
		GCancellable *cancellable) {
	Durchschrift *d = data;
	GError *error = NULL;

	if (sond_ausfertigen_pdf(d->odt, d->deutsch, d->pdf, &error))
		g_task_return_boolean(task, TRUE);
	else
		g_task_return_error(task, error);
}

/* das Anschreiben samt Empfängern neu lesen */
static gboolean brief_laden(Durchschrift *d, gint64 id, GError **error) {
	SondDokument *neu = sond_schriftverkehr_laden_dokument(d->client, id, error);

	if (!neu)
		return FALSE;
	sond_dokument_free(d->brief);
	d->brief = neu;

	return TRUE;
}

static void on_umgewandelt(GObject *source, GAsyncResult *result, gpointer user_data) {
	Durchschrift *d = user_data;
	GError *error = NULL;

	gesperrt(d, FALSE);
	if (!g_task_propagate_boolean(G_TASK(result), &error)) {
		fehler(d, "Nicht ausgefertigt", &error);

		return;
	}
	if (!sond_schriftverkehr_ausfertigen(d->client, d->brief, d->pdf_relativ, NULL, d->iso,
			SOND_WEG_POST, &error)) {
		sond_remove(d->pdf, NULL);
		fehler(d, "Nicht ausgefertigt", &error);

		return;
	}
	if (!brief_laden(d, d->brief->id, &error)) {
		fehler(d, "Anschreiben nicht geladen", &error);

		return;
	}
	status(d, "");
	drucken(d);
}

/* freier Name in Ausgang/, nach dem Entwurf benannt */
static void pdf_ziel(Durchschrift *d) {
	g_autofree gchar *name = g_path_get_basename(d->odt);
	gchar *punkt = strrchr(name, '.');
	g_autofree gchar *basis = NULL;

	if (punkt)
		*punkt = '\0';
	basis = g_strconcat(name, ".pdf", NULL);
	g_clear_pointer(&d->pdf, g_free);
	g_clear_pointer(&d->pdf_relativ, g_free);
	for (guint i = 1; !d->pdf; i++) {
		g_autofree gchar *datei = i == 1 ? g_strdup(basis) :
				sond_filename_add_counter(basis, i, TRUE);
		gchar *pfad = g_build_filename(d->akte_dir, SOND_ORDNER_AUSGANG, datei, NULL);

		if (sond_exists(pfad))
			g_free(pfad);
		else {
			d->pdf = pfad;
			d->pdf_relativ = g_strconcat(SOND_ORDNER_AUSGANG, "/", datei, NULL);
		}
	}
}

static void ausfertigen(Durchschrift *d) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autoptr(GTask) task = NULL;
	const gchar *entwurf = sond_dokument_entwurf(d->brief);
	GError *error = NULL;

	g_clear_pointer(&d->odt, g_free);
	if (entwurf)
		d->odt = g_build_filename(d->akte_dir, entwurf, NULL);
	if (!d->odt || !sond_exists(d->odt)) {
		status(d, "Der Entwurf ist nicht erreichbar.");

		return;
	}
	if (sond_ausfertigen_offen(d->odt)) {
		status(d, "Der Entwurf ist noch geöffnet. Bitte erst speichern und schließen.");

		return;
	}
	if (!sond_import_ordner_anlegen(d->akte_dir, &error)) {
		fehler(d, "Ordner nicht angelegt", &error);

		return;
	}
	g_free(d->iso);
	g_free(d->deutsch);
	d->iso = g_date_time_format(jetzt, "%Y-%m-%d");
	d->deutsch = g_date_time_format(jetzt, "%d.%m.%Y");
	pdf_ziel(d);
	gesperrt(d, TRUE);
	status(d, "PDF wird erzeugt …");
	task = g_task_new(d->fenster, NULL, on_umgewandelt, d);
	g_task_set_task_data(task, d, NULL);
	g_task_run_in_thread(task, umwandeln_thread);
}

/* ein am Auftrag schon vermerktes, noch nicht versandtes Anschreiben, sonst ein neues */
static gboolean brief_holen(Durchschrift *d, GError **error) {
	SondAufgabe *a = sond_aufgabe_server_laden(d->client, d->aufgabe_id, error);
	g_autofree gchar *pfad = NULL;
	gint64 neu_id = 0;

	if (!a)
		return FALSE;
	for (guint i = 0; a->ergebnisse && a->ergebnisse[i]; i++) {
		gint64 id = g_ascii_strtoll(a->ergebnisse[i], NULL, 10);
		SondDokument *brief = sond_schriftverkehr_laden_dokument(d->client, id, NULL);

		if (brief && sond_dokument_entwurf(brief)    /* keine E-Mail */
				&& (g_strcmp0(brief->stand, SOND_DOKUMENT_ENTWURF) == 0
				|| g_strcmp0(brief->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0)) {
			sond_dokument_free(d->brief);
			d->brief = brief;
			sond_aufgabe_free(a);

			return TRUE;
		}
		sond_dokument_free(brief);
	}
	sond_aufgabe_free(a);

	pfad = sond_schreiben_durchschrift(d->client, d->akte_id, d->an_id, d->original, &neu_id,
			error);

	return pfad && sond_aufgabe_server_ergebnis(d->client, d->aufgabe_id, neu_id, error)
			&& brief_laden(d, neu_id, error);
}

static void per_post(Durchschrift *d) {
	GError *error = NULL;

	if (!brief_holen(d, &error)) {
		fehler(d, "Anschreiben nicht angelegt", &error);

		return;
	}
	if (g_strcmp0(d->brief->stand, SOND_DOKUMENT_ENTWURF) == 0) {
		ausfertigen(d);     /* druckt danach */

		return;
	}
	/* anders ausgefertigt: der Weg Post fehlt noch */
	if (!post_offen(d->brief)
			&& !sond_schriftverkehr_wege(d->client, d->brief, SOND_WEG_POST, NULL, &error)) {
		fehler(d, "Versandweg nicht gespeichert", &error);

		return;
	}
	drucken(d);
}

/* ---- unversandtes Anschreiben verwerfen ------------------------------------------------------- */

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

		if (brief && sond_dokument_unversandt(brief))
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

/* ---- Fenster --------------------------------------------------------------------------------- */

static void on_weiter(GtkButton *button, gpointer user_data) {
	Durchschrift *d = user_data;

	status(d, "");
	if (gtk_drop_down_get_selected(GTK_DROP_DOWN(d->weg)) == WEG_EMAIL)
		per_mail(d);
	else
		per_post(d);
}

void sond_durchschrift_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, gint64 aufgabe_id, void (*fertig)(gpointer),
		gpointer user_data, GDestroyNotify frei) {
	static const gchar *const wege[] = { "per E-Mail", "per Post", NULL };
	Durchschrift *d = g_new0(Durchschrift, 1);
	g_autoptr(SondGraphNode) kontakt = NULL;
	g_autofree gchar *name = NULL, *kopf = NULL;
	GtkWidget *box, *label, *zeile, *leiste;
	GError *error = NULL;

	d->client = g_object_ref(client);
	d->akte_id = akte_id;
	d->an_id = an_id;
	d->aufgabe_id = aufgabe_id;
	d->fertig = fertig;
	d->user_data = user_data;
	d->frei = frei;

	d->original = sond_schriftverkehr_laden_dokument(client, original_id, &error);
	if (!d->original || !sond_dokument_pdf(d->original)) {
		if (!error)
			g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
					"Das Dokument hat keine PDF-Datei.");
		melden(parent, "Durchschrift nicht möglich", &error);
		durchschrift_free(d);

		return;
	}
	if (!sond_mail_verzeichnisse(client, akte_id, &d->akte_dir, &d->vorlagen_dir, &error)) {
		melden(parent, "Die Akte ist nicht erreichbar", &error);
		durchschrift_free(d);

		return;
	}
	kontakt = sond_client_load_node(client, an_id, &error);
	if (!kontakt) {
		melden(parent, "Empfänger nicht geladen", &error);
		durchschrift_free(d);

		return;
	}
	d->email = sond_graph_node_get_property_string(kontakt, "email");
	name = sond_graph_node_get_property_string(kontakt, "name");

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	kopf = g_strdup_printf("Durchschrift von \"%s\" an %s",
			sond_dokument_titel(d->original), name ? name : "?");
	label = gtk_label_new(kopf);
	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 60);
	gtk_box_append(GTK_BOX(box), label);

	zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	d->weg = gtk_drop_down_new_from_strings(wege);
	gtk_drop_down_set_selected(GTK_DROP_DOWN(d->weg),
			d->email && d->email[0] ? WEG_EMAIL : WEG_POST);
	gtk_box_append(GTK_BOX(zeile), d->weg);
	gtk_box_append(GTK_BOX(zeile), gtk_label_new(
			d->email && d->email[0] ? d->email : "keine E-Mail-Adresse beim Kontakt"));
	gtk_box_append(GTK_BOX(box), zeile);

	d->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(d->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(d->status), 60);
	gtk_box_append(GTK_BOX(box), d->status);

	leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	d->abbrechen = gtk_button_new_with_label("Abbrechen");
	d->weiter = gtk_button_new_with_label("Weiter");
	gtk_widget_add_css_class(d->weiter, "suggested-action");
	gtk_box_append(GTK_BOX(leiste), d->abbrechen);
	gtk_box_append(GTK_BOX(leiste), d->weiter);
	gtk_box_append(GTK_BOX(box), leiste);

	d->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(d->fenster), "Durchschrift ausführen");
	gtk_window_set_default_size(GTK_WINDOW(d->fenster), 460, -1);
	gtk_window_set_modal(GTK_WINDOW(d->fenster), TRUE);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(d->fenster), parent);
	gtk_window_set_child(GTK_WINDOW(d->fenster), box);
	g_object_set_data_full(G_OBJECT(d->fenster), "daten", d, durchschrift_free);
	g_signal_connect(d->weiter, "clicked", G_CALLBACK(on_weiter), d);
	g_signal_connect_swapped(d->abbrechen, "clicked", G_CALLBACK(gtk_window_destroy),
			d->fenster);
	gtk_window_present(GTK_WINDOW(d->fenster));
}
