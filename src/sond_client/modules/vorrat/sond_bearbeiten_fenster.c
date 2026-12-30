/*
 sond (sond_bearbeiten_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_bearbeiten_fenster.h"

#include "sond_aufgabe_server.h"
#include "sond_module_vorrat.h"
#include "../kalender/sond_kalender_frist.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../schriftverkehr/sond_schriftverkehr.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"

struct _SondBearbeiten {
	SondClient *client;
	gint64 akte_id, dokument_id;
	guint lfd_nr, year;
	SondAuftragMaske *maske;
	GtkWidget *fenster, *box, *anlass, *leiste, *status;
	GtkWidget *auftraege;   /* schon bestehende zum Dokument, sonst NULL */
	GtkWidget *termine;     /* Fristen und Wiedervorlagen der Akte */
	GtkWidget *rollen;      /* um die Liste */
	gchar* (*zugestellt)(gpointer);
	gpointer zugestellt_data;
	void (*geaendert)(gpointer);
	gpointer geaendert_data;
	GtkWidget *haken;           /* nullable */
	gchar* (*nehmen)(gpointer); /* gesetzt: die Akte liegt vor */
	gpointer nehmen_data;
};

static void bearbeiten_free(gpointer data) {
	SondBearbeiten *b = data;

	g_clear_object(&b->client);
	sond_auftrag_maske_free(b->maske);
	g_clear_object(&b->haken);
	g_free(b);
}

static GtkWidget* text_links(const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);

	return label;
}

static void ueberschrift(SondBearbeiten *b, const gchar *text) {
	GtkWidget *label = text_links(text);

	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(b->box), label);
}

/* ---- das Dokument ----------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	guint lfd_nr, year;
	gchar *datei;
} Datei;

static void datei_free(gpointer data) {
	Datei *f = data;

	g_object_unref(f->client);
	g_free(f->datei);
	g_free(f);
}

static void on_datei(GtkButton *button, gpointer user_data) {
	const Datei *f = user_data;
	GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(button));

	sond_schriftverkehr_datei_oeffnen(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, f->client,
			f->lfd_nr, f->year, f->datei);
}

/* was beim Import zu den Fristen vermerkt wurde */
static GtkWidget* fristen_vermerk(const SondDokument *d) {
	g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->fristen_geprueft_am);
	g_autofree gchar *text = d->fristen_geprueft_am ?
			g_strdup_printf("Auf Fristen geprüft am %s", tag) :
			g_strdup("Nicht auf Fristen geprüft");
	GtkWidget *label = text_links(text);

	if (!d->fristen_geprueft_am)
		gtk_widget_add_css_class(label, "error");

	return label;
}

void sond_anlass_dokument(GtkWidget *box, SondClient *client, guint lfd_nr, guint year,
		gboolean oeffenbar, const SondDokument *d, GtkWidget *zustellung) {
	gboolean eingang = g_strcmp0(d->richtung, "eingang") == 0;
	g_autofree gchar *datum = sond_zeitpunkt_anzeige(d->datum);
	g_autofree gchar *kopf = eingang ?
			g_strdup_printf("Eingang %s%s%s%s%s", datum, d->weg ? ", " : "",
					d->weg ? d->weg : "", d->von_name ? ", von " : "",
					d->von_name ? d->von_name : "") :
			g_strdup_printf("Unser Dokument vom %s: %s", datum, sond_dokument_titel(d));

	gtk_box_append(GTK_BOX(box), text_links(kopf));
	for (guint i = 0; d->dateien && d->dateien[i]; i++) {
		GtkWidget *datei = gtk_button_new_with_label(d->dateien[i]);
		Datei *f = g_new0(Datei, 1);

		f->client = g_object_ref(client);
		f->lfd_nr = lfd_nr;
		f->year = year;
		f->datei = g_strdup(d->dateien[i]);
		gtk_widget_set_halign(datei, GTK_ALIGN_START);
		gtk_widget_set_tooltip_text(datei, "Öffnen");
		gtk_widget_set_sensitive(datei, oeffenbar);
		g_object_set_data_full(G_OBJECT(datei), "datei", f, datei_free);
		g_signal_connect(datei, "clicked", G_CALLBACK(on_datei), f);
		gtk_box_append(GTK_BOX(box), datei);
	}
	if (!eingang)
		return;
	gtk_box_append(GTK_BOX(box), fristen_vermerk(d));
	if (!zustellung && d->zustellung) {
		g_autofree gchar *stand = sond_dokument_zustellung_text(d);

		zustellung = text_links(stand);
		if (sond_dokument_eb_offen(d))
			gtk_widget_add_css_class(zustellung, "error");
	}
	if (zustellung)
		gtk_box_append(GTK_BOX(box), zustellung);
}

void sond_bearbeiten_dokument(SondBearbeiten *b, const SondDokument *d, GtkWidget *zustellung) {
	gtk_window_set_title(GTK_WINDOW(b->fenster),
			d->neu ? "Eingang bearbeiten" : "Dokument bearbeiten");
	sond_anlass_dokument(b->anlass, b->client, b->lfd_nr, b->year, b->akte_id > 0, d,
			zustellung);
}

/* ---- Fristen und Wiedervorlagen --------------------------------------------------------------- */

/* "Frist  30.12.2026  Berufungsbegründung" */
static gchar* termin_text(SondGraphNode *node) {
	g_autofree gchar *typ = sond_graph_node_get_property_string(node, "typ");
	g_autofree gchar *ende = sond_graph_node_get_property_string(node, "ende");
	g_autofree gchar *grund = sond_graph_node_get_property_string(node, "grund");
	g_autofree gchar *titel = sond_graph_node_get_property_string(node, "titel");
	g_autofree gchar *tag = kal_datum_anzeige(ende);

	return g_strdup_printf("%s  %s  %s", g_strcmp0(typ, "Frist") == 0 ? "Frist" : "WV",
			tag ? tag : "", grund && *grund ? grund : titel && g_strcmp0(titel, typ) ? titel : "");
}

static gint nach_ende(gconstpointer a, gconstpointer b) {
	g_autofree gchar *x = sond_graph_node_get_property_string(*(SondGraphNode* const*) a, "ende");
	g_autofree gchar *y = sond_graph_node_get_property_string(*(SondGraphNode* const*) b, "ende");

	return g_strcmp0(x, y);
}

/* die offenen; NULL = nicht lesbar */
static GPtrArray* termine_laden(SondBearbeiten *b) {
	GPtrArray *kanten = sond_client_load_edges(b->client, b->akte_id, "Termin", FALSE, NULL);
	GPtrArray *termine = NULL;

	if (!kanten)
		return NULL;
	termine = g_ptr_array_new_with_free_func(g_object_unref);
	for (guint i = 0; i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		g_autofree gchar *typ = sond_graph_node_get_property_string(en->node, "typ");
		g_autofree gchar *erledigt = sond_graph_node_get_property_string(en->node,
				"erledigt_am");

		if (!erledigt && (g_strcmp0(typ, "Frist") == 0 || g_strcmp0(typ, "Wiedervorlage") == 0))
			g_ptr_array_add(termine, g_object_ref(en->node));
	}
	g_ptr_array_unref(kanten);
	g_ptr_array_sort(termine, nach_ende);

	return termine;
}

/* Termin-ID -> das Dokument, das ihn ausgelöst hat */
static GHashTable* anlaesse_laden(SondBearbeiten *b, const GPtrArray *termine) {
	GHashTable *namen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
			(GDestroyNotify) sond_dokument_free);
	g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));
	GPtrArray *kanten = NULL;

	for (guint i = 0; i < termine->len; i++) {
		gint64 id = sond_graph_node_get_id(g_ptr_array_index((GPtrArray*) termine, i));

		g_array_append_val(ids, id);
	}
	if (ids->len)
		kanten = sond_client_load_edges_multi(b->client, &g_array_index(ids, gint64, 0),
				ids->len, "Anlass", FALSE, NULL);
	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		SondDokument *d = en->node ? sond_dokument_aus_knoten(en->node) : NULL;
		gint64 *termin = g_new(gint64, 1);

		*termin = sond_graph_edge_get_source_id(en->edge);
		if (d) {
			d->id = sond_graph_node_get_id(en->node);
			g_hash_table_insert(namen, termin, d);
		} else
			g_free(termin);
	}
	if (kanten)
		g_ptr_array_unref(kanten);

	return namen;
}

static void termine_zeigen(SondBearbeiten *b);

static void on_termin_geaendert(gpointer user_data) {
	SondBearbeiten *b = user_data;

	termine_zeigen(b);
	sond_auftrag_maske_fristen_neu(b->maske);
	if (b->geaendert)
		b->geaendert(b->geaendert_data);
}

/* ---- Aufträge zum Dokument -------------------------------------------------------------------- */

static void auftraege_zeigen(SondBearbeiten *b);

static void on_auftrag_geaendert(gpointer user_data) {
	auftraege_zeigen(user_data);
	on_termin_geaendert(user_data);     /* "Erledigt" erledigt auch Fristen */
}

static void on_auftrag(GtkButton *button, gpointer user_data) {
	SondBearbeiten *b = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");

	sond_vorrat_auftrag_zeigen(GTK_WINDOW(b->fenster), b->client, b->akte_id, b->lfd_nr,
			b->year, *id, on_auftrag_geaendert, b);
}

/* "Diktat an muster: Klageentwurf · wahrt Frist bis 31.12.2026: Berufung" */
static gchar* auftrag_text(SondBearbeiten *b, const SondAufgabe *a) {
	GString *s = g_string_new(g_strcmp0(a->art, SOND_AUFGABE_AUFTRAG) == 0 ?
			"sonst. Auftrag" : a->art);

	if (a->fuer)
		g_string_append_printf(s, " an %s", a->fuer);
	if (a->text && a->text[0])
		g_string_append_printf(s, ": %s", a->text);
	for (guint i = 0; a->gruende && a->gruende[i]; i++) {
		SondGraphNode *grund = sond_client_load_node(b->client,
				g_ascii_strtoll(a->gruende[i], NULL, 10), NULL);
		g_autofree gchar *typ = grund ?
				sond_graph_node_get_property_string(grund, "typ") : NULL;

		if (g_strcmp0(typ, "Frist") == 0) {
			g_autofree gchar *satz = sond_aufgabe_grund_satz(grund, NULL);

			g_string_append_printf(s, " \302\267 wahrt %s", satz);
		}
		g_clear_object(&grund);
	}

	return g_string_free(s, FALSE);
}

/* die offenen */
static void auftraege_zeigen(SondBearbeiten *b) {
	g_autoptr(GPtrArray) aufgaben = NULL;
	GtkWidget *kind = NULL;
	guint gezeigt = 0;

	if (!b->auftraege)
		return;
	while ((kind = gtk_widget_get_first_child(b->auftraege)))
		gtk_box_remove(GTK_BOX(b->auftraege), kind);
	aufgaben = sond_aufgabe_der_akte(b->client, b->akte_id, NULL);
	if (!aufgaben) {
		gtk_box_append(GTK_BOX(b->auftraege), text_links("Die Aufträge sind nicht lesbar."));

		return;
	}
	for (guint i = 0; i < aufgaben->len; i++) {
		const SondAufgabe *a = g_ptr_array_index(aufgaben, i);
		g_autofree gchar *text = NULL;
		GtkWidget *button = NULL;
		gint64 *id = NULL;

		if (a->dokument_id != b->dokument_id
				|| g_strcmp0(a->stand, SOND_AUFGABE_OFFEN) != 0)
			continue;
		text = auftrag_text(b, a);
		button = gtk_button_new_with_label(text);
		id = g_new(gint64, 1);
		*id = a->id;
		gtk_widget_set_halign(button, GTK_ALIGN_START);
		gtk_widget_set_tooltip_text(button, "Auftrag öffnen");
		g_object_set_data_full(G_OBJECT(button), "id", id, g_free);
		g_signal_connect(button, "clicked", G_CALLBACK(on_auftrag), b);
		gtk_box_append(GTK_BOX(b->auftraege), button);
		gezeigt++;
	}
	if (!gezeigt)
		gtk_box_append(GTK_BOX(b->auftraege), text_links("keine"));
}

static void auftraege_block(SondBearbeiten *b) {
	GtkWidget *label = text_links("Aufträge zu diesem Dokument");

	gtk_widget_add_css_class(label, "heading");
	b->auftraege = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_start(b->auftraege, 18);
	gtk_box_append(GTK_BOX(b->anlass), label);
	gtk_box_append(GTK_BOX(b->anlass), b->auftraege);
	auftraege_zeigen(b);
}

static void on_termin_neu(GtkButton *button, gpointer user_data) {
	SondBearbeiten *b = user_data;
	g_autofree gchar *tag = b->zugestellt ? b->zugestellt(b->zugestellt_data) : NULL;

	kalender_wvfrist_dialog_anlass(GTK_WINDOW(b->fenster), b->client,
			g_object_get_data(G_OBJECT(button), "frist") != NULL, b->akte_id, b->dokument_id,
			tag, NULL, on_termin_geaendert, b);
}

static void on_aendern(GtkButton *button, gpointer user_data) {
	SondBearbeiten *b = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");

	kalender_wvfrist_dialog(GTK_WINDOW(b->fenster), b->client, *id,
			g_object_get_data(G_OBJECT(button), "frist") != NULL, b->akte_id,
			on_termin_geaendert, b);
}

/* die Verbindung wird sofort gespeichert, wie eine neu angelegte Frist */
static void on_zum_dokument(GtkCheckButton *haken, gpointer user_data) {
	SondBearbeiten *b = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(haken), "id");
	GError *error = NULL;
	gboolean ok = FALSE;

	gtk_label_set_text(GTK_LABEL(b->status), "");
	if (sond_client_lock_node(b->client, *id, "Anlass", &error)) {
		ok = sond_schriftverkehr_anlass_setzen(b->client, *id,
				gtk_check_button_get_active(haken) ? b->dokument_id : 0, &error);
		sond_client_unlock_node(b->client, *id, NULL);
	}
	if (!ok) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht gespeichert: %s", grund);

		gtk_label_set_text(GTK_LABEL(b->status), text);
		g_clear_error(&error);
	}
	termine_zeigen(b);      /* baut den Haken neu auf, mit dem gespeicherten Stand */
}

static void termine_zeigen(SondBearbeiten *b) {
	GtkWidget *kind = NULL;
	g_autoptr(GPtrArray) termine = b->akte_id > 0 ? termine_laden(b) : NULL;

	while ((kind = gtk_widget_get_first_child(b->termine)))
		gtk_box_remove(GTK_BOX(b->termine), kind);
	if (b->akte_id > 0 && !termine)
		gtk_box_append(GTK_BOX(b->termine),
				text_links("Die gespeicherten Termine sind nicht lesbar."));
	else if (!termine || !termine->len)
		gtk_box_append(GTK_BOX(b->termine), text_links("keine"));
	g_autoptr(GHashTable) anlaesse = termine ? anlaesse_laden(b, termine) : NULL;

	for (guint i = 0; termine && i < termine->len; i++) {
		SondGraphNode *node = g_ptr_array_index(termine, i);
		g_autofree gchar *typ = sond_graph_node_get_property_string(node, "typ");
		g_autofree gchar *satz = termin_text(node);
		gint64 nr = sond_graph_node_get_id(node);
		const SondDokument *zu = g_hash_table_lookup(anlaesse, &nr);
		gboolean dieses = zu && b->dokument_id > 0 && zu->id == b->dokument_id;
		g_autofree gchar *text = zu && !dieses ?
				g_strdup_printf("%s  (zu %s)", satz, sond_dokument_titel(zu)) : g_strdup(satz);
		GtkWidget *zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
		GtkWidget *label = text_links(text);
		GtkWidget *button = gtk_button_new_with_label("Ändern …");
		gint64 *id = g_new(gint64, 1);

		*id = sond_graph_node_get_id(node);
		g_object_set_data_full(G_OBJECT(button), "id", id, g_free);
		if (g_strcmp0(typ, "Frist") == 0)
			g_object_set_data(G_OBJECT(button), "frist", button);
		g_signal_connect(button, "clicked", G_CALLBACK(on_aendern), b);
		gtk_widget_set_hexpand(label, TRUE);
		gtk_box_append(GTK_BOX(zeile), label);
		if (b->dokument_id > 0) {
			GtkWidget *haken = gtk_check_button_new_with_label("zu diesem Dokument");
			gint64 *merken = g_new(gint64, 1);

			*merken = nr;
			gtk_check_button_set_active(GTK_CHECK_BUTTON(haken), dieses);
			g_object_set_data_full(G_OBJECT(haken), "id", merken, g_free);
			g_signal_connect(haken, "toggled", G_CALLBACK(on_zum_dokument), b);
			gtk_box_append(GTK_BOX(zeile), haken);
		}
		gtk_box_append(GTK_BOX(zeile), button);
		gtk_box_append(GTK_BOX(b->termine), zeile);
	}
	/* die Liste wächst bis zur Höchsthöhe mit; ohne Mindesthöhe bliebe sie so hoch wie beim
	 * Öffnen */
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(b->rollen),
			MIN(MAX(termine ? termine->len : 0, 1) * 38, 220));
}

static void fristen_block(SondBearbeiten *b) {
	GtkWidget *anlegen = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	ueberschrift(b, "Fristen und Wiedervorlagen der Akte");
	b->termine = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	b->rollen = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(b->rollen), b->termine);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(b->rollen), TRUE);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(b->rollen), 220);
	for (gint frist = 1; frist >= 0; frist--) {
		GtkWidget *button = gtk_button_new_with_label(frist ? "Neue Frist …" :
				"Neue Wiedervorlage …");

		if (frist)
			g_object_set_data(G_OBJECT(button), "frist", button);
		gtk_widget_set_sensitive(button, b->akte_id > 0);
		g_signal_connect(button, "clicked", G_CALLBACK(on_termin_neu), b);
		gtk_box_append(GTK_BOX(anlegen), button);
	}
	gtk_box_append(GTK_BOX(b->box), b->rollen);
	gtk_box_append(GTK_BOX(b->box), anlegen);
	termine_zeigen(b);
}

/* ---- Speichern -------------------------------------------------------------------------------- */

gboolean sond_bearbeiten_anlegen(SondBearbeiten *b, GPtrArray *aufgaben, GError **error) {
	guint angelegt = 0;

	if (!sond_auftrag_maske_ablegen(b->maske, aufgaben, error))
		return FALSE;
	while (angelegt < aufgaben->len
			&& sond_aufgabe_anlegen(b->client, g_ptr_array_index(aufgaben, angelegt), error))
		angelegt++;
	if (angelegt == aufgaben->len)
		return TRUE;
	/* sonst legte ein zweiter Versuch doppelt an */
	for (guint i = 0; i < angelegt; i++)
		sond_aufgabe_server_loeschen(b->client,
				((SondAufgabe*) g_ptr_array_index(aufgaben, i))->id, NULL);

	return FALSE;
}

gboolean sond_bearbeiten_speichern(SondBearbeiten *b, GPtrArray *aufgaben, gpointer data,
		GError **error) {
	return sond_bearbeiten_anlegen(b, aufgaben, error);
}

static void on_knopf(GtkButton *button, gpointer user_data) {
	SondBearbeiten *b = user_data;
	SondBearbeitenHandlung handlung = (SondBearbeitenHandlung) g_object_get_data(
			G_OBJECT(button), "handlung");
	g_autoptr(GPtrArray) aufgaben = g_ptr_array_new_with_free_func(
			(GDestroyNotify) sond_aufgabe_free);
	const gchar *fehler = NULL;
	GError *error = NULL;

	gtk_label_set_text(GTK_LABEL(b->status), "");
	if (!sond_auftrag_maske_sammeln(b->maske, aufgaben, &fehler)) {
		gtk_label_set_text(GTK_LABEL(b->status), fehler);

		return;
	}
	if (!handlung(b, aufgaben, g_object_get_data(G_OBJECT(button), "data"), &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Nicht gespeichert: %s", grund);

		gtk_label_set_text(GTK_LABEL(b->status), text);
		g_clear_error(&error);

		return;
	}
	if (g_object_get_data(G_OBJECT(button), "nehmen")) {
		g_autofree gchar *meldung = b->nehmen(b->nehmen_data);

		if (meldung) {
			GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", meldung);

			gtk_alert_dialog_show(dialog,
					gtk_window_get_transient_for(GTK_WINDOW(b->fenster)));
			g_object_unref(dialog);
		}
	}
	gtk_window_destroy(GTK_WINDOW(b->fenster));
}

/* ---- Aufbau ----------------------------------------------------------------------------------- */

/* "12/26 Müller ./. Meier" */
gchar* sond_anlass_akte_zeile(SondClient *client, gint64 akte_id, guint lfd_nr, guint year) {
	SondGraphNode *akte = NULL;
	g_autofree gchar *kurz = NULL;

	if (akte_id <= 0)
		return g_strdup("ohne Akte");
	akte = sond_client_load_node(client, akte_id, NULL);
	if (akte)
		kurz = sond_graph_node_get_property_string(akte, "kurzb");
	g_clear_object(&akte);

	return g_strdup_printf("%u/%02u%s%s", lfd_nr, year % 100, kurz ? " " : "", kurz ? kurz : "");
}

SondBearbeiten* sond_bearbeiten_new(SondClient *client, gint64 akte_id, guint lfd_nr,
		guint year, gint64 dokument_id, const gchar *zusatz) {
	SondBearbeiten *b = g_new0(SondBearbeiten, 1);
	g_autofree gchar *akte = sond_anlass_akte_zeile(client, akte_id, lfd_nr, year);
	g_autofree gchar *kopf = g_strconcat(akte, zusatz ? "\n" : NULL, zusatz, NULL);
	GtkWidget *label = text_links(kopf);

	b->client = g_object_ref(client);
	b->akte_id = akte_id;
	b->lfd_nr = lfd_nr;
	b->year = year;
	b->dokument_id = dokument_id;
	b->maske = sond_auftrag_maske_new(client, akte_id, lfd_nr, year, dokument_id);
	if (lfd_nr)
		sond_client_set_last_regnr(client, lfd_nr, year);

	b->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(b->fenster), "Akte bearbeiten");
	gtk_window_set_default_size(GTK_WINDOW(b->fenster), 760, -1);
	gtk_window_set_modal(GTK_WINDOW(b->fenster), TRUE);
	g_object_set_data_full(G_OBJECT(b->fenster), "bearbeiten", b, bearbeiten_free);
	b->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_top(b->box, 12);
	gtk_widget_set_margin_bottom(b->box, 12);
	gtk_widget_set_margin_start(b->box, 12);
	gtk_widget_set_margin_end(b->box, 12);
	gtk_window_set_child(GTK_WINDOW(b->fenster), b->box);
	gtk_widget_add_css_class(label, "heading");
	gtk_box_append(GTK_BOX(b->box), label);
	b->anlass = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_box_append(GTK_BOX(b->box), b->anlass);
	b->leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_widget_set_halign(b->leiste, GTK_ALIGN_END);
	g_object_ref_sink(b->leiste);   /* kommt erst beim Zeigen nach unten */

	return b;
}

GtkWindow* sond_bearbeiten_fenster(SondBearbeiten *b) {
	return GTK_WINDOW(b->fenster);
}

GtkWidget* sond_bearbeiten_anlass(SondBearbeiten *b) {
	return b->anlass;
}

SondAuftragMaske* sond_bearbeiten_maske(SondBearbeiten *b) {
	return b->maske;
}

void sond_bearbeiten_set_zugestellt(SondBearbeiten *b, gchar* (*tag)(gpointer), gpointer data) {
	b->zugestellt = tag;
	b->zugestellt_data = data;
}

void sond_bearbeiten_set_geaendert(SondBearbeiten *b, void (*geaendert)(gpointer),
		gpointer data) {
	b->geaendert = geaendert;
	b->geaendert_data = data;
}

void sond_bearbeiten_set_haken(SondBearbeiten *b, GtkWidget *haken) {
	g_set_object(&b->haken, haken);
}

void sond_bearbeiten_set_stapel(SondBearbeiten *b, gchar* (*nehmen)(gpointer), gpointer data) {
	b->nehmen = nehmen;
	b->nehmen_data = data;
}

/* aus dem einen Knopf des Einstiegs werden zwei, beide speichern wie er */
static void stapel_knoepfe(SondBearbeiten *b) {
	GtkWidget *lassen = gtk_widget_get_first_child(b->leiste);
	GtkWidget *nehmen = gtk_button_new_with_label("Meine Gründe erledigt");

	if (!lassen)
		return;
	gtk_button_set_label(GTK_BUTTON(lassen), "Noch nicht erledigt");
	gtk_widget_set_tooltip_text(lassen, "Speichern; was die Akte hergebracht hat, bleibt offen");
	gtk_widget_remove_css_class(lassen, "suggested-action");
	gtk_widget_set_tooltip_text(nehmen, "Speichern; was unter \"Warum liegt sie auf dem Stapel?\" steht, ist damit erledigt");
	gtk_widget_add_css_class(nehmen, "suggested-action");
	g_object_set_data(G_OBJECT(nehmen), "handlung",
			g_object_get_data(G_OBJECT(lassen), "handlung"));
	g_object_set_data(G_OBJECT(nehmen), "data", g_object_get_data(G_OBJECT(lassen), "data"));
	g_object_set_data(G_OBJECT(nehmen), "nehmen", nehmen);
	g_signal_connect(nehmen, "clicked", G_CALLBACK(on_knopf), b);
	gtk_box_prepend(GTK_BOX(b->leiste), nehmen);
}

void sond_bearbeiten_knopf(SondBearbeiten *b, const gchar *text, const gchar *tooltip,
		SondBearbeitenHandlung handlung, gpointer data) {
	GtkWidget *button = gtk_button_new_with_label(text);

	gtk_widget_set_tooltip_text(button, tooltip);
	if (!gtk_widget_get_first_child(b->leiste))
		gtk_widget_add_css_class(button, "suggested-action");
	g_object_set_data(G_OBJECT(button), "handlung", (gpointer) handlung);
	g_object_set_data(G_OBJECT(button), "data", data);
	g_signal_connect(button, "clicked", G_CALLBACK(on_knopf), b);
	gtk_box_append(GTK_BOX(b->leiste), button);
}

void sond_bearbeiten_zeigen(SondBearbeiten *b, GtkWindow *parent, const gchar *auftraege) {
	GtkWidget *abbrechen = gtk_button_new_with_label("Abbrechen");

	if (b->dokument_id > 0 && b->akte_id > 0)
		auftraege_block(b);
	sond_vorrat_anlass(b, b->client, b->akte_id, b->haken);
	if (b->nehmen)
		stapel_knoepfe(b);
	if (gtk_widget_get_first_child(b->anlass))
		gtk_box_append(GTK_BOX(b->box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	fristen_block(b);
	gtk_box_append(GTK_BOX(b->box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
	ueberschrift(b, auftraege ? auftraege : "Aufträge");
	gtk_box_append(GTK_BOX(b->box), sond_auftrag_maske_widget(b->maske));
	b->status = text_links("");
	gtk_widget_add_css_class(b->status, "error");
	gtk_box_append(GTK_BOX(b->box), b->status);
	g_signal_connect_swapped(abbrechen, "clicked", G_CALLBACK(gtk_window_destroy), b->fenster);
	gtk_box_append(GTK_BOX(b->leiste), abbrechen);
	gtk_box_append(GTK_BOX(b->box), b->leiste);
	g_object_unref(b->leiste);

	if (parent)
		gtk_window_set_transient_for(GTK_WINDOW(b->fenster), parent);
	gtk_window_present(GTK_WINDOW(b->fenster));
}
