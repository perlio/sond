/*
 sond (sond_eingang_fenster.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_eingang_fenster.h"

#include <glib/gstdio.h>
#include <string.h>

#include "sond_schriftverkehr_server.h"
#include "../../../sond_file_helper.h"
#include "../../../sond_renderer.h"
#include "../sond_posteingang.h"
#include "../sond_postfach.h"
#include "../sond_import.h"
#include "../sond_akten.h"
#include "../sond_akten_suche.h"
#include "../akte/sond_module_akte.h"
#include "../kontakt/sond_kontakt_daten.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../kalender/sond_kalender_frist.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_eingang_zettel.h"
#include "../../../sond_graph/sond_graph_node.h"

/* eine Datei, die gerade noch geschrieben wird, nicht anfassen */
#define RUHE_SEKUNDEN 5

/* lebt als Daten des GtkWindow */
typedef struct {
	SondClient *client;
	SondPosten *posten;
	gchar *ordner;
	SondImap konto;             /* host NULL: keines */
	SondEingangFertig fertig;
	GObject *halter;
	GtkWidget *win, *inhalt, *btn_import, *btn_weiter, *meldung;
	GtkWidget *suche, *akte_label;
	GtkWidget *von, *von_knopf, *datum, *zeit, *weg;
	GtkWidget *geprueft, *frist_knopf;
	GtkWidget *als;             /* Zielname eines Ordners, sonst NULL */
	GtkWidget *zustellung, *zugestellt;
	gint64 akte_id, von_id;
	guint lfd_nr, year;
	GArray *fristen;            /* gint64, schon angelegt, noch nicht mit dem Eingang verknüpft */
	gchar *user;
	gboolean laeuft, weiter;
	gint abbruch;
} Fenster;

/* was der Kopier-Thread braucht und zurückgibt */
typedef struct {
	Fenster *fenster;
	guint32 uid, uidvalidity;   /* Mail, sonst 0 */
	gchar *dateiname;           /* der Mail */
	gchar *pfad, *ziel;         /* ziel: Aktenbibliothek */
	gint64 akte_id;
	gchar *von_name, *datum, *zeit, *weg;
	gboolean geprueft;
	gchar *ordnername;          /* (nullable) Zielname eines Ordners */
	const gchar *zustellung;    /* SOND_ZUSTELLUNG_... oder NULL */
	gchar *zugestellt;          /* (nullable) */
	GArray *fristen;
	/* Ergebnis */
	gchar *rel;                 /* Pfad ab der Bibliothek, NULL: nicht kopiert */
	gboolean vollstaendig;
	gchar *fehler;
} Auftrag;

typedef struct {
	Fenster *fenster;
	gchar *text;
} Stand;

SondPosten* sond_posten_kopie(const SondPosten *p) {
	SondPosten *k = g_new0(SondPosten, 1);

	*k = *p;
	k->schluessel = g_strdup(p->schluessel);
	k->von = g_strdup(p->von);
	k->adresse = g_strdup(p->adresse);
	k->betreff = g_strdup(p->betreff);
	k->dateiname = g_strdup(p->dateiname);

	return k;
}

void sond_posten_free(gpointer data) {
	SondPosten *p = data;

	g_free(p->schluessel);
	g_free(p->von);
	g_free(p->adresse);
	g_free(p->betreff);
	g_free(p->dateiname);
	g_free(p);
}

/* die geholte Mail liegt nur vorübergehend auf der Platte */
static void temp_entfernen(const gchar *pfad) {
	g_autofree gchar *dir = g_path_get_dirname(pfad);

	g_remove(pfad);
	g_rmdir(dir);
}

static void auftrag_free(Auftrag *a) {
	if (a->uid && a->pfad)
		temp_entfernen(a->pfad);
	g_free(a->dateiname);
	g_free(a->pfad);
	g_free(a->ziel);
	g_free(a->von_name);
	g_free(a->ordnername);
	g_free(a->zugestellt);
	g_free(a->datum);
	g_free(a->zeit);
	g_free(a->weg);
	g_free(a->rel);
	g_free(a->fehler);
	if (a->fristen)
		g_array_unref(a->fristen);
	g_free(a);
}

static void fenster_free(gpointer data) {
	Fenster *f = data;

	sond_posten_free(f->posten);
	sond_postfach_konto_leeren(&f->konto);
	g_free(f->ordner);
	g_free(f->user);
	g_array_unref(f->fristen);
	g_clear_object(&f->halter);
	g_clear_object(&f->client);
	g_free(f);
}

static void melden(Fenster *f, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(f->meldung), text);
}

/* "Importieren" geht, sobald eine Akte gewählt ist */
static void knoepfe(Fenster *f) {
	gtk_widget_set_sensitive(f->btn_import, f->akte_id > 0 && !f->laeuft);
	gtk_widget_set_sensitive(f->btn_weiter, f->akte_id > 0 && !f->laeuft);
	gtk_widget_set_sensitive(f->inhalt, !f->laeuft);
}

/* ---- Ansehen --------------------------------------------------------------------------------- */

static void on_geoeffnet(GObject *source, GAsyncResult *result, gpointer user_data) {
	GError *error = NULL;

	if (!gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(source), result, &error))
		g_warning("Posteingang: nicht geöffnet: %s", error ? error->message : "?");
	g_clear_error(&error);
}

/* die Mail als .eml in ein eigenes temporäres Verzeichnis; auch aus dem Kopier-Thread */
static gchar* mail_holen(const SondImap *konto, guint32 uidvalidity, guint32 uid,
		const gchar *dateiname, GError **error) {
	GBytes *mail = sond_postfach_holen(konto, uidvalidity, uid, error);
	g_autofree gchar *dir = NULL;
	gchar *pfad = NULL;
	gsize laenge = 0;
	const gchar *daten = NULL;

	if (!mail)
		return NULL;
	dir = g_dir_make_tmp("sond-mail-XXXXXX", error);
	if (dir) {
		pfad = g_build_filename(dir, dateiname, NULL);
		daten = g_bytes_get_data(mail, &laenge);
		if (!g_file_set_contents(pfad, daten, laenge, error))
			g_clear_pointer(&pfad, g_free);
	}
	g_bytes_unref(mail);

	return pfad;
}

/* Mails im eigenen Fenster, alles andere mit dem Programm des Systems */
static void on_ansehen(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	SondPosten *p = f->posten;
	g_autofree gchar *klein = p->uid ? NULL : g_ascii_strdown(p->schluessel, -1);
	gboolean mail = p->uid || (!p->is_dir && g_str_has_suffix(klein, ".eml"));
	g_autoptr(GBytes) bytes = NULL;
	GError *error = NULL;

	if (!mail) {
		g_autoptr(GFile) datei = g_file_new_for_path(p->schluessel);
		g_autoptr(GtkFileLauncher) starter = gtk_file_launcher_new(datei);

		gtk_file_launcher_launch(starter, GTK_WINDOW(f->win), NULL, on_geoeffnet, NULL);

		return;
	}
	if (p->uid)
		bytes = sond_postfach_holen(&f->konto, p->uidvalidity, p->uid, &error);
	else {
		gchar *inhalt = NULL;
		gsize laenge = 0;

		if (g_file_get_contents(p->schluessel, &inhalt, &laenge, &error))
			bytes = g_bytes_new_take(inhalt, laenge);
	}
	if (!bytes || sond_render_mail(bytes, p->uid ? p->betreff : p->schluessel,
			GTK_WINDOW(f->win), &error)) {
		g_autofree gchar *text = g_strdup_printf("Mail nicht angezeigt: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);
	}
}

/* ---- Akte und Absender ----------------------------------------------------------------------- */

static void on_von_geaendert(GtkEditable *editable, gpointer user_data) {
	((Fenster*) user_data)->von_id = 0;
}

static void on_absender(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	gint64 *id = g_object_get_data(G_OBJECT(button), "id");

	gtk_editable_set_text(GTK_EDITABLE(f->von), gtk_button_get_label(button));
	f->von_id = *id;            /* nach dem Setzen: "changed" löscht sie */
	gtk_menu_button_popdown(GTK_MENU_BUTTON(f->von_knopf));
}

/* die Beteiligten der Akte zur Auswahl als Absender */
static void absender_laden(Fenster *f) {
	GPtrArray *kanten = sond_client_load_edges(f->client, f->akte_id, "Beteiligter", FALSE,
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
		g_signal_connect(wahl, "clicked", G_CALLBACK(on_absender), f);
		gtk_box_append(GTK_BOX(liste), wahl);
	}
	gtk_popover_set_child(GTK_POPOVER(popover), liste);
	gtk_menu_button_set_popover(GTK_MENU_BUTTON(f->von_knopf), popover);
	gtk_widget_set_sensitive(f->von_knopf, g_hash_table_size(schon) > 0);
	kontakt_umfeld_free(u);
	if (kanten)
		g_ptr_array_unref(kanten);
}

static void akte_setzen(Fenster *f, gint64 akte_id, const gchar *text, gboolean fehler) {
	if (f->akte_id != akte_id) {
		/* schon angelegte Fristen bleiben bei der alten Akte */
		if (f->fristen->len)
			melden(f, "Die schon angelegte Frist bleibt bei der zuerst gewählten Akte.");
		g_array_set_size(f->fristen, 0);
		gtk_button_set_label(GTK_BUTTON(f->frist_knopf), "Frist …");
		if (f->von_id > 0)
			gtk_editable_set_text(GTK_EDITABLE(f->von), "");
		f->von_id = 0;
	}
	f->akte_id = akte_id;
	gtk_label_set_text(GTK_LABEL(f->akte_label), text);
	gtk_widget_set_tooltip_text(f->akte_label, *text ? text : NULL);
	if (fehler)
		gtk_widget_add_css_class(f->akte_label, "error");
	else
		gtk_widget_remove_css_class(f->akte_label, "error");
	gtk_widget_set_sensitive(f->frist_knopf, akte_id > 0);
	if (akte_id > 0)
		absender_laden(f);
	else
		gtk_widget_set_sensitive(f->von_knopf, FALSE);
	knoepfe(f);
}

static void on_akte(const SondAkteTreffer *t, SondSucheServer server, gpointer user_data) {
	Fenster *f = user_data;
	SondGraphNode *node = NULL;
	const gchar *text = t->kurzbezeichnung ? t->kurzbezeichnung : "";
	GError *error = NULL;

	/* im Feld die Nummer in ihrer Normalform, egal womit gesucht wurde */
	gtk_editable_set_text(GTK_EDITABLE(f->suche), t->regnr_display);

	node = sond_akten_suche_node_by_regnr(f->client, t->lfd_nr, t->year, &error);
	if (!node) {
		akte_setzen(f, 0, "Akte nicht geladen", TRUE);
		g_clear_error(&error);

		return;
	}
	if (sond_module_akte_get_status(node) != SOND_AKTE_STATUS_AKTIV) {
		akte_setzen(f, 0, "abgelegt oder nicht angelegt", TRUE);
	} else {
		f->lfd_nr = t->lfd_nr;
		f->year = t->year;
		akte_setzen(f, sond_graph_node_get_id(node), text, FALSE);
	}
	g_object_unref(node);
}

/* ---- Vorschlag ------------------------------------------------------------------------------- */

/* die aktive Akte zur Registernummer in die Zeile; FALSE: gibt keine */
static gboolean akte_vorschlagen(Fenster *f, guint lfd_nr, guint year) {
	SondGraphNode *node = sond_akten_suche_node_by_regnr(f->client, lfd_nr, year, NULL);
	g_autofree gchar *kurzb = NULL;
	g_autofree gchar *nummer = NULL;

	if (!node || sond_module_akte_get_status(node) != SOND_AKTE_STATUS_AKTIV) {
		g_clear_object(&node);

		return FALSE;
	}
	kurzb = sond_graph_node_get_property_string(node, "kurzb");
	nummer = g_strdup_printf("%u/%02u", lfd_nr, year % 100);
	gtk_editable_set_text(GTK_EDITABLE(f->suche), nummer);
	f->lfd_nr = lfd_nr;
	f->year = year;
	akte_setzen(f, sond_graph_node_get_id(node), kurzb ? kurzb : "", FALSE);
	g_object_unref(node);

	return TRUE;
}

/* die einzige Akte, an der ein Kontakt mit dieser Adresse beteiligt ist */
static void akte_aus_adresse(Fenster *f, const gchar *adresse) {
	SondGraphNodeSearchCriteria *criteria = sond_graph_node_search_criteria_new();
	g_autoptr(GHashTable) akten = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free,
			NULL);
	GPtrArray *kontakte = NULL;
	guint lfd_nr = 0, year = 0;

	criteria->label = g_strdup("Kontakt");
	sond_graph_node_search_criteria_add_property_filter(criteria, "email", adresse);
	criteria->limit = 5;
	kontakte = sond_client_search_nodes(f->client, criteria, NULL);
	sond_graph_node_search_criteria_free(criteria);
	for (guint i = 0; kontakte && i < kontakte->len; i++) {
		GPtrArray *kanten = sond_client_load_edges(f->client,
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
		akte_vorschlagen(f, lfd_nr, year);
}

/* Aktenzeichen im Betreff, sonst die Absenderadresse */
static void vorschlagen(Fenster *f, const gchar *betreff, const gchar *adresse) {
	g_autoptr(GRegex) regex = g_regex_new("(?<![0-9/.])([0-9]{1,4})/([0-9]{2})(?![0-9/.])", 0, 0,
			NULL);
	g_autoptr(GMatchInfo) treffer = NULL;

	for (g_regex_match(regex, betreff, 0, &treffer); g_match_info_matches(treffer);
			g_match_info_next(treffer, NULL)) {
		g_autofree gchar *nr = g_match_info_fetch(treffer, 1);
		g_autofree gchar *jahr = g_match_info_fetch(treffer, 2);

		if (akte_vorschlagen(f, (guint) g_ascii_strtoull(nr, NULL, 10),
				2000 + (guint) g_ascii_strtoull(jahr, NULL, 10)))
			return;
	}
	if (*adresse)
		akte_aus_adresse(f, adresse);
}

/* ---- Zustellung ------------------------------------------------------------------------------ */

static const gchar* zustellung_gewaehlt(Fenster *f) {
	switch (gtk_drop_down_get_selected(GTK_DROP_DOWN(f->zustellung))) {
	case 1:
		return SOND_ZUSTELLUNG_PZU;
	case 2:
		return SOND_ZUSTELLUNG_EB;
	default:
		return NULL;
	}
}

/* NULL: keine Angabe */
static const gchar* weg_gewaehlt(Fenster *f) {
	GtkStringObject *o = gtk_drop_down_get_selected_item(GTK_DROP_DOWN(f->weg));
	const gchar *weg = o ? gtk_string_object_get_string(o) : NULL;

	return g_strcmp0(weg, sond_eingang_arten()[0]) == 0 ? NULL : weg;
}

/* zur Auswahl steht, was zur Zustellung passt; @weg bleibt gewählt, wenn er dabei ist */
static void wege_setzen(Fenster *f, const gchar *weg) {
	const gchar *const *erlaubt = sond_zustellung_wege(zustellung_gewaehlt(f));
	const gchar *const *wege = erlaubt ? erlaubt : sond_eingang_arten();
	g_autofree gchar *bisher = g_strdup(weg);      /* gehört vielleicht der alten Liste */
	g_autoptr(GtkStringList) liste = gtk_string_list_new((const char* const*) wege);
	guint wahl = 0;

	for (guint i = 0; bisher && wege[i]; i++)
		if (g_strcmp0(wege[i], bisher) == 0)
			wahl = i;
	gtk_drop_down_set_model(GTK_DROP_DOWN(f->weg), G_LIST_MODEL(liste));
	gtk_drop_down_set_selected(GTK_DROP_DOWN(f->weg), wahl);
	gtk_widget_set_sensitive(f->weg, !erlaubt || erlaubt[1]);
}

static void on_zustellung(GObject *dd, GParamSpec *pspec, gpointer user_data) {
	Fenster *f = user_data;

	wege_setzen(f, weg_gewaehlt(f));
	gtk_widget_set_sensitive(f->zugestellt, zustellung_gewaehlt(f) != NULL);
	if (!zustellung_gewaehlt(f))
		gtk_editable_set_text(GTK_EDITABLE(f->zugestellt), "");
}

/* ---- Frist ----------------------------------------------------------------------------------- */

static void on_frist_angelegt(gpointer user_data) {
	Fenster *f = user_data;

	if (f->fristen->len)
		gtk_button_set_label(GTK_BUTTON(f->frist_knopf), "weitere Frist …");
}

static void on_frist(GtkButton *button, gpointer user_data) {
	Fenster *f = user_data;
	g_autofree gchar *zugestellt = NULL;

	if (!sond_eingang_datum_parse(gtk_editable_get_text(GTK_EDITABLE(f->zugestellt)), &zugestellt))
		g_clear_pointer(&zugestellt, g_free);
	kalender_wvfrist_dialog_anlass(GTK_WINDOW(f->win), f->client, TRUE, f->akte_id, 0, zugestellt,
			f->fristen, on_frist_angelegt, f);
}

/* ---- Importieren ----------------------------------------------------------------------------- */

static gboolean stand_zeigen(gpointer data) {
	Stand *s = data;

	if (s->fenster->laeuft)
		melden(s->fenster, s->text);
	g_object_unref(s->fenster->win);
	g_free(s->text);
	g_free(s);

	return G_SOURCE_REMOVE;
}

/* aus dem Kopier-Thread */
static void on_fortschritt(const SondImportProgress *p, gpointer user_data) {
	Fenster *f = user_data;
	Stand *s = g_new0(Stand, 1);

	s->fenster = f;
	g_object_ref(f->win);
	s->text = g_strdup_printf("Kopiere %u von %u: %s", p->files_done, p->files_total,
			p->current ? p->current : "");
	g_idle_add(stand_zeigen, s);
}

/* eine Zeile kopieren und ihren Eingangszettel schreiben */
static void kopieren(Fenster *f, Auftrag *a) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *tag = g_date_time_format(jetzt, "%Y-%m-%d");
	g_autofree gchar *ziel = g_build_filename(a->ziel, SOND_ORDNER_EINGANG, tag, NULL);
	SondImportSource quelle = { a->pfad, a->ordnername };
	g_autoptr(GPtrArray) quellen = g_ptr_array_new();
	SondImportResult *r = NULL;
	SondImportEntry *eintrag = NULL;
	SondEingangZettel *zettel = NULL;
	g_autofree gchar *name = NULL;
	GError *error = NULL;

	g_ptr_array_add(quellen, &quelle);
	if (sond_import_ordner_anlegen(a->ziel, &error) && sond_mkdir_with_parents(ziel, &error))
		r = sond_import_copy(quellen, ziel, on_fortschritt, f, &f->abbruch,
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

	zettel = sond_eingang_zettel_new(f->user, "import");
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
static gboolean eintragen(Fenster *f, Auftrag *a, GString *s) {
	SondDokument *d = sond_dokument_eingang_new();
	g_autofree gchar *name = g_path_get_basename(a->pfad);
	GError *error = NULL;
	gboolean ok = FALSE;

	d->datum = sond_zeitpunkt(a->datum, a->zeit);
	d->weg = g_strdup(a->weg);
	d->zustellung = g_strdup(a->zustellung);
	d->zugestellt_am = g_strdup(a->zugestellt);
	d->von_name = g_strdup(a->von_name);
	sond_dokument_datei_anhaengen(d, a->rel);
	if (a->geprueft) {
		d->fristen_geprueft_am = sond_zeitpunkt_jetzt();
		d->fristen_geprueft_von = g_strdup(f->user);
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

/* nach dem Kopieren: E-Akte, Quelle aufräumen, Fenster schließen; im GTK-Thread */
static gboolean kopiert(gpointer data) {
	Auftrag *a = data;
	Fenster *f = a->fenster;
	GString *s = g_string_new(NULL);
	gboolean ok = a->rel && eintragen(f, a, s);
	g_autofree gchar *name = a->pfad ? g_path_get_basename(a->pfad) :
			g_strdup(a->dateiname);
	GError *error = NULL;

	f->laeuft = FALSE;
	if (a->fehler)
		g_string_append_printf(s, "\n%s: %s", name, a->fehler);
	if (!ok) {
		melden(f, s->str[0] == '\n' ? s->str + 1 : s->str);
		knoepfe(f);
	} else {
		SondEingangErgebnis e = { f->weiter, f->lfd_nr, f->year, NULL };

		/* was nur teilweise kopiert ist, bleibt liegen */
		if (!a->vollstaendig)
			g_string_append_printf(s, "\n%s: nicht vollständig kopiert, bitte prüfen", name);
		else if (a->uid) {
			/* erst jetzt, wo sie in Akte und E-Akte ist */
			if (!sond_postfach_entfernen(&f->konto, a->uidvalidity, a->uid, &error)) {
				g_string_append_printf(s, "\n%s: importiert, aber nicht aus dem Postfach entfernt: %s",
						name, error ? error->message : "unbekannt");
				g_clear_error(&error);
				/* damit sie nicht ein zweites Mal importiert wird */
				sond_posteingang_ausblenden(f->posten->schluessel);
			}
		} else if (f->ordner && !f->posten->hinzugefuegt
				&& !sond_posteingang_ablegen(f->ordner, a->pfad, &error)) {
			g_string_append_printf(s, "\nImportiert, aber %s",
					error ? error->message : "nicht verschoben");
			g_clear_error(&error);
		}
		g_autofree gchar *kopf = g_strdup_printf("%s importiert.", name);

		g_string_prepend(s, kopf);
		e.meldung = s->str;
		/* im Aktenmodul wird sie damit vorgeschlagen */
		sond_client_set_last_regnr(f->client, f->lfd_nr, f->year);
		/* erst schließen: "weiter" öffnet gleich das nächste Fenster */
		g_object_ref(f->win);
		gtk_window_destroy(GTK_WINDOW(f->win));
		f->fertig(f->posten, &e, f->halter);
		g_object_unref(f->win);
	}
	g_string_free(s, TRUE);
	g_object_unref(f->win);     /* die Referenz des Laufs */
	auftrag_free(a);

	return G_SOURCE_REMOVE;
}

static gpointer kopier_thread(gpointer data) {
	Auftrag *a = data;
	Fenster *f = a->fenster;
	GError *error = NULL;

	if (a->uidvalidity) {
		a->pfad = mail_holen(&f->konto, a->uidvalidity, f->posten->uid, a->dateiname, &error);
		if (a->pfad)
			a->uid = f->posten->uid;
		else
			a->fehler = g_strdup_printf("Mail nicht geholt: %s",
					error ? error->message : "unbekannt");
		g_clear_error(&error);
	}
	if (a->pfad)
		kopieren(f, a);
	g_idle_add(kopiert, a);

	return NULL;
}

/* die Angaben prüfen; NULL mit Meldung, wenn etwas fehlt */
static Auftrag* auftrag_neu(Fenster *f, const gchar *root) {
	Auftrag *a = g_new0(Auftrag, 1);
	SondPosten *p = f->posten;
	g_autofree gchar *bibliothek = sond_akten_library_name(f->lfd_nr, f->year);
	const gchar *zeit = gtk_editable_get_text(GTK_EDITABLE(f->zeit));
	const gchar *zugestellt = gtk_editable_get_text(GTK_EDITABLE(f->zugestellt));
	g_autofree gchar *heute = sond_eingang_datum_heute();
	g_autofree gchar *fehler = NULL;
	GStatBuf st;
	GError *error = NULL;

	a->fenster = f;
	a->uidvalidity = p->uidvalidity;
	a->dateiname = g_strdup(p->dateiname);
	if (!p->uid)
		a->pfad = g_strdup(p->schluessel);
	a->akte_id = f->akte_id;
	a->geprueft = gtk_check_button_get_active(GTK_CHECK_BUTTON(f->geprueft));
	a->fristen = g_array_copy(f->fristen);
	if (f->als) {
		const gchar *als = gtk_editable_get_text(GTK_EDITABLE(f->als));

		if (*als)
			a->ordnername = g_strdup(als);
	}
	a->von_name = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(f->von))));
	if (!*a->von_name)
		g_clear_pointer(&a->von_name, g_free);
	a->weg = g_strdup(weg_gewaehlt(f));
	a->zustellung = zustellung_gewaehlt(f);

	if (!sond_eingang_datum_parse(gtk_editable_get_text(GTK_EDITABLE(f->datum)), &a->datum))
		fehler = g_strdup("Das Eingangsdatum ist nicht lesbar (TT.MM.JJJJ).");
	else if (*zeit && !(a->zeit = kal_zeit_zu_text(zeit)))
		fehler = g_strdup("Die Uhrzeit ist nicht lesbar (HH:MM).");
	else if (a->zustellung && *zugestellt
			&& !sond_eingang_datum_parse(zugestellt, &a->zugestellt))
		fehler = g_strdup("Das Zustelldatum ist nicht lesbar (TT.MM.JJJJ).");
	else if (g_strcmp0(a->zustellung, SOND_ZUSTELLUNG_PZU) == 0 && !a->zugestellt)
		fehler = g_strdup("Bei PZU gehört das Zustelldatum vom Umschlag dazu.");
	else if (a->zugestellt && strcmp(a->zugestellt, heute) > 0)
		fehler = g_strdup("Das Zustelldatum liegt in der Zukunft.");
	else if (!p->uid && !p->is_dir && g_stat(p->schluessel, &st) == 0
			&& g_get_real_time() / G_USEC_PER_SEC - st.st_mtime < RUHE_SEKUNDEN)
		fehler = g_strdup("Die Datei wird gerade noch geschrieben.");
	else if (!(a->ziel = sond_import_find_library_dir(root, bibliothek, &error)))
		fehler = g_strdup_printf("Akte im SeaDrive-Laufwerk nicht erreichbar: %s",
				error ? error->message : "unbekannt");
	g_clear_error(&error);
	if (fehler) {
		melden(f, fehler);
		auftrag_free(a);

		return NULL;
	}

	return a;
}

static void importieren(Fenster *f, gboolean weiter) {
	g_autofree gchar *root = NULL;
	GError *error = NULL;
	Auftrag *a = NULL;

	if (f->laeuft || f->akte_id <= 0 || !sond_client_login(f->client, NULL))
		return;
	root = sond_client_find_seadrive_root(f->client, &error);
	if (!root) {
		g_autofree gchar *text = g_strdup_printf("SeaDrive nicht gefunden: %s",
				error ? error->message : "unbekannt");

		melden(f, text);
		g_clear_error(&error);

		return;
	}
	a = auftrag_neu(f, root);
	if (!a)
		return;
	g_free(f->user);
	f->user = g_strdup(sond_client_get_user_id(f->client));
	f->weiter = weiter;
	f->laeuft = TRUE;
	g_atomic_int_set(&f->abbruch, 0);
	g_object_ref(f->win);
	melden(f, "Import läuft …");
	knoepfe(f);
	g_thread_unref(g_thread_new("sond-posteingang", kopier_thread, a));
}

static void on_importieren(GtkButton *button, gpointer user_data) {
	importieren(user_data, FALSE);
}

static void on_weiter(GtkButton *button, gpointer user_data) {
	importieren(user_data, TRUE);
}

/* während des Imports bricht er ihn ab, sonst schließt er das Fenster */
static gboolean on_schliessen(GtkWindow *win, gpointer user_data) {
	Fenster *f = user_data;

	if (!f->laeuft)
		return FALSE;
	g_atomic_int_set(&f->abbruch, 1);

	return TRUE;
}

static void on_abbrechen(GtkButton *button, gpointer user_data) {
	gtk_window_close(GTK_WINDOW(((Fenster*) user_data)->win));
}

/* ---- Fenster --------------------------------------------------------------------------------- */

static void feld_zeile(GtkWidget *grid, gint zeile, const gchar *text, GtkWidget *a, GtkWidget *b) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 1.0f);
	gtk_grid_attach(GTK_GRID(grid), label, 0, zeile, 1, 1);
	gtk_grid_attach(GTK_GRID(grid), a, 1, zeile, b ? 1 : 2, 1);
	if (b)
		gtk_grid_attach(GTK_GRID(grid), b, 2, zeile, 1, 1);
}

static GtkWidget* knopf(GtkWidget *leiste, const gchar *text, GCallback cb, Fenster *f) {
	GtkWidget *button = gtk_button_new_with_label(text);

	g_signal_connect(button, "clicked", cb, f);
	gtk_box_append(GTK_BOX(leiste), button);

	return button;
}

/* @akte_fest: die Akte @lfd_nr/@year ist nicht änderbar. @alle: Teil einer Auswahl, die ganz
 * durchgenommen wird; solange noch etwas folgt, gibt es nur "Importieren und weiter" */
static void zeigen(GtkWindow *parent, SondClient *client, const SondPosten *posten,
		const gchar *ordner, const SondImap *konto, guint lfd_nr, guint year,
		gboolean akte_fest, gboolean alle, gboolean mit_weiter, SondEingangFertig fertig,
		GObject *halter) {
	Fenster *f = g_new0(Fenster, 1);
	const gchar *const *arten = sond_eingang_arten();
	const gchar *weg = sond_posteingang_weg(posten->schluessel);
	g_autoptr(GDateTime) zeit = g_date_time_new_from_unix_local(posten->mtime);
	g_autofree gchar *tag = g_date_time_format(zeit, "%d.%m.%Y");
	g_autofree gchar *uhr = g_date_time_format(zeit, "%H:%M");
	g_autofree gchar *name = posten->uid ? g_strdup_printf("%s: %s", posten->von,
			*posten->betreff ? posten->betreff : "ohne Betreff") :
			g_path_get_basename(posten->schluessel);
	GtkWidget *aussen = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *leiste = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *kopf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *titel = gtk_label_new(name);
	GtkWidget *datum_zeit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

	if (!weg && !posten->hinzugefuegt)
		weg = "Post";
	f->client = g_object_ref(client);
	f->posten = sond_posten_kopie(posten);
	f->ordner = g_strdup(ordner);
	if (konto)
		sond_postfach_konto_kopieren(&f->konto, konto);
	f->fertig = fertig;
	f->halter = g_object_ref(halter);
	f->fristen = g_array_new(FALSE, FALSE, sizeof(gint64));

	f->win = gtk_window_new();
	g_object_set_data_full(G_OBJECT(f->win), "fenster", f, fenster_free);
	gtk_window_set_title(GTK_WINDOW(f->win), "Eingang");
	gtk_window_set_modal(GTK_WINDOW(f->win), TRUE);
	gtk_window_set_transient_for(GTK_WINDOW(f->win), parent);
	gtk_window_set_default_size(GTK_WINDOW(f->win), 560, -1);
	g_signal_connect(f->win, "close-request", G_CALLBACK(on_schliessen), f);

	gtk_widget_set_margin_top(aussen, 12);
	gtk_widget_set_margin_bottom(aussen, 12);
	gtk_widget_set_margin_start(aussen, 12);
	gtk_widget_set_margin_end(aussen, 12);
	f->inhalt = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);

	gtk_widget_add_css_class(titel, "heading");
	gtk_label_set_xalign(GTK_LABEL(titel), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(titel), TRUE);
	gtk_label_set_wrap_mode(GTK_LABEL(titel), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(titel), 60);
	gtk_widget_set_hexpand(titel, TRUE);
	gtk_box_append(GTK_BOX(kopf), titel);
	knopf(kopf, "Ansehen", G_CALLBACK(on_ansehen), f);
	gtk_box_append(GTK_BOX(f->inhalt), kopf);

	gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
	gtk_grid_set_column_spacing(GTK_GRID(grid), 8);

	f->suche = sond_akten_suche_new(f->client);
	sond_akten_suche_set_funcs(f->suche, on_akte, NULL, f);
	gtk_editable_set_width_chars(GTK_EDITABLE(f->suche), 12);
	f->akte_label = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->akte_label), 0.0f);
	gtk_label_set_ellipsize(GTK_LABEL(f->akte_label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_hexpand(f->akte_label, TRUE);
	feld_zeile(grid, 0, "Akte", f->suche, f->akte_label);

	f->von = gtk_entry_new();
	gtk_widget_set_hexpand(f->von, TRUE);
	gtk_editable_set_text(GTK_EDITABLE(f->von), posten->von ? posten->von : "");
	g_signal_connect(f->von, "changed", G_CALLBACK(on_von_geaendert), f);
	f->von_knopf = gtk_menu_button_new();
	gtk_widget_set_tooltip_text(f->von_knopf, "Aus den Beteiligten der Akte wählen");
	gtk_widget_set_sensitive(f->von_knopf, FALSE);
	gtk_widget_set_halign(f->von_knopf, GTK_ALIGN_START);
	gtk_box_append(GTK_BOX(datum_zeit), f->von);
	gtk_box_append(GTK_BOX(datum_zeit), f->von_knopf);
	feld_zeile(grid, 1, "Von", datum_zeit, NULL);

	datum_zeit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	f->datum = sond_datum_feld_new();
	gtk_editable_set_text(GTK_EDITABLE(f->datum), tag);
	gtk_box_append(GTK_BOX(datum_zeit), f->datum);
	f->zeit = gtk_entry_new();
	gtk_editable_set_width_chars(GTK_EDITABLE(f->zeit), 6);
	gtk_editable_set_max_width_chars(GTK_EDITABLE(f->zeit), 6);
	gtk_editable_set_text(GTK_EDITABLE(f->zeit), uhr);
	gtk_box_append(GTK_BOX(datum_zeit), f->zeit);
	feld_zeile(grid, 2, "Eingang", datum_zeit, NULL);

	f->weg = gtk_drop_down_new_from_strings((const char* const*) arten);
	gtk_widget_set_halign(f->weg, GTK_ALIGN_START);
	for (guint i = 0; weg && arten[i]; i++)
		if (g_strcmp0(arten[i], weg) == 0)
			gtk_drop_down_set_selected(GTK_DROP_DOWN(f->weg), i);
	feld_zeile(grid, 3, "Weg", f->weg, NULL);

	static const char *const zustellungen[] = { "keine förmliche", "PZU", "gegen EB", NULL };

	f->zustellung = gtk_drop_down_new_from_strings(zustellungen);
	f->zugestellt = sond_datum_feld_new();
	gtk_widget_set_sensitive(f->zugestellt, FALSE);
	gtk_widget_set_tooltip_text(f->zugestellt,
			"zugestellt am; bei EB der Tag der Kenntnisnahme durch den Anwalt, leer = offen");
	g_signal_connect(f->zustellung, "notify::selected", G_CALLBACK(on_zustellung), f);
	datum_zeit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_box_append(GTK_BOX(datum_zeit), f->zustellung);
	gtk_box_append(GTK_BOX(datum_zeit), gtk_label_new("am"));
	gtk_box_append(GTK_BOX(datum_zeit), f->zugestellt);
	feld_zeile(grid, 4, "Zustellung", datum_zeit, NULL);

	f->geprueft = gtk_check_button_new_with_label("auf Fristen geprüft");
	f->frist_knopf = gtk_button_new_with_label("Frist …");
	gtk_widget_set_sensitive(f->frist_knopf, FALSE);
	gtk_widget_set_halign(f->frist_knopf, GTK_ALIGN_START);
	g_signal_connect(f->frist_knopf, "clicked", G_CALLBACK(on_frist), f);
	datum_zeit = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_box_append(GTK_BOX(datum_zeit), f->geprueft);
	gtk_box_append(GTK_BOX(datum_zeit), f->frist_knopf);
	feld_zeile(grid, 5, "Fristen", datum_zeit, NULL);
	if (posten->is_dir) {
		g_autofree gchar *ordnername = g_path_get_basename(posten->schluessel);

		f->als = gtk_entry_new();
		gtk_editable_set_text(GTK_EDITABLE(f->als), ordnername);
		feld_zeile(grid, 6, "Als Ordner", f->als, NULL);
	}
	gtk_box_append(GTK_BOX(f->inhalt), grid);
	gtk_box_append(GTK_BOX(aussen), f->inhalt);

	f->meldung = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(f->meldung), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(f->meldung), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(f->meldung), 60);
	gtk_box_append(GTK_BOX(aussen), f->meldung);

	gtk_widget_set_halign(leiste, GTK_ALIGN_END);
	knopf(leiste, "Abbrechen", G_CALLBACK(on_abbrechen), f);
	f->btn_import = knopf(leiste, "Importieren", G_CALLBACK(on_importieren), f);
	f->btn_weiter = knopf(leiste, "Importieren und weiter", G_CALLBACK(on_weiter), f);
	gtk_widget_set_visible(f->btn_weiter, mit_weiter);
	gtk_widget_set_visible(f->btn_import, !(alle && mit_weiter));
	gtk_widget_add_css_class(mit_weiter ? f->btn_weiter : f->btn_import, "suggested-action");
	gtk_box_append(GTK_BOX(aussen), leiste);
	gtk_window_set_child(GTK_WINDOW(f->win), aussen);
	knoepfe(f);

	/* die zuletzt gewählte Akte geht vor, sonst bei Mails Betreff und Absender */
	if ((!lfd_nr || !akte_vorschlagen(f, lfd_nr, year)) && posten->uid)
		vorschlagen(f, posten->betreff, posten->adresse);
	if (akte_fest) {
		gtk_widget_set_sensitive(f->suche, FALSE);
		if (f->akte_id <= 0)
			akte_setzen(f, 0, "Akte nicht geladen", TRUE);
	}
	gtk_window_present(GTK_WINDOW(f->win));
	gtk_widget_grab_focus(akte_fest ? f->von : f->suche);
}

void sond_eingang_fenster_zeigen(GtkWindow *parent, SondClient *client, const SondPosten *posten,
		const gchar *ordner, const SondImap *konto, guint lfd_nr, guint year,
		gboolean mit_weiter, SondEingangFertig fertig, GObject *halter) {
	zeigen(parent, client, posten, ordner, konto, lfd_nr, year, FALSE, FALSE, mit_weiter,
			fertig, halter);
}

/* ---- mehrere nacheinander -------------------------------------------------------------------- */

/* die noch nicht importierten einer Auswahl; Daten eines eigenen Objekts, das als halter dient */
typedef struct {
	SondClient *client;
	GtkWindow *parent;
	gboolean ordner_waehlen;
	guint lfd_nr, year;
	gchar *ordner;              /* Posteingangsordner, nullable */
	GPtrArray *posten;
	SondEingangFertig fertig;
	GObject *halter;
} Folge;

static void folge_free(gpointer data) {
	Folge *f = data;

	g_clear_object(&f->client);
	g_clear_object(&f->parent);
	g_clear_object(&f->halter);
	g_free(f->ordner);
	g_ptr_array_unref(f->posten);
	g_free(f);
}

static void naechster(GObject *objekt, guint lfd_nr, guint year);

static void on_folge_importiert(const SondPosten *p, const SondEingangErgebnis *e,
		gpointer user_data) {
	GObject *objekt = user_data;
	Folge *f = g_object_get_data(objekt, "folge");

	f->fertig(p, e, f->halter);
	if (e->weiter)
		naechster(objekt, e->lfd_nr, e->year);
}

static void naechster(GObject *objekt, guint lfd_nr, guint year) {
	Folge *f = g_object_get_data(objekt, "folge");
	SondPosten *p = NULL;

	if (!f->posten->len)
		return;
	p = g_ptr_array_steal_index(f->posten, 0);
	/* mit einer Akte aufgerufen: dort hinein und nirgends sonst */
	zeigen(f->parent, f->client, p, f->ordner, NULL, lfd_nr, year, f->lfd_nr > 0, TRUE,
			f->posten->len > 0, on_folge_importiert, objekt);
	sond_posten_free(p);
}

static void on_gewaehlt(GObject *source, GAsyncResult *result, gpointer user_data) {
	GObject *objekt = user_data;
	Folge *f = g_object_get_data(objekt, "folge");
	g_autoptr(GListModel) liste = f->ordner_waehlen ?
			gtk_file_dialog_select_multiple_folders_finish(GTK_FILE_DIALOG(source), result,
					NULL) :
			gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(source), result, NULL);

	for (guint i = 0; liste && i < g_list_model_get_n_items(liste); i++) {
		g_autoptr(GFile) datei = g_list_model_get_item(liste, i);
		g_autofree gchar *pfad = g_file_get_path(datei);

		if (pfad) {
			SondPosten *p = g_new0(SondPosten, 1);

			p->schluessel = g_strdup(pfad);
			p->is_dir = g_file_test(pfad, G_FILE_TEST_IS_DIR);
			/* was im Posteingangsordner liegt, wandert danach nach "importiert" */
			p->hinzugefuegt = !f->ordner || !sond_posteingang_liegt_in(f->ordner, pfad);
			p->mtime = g_get_real_time() / G_USEC_PER_SEC;
			g_ptr_array_add(f->posten, p);
		}
	}
	naechster(objekt, f->lfd_nr, f->year);
	g_object_unref(objekt);
}

void sond_eingang_waehlen(GtkWindow *parent, SondClient *client, gboolean ordner_waehlen,
		guint lfd_nr, guint year, SondEingangFertig fertig, GObject *halter) {
	GObject *objekt = g_object_new(G_TYPE_OBJECT, NULL);
	Folge *f = g_new0(Folge, 1);
	g_autoptr(GtkFileDialog) dialog = gtk_file_dialog_new();

	f->client = g_object_ref(client);
	f->parent = parent ? g_object_ref(parent) : NULL;
	f->ordner_waehlen = ordner_waehlen;
	f->lfd_nr = lfd_nr;
	f->year = year;
	f->ordner = sond_posteingang_ordner_laden();
	f->posten = g_ptr_array_new_with_free_func(sond_posten_free);
	f->fertig = fertig;
	f->halter = g_object_ref(halter);
	g_object_set_data_full(objekt, "folge", f, folge_free);
	/* die Referenz auf @objekt geht an die Auswahl, das Eingangsfenster hält eine eigene */
	if (ordner_waehlen)
		gtk_file_dialog_select_multiple_folders(dialog, parent, NULL, on_gewaehlt, objekt);
	else
		gtk_file_dialog_open_multiple(dialog, parent, NULL, on_gewaehlt, objekt);
}
