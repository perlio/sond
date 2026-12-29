#include "sond_mail_fenster.h"

#include <string.h>

#include "sond_schriftverkehr_server.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../sond_akten.h"
#include "../sond_import.h"
#include "../../../sond_mail.h"
#include "../../../sond_file_helper.h"

#define VORLAGE_EMAIL "E-Mail.txt"    /* Begleittext, im Ordner der Vorlagen */

static const gchar *STANDARDTEXT =
		"Sehr geehrte Damen und Herren,\n\nanbei erhalten Sie unser Schreiben.\n\n"
		"Mit freundlichen Grüßen\n";

typedef struct {
	SondClient *client;
	gchar **dateien;        /* absolute Pfade der Anlagen */
	gchar *eml;             /* Ziel der gesendeten Mail */
	void (*fertig)(gpointer);
	void (*gesendet)(const gchar *eml, gpointer user_data);   /* statt @fertig */
	gchar *eml_relativ;
	gpointer user_data;
	GtkWidget *fenster, *an, *betreff, *text, *status;
} Mail;

static void mail_free(gpointer data) {
	Mail *m = data;

	g_object_unref(m->client);
	g_strfreev(m->dateien);
	g_free(m->eml);
	g_free(m->eml_relativ);
	g_free(m);
}

/* Aktenbibliothek und Ordner der Vorlagen (g_free) */
gboolean sond_mail_verzeichnisse(SondClient *client, gint64 akte_id, gchar **akte_dir,
		gchar **vorlagen_dir, GError **error) {
	g_autoptr(SondGraphNode) akte = sond_client_load_node(client, akte_id, error);
	g_autofree gchar *root = NULL, *name = NULL, *bibliothek = NULL, *lib = NULL;
	GPtrArray *nr = NULL;

	if (!akte)
		return FALSE;
	nr = sond_graph_node_get_property(akte, "regnr");
	if (nr && nr->len >= 2)
		name = sond_akten_library_name(
				(guint) g_ascii_strtoull(g_ptr_array_index(nr, 1), NULL, 10),
				(guint) g_ascii_strtoull(g_ptr_array_index(nr, 0), NULL, 10));
	if (nr)
		g_ptr_array_unref(nr);
	if (!name) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				"Die Akte hat keine Registernummer");

		return FALSE;
	}
	root = sond_client_find_seadrive_root(client, error);
	if (!root)
		return FALSE;
	*akte_dir = sond_import_find_library_dir(root, name, error);
	if (!*akte_dir)
		return FALSE;
	/* ohne Vorlagen gilt der Standardtext */
	bibliothek = sond_schriftverkehr_bibliothek(client, NULL);
	if (bibliothek && (lib = sond_import_find_library_dir(root, bibliothek, NULL)))
		*vorlagen_dir = g_build_filename(lib, SOND_SCHRIFTVERKEHR_VORLAGEN, NULL);

	return TRUE;
}

gchar** sond_mail_anlagen(SondClient *client, const SondDokument *d, GError **error) {
	g_autoptr(GStrvBuilder) pfade = g_strv_builder_new();

	for (guint i = 0; d->anlagen && i < d->anlagen->len; i++) {
		const SondAnlage *a = g_ptr_array_index(d->anlagen, i);
		g_autofree gchar *dir = NULL, *vorlagen = NULL, *pfad = NULL;
		GPtrArray *kanten = sond_client_load_edges(client, a->id, SOND_DOKUMENT_KANTE_AKTE, TRUE,
				error);
		gint64 akte = 0;

		if (!kanten)
			return NULL;
		if (kanten->len)
			akte = sond_graph_node_get_id(
					((SondClientEdgeNode*) g_ptr_array_index(kanten, 0))->node);
		g_ptr_array_unref(kanten);
		if (akte && !sond_mail_verzeichnisse(client, akte, &dir, &vorlagen, error))
			return NULL;
		if (dir && a->datei)
			pfad = g_build_filename(dir, a->datei, NULL);
		if (!pfad || !sond_exists(pfad)) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Anlage '%s' fehlt.",
					a->datei ? a->datei : "?");

			return NULL;
		}
		g_strv_builder_add(pfade, pfad);
	}

	return g_strv_builder_end(pfade);
}

/* Text der Vorlage; fehlt sie, wird sie angelegt (g_free) */
static gchar* begleittext(const gchar *vorlagen_dir) {
	g_autofree gchar *pfad = NULL;
	gchar *text = NULL;

	if (!vorlagen_dir)
		return g_strdup(STANDARDTEXT);
	pfad = g_build_filename(vorlagen_dir, VORLAGE_EMAIL, NULL);
	if (g_file_get_contents(pfad, &text, NULL, NULL) && g_utf8_validate(text, -1, NULL))
		return text;
	g_free(text);
	if (!sond_exists(pfad) && sond_mkdir_with_parents(vorlagen_dir, NULL))
		g_file_set_contents(pfad, STANDARDTEXT, -1, NULL);

	return g_strdup(STANDARDTEXT);
}

static gchar* adresse_des_empfaengers(SondClient *client, const SondDokument *d) {
	SondEmpfaenger *e = d->empfaenger && d->empfaenger->len ?
			g_ptr_array_index(d->empfaenger, 0) : NULL;
	g_autoptr(SondGraphNode) kontakt = e && e->an_id > 0 ?
			sond_client_load_node(client, e->an_id, NULL) : NULL;

	return kontakt ? sond_graph_node_get_property_string(kontakt, "email") : NULL;
}

static void beenden(Mail *m) {
	void (*fertig)(gpointer) = m->fertig;
	void (*gesendet)(const gchar*, gpointer) = m->gesendet;
	g_autofree gchar *eml = g_strdup(m->eml_relativ);
	gpointer user_data = m->user_data;

	gtk_window_destroy(GTK_WINDOW(m->fenster));
	if (gesendet)
		gesendet(eml, user_data);
	else
		fertig(user_data);
}

static void on_senden(GtkButton *button, gpointer user_data) {
	Mail *m = user_data;
	const gchar *an = gtk_editable_get_text(GTK_EDITABLE(m->an));
	GtkTextBuffer *buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->text));
	GtkTextIter anfang, ende;
	g_autofree gchar *text = NULL;
	g_autoptr(GBytes) nachricht = NULL;
	g_autoptr(GBytes) gesendet = NULL;
	GError *error = NULL;

	gtk_text_buffer_get_bounds(buffer, &anfang, &ende);
	text = gtk_text_buffer_get_text(buffer, &anfang, &ende, FALSE);
	nachricht = sond_mail_bauen(an, gtk_editable_get_text(GTK_EDITABLE(m->betreff)), text,
			(const gchar* const*) m->dateien, &error);
	if (!nachricht || !sond_client_mail_senden(m->client, an, nachricht, &gesendet, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *meldung = g_strdup_printf("Nicht gesendet: %s", grund);

		gtk_label_set_text(GTK_LABEL(m->status), meldung);
		g_clear_error(&error);

		return;
	}
	{
		gsize laenge = 0;
		const gchar *daten = g_bytes_get_data(gesendet, &laenge);

		if (!g_file_set_contents(m->eml, daten, laenge, &error)) {
			GtkAlertDialog *dialog = gtk_alert_dialog_new(
					"Die E-Mail ist gesendet, aber nicht in der Akte abgelegt: %s",
					error->message);

			gtk_alert_dialog_show(dialog,
					gtk_window_get_transient_for(GTK_WINDOW(m->fenster)));
			g_object_unref(dialog);
			g_clear_error(&error);
			g_clear_pointer(&m->eml_relativ, g_free);
		}
	}
	beenden(m);
}

static void on_nur_vermerken(GtkButton *button, gpointer user_data) {
	beenden(user_data);
}

static GtkWidget* feld(GtkWidget *grid, gint zeile, const gchar *name, const gchar *wert) {
	GtkWidget *label = gtk_label_new(name);
	GtkWidget *entry = gtk_entry_new();

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_editable_set_text(GTK_EDITABLE(entry), wert ? wert : "");
	gtk_widget_set_hexpand(entry, TRUE);
	gtk_grid_attach(GTK_GRID(grid), label, 0, zeile, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), entry, 1, zeile, 1, 1);

	return entry;
}

static void fenster_bauen(Mail *m, GtkWindow *parent, const gchar *adresse, const gchar *betreff,
		const gchar *text, const gchar *anlagen, const gchar *hinweis) {
	GtkWidget *box, *grid, *rahmen, *leiste, *senden, *vermerken, *abbrechen;

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	grid = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
	m->an = feld(grid, 0, "An", adresse);
	gtk_widget_set_tooltip_text(m->an, "Mehrere Adressen mit Komma trennen");
	m->betreff = feld(grid, 1, "Betreff", betreff);
	gtk_box_append(GTK_BOX(box), grid);

	m->text = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(m->text), GTK_WRAP_WORD_CHAR);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(m->text)), text, -1);
	rahmen = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rahmen), m->text);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(rahmen), TRUE);
	gtk_widget_set_vexpand(rahmen, TRUE);
	gtk_box_append(GTK_BOX(box), rahmen);

	{
		GtkWidget *label = gtk_label_new(anlagen);

		gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_box_append(GTK_BOX(box), label);
	}
	if (hinweis) {
		GtkWidget *label = gtk_label_new(hinweis);

		gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
		gtk_label_set_wrap(GTK_LABEL(label), TRUE);
		gtk_box_append(GTK_BOX(box), label);
	}
	m->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(m->status), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(m->status), TRUE);
	gtk_box_append(GTK_BOX(box), m->status);

	leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	abbrechen = gtk_button_new_with_label("Abbrechen");
	vermerken = gtk_button_new_with_label("Ohne Senden vermerken");
	/* die Durchschrift gibt es nur als gesendete Mail */
	gtk_widget_set_visible(vermerken, m->gesendet == NULL);
	gtk_widget_set_tooltip_text(vermerken, "Die Mail ist schon auf anderem Weg hinausgegangen");
	senden = gtk_button_new_with_label("Senden");
	gtk_widget_add_css_class(senden, "suggested-action");
	gtk_box_append(GTK_BOX(leiste), abbrechen);
	gtk_box_append(GTK_BOX(leiste), vermerken);
	gtk_box_append(GTK_BOX(leiste), senden);
	gtk_box_append(GTK_BOX(box), leiste);

	m->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(m->fenster), "E-Mail senden");
	gtk_window_set_default_size(GTK_WINDOW(m->fenster), 560, 480);
	gtk_window_set_transient_for(GTK_WINDOW(m->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(m->fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(m->fenster), TRUE);
	gtk_window_set_child(GTK_WINDOW(m->fenster), box);
	g_object_set_data_full(G_OBJECT(m->fenster), "daten", m, mail_free);
	g_signal_connect(senden, "clicked", G_CALLBACK(on_senden), m);
	g_signal_connect(vermerken, "clicked", G_CALLBACK(on_nur_vermerken), m);
	g_signal_connect_swapped(abbrechen, "clicked", G_CALLBACK(gtk_window_destroy), m->fenster);
	gtk_window_present(GTK_WINDOW(m->fenster));
}

void sond_mail_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		const SondDokument *d, const gchar *hinweis, void (*fertig)(gpointer),
		gpointer user_data) {
	const gchar *pdf = sond_dokument_pdf(d);
	g_autofree gchar *akte_dir = NULL, *vorlagen_dir = NULL, *adresse = NULL, *text = NULL,
			*stamm = NULL, *anlagen = NULL;
	GPtrArray *dateien = NULL;
	GError *error = NULL;
	g_auto(GStrv) anhaenge = NULL;
	Mail *m = NULL;

	if (!pdf || !sond_mail_verzeichnisse(client, akte_id, &akte_dir, &vorlagen_dir, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) :
				g_strdup("Es gibt kein ausgefertigtes PDF.");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("E-Mail nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}

	anhaenge = sond_mail_anlagen(client, d, &error);
	if (!anhaenge) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("E-Mail nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);

		return;
	}

	m = g_new0(Mail, 1);
	m->client = g_object_ref(client);
	m->fertig = fertig;
	m->user_data = user_data;
	dateien = g_ptr_array_new();
	g_ptr_array_add(dateien, g_build_filename(akte_dir, pdf, NULL));
	for (guint i = 0; anhaenge[i]; i++)
		g_ptr_array_add(dateien, g_strdup(anhaenge[i]));
	g_ptr_array_add(dateien, NULL);
	m->dateien = (gchar**) g_ptr_array_free(dateien, FALSE);
	stamm = g_str_has_suffix(m->dateien[0], ".pdf") ?
			g_strndup(m->dateien[0], strlen(m->dateien[0]) - 4) : g_strdup(m->dateien[0]);
	m->eml = g_strconcat(stamm, ".eml", NULL);
	for (guint i = 2; sond_exists(m->eml); i++) {
		g_free(m->eml);
		m->eml = g_strdup_printf("%s (%u).eml", stamm, i);
	}

	adresse = adresse_des_empfaengers(client, d);
	text = begleittext(vorlagen_dir);
	{
		GString *namen = g_string_new("Anlagen: ");

		for (guint i = 0; m->dateien[i]; i++) {
			g_autofree gchar *name = g_path_get_basename(m->dateien[i]);

			g_string_append_printf(namen, "%s%s", i ? ", " : "", name);
		}
		anlagen = g_string_free(namen, FALSE);
	}
	fenster_bauen(m, parent, adresse, d->betreff, text, anlagen, hinweis);
}

void sond_mail_fenster_durchschrift(GtkWindow *parent, SondClient *client, const gchar *akte_dir,
		const gchar *name, const gchar *adresse, const gchar *betreff, const gchar *text,
		const gchar *anhang, void (*gesendet)(const gchar *eml, gpointer user_data),
		gpointer user_data) {
	Mail *m = g_new0(Mail, 1);
	g_autofree gchar *datei = g_path_get_basename(anhang);
	g_autofree gchar *anlagen = g_strdup_printf("Anlage: %s", datei);

	m->client = g_object_ref(client);
	m->gesendet = gesendet;
	m->user_data = user_data;
	m->dateien = g_new0(gchar*, 2);
	m->dateien[0] = g_strdup(anhang);
	for (guint i = 1; !m->eml; i++) {
		g_autofree gchar *ziel = i == 1 ? g_strdup_printf("%s.eml", name) :
				g_strdup_printf("%s (%u).eml", name, i);
		gchar *pfad = g_build_filename(akte_dir, SOND_ORDNER_AUSGANG, ziel, NULL);

		if (sond_exists(pfad))
			g_free(pfad);
		else {
			m->eml = pfad;
			m->eml_relativ = g_strconcat(SOND_ORDNER_AUSGANG, "/", ziel, NULL);
		}
	}
	fenster_bauen(m, parent, adresse, betreff, text, anlagen, NULL);
}
