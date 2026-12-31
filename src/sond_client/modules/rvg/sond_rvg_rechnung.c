/*
 sond (sond_rvg_rechnung.c) - Akten, Beweisstücke, Unterlagen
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
 * Rechnung als Entwurf in die E-Akte: Nummer und Buchung folgen erst beim Ausfertigen
 * (sond_rvg_beleg).
 */

#include "sond_rvg_rechnung.h"

#include <string.h>
#include <glib/gstdio.h>

#include "sond_rvg_datei.h"
#include "../schriftverkehr/sond_ausfertigen.h"
#include "sond_rvg_beleg.h"
#include "sond_rvg_konto_server.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_rvg_nummer.h"
#include "sond_rvg_odt.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../../../gtk4/sond_datum_feld.h"

/* eine frühere Rechnung im Dialog */
typedef struct {
	const SondRechnung *r;      /* gehört Dialog.rechnungen */
	GtkWidget *haken, *offen;
} Frueher;

typedef struct {
	gint64 akte_id;
	GPtrArray *rechnungen;      /* der Akte; NULL = nicht geladen */
	GArray *frueher;            /* Frueher */
	GtkWidget *frueher_box;
	GtkWidget *guthaben;        /* Bestätigung; erst sichtbar, wenn nötig */
	GtkWindow *parent;          /* Erfassungsfenster */
	GtkWindow *fenster;
	SondClient *client;
	const SondRvgAbrechnung *abr;
	GHashTable *abgewaehlt;
	gchar *akte;
	GPtrArray *anschriften;     /* Empfängerblöcke zur Auswahl */
	GArray *kontakte;           /* gint64, je Block der Beteiligte */
	GtkWidget *auswahl;
	GtkWidget *empfaenger;      /* GtkTextView */
	GtkWidget *zeitraum;
	GtkWidget *status;
} Dialog;

static void dialog_free(gpointer data) {
	Dialog *d = data;

	g_object_unref(d->client);
	g_ptr_array_unref(d->anschriften);
	g_array_unref(d->kontakte);
	if (d->rechnungen)
		g_ptr_array_unref(d->rechnungen);
	g_array_unref(d->frueher);
	g_free(d->akte);
	g_free(d);
}

gboolean sond_rvg_rechnung_erstellt(GtkWindow *parent) {
	return g_object_get_data(G_OBJECT(parent), "rvg-rechnung") != NULL;
}

static void melden(Dialog *d, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(d->status), text);
}

static void oeffnen(Dialog *d, const gchar *pfad) {
	GFile *file = g_file_new_for_path(pfad);
	GtkFileLauncher *launcher = gtk_file_launcher_new(file);

	gtk_file_launcher_launch(launcher, d->fenster, NULL, NULL, NULL);
	g_object_unref(launcher);
	g_object_unref(file);
}

/* eine andere Auswahl: ein Guthaben ist neu zu bestätigen */
static void on_haken(GtkCheckButton *haken, gpointer user_data) {
	Dialog *d = user_data;
	GtkWidget *offen = g_object_get_data(G_OBJECT(haken), "offen");

	gtk_widget_set_sensitive(offen, gtk_check_button_get_active(haken));
	gtk_check_button_set_active(GTK_CHECK_BUTTON(d->guthaben), FALSE);
	gtk_widget_set_visible(d->guthaben, FALSE);
}

/* die früheren Rechnungen der Akte zum Anhaken */
static void frueher_laden(Dialog *d) {
	GError *error = NULL;
	GtkWidget *kind = NULL;
	guint zahl = 0;

	while ((kind = gtk_widget_get_first_child(d->frueher_box)))
		gtk_box_remove(GTK_BOX(d->frueher_box), kind);
	g_array_set_size(d->frueher, 0);
	g_clear_pointer(&d->rechnungen, g_ptr_array_unref);
	d->rechnungen = sond_rvg_konto_liste(d->client, d->akte_id, &error);
	if (!d->rechnungen) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Frühere Rechnungen nicht geladen: %s", grund);

		gtk_box_append(GTK_BOX(d->frueher_box), gtk_label_new(text));
		g_clear_error(&error);

		return;
	}
	for (guint i = 0; i < d->rechnungen->len; i++) {
		const SondRechnung *r = g_ptr_array_index(d->rechnungen, i);
		g_autofree gchar *datum = NULL, *brutto = NULL, *text = NULL;
		GtkWidget *zeile_box = NULL;
		Frueher f = { r };

		if (!sond_rechnung_abziehbar(r))
			continue;
		if (!zahl++) {
			GtkWidget *titel = gtk_label_new("Frühere Rechnungen dieser Akte. Nur anhaken, wenn "
					"die Positionen der Rechnung oben wieder erfasst sind:");

			gtk_label_set_xalign(GTK_LABEL(titel), 0.0f);
			gtk_label_set_wrap(GTK_LABEL(titel), TRUE);
			gtk_box_append(GTK_BOX(d->frueher_box), titel);
		}
		datum = kal_datum_anzeige(r->datum);
		brutto = sond_rvg_betrag_text(sond_rechnung_brutto(r));
		text = g_strdup_printf("Nr. %s vom %s, %s €", r->nummer, datum, brutto);
		zeile_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		f.haken = gtk_check_button_new_with_label(text);
		gtk_widget_set_hexpand(f.haken, TRUE);
		f.offen = gtk_entry_new();
		gtk_entry_set_placeholder_text(GTK_ENTRY(f.offen), "0,00 = bezahlt");
		gtk_widget_set_sensitive(f.offen, FALSE);
		g_object_set_data(G_OBJECT(f.haken), "offen", f.offen);
		g_signal_connect(f.haken, "toggled", G_CALLBACK(on_haken), d);
		gtk_box_append(GTK_BOX(zeile_box), f.haken);
		gtk_box_append(GTK_BOX(zeile_box), gtk_label_new("noch offen €"));
		gtk_box_append(GTK_BOX(zeile_box), f.offen);
		gtk_box_append(GTK_BOX(d->frueher_box), zeile_box);
		g_array_append_val(d->frueher, f);
	}
}

/* die angehakten abziehen; @nummern bekommt ihre Nummern, je Zeile eine */
static gboolean frueher_abziehen(Dialog *d, SondRvgErgebnis *erg, GString *nummern) {
	if (!d->rechnungen) {
		melden(d, "Die früheren Rechnungen der Akte sind nicht geladen. Ohne sie wird keine "
				"Rechnung erstellt (§ 14c UStG).");

		return FALSE;
	}
	for (guint i = 0; i < d->frueher->len; i++) {
		const Frueher *f = &g_array_index(d->frueher, Frueher, i);
		const gchar *text = NULL;
		g_autofree gchar *datum = NULL;
		gint64 offen = 0;

		if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(f->haken)))
			continue;
		text = gtk_editable_get_text(GTK_EDITABLE(f->offen));
		if (!text[0] || !sond_rvg_betrag_lesen(text, &offen) || offen < 0
				|| offen > MAX(sond_rechnung_brutto(f->r), 0)) {
			g_autofree gchar *m = g_strdup_printf("Bitte bei Rechnung %s eintragen, was noch offen "
					"ist (0,00, wenn bezahlt).", f->r->nummer);

			melden(d, m);

			return FALSE;
		}
		datum = kal_datum_anzeige(f->r->datum);
		sond_rvg_abziehen(erg, f->r->nummer, datum, f->r->netto, f->r->ust, f->r->durchlaufend,
				offen);
		g_string_append_printf(nummern, "%s%s", nummern->len ? "\n" : "", f->r->nummer);
	}

	return TRUE;
}

/* der Kontakt, dessen Anschrift im Feld steht; 0 = frei eingetragen */
static gint64 kontakt_gewaehlt(Dialog *d) {
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->auswahl));

	return i < d->kontakte->len ? g_array_index(d->kontakte, gint64, i) : 0;
}

/* @ansehen: nur eine Datei zum Ansehen, sonst der Entwurf in die E-Akte */
static void erstellen(Dialog *d, gboolean ansehen) {
	GError *error = NULL;
	SondRvgErgebnis *erg = NULL;
	GtkTextBuffer *puffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger));
	GtkTextIter a, b;
	g_autofree gchar *empfaenger = NULL, *vorlage = NULL, *akte_dir = NULL, *tmp = NULL,
			*datei = NULL, *stand = NULL, *heute = NULL;
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autoptr(GString) abgezogen = g_string_new(NULL);
	SondRvgRechnung r = { 0 };
	gboolean neu = FALSE;

	gtk_text_buffer_get_bounds(puffer, &a, &b);
	empfaenger = g_strstrip(gtk_text_buffer_get_text(puffer, &a, &b, FALSE));
	heute = g_date_time_format(jetzt, "%d.%m.%Y");
	if (!ansehen && !empfaenger[0]) {
		melden(d, "Der Empfänger fehlt.");

		return;
	}
	erg = sond_rvg_berechnen(d->abr, &error);
	if (!erg)
		goto fehler;
	if (!erg->zeilen->len) {
		melden(d, "Die Abrechnung hat noch keine Positionen.");
		goto ende;
	}
	if (!frueher_abziehen(d, erg, abgezogen))
		goto ende;
	/* mehr abgezogen als berechnet: meist fehlen die alten Positionen */
	if (!ansehen && erg->abzuege->len && erg->brutto < 0
			&& !gtk_check_button_get_active(GTK_CHECK_BUTTON(d->guthaben))) {
		gtk_widget_set_visible(d->guthaben, TRUE);
		melden(d, "Abgezogen wird mehr, als diese Rechnung berechnet. Sind die Positionen der "
				"angehakten Rechnungen wieder erfasst? Ist das Guthaben richtig, bitte bestätigen.");
		goto ende;
	}

	vorlage = sond_rvg_beleg_vorlage(d->client, d->akte_id, &akte_dir, &neu, &error);
	if (!vorlage)
		goto fehler;
	/* Nummer und Datum setzt erst das Ausfertigen ein */
	r = (SondRvgRechnung) { .empfaenger = empfaenger, .akte = d->akte,
			.zeitraum = gtk_editable_get_text(GTK_EDITABLE(d->zeitraum)) };

	if (ansehen) {
		g_autofree gchar *probe = NULL;

		r.nummer = "ENTWURF";
		r.datum = heute;
		tmp = g_dir_make_tmp("sond-rvg-XXXXXX", &error);
		if (!tmp)
			goto fehler;
		probe = g_build_filename(tmp, "Rechnung-Entwurf.odt", NULL);
		if (!sond_rvg_odt_erstellen(vorlage, probe, &r, d->abr, erg, &error))
			goto fehler;
		oeffnen(d, probe);
		melden(d, "Zum Ansehen geöffnet; in der E-Akte liegt noch nichts.");
		goto ende;
	}

	stand = sond_rechnung_stand(d->rechnungen, NULL);
	{
		SondRechnung beleg = { .empfaenger = empfaenger, .an_id = kontakt_gewaehlt(d),
				.abgezogen = abgezogen->str, .netto = erg->netto, .ust = erg->ust,
				.durchlaufend = erg->durchlaufend, .akonto = d->abr->vorschuss,
				.ust_prozent = d->abr->ust_prozent };

		g_autofree gchar *eingaben = sond_rvg_datei_text(d->abr, d->abgewaehlt, &r);
		g_autofree gchar *text = g_strdup_printf("Der Entwurf liegt in der E-Akte. Nummer und "
				"Buchung folgen beim Ausfertigen.%s", neu ? "\nIm Ordner \"Vorlagen\" wurde "
				SOND_BRIEFVORLAGE " neu angelegt: bitte anpassen (dann den Entwurf neu "
				"erstellen)." : "");

		if (!sond_rvg_beleg_entwurf(d->client, d->akte_id, vorlage, akte_dir, &beleg, stand, &r,
				d->abr, erg, eingaben, &datei, &error))
			goto fehler;
		g_object_set_data_full(G_OBJECT(d->parent), "rvg-rechnung", g_strdup(datei), g_free);
		oeffnen(d, datei);
		melden(d, text);
	}
	goto ende;

fehler:
	{
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");

		melden(d, grund);
	}

ende:
	g_clear_error(&error);
	sond_rvg_ergebnis_free(erg);
}

static void on_entwurf(GtkButton *button, gpointer user_data) {
	erstellen(user_data, TRUE);
}

static void on_nochmal_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
	GtkWindow *fenster = user_data;
	Dialog *d = g_object_get_data(G_OBJECT(fenster), "rechnung");

	if (d && gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, NULL) == 1)
		erstellen(d, FALSE);
	g_object_unref(fenster);
}

static void on_erstellen(GtkButton *button, gpointer user_data) {
	Dialog *d = user_data;
	const gchar *knoepfe[] = { "Zurück", "Noch einen anlegen", NULL };
	GtkAlertDialog *frage = NULL;

	if (!g_object_get_data(G_OBJECT(d->parent), "rvg-rechnung")) {
		erstellen(d, FALSE);

		return;
	}

	frage = gtk_alert_dialog_new("Aus diesem Fenster liegt schon ein Entwurf in der E-Akte.");
	gtk_alert_dialog_set_buttons(frage, knoepfe);
	gtk_alert_dialog_set_cancel_button(frage, 0);
	gtk_alert_dialog_set_default_button(frage, 0);
	gtk_alert_dialog_choose(frage, d->fenster, NULL, on_nochmal_antwort, g_object_ref(d->fenster));
	g_object_unref(frage);
}

static void on_schliessen(GtkButton *button, gpointer user_data) {
	Dialog *d = user_data;

	gtk_window_close(d->fenster);
}

static void on_empfaenger_gewaehlt(GObject *auswahl, GParamSpec *pspec, gpointer user_data) {
	Dialog *d = user_data;
	guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(auswahl));

	if (i < d->anschriften->len)
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger)),
				g_ptr_array_index(d->anschriften, i), -1);
}

/* Name und Anschrift der Beteiligten; Mandanten und Rechtsschutz zuerst */
static void beteiligte_laden(Dialog *d, gint64 akte_id, GtkStringList *namen) {
	GError *error = NULL;
	GPtrArray *beteiligte = NULL;
	KontaktUmfeld *u = NULL;
	GArray *ids = NULL;
	guint vorn = 0;

	if (akte_id <= 0)
		return;
	beteiligte = sond_client_load_edges(d->client, akte_id, "Beteiligter", FALSE, &error);
	if (!beteiligte) {
		g_clear_error(&error);

		return;
	}

	u = kontakt_umfeld_new();
	ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	for (guint i = 0; i < beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
		gint64 id = sond_graph_node_get_id(en->node);

		if (kontakt_knoten(u, id) == NULL)
			g_array_append_val(ids, id);
		kontakt_umfeld_merken(u, en->node);
	}
	if (!kontakt_umfeld_laden(u, d->client, ids, &error))
		g_clear_error(&error); /* dann ohne Anschriften */

	for (guint i = 0; i < beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
		gint64 id = sond_graph_node_get_id(en->node);
		GArray *kette = kontakt_kette(u, id);
		gchar *rolle = kontakt_kante_wert(en->edge, "rolle");
		gchar *wunsch = kontakt_kante_wert(en->edge, "anschrift");
		gchar *wer = kontakt_name(u, kette);
		GPtrArray *anschriften = kontakt_anschriften(u, kette,
				g_ascii_strtoll(wunsch, NULL, 10));
		gboolean zuerst = strcmp(rolle, "Mandant") == 0
				|| strcmp(rolle, "Rechtsschutzversicherung") == 0;

		/* je Erreichbarkeit ein Eintrag zur Auswahl, ohne Anschrift einer mit dem Namen */
		for (guint k = 0; k < MAX(anschriften->len, 1); k++) {
			const gchar *anschrift = k < anschriften->len ? g_ptr_array_index(anschriften, k) : "";
			gchar **teile = g_strsplit(anschrift, ", ", -1);
			gchar *zeilen = g_strjoinv("\n", teile);
			gchar *block = zeilen[0] ? g_strdup_printf("%s\n%s", wer, zeilen) : g_strdup(wer);
			gchar *eintrag = anschriften->len > 1 ?
					g_strdup_printf("%s: %s – %s", rolle, wer, anschrift) :
					g_strdup_printf("%s: %s", rolle, wer);

			if (zuerst) {
				const gchar *neu[] = { eintrag, NULL };

				gtk_string_list_splice(namen, vorn, 0, neu);
				g_array_insert_val(d->kontakte, vorn, id);
				g_ptr_array_insert(d->anschriften, vorn++, block);
			} else {
				gtk_string_list_append(namen, eintrag);
				g_array_append_val(d->kontakte, id);
				g_ptr_array_add(d->anschriften, block);
			}

			g_free(eintrag);
			g_free(zeilen);
			g_strfreev(teile);
		}

		g_ptr_array_unref(anschriften);
		g_free(wer);
		g_free(wunsch);
		g_free(rolle);
		g_array_unref(kette);
	}

	kontakt_umfeld_free(u);
	g_ptr_array_unref(beteiligte);
}

/* "vom ältesten Auftrag bis heute" */
static gchar* zeitraum_vorschlag(const SondRvgAbrechnung *abr, const gchar *heute) {
	guint32 erster = 0;

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

		if (a->auftrag && (!erster || a->auftrag < erster))
			erster = a->auftrag;
	}

	return erster ?
			g_strdup_printf("%02u.%02u.%04u – %s", erster % 100, erster / 100 % 100,
					erster / 10000, heute) :
			g_strdup(heute);
}

static GtkWidget* zeile(GtkWidget *box, const gchar *name, GtkWidget *feld) {
	GtkWidget *z = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *l = gtk_label_new(name);

	gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
	gtk_label_set_width_chars(GTK_LABEL(l), 18);
	gtk_widget_set_valign(l, GTK_ALIGN_START);
	gtk_widget_set_hexpand(feld, TRUE);
	gtk_box_append(GTK_BOX(z), l);
	gtk_box_append(GTK_BOX(z), feld);
	gtk_box_append(GTK_BOX(box), z);

	return z;
}

static GtkWidget* knopf(GtkWidget *box, const gchar *name, GCallback cb, Dialog *d) {
	GtkWidget *k = gtk_button_new_with_label(name);

	g_signal_connect(k, "clicked", cb, d);
	gtk_box_append(GTK_BOX(box), k);

	return k;
}

void sond_rvg_rechnung_dialog(GtkWindow *parent, SondClient *client, const SondRvgAbrechnung *abr,
		GHashTable *abgewaehlt, gint64 akte_id, const gchar *akte, const gchar *empfaenger,
		const gchar *leistungszeitraum) {
	Dialog *d = g_new0(Dialog, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *auswahl = NULL;
	GtkStringList *namen = gtk_string_list_new(NULL);
	GDateTime *jetzt = g_date_time_new_now_local();
	gchar *heute = g_date_time_format(jetzt, "%d.%m.%Y");
	gchar *zeitraum = zeitraum_vorschlag(abr, heute);

	d->parent = parent;
	d->client = g_object_ref(client);
	d->abr = abr;
	d->abgewaehlt = abgewaehlt;
	d->akte = g_strdup(akte);
	d->anschriften = g_ptr_array_new_with_free_func(g_free);
	d->kontakte = g_array_new(FALSE, FALSE, sizeof(gint64));
	beteiligte_laden(d, akte_id, namen);
	d->akte_id = akte_id;
	d->frueher = g_array_new(FALSE, FALSE, sizeof(Frueher));
	d->frueher_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

	auswahl = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
	d->empfaenger = gtk_text_view_new();
	d->zeitraum = gtk_entry_new();
	d->auswahl = auswahl;
	d->status = gtk_label_new("");

	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d->empfaenger);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_widget_set_size_request(scroll, -1, 110);
	gtk_editable_set_text(GTK_EDITABLE(d->zeitraum), zeitraum);
	gtk_label_set_xalign(GTK_LABEL(d->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(d->status), TRUE);
	gtk_label_set_wrap_mode(GTK_LABEL(d->status), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(d->status), 60);
	gtk_label_set_selectable(GTK_LABEL(d->status), TRUE);

	zeile(box, "Beteiligte", auswahl);
	zeile(box, "Empfänger", scroll);
	zeile(box, "Leistungszeitraum", d->zeitraum);
	gtk_box_append(GTK_BOX(box), d->frueher_box);
	d->guthaben = gtk_check_button_new_with_label("Das Guthaben ist richtig.");
	gtk_widget_set_visible(d->guthaben, FALSE);
	gtk_box_append(GTK_BOX(box), d->guthaben);
	frueher_laden(d);
	gtk_box_append(GTK_BOX(box), d->status);

	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	knopf(fuss, "Entwurf ansehen", G_CALLBACK(on_entwurf), d);
	knopf(fuss, "In die E-Akte legen", G_CALLBACK(on_erstellen), d);
	knopf(fuss, "Schließen", G_CALLBACK(on_schliessen), d);
	gtk_box_append(GTK_BOX(box), fuss);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);

	g_signal_connect(auswahl, "notify::selected", G_CALLBACK(on_empfaenger_gewaehlt), d);
	on_empfaenger_gewaehlt(G_OBJECT(auswahl), NULL, d);
	/* aus einer geladenen Eingabedatei */
	if (empfaenger && empfaenger[0])
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(d->empfaenger)),
				empfaenger, -1);
	if (leistungszeitraum && leistungszeitraum[0])
		gtk_editable_set_text(GTK_EDITABLE(d->zeitraum), leistungszeitraum);

	d->fenster = GTK_WINDOW(gtk_window_new());
	gtk_window_set_title(d->fenster, "Rechnung entwerfen");
	gtk_window_set_default_size(d->fenster, 620, -1);
	gtk_window_set_transient_for(d->fenster, parent);
	gtk_window_set_modal(d->fenster, TRUE);
	gtk_window_set_destroy_with_parent(d->fenster, TRUE);
	gtk_window_set_child(d->fenster, box);
	g_object_set_data_full(G_OBJECT(d->fenster), "rechnung", d, dialog_free);
	gtk_window_present(d->fenster);

	g_free(zeitraum);
	g_free(heute);
	g_date_time_unref(jetzt);
}

/* ---------------------------------------------------------------------------------------- */
/* Verwaltung                                                                               */

typedef struct {
	SondClient *client;
	GtkWidget *format;
	GtkWidget *letzte;
	GtkWidget *letzte_name;
	GtkWidget *status;
	guint jahr;
} Seite;

static void seite_free(gpointer data) {
	Seite *s = data;

	g_object_unref(s->client);
	g_free(s);
}

static void on_seite_zeigen(GtkWidget *widget, gpointer user_data) {
	Seite *s = user_data;
	SondRvgEinstellungen e = { 0 };
	GError *error = NULL;
	GDateTime *jetzt = g_date_time_new_now_local();
	gchar *text = NULL;

	s->jahr = g_date_time_get_year(jetzt);
	g_date_time_unref(jetzt);
	if (!sond_rvg_einstellungen_laden(s->client, s->jahr, &e, &error)) {
		gtk_label_set_text(GTK_LABEL(s->status), error ? error->message : "nicht geladen");
		g_clear_error(&error);
		s->jahr = 0; /* dann nicht speichern */

		return;
	}
	gtk_editable_set_text(GTK_EDITABLE(s->format), e.format);
	text = g_strdup_printf("%u", e.letzte);
	gtk_editable_set_text(GTK_EDITABLE(s->letzte), text);
	g_free(text);
	text = g_strdup_printf("Letzte Nummer %u", s->jahr);
	gtk_label_set_text(GTK_LABEL(s->letzte_name), text);
	g_free(text);
	gtk_label_set_text(GTK_LABEL(s->status), "");
	sond_rvg_einstellungen_leeren(&e);
}

static void on_seite_speichern(GtkButton *button, gpointer user_data) {
	Seite *s = user_data;
	SondRvgEinstellungen e = { 0 };
	GError *error = NULL;
	guint64 letzte = 0;

	if (!s->jahr)
		return;
	e.format = (gchar*) gtk_editable_get_text(GTK_EDITABLE(s->format));
	if (!strchr(e.format, 'N')
			|| !g_ascii_string_to_unsigned(gtk_editable_get_text(GTK_EDITABLE(s->letzte)), 10, 0,
					1000000, &letzte, NULL)) {
		gtk_label_set_text(GTK_LABEL(s->status),
				"Das Format braucht N, die Nummer eine Zahl.");

		return;
	}
	e.letzte = (guint) letzte;
	if (sond_rvg_einstellungen_speichern(s->client, s->jahr, &e, &error))
		gtk_label_set_text(GTK_LABEL(s->status), "Gespeichert.");
	else
		gtk_label_set_text(GTK_LABEL(s->status), error ? error->message : "nicht gespeichert");
	g_clear_error(&error);
}

GtkWidget* sond_rvg_einstellungen_seite_new(SondClient *client) {
	Seite *s = g_new0(Seite, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	GtkWidget *speichern = gtk_button_new_with_label("Speichern");
	GtkWidget *z = NULL;

	s->client = g_object_ref(client);
	s->format = gtk_entry_new();
	s->letzte = gtk_entry_new();
	s->status = gtk_label_new("");

	zeile(box, "Nummernformat", s->format);
	gtk_widget_set_tooltip_text(s->format, "JJJJ oder JJ = Jahr, NNNN = laufende Nummer");
	z = zeile(box, "Letzte Nummer", s->letzte);
	s->letzte_name = gtk_widget_get_first_child(z);

	gtk_widget_set_halign(speichern, GTK_ALIGN_START);
	g_signal_connect(speichern, "clicked", G_CALLBACK(on_seite_speichern), s);
	gtk_box_append(GTK_BOX(box), speichern);
	gtk_label_set_xalign(GTK_LABEL(s->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(s->status), TRUE);
	gtk_box_append(GTK_BOX(box), s->status);

	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);

	g_signal_connect(box, "map", G_CALLBACK(on_seite_zeigen), s);
	g_object_set_data_full(G_OBJECT(box), "seite", s, seite_free);

	return box;
}
