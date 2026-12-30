/*
 sond (sond_email_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_email_fenster.h"

#include <string.h>

#include "sond_durchschrift.h"
#include "sond_mail_fenster.h"
#include "sond_schreiben_fenster.h"
#include "sond_schriftverkehr_server.h"
#include "../vorrat/sond_aufgabe_server.h"
#include "../akte/sond_akte_beteiligte_fenster.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../sond_import.h"
#include "../../../sond_mail.h"
#include "../../../sond_file_helper.h"

typedef struct {
	SondClient *client;
	gint64 akte_id;
	gint64 aufgabe_id;          /* deren Ergebnis eine neue Mail ist, 0 = keine */
	SondDokument *d;            /* der Entwurf, NULL bei einer neuen */
	SondDokument *original;     /* neue Durchschrift dieses Dokuments, sonst NULL */
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
	gchar *akte_dir, *vorlagen_dir, *kurzb;
	GPtrArray *beteiligte;      /* SondClientEdgeNode */
	GPtrArray *anlagen;         /* je Häkchen ein SondAnlage */
	GPtrArray *haken;
	/* Vorbelegung: nur ersetzen, was noch unverändert ist */
	gchar *betreff_vorschlag, *text_vorschlag;
	GtkWidget *fenster, *dd_an, *adresse, *betreff, *text, *status;
	GtkWidget *btn_speichern, *btn_senden;
} Email;

gboolean sond_email_ist_entwurf(const SondDokument *d) {
	return d && g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0 && !sond_dokument_entwurf(d)
			&& sond_dokument_mail(d);
}

static void email_free(gpointer data) {
	Email *m = data;

	if (m->frei)
		m->frei(m->user_data);
	g_clear_object(&m->client);
	sond_dokument_free(m->d);
	sond_dokument_free(m->original);
	g_free(m->akte_dir);
	g_free(m->vorlagen_dir);
	g_free(m->kurzb);
	g_free(m->betreff_vorschlag);
	g_free(m->text_vorschlag);
	g_clear_pointer(&m->beteiligte, g_ptr_array_unref);
	g_clear_pointer(&m->anlagen, g_ptr_array_unref);
	g_clear_pointer(&m->haken, g_ptr_array_unref);
	g_free(m);
}

static void anlage_free(gpointer data) {
	SondAnlage *a = data;

	g_free(a->datei);
	g_free(a);
}

static void status(Email *m, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(m->status), text);
}

static void fehler(Email *m, const gchar *was, GError **error) {
	g_autofree gchar *grund = *error ? kal_fehlertext(*error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	status(m, text);
	g_clear_error(error);
}

static gchar* text_lesen(Email *m) {
	GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->text));
	GtkTextIter von, bis;

	gtk_text_buffer_get_bounds(puffer, &von, &bis);

	return gtk_text_buffer_get_text(puffer, &von, &bis, FALSE);
}

static void text_setzen(Email *m, const gchar *text) {
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->text)), text, -1);
}

static SondClientEdgeNode* gewaehlt(Email *m) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(m->dd_an));

	return i < m->beteiligte->len ? g_ptr_array_index(m->beteiligte, i) : NULL;
}

/* Adresse, Betreff und Anrede aus den Angaben zum Beteiligten */
static void on_beteiligter(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Email *m = user_data;
	SondClientEdgeNode *en = gewaehlt(m);
	g_autofree gchar *adresse = NULL, *zeilen = NULL, *anrede = NULL, *name = NULL,
			*block = NULL, *jetzt_text = text_lesen(m);

	if (!en)
		return;
	adresse = sond_graph_node_get_property_string(en->node, "email");
	gtk_editable_set_text(GTK_EDITABLE(m->adresse), adresse ? adresse : "");
	status(m, adresse && adresse[0] ? "" : "Beim Kontakt ist keine E-Mail-Adresse eingetragen.");

	zeilen = sond_schreiben_betreffzeilen(en->edge);
	if (m->original) {
		g_free(zeilen);
		zeilen = g_strconcat("Durchschrift: ", sond_dokument_titel(m->original), NULL);
	} else if (!zeilen[0]) {
		g_free(zeilen);
		zeilen = g_strdup(m->kurzb ? m->kurzb : "");
	}
	g_strdelimit(zeilen, "\n", ' ');
	if (g_strcmp0(gtk_editable_get_text(GTK_EDITABLE(m->betreff)), m->betreff_vorschlag) == 0) {
		gtk_editable_set_text(GTK_EDITABLE(m->betreff), zeilen);
		g_free(m->betreff_vorschlag);
		m->betreff_vorschlag = g_strdup(zeilen);
	}

	sond_akte_beteiligte_anschreiben(m->client, sond_graph_node_get_id(en->node), en->edge,
			&name, &block, &anrede, NULL);
	if (g_strcmp0(jetzt_text, m->text_vorschlag) == 0) {
		g_free(m->text_vorschlag);
		m->text_vorschlag = m->original ?
				sond_durchschrift_mailtext(m->vorlagen_dir, anrede, m->original) :
				g_strdup_printf("%s\n\n\n\nMit freundlichen Grüßen\n",
						anrede && anrede[0] ? anrede : "Sehr geehrte Damen und Herren,");
		text_setzen(m, m->text_vorschlag);
	}
}

/* eine neue Mail geht an @an_id, sonst zunächst an den Mandanten */
static void vorwaehlen(Email *m, gint64 an_id) {
	for (guint i = 0; i < m->beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(m->beteiligte, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");

		if (an_id > 0 ? sond_graph_node_get_id(en->node) == an_id :
				g_str_has_prefix(rolle, "Mandant")) {
			gtk_drop_down_set_selected(GTK_DROP_DOWN(m->dd_an), i);
			break;
		}
	}
	/* auch ohne Wechsel der Auswahl vorbelegen; zweimal schadet nicht */
	on_beteiligter(NULL, NULL, m);
}

/* Dokument mit den Angaben aus dem Fenster, ohne Datei und Stand (sond_dokument_free) */
static SondDokument* aus_fenster(Email *m) {
	SondDokument *d = sond_dokument_new();
	SondClientEdgeNode *en = gewaehlt(m);
	SondEmpfaenger *e = NULL;

	if (m->d) {
		d->id = m->d->id;
		g_free(d->kennung);
		d->kennung = g_strdup(m->d->kennung);
	}
	d->betreff = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(m->betreff))));
	d->datum = sond_zeitpunkt_jetzt();
	d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	if (en) {
		e = g_new0(SondEmpfaenger, 1);
		e->an_id = sond_graph_node_get_id(en->node);
		e->name = sond_graph_node_get_property_string(en->node, "name");
		g_ptr_array_add(d->empfaenger, e);
		d->an_id = e->an_id;
		d->an_name = g_strdup(e->name);
	}
	for (guint i = 0; i < m->haken->len; i++) {
		const SondAnlage *a = g_ptr_array_index(m->anlagen, i);

		if (gtk_check_button_get_active(GTK_CHECK_BUTTON(g_ptr_array_index(m->haken, i))))
			sond_dokument_anlage_anhaengen(d, a->id, a->datei);
	}

	return d;
}

/* "2026-12-29 Name - Betreff" */
static gchar* dateistamm(const SondDokument *d) {
	g_autofree gchar *tag = sond_zeitpunkt_tag(d->datum);
	gchar *name = sond_dokument_dateiname(tag, d->an_name ? d->an_name : "",
			d->betreff ? d->betreff : "");

	if (g_str_has_suffix(name, ".odt"))
		name[strlen(name) - 4] = '\0';

	return name;
}

/* die Datei des bisherigen Entwurfs, wenn sie ersetzt ist */
static void alten_entwurf_loeschen(Email *m) {
	const gchar *datei = m->d ? sond_dokument_mail(m->d) : NULL;
	g_autofree gchar *pfad = datei ? g_build_filename(m->akte_dir, datei, NULL) : NULL;

	if (pfad && sond_exists(pfad))
		sond_remove(pfad, NULL);
}

/* eine neue Mail aus einer Aufgabe: dort vermerken. Gespeichert ist sie auch ohne. */
static void ergebnis_vermerken(Email *m, gint64 dokument_id) {
	GError *error = NULL;

	if (m->d || m->aufgabe_id <= 0
			|| sond_aufgabe_server_ergebnis(m->client, m->aufgabe_id, dokument_id, &error))
		return;

	g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
	GtkAlertDialog *dialog = gtk_alert_dialog_new(
			"Die E-Mail ist in der E-Akte, aber nicht an der Aufgabe vermerkt: %s", grund);

	gtk_alert_dialog_show(dialog, gtk_window_get_transient_for(GTK_WINDOW(m->fenster)));
	g_object_unref(dialog);
	g_clear_error(&error);
}

static void fertig_und_zu(Email *m) {
	if (m->fertig)
		m->fertig(m->user_data);
	gtk_window_destroy(GTK_WINDOW(m->fenster));
}

static void on_speichern(GtkButton *button, gpointer user_data) {
	Email *m = user_data;
	SondDokument *d = aus_fenster(m);
	g_autofree gchar *text = text_lesen(m), *stamm = dateistamm(d), *eml = NULL;
	g_autoptr(GBytes) nachricht = NULL;
	GError *error = NULL;

	nachricht = sond_mail_entwurf(gtk_editable_get_text(GTK_EDITABLE(m->adresse)), d->betreff,
			text, &error);
	if (!nachricht || !sond_mail_ablegen(m->akte_dir, SOND_DOKUMENT_ORDNER, stamm, nachricht,
			&eml, &error)) {
		fehler(m, "Nicht gespeichert", &error);
		sond_dokument_free(d);

		return;
	}
	sond_dokument_datei_anhaengen(d, eml);
	if (!sond_schriftverkehr_mail_speichern(m->client, m->akte_id, d, &error)) {
		g_autofree gchar *pfad = g_build_filename(m->akte_dir, eml, NULL);

		sond_remove(pfad, NULL);
		fehler(m, "Nicht gespeichert", &error);
		sond_dokument_free(d);

		return;
	}
	alten_entwurf_loeschen(m);
	ergebnis_vermerken(m, d->id);
	sond_dokument_free(d);
	fertig_und_zu(m);
}

/* die Frage nach dem Senden; sie hat die Aufrufe des Fensters übernommen */
typedef struct {
	SondClient *client;
	GtkWindow *parent;
	GPtrArray *auftraege;       /* die offenen, aus denen die Mail entstanden ist */
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify frei;
} Frage;

static void on_auftrag_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	Frage *q = user_data;
	GError *error = NULL;

	/* Knöpfe: "Offen lassen", "Erledigt" */
	if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 1)
		for (guint i = 0; !error && i < q->auftraege->len; i++)
			sond_aufgabe_server_ausfuehren(q->client, g_ptr_array_index(q->auftraege, i),
					&error);
	if (error) {
		g_autofree gchar *grund = kal_fehlertext(error);
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Nicht abgehakt: %s", grund);

		gtk_alert_dialog_show(dialog, q->parent);
		g_object_unref(dialog);
		g_clear_error(&error);
	}
	if (q->fertig)
		q->fertig(q->user_data);
	if (q->frei)
		q->frei(q->user_data);
	g_clear_object(&q->client);
	g_clear_object(&q->parent);
	g_ptr_array_unref(q->auftraege);
	g_free(q);
}

/* Ist die gesendete Mail @dokument_id aus einem offenen Auftrag entstanden: damit erledigt? */
static void auftrag_fragen(Email *m, gint64 dokument_id) {
	static const gchar *knoepfe[] = { "Offen lassen", "Erledigt", NULL };
	GPtrArray *kanten = sond_client_load_edges(m->client, dokument_id,
			SOND_AUFGABE_KANTE_ERGEBNIS, TRUE, NULL);
	GtkWindow *parent = gtk_window_get_transient_for(GTK_WINDOW(m->fenster));
	g_autoptr(GString) text = g_string_new(NULL);
	g_autoptr(GtkAlertDialog) dialog = NULL;
	Frage *q = g_new0(Frage, 1);

	q->auftraege = g_ptr_array_new_with_free_func((GDestroyNotify) sond_aufgabe_free);
	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		/* mit den Fristen, die er wahren soll */
		SondAufgabe *a = sond_aufgabe_server_laden(m->client,
				sond_graph_edge_get_source_id(en->edge), NULL);

		if (a && sond_aufgabe_offen(a)) {
			g_string_append_printf(text, "%s%s%s", text->len ? "\n" : "",
					a->text ? a->text : "Diktat",
					a->gruende && a->gruende[0] ?
							" (damit auch die Fristen, die er wahren soll)" : "");
			g_ptr_array_add(q->auftraege, a);
		} else
			sond_aufgabe_free(a);
	}
	g_clear_pointer(&kanten, g_ptr_array_unref);
	if (!q->auftraege->len) {
		g_ptr_array_unref(q->auftraege);
		g_free(q);

		return;
	}
	q->client = g_object_ref(m->client);
	q->parent = parent ? g_object_ref(parent) : NULL;
	q->fertig = m->fertig;
	q->user_data = m->user_data;
	q->frei = m->frei;
	m->fertig = NULL;
	m->frei = NULL;
	dialog = gtk_alert_dialog_new("Auftrag damit erledigt?");
	gtk_alert_dialog_set_detail(dialog, text->str);
	gtk_alert_dialog_set_buttons(dialog, knoepfe);
	gtk_alert_dialog_set_cancel_button(dialog, 0);
	gtk_alert_dialog_set_default_button(dialog, 1);
	gtk_alert_dialog_choose(dialog, q->parent, NULL, on_auftrag_antwort, q);
}

/* die Mail ist hinaus: ablegen und als versandt eintragen */
static gboolean gesendet_vermerken(Email *m, SondDokument *d, GBytes *gesendet, GError **error) {
	g_autofree gchar *stamm = dateistamm(d), *eml = NULL;
	SondEmpfaenger *e = d->empfaenger->len ? g_ptr_array_index(d->empfaenger, 0) : NULL;
	const gchar *benutzer = sond_client_get_user_id(m->client);

	if (!sond_mail_ablegen(m->akte_dir, SOND_ORDNER_AUSGANG, stamm, gesendet, &eml, error))
		return FALSE;
	sond_dokument_datei_anhaengen(d, eml);
	g_free(d->stand);
	d->stand = g_strdup(SOND_DOKUMENT_VERSANDT);
	d->ausgefertigt_am = g_strdup(d->datum);
	d->ausgefertigt_von = g_strdup(benutzer);
	if (e) {
		e->weg = g_strdup("E-Mail");
		e->datum = g_strdup(d->datum);
		e->von = g_strdup(benutzer);
	}

	return sond_schriftverkehr_mail_speichern(m->client, m->akte_id, d, error);
}

static void on_senden(GtkButton *button, gpointer user_data) {
	Email *m = user_data;
	const gchar *an = gtk_editable_get_text(GTK_EDITABLE(m->adresse));
	SondDokument *d = NULL;
	g_autofree gchar *text = text_lesen(m);
	g_auto(GStrv) anlagen = NULL;
	g_autoptr(GBytes) nachricht = NULL;
	g_autoptr(GBytes) gesendet = NULL;
	GError *error = NULL;

	/* ohne Kante "An" stünde die Mail in keiner Liste */
	if (!gewaehlt(m)) {
		status(m, "Bitte einen Beteiligten wählen.");

		return;
	}
	d = aus_fenster(m);
	anlagen = sond_mail_anlagen(m->client, d, &error);
	if (anlagen)
		nachricht = sond_mail_bauen(an, d->betreff, text, (const gchar* const*) anlagen,
				&error);
	if (!nachricht || !sond_client_mail_senden(m->client, an, nachricht, &gesendet, &error)) {
		fehler(m, "Nicht gesendet", &error);
		sond_dokument_free(d);

		return;
	}
	if (!gesendet_vermerken(m, d, gesendet, &error)) {
		fehler(m, "Die E-Mail ist gesendet, aber nicht (vollständig) vermerkt", &error);
		/* nicht noch einmal senden */
		gtk_widget_set_sensitive(m->btn_senden, FALSE);
		gtk_widget_set_sensitive(m->btn_speichern, FALSE);
		sond_dokument_free(d);
		if (m->fertig)
			m->fertig(m->user_data);

		return;
	}
	alten_entwurf_loeschen(m);
	ergebnis_vermerken(m, d->id);
	auftrag_fragen(m, d->id);
	sond_dokument_free(d);
	fertig_und_zu(m);
}

static void on_verwerfen_antwort(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *fenster = user_data;
	Email *m = g_object_get_data(G_OBJECT(fenster), "daten");
	GError *error = NULL;

	if (m && gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, NULL) == 1) {
		if (!sond_schriftverkehr_loeschen(m->client, m->d->id, &error))
			fehler(m, "Nicht verworfen", &error);
		else {
			alten_entwurf_loeschen(m);
			fertig_und_zu(m);
		}
	}
	g_object_unref(fenster);
}

static void on_verwerfen(GtkButton *button, gpointer user_data) {
	static const gchar *knoepfe[] = { "Abbrechen", "Verwerfen", NULL };
	Email *m = user_data;
	g_autoptr(GtkAlertDialog) frage = gtk_alert_dialog_new("Entwurf verwerfen?");

	gtk_alert_dialog_set_buttons(frage, knoepfe);
	gtk_alert_dialog_set_cancel_button(frage, 0);
	gtk_alert_dialog_choose(frage, GTK_WINDOW(m->fenster), NULL, on_verwerfen_antwort,
			g_object_ref(m->fenster));
}

static void anlage_anbieten(Email *m, GtkWidget *box, gint64 id, const gchar *datei,
		const gchar *titel, gboolean gewaehlt_schon) {
	SondAnlage *a = g_new0(SondAnlage, 1);
	GtkWidget *haken = gtk_check_button_new_with_label(titel);

	a->id = id;
	a->datei = g_strdup(datei);
	g_ptr_array_add(m->anlagen, a);
	g_ptr_array_add(m->haken, haken);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(haken), gewaehlt_schon);
	gtk_widget_set_tooltip_text(haken, datei);
	gtk_box_append(GTK_BOX(box), haken);
}

/* die PDF-Dokumente der Akte zum Ankreuzen; schon Beigefügtes bleibt angekreuzt */
static gboolean anlagen_laden(Email *m, GtkWidget *box, GError **error) {
	GPtrArray *liste = sond_schriftverkehr_liste(m->client, m->akte_id, error);
	SondDokument *entwurf = NULL;

	if (!liste)
		return FALSE;
	for (guint i = 0; m->d && i < liste->len; i++)
		if (((SondDokument*) g_ptr_array_index(liste, i))->id == m->d->id)
			entwurf = g_ptr_array_index(liste, i);
	if (m->original)
		anlage_anbieten(m, box, m->original->id, sond_dokument_pdf(m->original),
				sond_dokument_titel(m->original), TRUE);
	/* erst das schon Beigefügte, auch aus anderen Akten */
	for (guint i = 0; entwurf && entwurf->anlagen && i < entwurf->anlagen->len; i++) {
		const SondAnlage *a = g_ptr_array_index(entwurf->anlagen, i);
		g_autofree gchar *name = a->datei ? g_path_get_basename(a->datei) : g_strdup("?");

		anlage_anbieten(m, box, a->id, a->datei, name, TRUE);
	}
	for (guint i = 0; i < liste->len; i++) {
		SondDokument *d = g_ptr_array_index(liste, i);
		const gchar *pdf = sond_dokument_pdf(d);
		gboolean schon = !pdf;
		g_autofree gchar *tag = NULL, *titel = NULL;

		for (guint k = 0; !schon && k < m->anlagen->len; k++)
			schon = ((SondAnlage*) g_ptr_array_index(m->anlagen, k))->id == d->id;
		/* das Original der Durchschrift steht schon oben */
		if (schon)
			continue;
		tag = sond_zeitpunkt_tag(d->datum);
		titel = g_strdup_printf("%s%s%s", tag ? tag : "", tag ? "  " : "",
				sond_dokument_titel(d));
		anlage_anbieten(m, box, d->id, pdf, titel, FALSE);
	}
	g_ptr_array_unref(liste);

	return TRUE;
}

static void zeile(GtkWidget *grid, gint nr, const gchar *name, GtkWidget *feld) {
	GtkWidget *label = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, nr, 1, 1);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_grid_attach(GTK_GRID(grid), feld, 1, nr, 1, 1);
}

static GtkWidget* rollbar(GtkWidget *kind, gint hoehe) {
	GtkWidget *scroll = gtk_scrolled_window_new();

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), kind);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), hoehe);

	return scroll;
}

/* Akte und Beteiligte; die Namen kommen in @namen */
static gboolean akte_laden(Email *m, GtkStringList *namen, GError **error) {
	g_autoptr(SondGraphNode) akte = NULL;

	if (!sond_mail_verzeichnisse(m->client, m->akte_id, &m->akte_dir, &m->vorlagen_dir, error))
		return FALSE;
	akte = sond_client_load_node(m->client, m->akte_id, error);
	if (!akte)
		return FALSE;
	m->kurzb = sond_graph_node_get_property_string(akte, "kurzb");
	m->beteiligte = sond_client_load_edges(m->client, m->akte_id, "Beteiligter", FALSE, error);
	if (!m->beteiligte)
		return FALSE;
	for (guint i = 0; i < m->beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(m->beteiligte, i);
		g_autofree gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		g_autofree gchar *name = kontakt_wert(en->node, "name");
		g_autofree gchar *vorname = kontakt_wert(en->node, "vorname");
		g_autofree gchar *eintrag = g_strconcat(rolle, rolle[0] ? ": " : "", vorname,
				vorname[0] ? " " : "", name, NULL);

		gtk_string_list_append(namen, eintrag);
	}

	return TRUE;
}

/* Felder aus dem gespeicherten Entwurf */
static gboolean entwurf_laden(Email *m, GError **error) {
	g_autofree gchar *pfad = g_build_filename(m->akte_dir, sond_dokument_mail(m->d), NULL);
	g_autofree gchar *an = NULL, *betreff = NULL, *text = NULL;
	gchar *inhalt = NULL;
	gsize laenge = 0;
	g_autoptr(GBytes) nachricht = NULL;
	SondEmpfaenger *e = m->d->empfaenger && m->d->empfaenger->len ?
			g_ptr_array_index(m->d->empfaenger, 0) : NULL;

	if (!g_file_get_contents(pfad, &inhalt, &laenge, error))
		return FALSE;
	nachricht = g_bytes_new_take(inhalt, laenge);
	sond_mail_lesen(nachricht, &an, &betreff, &text);
	for (guint i = 0; e && i < m->beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(m->beteiligte, i);

		if (sond_graph_node_get_id(en->node) == e->an_id) {
			gtk_drop_down_set_selected(GTK_DROP_DOWN(m->dd_an), i);
			break;
		}
	}
	gtk_editable_set_text(GTK_EDITABLE(m->adresse), an);
	gtk_editable_set_text(GTK_EDITABLE(m->betreff), betreff);
	text_setzen(m, text);

	return TRUE;
}

/* übernimmt @entwurf und @original */
static void fenster_oeffnen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, SondDokument *entwurf, SondDokument *original, gint64 an_id,
		void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei) {
	Email *m = g_new0(Email, 1);
	GtkStringList *namen = gtk_string_list_new(NULL);
	GtkWidget *box, *grid, *haken_box, *leiste, *abbrechen, *verwerfen;
	GError *error = NULL;

	m->client = g_object_ref(client);
	m->akte_id = akte_id;
	m->aufgabe_id = aufgabe_id;
	m->d = entwurf;
	m->original = original;
	m->fertig = fertig;
	m->user_data = user_data;
	m->frei = frei;
	m->anlagen = g_ptr_array_new_with_free_func(anlage_free);
	m->haken = g_ptr_array_new();
	m->betreff_vorschlag = g_strdup("");
	m->text_vorschlag = g_strdup("");

	haken_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	if (!akte_laden(m, namen, &error) || !anlagen_laden(m, haken_box, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("E-Mail nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);
		g_object_unref(namen);
		g_object_ref_sink(haken_box);
		g_object_unref(haken_box);
		email_free(m);

		return;
	}

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	m->dd_an = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	zeile(grid, 0, "An", m->dd_an);
	m->adresse = gtk_entry_new();
	gtk_widget_set_tooltip_text(m->adresse, "Mehrere Adressen mit Komma trennen");
	zeile(grid, 1, "Adresse", m->adresse);
	m->betreff = gtk_entry_new();
	zeile(grid, 2, "Betreff", m->betreff);
	gtk_box_append(GTK_BOX(box), grid);

	m->text = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m->text), GTK_WRAP_WORD_CHAR);
	{
		GtkWidget *rahmen = rollbar(m->text, 220);

		gtk_widget_set_vexpand(rahmen, TRUE);
		gtk_box_append(GTK_BOX(box), rahmen);
	}
	{
		GtkWidget *label = gtk_label_new("Anlagen");

		gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
		gtk_box_append(GTK_BOX(box), label);
		gtk_box_append(GTK_BOX(box), rollbar(haken_box, 90));
	}
	m->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(m->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(m->status), TRUE);
	gtk_box_append(GTK_BOX(box), m->status);

	leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	verwerfen = gtk_button_new_with_label("Verwerfen");
	gtk_widget_set_visible(verwerfen, m->d != NULL);
	abbrechen = gtk_button_new_with_label("Abbrechen");
	m->btn_speichern = gtk_button_new_with_label("Als Entwurf speichern");
	m->btn_senden = gtk_button_new_with_label("Senden");
	gtk_widget_add_css_class(m->btn_senden, "suggested-action");
	gtk_box_append(GTK_BOX(leiste), verwerfen);
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(leiste), m->btn_speichern);
	gtk_box_append(GTK_BOX(leiste), m->btn_senden);
	gtk_box_append(GTK_BOX(box), leiste);

	m->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(m->fenster), m->d ? "E-Mail-Entwurf" : "Neue E-Mail");
	gtk_window_set_default_size(GTK_WINDOW(m->fenster), 620, 640);
	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(m->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(m->fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(m->fenster), TRUE);
	gtk_window_set_child(GTK_WINDOW(m->fenster), box);
	g_object_set_data_full(G_OBJECT(m->fenster), "daten", m, email_free);

	if (m->d && !entwurf_laden(m, &error))
		fehler(m, "Entwurf nicht lesbar", &error);
	g_signal_connect(m->dd_an, "notify::selected", G_CALLBACK(on_beteiligter), m);
	g_signal_connect(verwerfen, "clicked", G_CALLBACK(on_verwerfen), m);
	g_signal_connect_swapped(abbrechen, "clicked", G_CALLBACK(gtk_window_destroy), m->fenster);
	g_signal_connect(m->btn_speichern, "clicked", G_CALLBACK(on_speichern), m);
	g_signal_connect(m->btn_senden, "clicked", G_CALLBACK(on_senden), m);
	if (!m->d)
		vorwaehlen(m, an_id);
	gtk_window_present(GTK_WINDOW(m->fenster));
}

void sond_email_fenster_zeigen(GtkWindow *parent, SondClient *client, gint64 akte_id,
		SondDokument *entwurf, void (*fertig)(gpointer), gpointer user_data,
		GDestroyNotify frei) {
	fenster_oeffnen(parent, client, akte_id, 0, entwurf, NULL, 0, fertig, user_data, frei);
}

void sond_email_fenster_zur_aufgabe(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 aufgabe_id, void (*fertig)(gpointer), gpointer user_data, GDestroyNotify frei) {
	fenster_oeffnen(parent, client, akte_id, aufgabe_id, NULL, NULL, 0, fertig, user_data,
			frei);
}

void sond_email_fenster_durchschrift(GtkWindow *parent, SondClient *client, gint64 akte_id,
		gint64 an_id, gint64 original_id, void (*fertig)(gpointer),
		gpointer user_data, GDestroyNotify frei) {
	GError *error = NULL;
	SondDokument *original = sond_schriftverkehr_laden_dokument(client, original_id, &error);

	if (!original || !sond_dokument_pdf(original)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) :
				g_strdup("Das Dokument hat keine PDF-Datei.");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Durchschrift nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);
		sond_dokument_free(original);
		if (frei)
			frei(user_data);

		return;
	}
	fenster_oeffnen(parent, client, akte_id, 0, NULL, original, an_id, fertig,
			user_data, frei);
}
