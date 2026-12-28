/*
 sond (sond_posteingang_feld.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_posteingang_feld.h"

#include <glib/gstdio.h>

#include "sond_schriftverkehr_server.h"
#include "../../../sond_file_helper.h"
#include "../sond_posteingang.h"
#include "../sond_import.h"
#include "../sond_akten.h"
#include "../sond_akten_suche.h"
#include "../akte/sond_module_akte.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../kalender/sond_kalender_frist.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_eingang_zettel.h"
#include "../../../sond_log_and_error.h"
#include "../../../sond_graph/sond_graph_node.h"

/* eine Datei, die gerade noch geschrieben wird, nicht anfassen */
#define RUHE_SEKUNDEN 5

typedef struct _Feld Feld;

/* eine Zeile: ein noch nicht verteilter Eingang */
typedef struct {
	Feld *feld;
	gchar *pfad;
	gboolean is_dir;
	gboolean hinzugefuegt;      /* von Hand, nicht aus dem Posteingangsordner */
	GtkWidget *box;
	GtkWidget *wahl, *suche, *akte_label;
	GtkWidget *von, *von_knopf, *datum, *zeit, *weg;
	GtkWidget *geprueft, *frist_knopf;
	gint64 akte_id, von_id;
	guint lfd_nr, year;
	GArray *fristen;            /* gint64, schon angelegt, noch nicht mit dem Eingang verknüpft */
	/* Mail aus dem Postfach: pfad ist dann nur ihr Schlüssel "mail:..." */
	guint32 uid, uidvalidity;
} Zeile;

struct _Feld {
	SondClient *client;
	GtkWidget *seite, *ordner_label, *liste, *leiste_oben;
	GtkWidget *btn_import, *btn_abbrechen, *meldung;
	GPtrArray *zeilen;          /* Zeile */
	gchar *ordner;              /* NULL: keiner festgelegt */
	GFileMonitor *waechter;
	guint nachlesen;            /* Idle- bzw. Timeout-Quelle */
	gboolean mails_laeuft;
	GtkWidget *mail_meldung;
	gboolean laeuft;
	gint abbruch;
	void (*importiert)(gpointer);
	gpointer user_data;
};

/* was der Kopier-Thread je Zeile braucht und zurückgibt */
typedef struct {
	gchar *schluessel;          /* der Zeile */
	guint32 uid, uidvalidity;   /* Mail, sonst 0 */
	gchar *pfad, *ziel;         /* ziel: Aktenbibliothek */
	gint64 akte_id, von_id;
	gchar *von_name, *datum, *zeit, *weg;
	gboolean geprueft;
	GArray *fristen;
	/* Ergebnis */
	gchar *rel;                 /* Pfad ab der Bibliothek, NULL: nicht kopiert */
	gboolean vollstaendig;
	gchar *fehler;
} Auftrag;

typedef struct {
	Feld *feld;
	GPtrArray *auftraege;       /* Auftrag */
	gchar *user;
} Lauf;

typedef struct {
	Feld *feld;
	gchar *text;
} Stand;

static void auftrag_free(gpointer data) {
	Auftrag *a = data;

	/* die geholte Mail lag nur zum Kopieren auf der Platte */
	if (a->uid && a->pfad) {
		g_autofree gchar *dir = g_path_get_dirname(a->pfad);

		g_remove(a->pfad);
		g_rmdir(dir);
	}
	g_free(a->schluessel);
	g_free(a->pfad);
	g_free(a->ziel);
	g_free(a->von_name);
	g_free(a->datum);
	g_free(a->zeit);
	g_free(a->weg);
	g_free(a->rel);
	g_free(a->fehler);
	if (a->fristen)
		g_array_unref(a->fristen);
	g_free(a);
}

static void zeile_free(gpointer data) {
	Zeile *z = data;

	g_free(z->pfad);
	g_array_unref(z->fristen);
	g_free(z);
}

static void feld_free(gpointer data) {
	Feld *f = data;

	if (f->nachlesen)
		g_source_remove(f->nachlesen);
	if (f->waechter)
		g_file_monitor_cancel(f->waechter);
	g_clear_object(&f->waechter);
	g_ptr_array_unref(f->zeilen);
	g_free(f->ordner);
	g_clear_object(&f->client);
	g_free(f);
}

static void melden(Feld *f, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(f->meldung), text);
}

static GtkWindow* fenster(Feld *f) {
	GtkRoot *root = gtk_widget_get_root(f->seite);

	return GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL;
}

/* "Importieren" geht, sobald eine angehakte Zeile da ist */
static void knoepfe(Feld *f) {
	gboolean gewaehlt = FALSE;

	for (guint i = 0; i < f->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(f->zeilen, i);

		gewaehlt |= gtk_check_button_get_active(GTK_CHECK_BUTTON(z->wahl));
	}
	gtk_widget_set_sensitive(f->btn_import, gewaehlt && !f->laeuft);
	gtk_widget_set_visible(f->btn_abbrechen, f->laeuft);
	gtk_widget_set_sensitive(f->liste, !f->laeuft);
	gtk_widget_set_sensitive(f->leiste_oben, !f->laeuft);
}

/* ---- Ansehen --------------------------------------------------------------------------------- */

static void on_geoeffnet(GObject *source, GAsyncResult *result, gpointer user_data) {
	GError *error = NULL;

	if (!gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(source), result, &error))
		g_warning("Posteingang: nicht geöffnet: %s", error ? error->message : "?");
	g_clear_error(&error);
}

/* die Mail der Zeile als .eml in ein eigenes temporäres Verzeichnis */
static gchar* mail_holen(Zeile *z, GError **error) {
	const gchar *titel = g_object_get_data(G_OBJECT(z->box), "dateiname");
	GBytes *mail = sond_client_mail_holen(z->feld->client, z->uidvalidity, z->uid, error);
	g_autofree gchar *dir = NULL;
	gchar *pfad = NULL;
	gsize laenge = 0;
	const gchar *daten = NULL;

	if (!mail)
		return NULL;
	dir = g_dir_make_tmp("sond-mail-XXXXXX", error);
	if (dir) {
		pfad = g_build_filename(dir, titel, NULL);
		daten = g_bytes_get_data(mail, &laenge);
		if (!g_file_set_contents(pfad, daten, laenge, error))
			g_clear_pointer(&pfad, g_free);
	}
	g_bytes_unref(mail);

	return pfad;
}

static void on_ansehen(GtkButton *button, gpointer user_data) {
	Zeile *z = user_data;
	g_autofree gchar *pfad = NULL;
	GError *error = NULL;

	pfad = z->uid ? mail_holen(z, &error) : g_strdup(z->pfad);
	if (!pfad) {
		g_autofree gchar *text = g_strdup_printf("Mail nicht geholt: %s",
				error ? error->message : "unbekannt");

		melden(z->feld, text);
		g_clear_error(&error);

		return;
	}

	g_autoptr(GFile) datei = g_file_new_for_path(pfad);
	g_autoptr(GtkFileLauncher) starter = gtk_file_launcher_new(datei);

	gtk_file_launcher_launch(starter, fenster(z->feld), NULL, on_geoeffnet, NULL);
}

/* ---- Akte und Absender ----------------------------------------------------------------------- */

static void on_wahl(GtkCheckButton *button, gpointer user_data) {
	knoepfe(((Zeile*) user_data)->feld);
}

static void on_von_geaendert(GtkEditable *editable, gpointer user_data) {
	((Zeile*) user_data)->von_id = 0;
}

static void on_absender(GtkButton *button, gpointer user_data) {
	Zeile *z = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");

	gtk_editable_set_text(GTK_EDITABLE(z->von), gtk_button_get_label(button));
	z->von_id = *id;            /* nach dem Setzen: "changed" löscht sie */
	gtk_menu_button_popdown(GTK_MENU_BUTTON(z->von_knopf));
}

/* die Beteiligten der Akte zur Auswahl als Absender */
static void absender_laden(Zeile *z) {
	GPtrArray *kanten = sond_client_load_edges(z->feld->client, z->akte_id, "Beteiligter", FALSE,
			NULL);
	GtkWidget *liste = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *popover = gtk_popover_new();
	g_autoptr(GHashTable) schon = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
			NULL);
	KontaktUmfeld *u = kontakt_umfeld_new();

	for (guint i = 0; kanten && i < kanten->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(kanten, i);
		gint64 id = sond_graph_node_get_id(en->node);
		g_autoptr(GArray) ids = g_array_new(FALSE, FALSE, sizeof(gint64));
		g_autofree gchar *name = NULL;
		GtkWidget *wahl = NULL;
		gint64 *kopie = NULL;

		if (g_hash_table_contains(schon, &id))
			continue;
		g_hash_table_add(schon, g_memdup2(&id, sizeof(id)));
		kontakt_umfeld_merken(u, en->node);
		g_array_append_val(ids, id);
		name = kontakt_name(u, ids);
		wahl = gtk_button_new_with_label(name);
		gtk_widget_add_css_class(wahl, "flat");
		kopie = g_memdup2(&id, sizeof(id));
		g_object_set_data_full(G_OBJECT(wahl), "id", kopie, g_free);
		g_signal_connect(wahl, "clicked", G_CALLBACK(on_absender), z);
		gtk_box_append(GTK_BOX(liste), wahl);
	}
	gtk_popover_set_child(GTK_POPOVER(popover), liste);
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(z->von_knopf), popover);
	gtk_widget_set_sensitive(z->von_knopf, g_hash_table_size(schon) > 0);
	kontakt_umfeld_free(u);
	if (kanten)
		g_ptr_array_unref(kanten);
}

static void akte_setzen(Zeile *z, gint64 akte_id, const gchar *text, gboolean fehler) {
	if (z->akte_id != akte_id) {
		/* schon angelegte Fristen bleiben bei der alten Akte */
		if (z->fristen->len)
			melden(z->feld, "Die schon angelegte Frist bleibt bei der zuerst gewählten Akte.");
		g_array_set_size(z->fristen, 0);
		gtk_button_set_label(GTK_BUTTON(z->frist_knopf), "Frist …");
		if (z->von_id > 0)
			gtk_editable_set_text(GTK_EDITABLE(z->von), "");
		z->von_id = 0;
	}
	z->akte_id = akte_id;
	gtk_label_set_text(GTK_LABEL(z->akte_label), text);
	gtk_widget_set_tooltip_text(z->akte_label, *text ? text : NULL);
	if (fehler)
		gtk_widget_add_css_class(z->akte_label, "error");
	else
		gtk_widget_remove_css_class(z->akte_label, "error");
	gtk_widget_set_sensitive(z->frist_knopf, akte_id > 0);
	gtk_widget_set_sensitive(z->wahl, akte_id > 0);
	gtk_check_button_set_active(GTK_CHECK_BUTTON(z->wahl), akte_id > 0);
	if (akte_id > 0)
		absender_laden(z);
	else
		gtk_widget_set_sensitive(z->von_knopf, FALSE);
	knoepfe(z->feld);
}

static void on_akte(const SondAkteTreffer *t, SondSucheServer server, gpointer user_data) {
	Zeile *z = user_data;
	SondGraphNode *node = NULL;
	const gchar *text = t->kurzbezeichnung ? t->kurzbezeichnung : "";
	GError *error = NULL;

	/* im Feld die Nummer in ihrer Normalform, egal womit gesucht wurde */
	gtk_editable_set_text(GTK_EDITABLE(z->suche), t->regnr_display);

	node = sond_akten_suche_node_by_regnr(z->feld->client, t->lfd_nr, t->year, &error);
	if (!node) {
		akte_setzen(z, 0, "Akte nicht geladen", TRUE);
		g_clear_error(&error);

		return;
	}
	if (sond_module_akte_get_status(node) != SOND_AKTE_STATUS_AKTIV) {
		akte_setzen(z, 0, "abgelegt oder nicht angelegt", TRUE);
	} else {
		z->lfd_nr = t->lfd_nr;
		z->year = t->year;
		akte_setzen(z, sond_graph_node_get_id(node), text, FALSE);
	}
	g_object_unref(node);
}

/* ---- Frist ----------------------------------------------------------------------------------- */

/* der Rückruf hängt am Feld: die Zeile kann inzwischen verschwunden sein */
static void on_frist_angelegt(gpointer user_data) {
	Feld *f = user_data;

	for (guint i = 0; i < f->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(f->zeilen, i);

		if (z->fristen->len)
			gtk_button_set_label(GTK_BUTTON(z->frist_knopf), "Frist + …");
	}
}

static void on_frist(GtkButton *button, gpointer user_data) {
	Zeile *z = user_data;

	kalender_wvfrist_dialog_anlass(fenster(z->feld), z->feld->client, TRUE, z->akte_id, 0,
			z->fristen, on_frist_angelegt, z->feld);
}

/* ---- Zeilen ---------------------------------------------------------------------------------- */

static void zeile_entfernen(Feld *f, guint i) {
	Zeile *z = g_ptr_array_index(f->zeilen, i);

	gtk_list_box_remove(GTK_LIST_BOX(f->liste), gtk_widget_get_parent(z->box));
	g_ptr_array_remove_index(f->zeilen, i);
}

static void on_entfernen(GtkButton *button, gpointer user_data) {
	Zeile *z = user_data;
	Feld *f = z->feld;
	guint i = 0;

	/* eine Mail bleibt ausgeblendet, im Postfach ändert sich nichts */
	if (z->uid)
		sond_posteingang_ausblenden(z->pfad);
	if (g_ptr_array_find(f->zeilen, z, &i))
		zeile_entfernen(f, i);
	knoepfe(f);
}

/* schmales Feld; was es ist, sagen Platzhalter und Tooltip */
static void schmal(GtkWidget *entry, gint zeichen, const gchar *hinweis) {
	gtk_editable_set_width_chars(GTK_EDITABLE(entry), zeichen);
	gtk_editable_set_max_width_chars(GTK_EDITABLE(entry), zeichen);
	gtk_entry_set_placeholder_text(GTK_ENTRY(entry), hinweis);
	gtk_widget_set_tooltip_text(entry, hinweis);
}

static Zeile* zeile_neu(Feld *f, const gchar *pfad, gboolean is_dir, gint64 mtime,
		gboolean hinzugefuegt, const gchar *anzeige) {
	Zeile *z = g_new0(Zeile, 1);
	g_autofree gchar *name = g_path_get_basename(pfad);
	g_autofree gchar *titel = anzeige ? g_strdup(anzeige) :
			is_dir ? g_strconcat(name, G_DIR_SEPARATOR_S, NULL) : g_strdup(name);
	g_autoptr(GDateTime) zeit = hinzugefuegt ? g_date_time_new_now_local() :
			g_date_time_new_from_unix_local(mtime);
	g_autofree gchar *tag = g_date_time_format(zeit, "%d.%m.%Y");
	g_autofree gchar *uhr = g_date_time_format(zeit, "%H:%M");
	const gchar *const *arten = sond_eingang_arten();
	const gchar *weg = sond_posteingang_weg(pfad);
	GtkWidget *ansehen = gtk_button_new_with_label(titel);
	GtkWidget *entfernen = NULL;

	if (!weg && !hinzugefuegt)
		weg = "Post";
	z->feld = f;
	z->pfad = g_strdup(pfad);
	z->is_dir = is_dir;
	z->hinzugefuegt = hinzugefuegt;
	z->fristen = g_array_new(FALSE, FALSE, sizeof(gint64));
	z->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_set_margin_start(z->box, 6);
	gtk_widget_set_margin_end(z->box, 6);
	gtk_widget_set_margin_top(z->box, 1);
	gtk_widget_set_margin_bottom(z->box, 1);

	z->wahl = gtk_check_button_new();
	gtk_widget_set_sensitive(z->wahl, FALSE);
	g_signal_connect(z->wahl, "toggled", G_CALLBACK(on_wahl), z);
	gtk_box_append(GTK_BOX(z->box), z->wahl);

	gtk_widget_add_css_class(ansehen, "flat");
	gtk_widget_set_tooltip_text(ansehen, anzeige ? anzeige : pfad);
	gtk_label_set_ellipsize(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(ansehen))),
			PANGO_ELLIPSIZE_MIDDLE);
	gtk_label_set_width_chars(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(ansehen))), 16);
	gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(ansehen))), 0.0f);
	gtk_widget_set_hexpand(ansehen, TRUE);
	g_signal_connect(ansehen, "clicked", G_CALLBACK(on_ansehen), z);
	gtk_box_append(GTK_BOX(z->box), ansehen);

	z->suche = sond_akten_suche_new(f->client);
	sond_akten_suche_set_funcs(z->suche, on_akte, NULL, z);
	schmal(z->suche, 7, "Akte");
	gtk_box_append(GTK_BOX(z->box), z->suche);
	z->akte_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(z->akte_label), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(z->akte_label), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(z->akte_label), 18);
	gtk_label_set_max_width_chars(GTK_LABEL(z->akte_label), 18);
	gtk_box_append(GTK_BOX(z->box), z->akte_label);

	z->von = gtk_entry_new();
	schmal(z->von, 14, "Von");
	g_signal_connect(z->von, "changed", G_CALLBACK(on_von_geaendert), z);
	gtk_box_append(GTK_BOX(z->box), z->von);
	z->von_knopf = gtk_menu_button_new();
	gtk_widget_set_tooltip_text(z->von_knopf, "Aus den Beteiligten der Akte wählen");
	gtk_widget_set_sensitive(z->von_knopf, FALSE);
	gtk_box_append(GTK_BOX(z->box), z->von_knopf);
	z->datum = sond_datum_feld_new();
	gtk_editable_set_text(GTK_EDITABLE(z->datum), tag);
	gtk_editable_set_width_chars(GTK_EDITABLE(z->datum), 10);
	gtk_editable_set_max_width_chars(GTK_EDITABLE(z->datum), 10);
	gtk_widget_set_tooltip_text(z->datum, "Eingangsdatum");
	gtk_box_append(GTK_BOX(z->box), z->datum);
	z->zeit = gtk_entry_new();
	schmal(z->zeit, 5, "Uhrzeit");
	gtk_editable_set_text(GTK_EDITABLE(z->zeit), uhr);
	gtk_box_append(GTK_BOX(z->box), z->zeit);
	z->weg = gtk_drop_down_new_from_strings((const char* const*) arten);
	gtk_widget_set_tooltip_text(z->weg, "Eingangsweg");
	for (guint i = 0; weg && arten[i]; i++)
		if (g_strcmp0(arten[i], weg) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(z->weg), i);
	gtk_box_append(GTK_BOX(z->box), z->weg);
	z->geprueft = gtk_check_button_new_with_label("geprüft");
	gtk_widget_set_tooltip_text(z->geprueft, "auf Fristen geprüft");
	gtk_box_append(GTK_BOX(z->box), z->geprueft);
	z->frist_knopf = gtk_button_new_with_label("Frist …");
	gtk_widget_set_sensitive(z->frist_knopf, FALSE);
	g_signal_connect(z->frist_knopf, "clicked", G_CALLBACK(on_frist), z);
	gtk_box_append(GTK_BOX(z->box), z->frist_knopf);

	/* ohne Kreuz bleibt sein Platz frei, damit die Spalten untereinander stehen */
	entfernen = gtk_button_new_from_icon_name("window-close-symbolic");
	gtk_widget_add_css_class(entfernen, "flat");
	if (hinzugefuegt || anzeige) {
		gtk_widget_set_tooltip_text(entfernen, anzeige ?
				"Ausblenden; im Postfach bleibt die Mail" : "Zeile entfernen, die Datei bleibt");
		g_signal_connect(entfernen, "clicked", G_CALLBACK(on_entfernen), z);
	} else {
		gtk_widget_set_opacity(entfernen, 0);
		gtk_widget_set_sensitive(entfernen, FALSE);
	}
	gtk_box_append(GTK_BOX(z->box), entfernen);

	gtk_list_box_append(GTK_LIST_BOX(f->liste), z->box);
	g_ptr_array_add(f->zeilen, z);

	return z;
}

static Zeile* zeile_zu(Feld *f, const gchar *pfad) {
	for (guint i = 0; i < f->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(f->zeilen, i);

		if (g_strcmp0(z->pfad, pfad) == 0)
			return z;
	}

	return NULL;
}

/* den Ordner lesen; vorhandene Zeilen behalten ihre Angaben */
static void lesen(Feld *f) {
	GPtrArray *dateien = NULL;
	g_autoptr(GHashTable) da = g_hash_table_new(g_str_hash, g_str_equal);
	GError *error = NULL;

	if (f->laeuft)
		return;
	if (f->ordner && !(dateien = sond_posteingang_lesen(f->ordner, &error))) {
		g_autofree gchar *text = g_strdup_printf("Posteingangsordner nicht lesbar: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);
	}
	for (guint i = 0; dateien && i < dateien->len; i++) {
		SondPostDatei *d = g_ptr_array_index(dateien, i);

		g_hash_table_add(da, d->pfad);
		if (!zeile_zu(f, d->pfad))
			zeile_neu(f, d->pfad, d->is_dir, d->mtime, FALSE, NULL);
	}
	for (guint i = f->zeilen->len; i > 0; i--) {
		Zeile *z = g_ptr_array_index(f->zeilen, i - 1);

		if (z->uid)
			continue;
		if (z->hinzugefuegt ? !g_file_test(z->pfad, G_FILE_TEST_EXISTS) :
				!g_hash_table_contains(da, z->pfad))
			zeile_entfernen(f, i - 1);
	}
	if (dateien)
		g_ptr_array_unref(dateien);
	knoepfe(f);
}

static gboolean nachlesen(gpointer data) {
	Feld *f = data;

	f->nachlesen = 0;
	lesen(f);

	return G_SOURCE_REMOVE;
}

/* der Ordner meldet viele Änderungen nacheinander: kurz sammeln */
static void on_ordner_geaendert(GFileMonitor *monitor, GFile *datei, GFile *andere,
		GFileMonitorEvent ereignis, gpointer user_data) {
	Feld *f = user_data;

	if (!f->nachlesen)
		f->nachlesen = g_timeout_add_seconds(1, nachlesen, f);
}

static void ordner_setzen(Feld *f, const gchar *ordner) {
	g_autofree gchar *text = NULL;

	if (f->waechter)
		g_file_monitor_cancel(f->waechter);
	g_clear_object(&f->waechter);
	/* die Zeilen des bisherigen Ordners verschwinden */
	for (guint i = f->zeilen->len; i > 0; i--)
		if (!((Zeile*) g_ptr_array_index(f->zeilen, i - 1))->hinzugefuegt
				&& !((Zeile*) g_ptr_array_index(f->zeilen, i - 1))->uid)
			zeile_entfernen(f, i - 1);
	g_free(f->ordner);
	f->ordner = g_strdup(ordner);
	text = f->ordner ? g_strdup_printf("Posteingang  (%s)", f->ordner) :
			g_strdup("Posteingang  (kein Ordner festgelegt)");
	gtk_label_set_text(GTK_LABEL(f->ordner_label), text);
	if (f->ordner) {
		g_autoptr(GFile) dir = g_file_new_for_path(f->ordner);

		f->waechter = g_file_monitor_directory(dir, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
		if (f->waechter)
			g_signal_connect(f->waechter, "changed", G_CALLBACK(on_ordner_geaendert), f);
	}
	lesen(f);
}

/* ---- Kanzleipostfach ------------------------------------------------------------------------- */

/* die aktive Akte zur Registernummer in die Zeile; FALSE: gibt keine */
static gboolean akte_vorschlagen(Zeile *z, guint lfd_nr, guint year) {
	SondGraphNode *node = sond_akten_suche_node_by_regnr(z->feld->client, lfd_nr, year, NULL);
	g_autofree gchar *kurzb = NULL;
	g_autofree gchar *nummer = NULL;

	if (!node || sond_module_akte_get_status(node) != SOND_AKTE_STATUS_AKTIV) {
		g_clear_object(&node);

		return FALSE;
	}
	kurzb = sond_graph_node_get_property_string(node, "kurzb");
	nummer = g_strdup_printf("%u/%02u", lfd_nr, year % 100);
	gtk_editable_set_text(GTK_EDITABLE(z->suche), nummer);
	z->lfd_nr = lfd_nr;
	z->year = year;
	akte_setzen(z, sond_graph_node_get_id(node), kurzb ? kurzb : "", FALSE);
	/* vorgeschlagen ist nicht gewählt: den Haken setzt man selbst */
	gtk_check_button_set_active(GTK_CHECK_BUTTON(z->wahl), FALSE);
	g_object_unref(node);

	return TRUE;
}

/* die einzige Akte, an der ein Kontakt mit dieser Adresse beteiligt ist */
static void akte_aus_adresse(Zeile *z, const gchar *adresse) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	g_autoptr(GHashTable) akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
			NULL);
	GPtrArray *kontakte = NULL;
	guint lfd_nr = 0, year = 0;

	criteria->label = g_strdup("Kontakt");
	sond_graph_node_search_criteria_add_property_filter(criteria, "email", adresse);
	criteria->limit = 5;
	kontakte = sond_client_search_nodes(z->feld->client, criteria, NULL);
	sond_graph_node_search_criteria_free(criteria);
	for (guint i = 0; kontakte && i < kontakte->len; i++) {
		GPtrArray *kanten = sond_client_load_edges(z->feld->client,
				sond_graph_node_get_id(g_ptr_array_index(kontakte, i)), "Beteiligter", TRUE, NULL);

		for (guint k = 0; kanten && k < kanten->len; k++) {
			SondGraphNode *akte = ((SondClientEdgeNode*) g_ptr_array_index(kanten, k))->node;
			gint64 id = sond_graph_node_get_id(akte);
			GPtrArray *regnr = NULL;

			if (sond_module_akte_get_status(akte) != SOND_AKTE_STATUS_AKTIV
					|| g_hash_table_contains(akten, &id))
				continue;
			g_hash_table_add(akten, g_memdup2(&id, sizeof(id)));
			regnr = sond_graph_node_get_property(akte, "regnr");
			if (regnr && regnr->len >= 2) {
				year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
				lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
			}
			if (regnr)
				g_ptr_array_unref(regnr);
		}
		if (kanten)
			g_ptr_array_unref(kanten);
	}
	if (kontakte)
		g_ptr_array_unref(kontakte);
	if (g_hash_table_size(akten) == 1 && lfd_nr)
		akte_vorschlagen(z, lfd_nr, year);
}

/* Aktenzeichen im Betreff, sonst die Absenderadresse */
static void vorschlagen(Zeile *z, const gchar *betreff, const gchar *adresse) {
	g_autoptr(GRegex) regex = g_regex_new("(?<![0-9/.])([0-9]{1,4})/([0-9]{2})(?![0-9/.])", 0, 0,
			NULL);
	g_autoptr(GMatchInfo) treffer = NULL;

	for (g_regex_match(regex, betreff, 0, &treffer); g_match_info_matches(treffer);
			g_match_info_next(treffer, NULL)) {
		g_autofree gchar *nr = g_match_info_fetch(treffer, 1);
		g_autofree gchar *jahr = g_match_info_fetch(treffer, 2);

		if (akte_vorschlagen(z, (guint) g_ascii_strtoull(nr, NULL, 10),
				2000 + (guint) g_ascii_strtoull(jahr, NULL, 10)))
			return;
	}
	if (*adresse)
		akte_aus_adresse(z, adresse);
}

/* "2026-12-28 Müller - Betreff.eml" */
static gchar* mail_dateiname(const gchar *datum, const gchar *von, const gchar *betreff) {
	g_autofree gchar *roh = g_strdup_printf("%.10s %.40s - %.80s", datum, von,
			*betreff ? betreff : "ohne Betreff");
	g_autofree gchar *gueltig = g_utf8_make_valid(roh, -1);

	g_strdelimit(gueltig, "/\\:*?\"<>|\r\n\t", '_');

	return g_strconcat(g_strstrip(gueltig), ".eml", NULL);
}

static void mail_zeile(Feld *f, JsonObject *mail, guint32 uidvalidity, const gchar *schluessel) {
	const gchar *name = json_object_get_string_member_with_default(mail, "name", "");
	const gchar *adresse = json_object_get_string_member_with_default(mail, "address", "");
	const gchar *betreff = json_object_get_string_member_with_default(mail, "subject", "");
	const gchar *datum = json_object_get_string_member_with_default(mail, "date", "");
	const gchar *von = *name ? name : adresse;
	g_autofree gchar *anzeige = g_strdup_printf("%s: %s", von, *betreff ? betreff : "ohne Betreff");
	g_autofree gchar *dateiname = mail_dateiname(datum, von, betreff);
	g_autoptr(GTimeZone) zone = g_time_zone_new_local();
	g_autoptr(GDateTime) zeit = *datum ? g_date_time_new_from_iso8601(datum, zone) : NULL;
	Zeile *z = NULL;

	/* der Weg folgt aus der Endung des Schlüssels */
	z = zeile_neu(f, schluessel, FALSE,
			zeit ? g_date_time_to_unix(zeit) : g_get_real_time() / G_USEC_PER_SEC, FALSE, anzeige);
	z->uid = (guint32) json_object_get_int_member(mail, "uid");
	z->uidvalidity = uidvalidity;
	g_object_set_data_full(G_OBJECT(z->box), "dateiname", g_steal_pointer(&dateiname), g_free);
	gtk_editable_set_text(GTK_EDITABLE(z->von), von);
	vorschlagen(z, betreff, adresse);
}

static void on_mails(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;
	Feld *f = g_object_get_data(G_OBJECT(seite), "feld");
	GError *error = NULL;
	JsonObject *data = sond_client_mail_eingang_finish(SOND_CLIENT(source), result, &error);

	f->mails_laeuft = FALSE;
	if (!data) {
		g_autofree gchar *text = g_strdup_printf("Postfach nicht gelesen: %s",
				error ? error->message : "unbekannt");

		gtk_label_set_text(GTK_LABEL(f->mail_meldung), text);
		g_clear_error(&error);
	} else if (!f->laeuft) {
		JsonArray *mails = json_object_get_array_member(data, "mails");
		guint32 gueltig = (guint32) json_object_get_int_member(data, "uidvalidity");
		g_autoptr(GHashTable) weg = sond_posteingang_ausgeblendet();
		g_autoptr(GHashTable) da = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		guint verborgen = 0;
		g_autofree gchar *text = NULL;

		for (guint i = 0; i < json_array_get_length(mails); i++) {
			JsonObject *mail = json_array_get_object_element(mails, i);
			gchar *schluessel = g_strdup_printf("mail:%u:%u.eml", gueltig,
					(guint32) json_object_get_int_member(mail, "uid"));

			g_hash_table_add(da, schluessel);
			if (g_hash_table_contains(weg, schluessel))
				verborgen++;
			else if (!zeile_zu(f, schluessel))
				mail_zeile(f, mail, gueltig, schluessel);
		}
		/* was nicht mehr im Postfach ist */
		for (guint i = f->zeilen->len; i > 0; i--) {
			Zeile *z = g_ptr_array_index(f->zeilen, i - 1);

			if (z->uid && !g_hash_table_contains(da, z->pfad))
				zeile_entfernen(f, i - 1);
		}
		text = verborgen ? g_strdup_printf("%u ausgeblendet", verborgen) : g_strdup("");
		gtk_label_set_text(GTK_LABEL(f->mail_meldung), text);
		knoepfe(f);
	}
	g_clear_pointer(&data, json_object_unref);
	g_object_unref(seite);
}

static void mails_abrufen(Feld *f) {
	if (f->mails_laeuft || f->laeuft)
		return;
	if (!sond_client_is_logged_in(f->client)) {
		gtk_label_set_text(GTK_LABEL(f->mail_meldung), "Nicht angemeldet: keine Mails");

		return;
	}
	f->mails_laeuft = TRUE;
	gtk_label_set_text(GTK_LABEL(f->mail_meldung), "Rufe Mails ab …");
	sond_client_mail_eingang_async(f->client, on_mails, g_object_ref(f->seite));
}

static void on_abrufen(GtkButton *button, gpointer user_data) {
	mails_abrufen(user_data);
}

static void on_einblenden(GtkButton *button, gpointer user_data) {
	sond_posteingang_alle_einblenden();
	mails_abrufen(user_data);
}

/* ---- Ordner und Quellen wählen --------------------------------------------------------------- */

static void on_ordner_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;
	Feld *f = g_object_get_data(G_OBJECT(seite), "feld");
	GFile *ordner = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source), result, NULL);

	if (ordner) {
		g_autofree gchar *pfad = g_file_get_path(ordner);

		if (pfad) {
			sond_posteingang_ordner_merken(pfad);
			ordner_setzen(f, pfad);
		}
		g_object_unref(ordner);
	}
	g_object_unref(seite);
}

static void on_ordner_festlegen(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_set_title(dialog, "Posteingangsordner dieses Arbeitsplatzes");
	gtk_file_dialog_select_folder(dialog, fenster(f), NULL, on_ordner_gewaehlt,
			g_object_ref(f->seite));
}

static void hinzufuegen(Feld *f, GListModel *liste) {
	for (guint i = 0; liste && i < g_list_model_get_n_items(liste); i++) {
		g_autoptr(GFile) datei = g_list_model_get_item(liste, i);
		g_autofree gchar *pfad = g_file_get_path(datei);

		if (pfad && !zeile_zu(f, pfad))
			zeile_neu(f, pfad, g_file_test(pfad, G_FILE_TEST_IS_DIR), 0, TRUE, NULL);
	}
	g_clear_object(&liste);
	knoepfe(f);
}

static void on_dateien_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	hinzufuegen(g_object_get_data(G_OBJECT(seite), "feld"),
			gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source), result, NULL));
	g_object_unref(seite);
}

static void on_ordnerquellen_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GtkWidget *seite = user_data;

	hinzufuegen(g_object_get_data(G_OBJECT(seite), "feld"),
			gtk_file_dialog_select_multiple_folders_finish(GTK_FILE_DIALOG(source), result,
					NULL));
	g_object_unref(seite);
}

static void on_dateien(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_open_multiple(dialog, fenster(f), NULL, on_dateien_gewaehlt,
			g_object_ref(f->seite));
}

static void on_ordnerquellen(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	gtk_file_dialog_select_multiple_folders(dialog, fenster(f), NULL, on_ordnerquellen_gewaehlt,
			g_object_ref(f->seite));
}

/* ---- Importieren ----------------------------------------------------------------------------- */

static gboolean stand_zeigen(gpointer data) {
	Stand *s = data;

	if (s->feld->laeuft)
		melden(s->feld, s->text);
	g_object_unref(s->feld->seite);
	g_free(s->text);
	g_free(s);

	return G_SOURCE_REMOVE;
}

/* aus dem Kopier-Thread */
static void on_fortschritt(const SondImportProgress *p, gpointer user_data) {
	Feld *f = user_data;
	Stand *s = g_new0(Stand, 1);

	s->feld = f;
	g_object_ref(f->seite);
	s->text = g_strdup_printf("Kopiere %u von %u: %s", p->files_done, p->files_total,
			p->current ? p->current : "");
	g_idle_add(stand_zeigen, s);
}

/* eine Zeile kopieren und ihren Eingangszettel schreiben */
static void kopieren(Lauf *lauf, Auftrag *a) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *tag = g_date_time_format(jetzt, "%Y-%m-%d");
	g_autofree gchar *ziel = g_build_filename(a->ziel, SOND_ORDNER_EINGANG, tag, NULL);
	SondImportSource quelle = { a->pfad, NULL };
	g_autoptr(GPtrArray) quellen = g_ptr_array_new();
	SondImportResult *r = NULL;
	SondImportEntry *eintrag = NULL;
	SondEingangZettel *zettel = NULL;
	g_autofree gchar *name = NULL;
	GError *error = NULL;

	g_ptr_array_add(quellen, &quelle);
	if (sond_import_ordner_anlegen(a->ziel, &error) && sond_mkdir_with_parents(ziel, &error))
		r = sond_import_copy(quellen, ziel, on_fortschritt, lauf->feld, &lauf->feld->abbruch,
				&error);
	if (!r || !r->entries->len) {
		a->fehler = g_strdup(error ? error->message : r && r->failed->len ?
				(const gchar*) r->failed->pdata[0] : "nichts kopiert");
		g_clear_error(&error);
		sond_import_result_free(r);

		return;
	}
	eintrag = g_ptr_array_index(r->entries, 0);
	a->rel = g_strconcat(SOND_ORDNER_EINGANG, "/", tag, "/", eintrag->rel, NULL);
	a->vollstaendig = !r->cancelled && !r->failed->len && !r->skipped->len;

	zettel = sond_eingang_zettel_new(lauf->user, "import");
	sond_eingang_zettel_add(zettel, a->rel, eintrag->is_dir, a->datum, a->weg, NULL,
			eintrag->mtime);
	name = sond_eingang_zettel_write(zettel, a->ziel, &error);
	if (!name)
		a->fehler = g_strdup_printf("kopiert, aber ohne Eingangsstempel: %s",
				error ? error->message : "unbekannt");
	g_clear_error(&error);
	sond_eingang_zettel_free(zettel);
	sond_import_result_free(r);
}

/* den kopierten Eingang in die E-Akte; im GTK-Thread */
static gboolean eintragen(Feld *f, const gchar *user, Auftrag *a, GString *s) {
	SondDokument *d = sond_dokument_eingang_new();
	g_autofree gchar *name = g_path_get_basename(a->pfad);
	GError *error = NULL;
	gboolean ok = FALSE;

	d->datum = g_strdup(a->datum);
	d->zeit = g_strdup(a->zeit);
	d->weg = g_strdup(a->weg);
	d->betreff = g_path_get_basename(a->rel);
	d->von_id = a->von_id;
	d->von_name = g_strdup(a->von_name);
	sond_dokument_datei_anhaengen(d, a->rel);
	if (a->geprueft) {
		g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

		d->fristen_geprueft_am = g_date_time_format(jetzt, "%Y-%m-%d");
		d->fristen_geprueft_zeit = g_date_time_format(jetzt, "%H:%M");
		d->fristen_geprueft_von = g_strdup(user);
	}
	ok = sond_schriftverkehr_eintragen(f->client, a->akte_id, d, &error);
	if (!ok)
		g_string_append_printf(s, "\n%s: kopiert, steht aber NICHT in der E-Akte: %s", name,
				error ? error->message : "unbekannt");
	g_clear_error(&error);
	for (guint i = 0; ok && i < a->fristen->len; i++)
		if (!sond_schriftverkehr_anlass(f->client, d->id, g_array_index(a->fristen, gint64, i),
				&error)) {
			g_string_append_printf(s, "\n%s: Frist nicht verknüpft: %s", name,
					error ? error->message : "unbekannt");
			g_clear_error(&error);
		}
	sond_dokument_free(d);

	return ok;
}

static gboolean fertig(gpointer data) {
	Lauf *lauf = data;
	Feld *f = lauf->feld;
	GString *s = g_string_new(NULL);
	guint ok = 0;

	for (guint i = 0; i < lauf->auftraege->len; i++) {
		Auftrag *a = g_ptr_array_index(lauf->auftraege, i);
		g_autofree gchar *name = g_path_get_basename(a->pfad);
		Zeile *z = zeile_zu(f, a->schluessel);
		guint nr = 0;
		GError *error = NULL;

		if (a->fehler)
			g_string_append_printf(s, "\n%s: %s", name, a->fehler);
		if (!a->rel || !eintragen(f, lauf->user, a, s))
			continue;
		ok++;
		/* was nur teilweise kopiert ist, bleibt liegen */
		if (!a->vollstaendig)
			g_string_append_printf(s, "\n%s: nicht vollständig kopiert, bitte prüfen", name);
		else if (a->uid) {
			/* erst jetzt, wo sie in Akte und E-Akte ist */
			if (!sond_client_mail_entfernen(f->client, a->uidvalidity, a->uid, &error)) {
				g_string_append_printf(s, "\n%s: importiert, aber nicht aus dem Postfach entfernt: %s",
						name, error ? error->message : "unbekannt");
				g_clear_error(&error);
				/* damit sie nicht ein zweites Mal importiert wird */
				sond_posteingang_ausblenden(a->schluessel);
			}
		} else if (f->ordner && z && !z->hinzugefuegt
				&& !sond_posteingang_ablegen(f->ordner, a->pfad, &error)) {
			g_string_append_printf(s, "\nImportiert, aber %s",
					error ? error->message : "nicht verschoben");
			g_clear_error(&error);
		}
		if (z && g_ptr_array_find(f->zeilen, z, &nr))
			zeile_entfernen(f, nr);
	}
	g_autofree gchar *kopf = g_strdup_printf("%u %s importiert.", ok,
			ok == 1 ? "Eingang" : "Eingänge");

	g_string_prepend(s, kopf);
	f->laeuft = FALSE;
	lesen(f);
	melden(f, s->str);
	g_string_free(s, TRUE);
	if (ok && f->importiert)
		f->importiert(f->user_data);

	g_ptr_array_unref(lauf->auftraege);
	g_free(lauf->user);
	g_free(lauf);
	g_object_unref(f->seite);

	return G_SOURCE_REMOVE;
}

static gpointer kopier_thread(gpointer data) {
	Lauf *lauf = data;

	for (guint i = 0; i < lauf->auftraege->len; i++)
		if (!g_atomic_int_get(&lauf->feld->abbruch))
			kopieren(lauf, g_ptr_array_index(lauf->auftraege, i));
	g_idle_add(fertig, lauf);

	return NULL;
}

/* die Angaben einer Zeile prüfen; NULL mit Meldung, wenn etwas fehlt */
static Auftrag* auftrag_aus_zeile(Feld *f, Zeile *z, const gchar *root) {
	Auftrag *a = g_new0(Auftrag, 1);
	g_autofree gchar *name = g_path_get_basename(z->pfad);
	g_autofree gchar *bibliothek = sond_akten_library_name(z->lfd_nr, z->year);
	const gchar *zeit = gtk_editable_get_text(GTK_EDITABLE(z->zeit));
	const gchar *const *arten = sond_eingang_arten();
	guint art = gtk_drop_down_get_selected(GTK_DROP_DOWN(z->weg));
	g_autofree gchar *fehler = NULL;
	GStatBuf st;
	GError *error = NULL;

	a->schluessel = g_strdup(z->pfad);
	a->uidvalidity = z->uidvalidity;
	if (!z->uid)
		a->pfad = g_strdup(z->pfad);
	a->akte_id = z->akte_id;
	a->geprueft = gtk_check_button_get_active(GTK_CHECK_BUTTON(z->geprueft));
	a->fristen = g_array_copy(z->fristen);
	a->von_name = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(z->von))));
	a->von_id = z->von_id;
	if (!*a->von_name)
		g_clear_pointer(&a->von_name, g_free);
	if (art > 0 && arten[art])
		a->weg = g_strdup(arten[art]);

	if (!sond_eingang_datum_parse(gtk_editable_get_text(GTK_EDITABLE(z->datum)), &a->datum))
		fehler = g_strdup("Das Eingangsdatum ist nicht lesbar (TT.MM.JJJJ).");
	else if (*zeit && !(a->zeit = kal_zeit_zu_text(zeit)))
		fehler = g_strdup("Die Uhrzeit ist nicht lesbar (HH:MM).");
	else if (!z->uid && !z->is_dir && g_stat(z->pfad, &st) == 0
			&& g_get_real_time() / G_USEC_PER_SEC - st.st_mtime < RUHE_SEKUNDEN)
		fehler = g_strdup("Die Datei wird gerade noch geschrieben.");
	else if (!(a->ziel = sond_import_find_library_dir(root, bibliothek, &error)))
		fehler = g_strdup_printf("Akte im SeaDrive-Laufwerk nicht erreichbar: %s",
				error ? error->message : "unbekannt");
	else if (z->uid) {
		a->pfad = mail_holen(z, &error);
		if (a->pfad)
			a->uid = z->uid;
		else
			fehler = g_strdup_printf("Mail nicht geholt: %s", error ? error->message : "unbekannt");
	}
	g_clear_error(&error);
	if (fehler) {
		g_autofree gchar *text = g_strdup_printf("%s: %s", name, fehler);

		melden(f, text);
		auftrag_free(a);

		return NULL;
	}

	return a;
}

static void on_importieren(GtkButton *button, gpointer user_data) {
	Feld *f = user_data;
	g_autofree gchar *root = NULL;
	g_autoptr(GPtrArray) auftraege = g_ptr_array_new_with_free_func(auftrag_free);
	GError *error = NULL;
	Lauf *lauf = NULL;

	if (f->laeuft || !sond_client_login(f->client, NULL))
		return;
	root = sond_client_find_seadrive_root(f->client, &error);
	if (!root) {
		g_autofree gchar *text = g_strdup_printf("SeaDrive nicht gefunden: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);

		return;
	}
	/* erst alle Zeilen prüfen, dann kopieren */
	for (guint i = 0; i < f->zeilen->len; i++) {
		Zeile *z = g_ptr_array_index(f->zeilen, i);
		Auftrag *a = NULL;

		if (!gtk_check_button_get_active(GTK_CHECK_BUTTON(z->wahl)) || z->akte_id <= 0)
			continue;
		a = auftrag_aus_zeile(f, z, root);
		if (!a)
			return;
		g_ptr_array_add(auftraege, a);
	}
	if (!auftraege->len)
		return;

	lauf = g_new0(Lauf, 1);
	lauf->feld = f;
	lauf->auftraege = g_steal_pointer(&auftraege);
	lauf->user = g_strdup(sond_client_get_user_id(f->client));
	f->laeuft = TRUE;
	g_atomic_int_set(&f->abbruch, 0);
	g_object_ref(f->seite);
	melden(f, "Import läuft …");
	knoepfe(f);
	g_thread_unref(g_thread_new("sond-posteingang", kopier_thread, lauf));
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	g_atomic_int_set(&((Feld*) user_data)->abbruch, 1);
}

static void on_map(GtkWidget *seite, gpointer user_data) {
	Feld *f = user_data;

	if (!f->nachlesen)
		f->nachlesen = g_idle_add(nachlesen, f);
	mails_abrufen(f);
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, GCallback cb, Feld *f) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, f);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

GtkWidget* sond_posteingang_feld_new(SondClient *client, void (*importiert)(gpointer),
		gpointer user_data) {
	Feld *f = g_new0(Feld, 1);
	GtkWidget *scroll = gtk_scrolled_window_new();
	GtkWidget *unten = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	g_autofree gchar *ordner = sond_posteingang_ordner_laden();

	f->client = g_object_ref(client);
	f->importiert = importiert;
	f->user_data = user_data;
	f->zeilen = g_ptr_array_new_with_free_func(zeile_free);
	f->seite = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);

	f->leiste_oben = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	f->ordner_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->ordner_label), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(f->ordner_label), PANGO_ELLIPSIZE_MIDDLE);
	gtk_widget_set_hexpand(f->ordner_label, TRUE);
	gtk_widget_add_css_class(f->ordner_label, "heading");
	gtk_box_append(GTK_BOX(f->leiste_oben), f->ordner_label);
	knopf(f->leiste_oben, "Ordner festlegen …", G_CALLBACK(on_ordner_festlegen), f);
	knopf(f->leiste_oben, "Dateien hinzufügen …", G_CALLBACK(on_dateien), f);
	knopf(f->leiste_oben, "Ordner hinzufügen …", G_CALLBACK(on_ordnerquellen), f);
	knopf(f->leiste_oben, "Mails abrufen", G_CALLBACK(on_abrufen), f);
	gtk_box_append(GTK_BOX(f->seite), f->leiste_oben);

	f->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(f->liste), GTK_SELECTION_NONE);
	gtk_list_box_set_placeholder(GTK_LIST_BOX(f->liste), gtk_label_new("Nichts zu verteilen"));
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(scroll), TRUE);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 120);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), f->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(f->seite), scroll);

	f->btn_import = knopf(unten, "Ausgewählte importieren", G_CALLBACK(on_importieren), f);
	f->btn_abbrechen = knopf(unten, "Abbrechen", G_CALLBACK(on_abbrechen), f);
	f->meldung = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->meldung), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->meldung), TRUE);
	gtk_widget_set_hexpand(f->meldung, TRUE);
	gtk_box_append(GTK_BOX(unten), f->meldung);
	f->mail_meldung = gtk_label_new("");
	gtk_widget_add_css_class(f->mail_meldung, "dim-label");
	gtk_box_append(GTK_BOX(unten), f->mail_meldung);
	knopf(unten, "Ausgeblendete zeigen", G_CALLBACK(on_einblenden), f);
	gtk_box_append(GTK_BOX(f->seite), unten);

	g_object_set_data_full(G_OBJECT(f->seite), "feld", f, feld_free);
	g_signal_connect(f->seite, "map", G_CALLBACK(on_map), f);
	ordner_setzen(f, ordner);

	return f->seite;
}
