#include "sond_verschieben_fenster.h"

#include "sond_dokument.h"
#include "sond_schriftverkehr_server.h"
#include "sond_umzug.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../projekt/sond_zond_start.h"
#include "../sond_akten.h"
#include "../sond_akten_suche.h"
#include "../sond_import.h"
#include "../../../sond_eingang_zettel.h"
#include "../../../sond_file_helper.h"
#include "../../../znd/dbase_zond.h"

typedef struct {
	SondClient *client;
	gint64 dokument_id, akte_id, neue_akte;
	guint lfd_nr, year, neu_lfd_nr, neu_year;
	SondDokument *d;
	gchar *alt_dir;
	void (*fertig)(gpointer);
	gpointer user_data;
	GDestroyNotify destroy;
	GtkWidget *fenster, *suche, *ziel, *status, *ja;
} Umzug;

static void umzug_free(gpointer data) {
	Umzug *u = data;

	if (u->destroy)
		u->destroy(u->user_data);
	g_object_unref(u->client);
	sond_dokument_free(u->d);
	g_free(u->alt_dir);
	g_free(u);
}

static gchar* library_dir(SondClient *client, guint lfd_nr, guint year, GError **error) {
	g_autofree gchar *root = sond_client_find_seadrive_root(client, error);
	g_autofree gchar *name = sond_akten_library_name(lfd_nr, year);

	return root ? sond_import_find_library_dir(root, name, error) : NULL;
}

/* in der zond-Projektdatei der Akte angebunden? Nicht lesbar: nein */
static gboolean angebunden(Umzug *u) {
	g_autofree gchar *name = sond_akten_library_name(u->lfd_nr, u->year);
	g_autofree gchar *projekt = sond_zond_project_file(u->alt_dir, name);
	DBaseZond *db = sond_exists(projekt) ?
			dbase_zond_new_store_readonly(projekt, NULL) : NULL;
	gboolean ja = FALSE;

	for (guint i = 0; db && !ja && u->d->dateien && u->d->dateien[i]; i++) {
		DBaseZondRef ref = DBASE_ZOND_REF_NONE;

		if (dbase_zond_test_path(db, u->d->dateien[i], &ref, NULL) == 0)
			ja = ref != DBASE_ZOND_REF_NONE;
	}
	dbase_zond_free(db);

	return ja;
}

static void status(Umzug *u, const gchar *was, GError *error) {
	g_autofree gchar *grund = error ? kal_fehlertext(error) : NULL;
	g_autofree gchar *text = grund ? g_strdup_printf("%s: %s", was, grund) : g_strdup(was);

	gtk_label_set_text(GTK_LABEL(u->status), text);
	g_clear_error(&error);
}

static void on_akte_gewaehlt(const SondAkteTreffer *t, SondSucheServer server,
		gpointer user_data) {
	Umzug *u = user_data;
	SondGraphNode *node = NULL;
	g_autofree gchar *text = NULL;
	GError *error = NULL;

	u->neue_akte = 0;
	gtk_widget_set_sensitive(u->ja, FALSE);
	gtk_label_set_text(GTK_LABEL(u->ziel), "");
	if (t->lfd_nr == u->lfd_nr && t->year % 100 == u->year % 100) {
		status(u, "Dort liegt der Eingang schon.", NULL);

		return;
	}
	if (t->zustand == SOND_AKTE_ZUSTAND_ABGELEGT
			|| t->zustand == SOND_AKTE_ZUSTAND_ARCHIVIERT) {
		status(u, "Die Akte ist abgelegt.", NULL);

		return;
	}
	node = sond_akten_suche_node_by_regnr(u->client, t->lfd_nr, t->year, &error);
	if (!node) {
		status(u, "Akte nicht geladen", error);

		return;
	}
	u->neue_akte = sond_graph_node_get_id(node);
	u->neu_lfd_nr = t->lfd_nr;
	u->neu_year = t->year;
	g_object_unref(node);
	text = g_strdup_printf("Nach: %s %s", t->regnr_display,
			t->kurzbezeichnung ? t->kurzbezeichnung : "");
	gtk_label_set_text(GTK_LABEL(u->ziel), text);
	gtk_label_set_text(GTK_LABEL(u->status), "");
	gtk_widget_set_sensitive(u->ja, TRUE);
}

/* Stempel in der alten Akte zurücknehmen, in der neuen setzen; FALSE, wenn das nicht ging */
static gboolean stempel(Umzug *u, const gchar *neu_dir, const gchar *const *neu) {
	const gchar *benutzer = sond_client_get_user_id(u->client);
	SondEingangZettel *weg = sond_eingang_zettel_new(benutzer, "loeschen");
	SondEingangZettel *hin = sond_eingang_zettel_new(benutzer, "import");
	g_autofree gchar *name_weg = NULL, *name_hin = NULL;

	for (guint i = 0; neu[i]; i++) {
		g_autofree gchar *pfad = g_build_filename(neu_dir, neu[i], NULL);

		sond_eingang_zettel_add_entfernen(weg, u->d->dateien[i]);
		g_autofree gchar *tag = sond_zeitpunkt_tag(u->d->datum);

		if (tag)
			sond_eingang_zettel_add(hin, neu[i], g_file_test(pfad, G_FILE_TEST_IS_DIR),
					tag, u->d->weg, NULL, 0);
	}
	name_weg = sond_eingang_zettel_write(weg, u->alt_dir, NULL);
	name_hin = sond_eingang_zettel_write(hin, neu_dir, NULL);
	sond_eingang_zettel_free(weg);
	sond_eingang_zettel_free(hin);

	return name_weg && (name_hin || !u->d->datum);
}

static gchar* vermerk(Umzug *u) {
	GHashTable *kuerzel = kal_sb_konten_laden(u->client);
	const gchar *benutzer = sond_client_get_user_id(u->client);
	const gchar *wer = kuerzel ? g_hash_table_lookup(kuerzel, benutzer) : NULL;
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *wann = g_date_time_format(jetzt, "%d.%m.%Y %H:%M");
	gchar *text = g_strdup_printf("Verschoben aus Akte %u/%02u am %s von %s", u->lfd_nr,
			u->year % 100, wann, wer ? wer : benutzer);

	if (kuerzel)
		g_hash_table_destroy(kuerzel);

	return text;
}

static void on_verschieben(GtkButton *button, gpointer user_data) {
	Umzug *u = user_data;
	g_autofree gchar *neu_dir = NULL, *text = NULL;
	GPtrArray *neu = NULL;
	GString *reste = g_string_new(NULL);
	GError *error = NULL;
	gboolean ok = TRUE;

	neu_dir = library_dir(u->client, u->neu_lfd_nr, u->neu_year, &error);
	if (!neu_dir) {
		status(u, "Bibliothek der neuen Akte nicht erreichbar", error);
		g_string_free(reste, TRUE);

		return;
	}
	neu = g_ptr_array_new_with_free_func(g_free);
	for (guint i = 0; ok && u->d->dateien && u->d->dateien[i]; i++) {
		gchar *pfad = NULL;

		ok = sond_umzug_kopieren(u->alt_dir, neu_dir, u->d->dateien[i], &pfad, &error);
		if (ok)
			g_ptr_array_add(neu, pfad);
	}
	g_ptr_array_add(neu, NULL);
	if (ok) {
		text = vermerk(u);
		ok = sond_schriftverkehr_verschieben(u->client, u->dokument_id, u->akte_id,
				u->neue_akte, (const gchar* const*) neu->pdata, text, &error);
	}
	if (!ok) {
		for (guint i = 0; i + 1 < neu->len; i++)
			sond_umzug_loeschen(neu_dir, g_ptr_array_index(neu, i), NULL);
		status(u, "Nicht verschoben", error);
		g_ptr_array_unref(neu);
		g_string_free(reste, TRUE);

		return;
	}

	/* der Eintrag ist umgezogen, jetzt das Alte wegräumen */
	for (guint i = 0; u->d->dateien && u->d->dateien[i]; i++)
		if (!sond_umzug_loeschen(u->alt_dir, u->d->dateien[i], NULL))
			g_string_append_printf(reste, "\nIn der alten Akte noch zu löschen: %s",
					u->d->dateien[i]);
	if (!stempel(u, neu_dir, (const gchar* const*) neu->pdata))
		g_string_append(reste, "\nDer Eingangsstempel für zond konnte nicht umgesetzt werden.");
	if (reste->len) {
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Verschoben.%s", reste->str);

		gtk_alert_dialog_show(dialog, gtk_window_get_transient_for(GTK_WINDOW(u->fenster)));
		g_object_unref(dialog);
	}
	g_string_free(reste, TRUE);
	g_ptr_array_unref(neu);
	u->fertig(u->user_data);
	gtk_window_destroy(GTK_WINDOW(u->fenster));
}

static GtkWidget* zeile(GtkWidget *box, const gchar *text) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 60);
	gtk_box_append(GTK_BOX(box), label);

	return label;
}

void sond_verschieben_fenster(GtkWindow *parent, SondClient *client, gint64 dokument_id,
		gint64 akte_id, guint lfd_nr, guint year, void (*fertig)(gpointer), gpointer user_data,
		GDestroyNotify destroy) {
	Umzug *u = g_new0(Umzug, 1);
	GError *error = NULL;
	GtkWidget *box = NULL, *leiste = NULL, *nein = NULL;
	g_autofree gchar *was = NULL;

	u->client = g_object_ref(client);
	u->dokument_id = dokument_id;
	u->akte_id = akte_id;
	u->lfd_nr = lfd_nr;
	u->year = year;
	u->fertig = fertig;
	u->user_data = user_data;
	u->destroy = destroy;
	u->d = sond_schriftverkehr_laden_dokument(client, dokument_id, &error);
	if (u->d)
		u->alt_dir = library_dir(client, lfd_nr, year, &error);
	if (!u->d || !u->alt_dir) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		GtkAlertDialog *dialog = gtk_alert_dialog_new("Verschieben nicht möglich: %s", grund);

		gtk_alert_dialog_show(dialog, parent);
		g_object_unref(dialog);
		g_clear_error(&error);
		umzug_free(u);

		return;
	}

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	was = g_strdup_printf("Eingang \"%s\" aus Akte %u/%02u verschieben. Er ist danach neu zu "
			"verfügen.", sond_dokument_titel(u->d), lfd_nr, year % 100);
	zeile(box, was);
	if (angebunden(u))
		zeile(box, "Achtung: Die Datei ist in zond angebunden. Die Anbindungen der alten Akte "
				"zeigen danach ins Leere.");
	u->suche = sond_akten_suche_new(client);
	sond_akten_suche_set_funcs(u->suche, on_akte_gewaehlt, NULL, u);
	gtk_box_append(GTK_BOX(box), u->suche);
	u->ziel = zeile(box, "");
	u->status = zeile(box, "");

	leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	nein = gtk_button_new_with_label("Abbrechen");
	u->ja = gtk_button_new_with_label("Verschieben");
	gtk_widget_add_css_class(u->ja, "suggested-action");
	gtk_widget_set_sensitive(u->ja, FALSE);
	gtk_box_append(GTK_BOX(leiste), nein);
	gtk_box_append(GTK_BOX(leiste), u->ja);
	gtk_box_append(GTK_BOX(box), leiste);

	u->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(u->fenster), "In andere Akte verschieben");
	gtk_window_set_default_size(GTK_WINDOW(u->fenster), 480, -1);
	gtk_window_set_transient_for(GTK_WINDOW(u->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(u->fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(u->fenster), TRUE);
	gtk_window_set_child(GTK_WINDOW(u->fenster), box);
	g_object_set_data_full(G_OBJECT(u->fenster), "daten", u, umzug_free);
	g_signal_connect(u->ja, "clicked", G_CALLBACK(on_verschieben), u);
	g_signal_connect_swapped(nein, "clicked", G_CALLBACK(gtk_window_destroy), u->fenster);
	gtk_window_present(GTK_WINDOW(u->fenster));
	sond_akten_suche_fokus(u->suche);
}
