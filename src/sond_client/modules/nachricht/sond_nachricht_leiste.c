/*
 sond (sond_nachricht_leiste.c) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2027  pelo america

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

#include "sond_nachricht_leiste.h"

#include "sond_nachricht_server.h"
#include "../sond_akten_suche.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../schriftverkehr/sond_dokument.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"
#include "../../sond_client_ereignisse.h"
#include "../../../sond_graph/sond_graph_db.h"

#define HOECHSTENS 200          /* Nachrichten je Gespräch im Verlauf */

typedef struct {
	SondClient *client;
	void (*ungelesen)(guint, gpointer);
	gpointer user_data;
	SondEreignisse *ereignisse;

	GPtrArray *personen;        /* SondNachrichtPerson */
	const SondNachrichtPerson *ich;
	GPtrArray *nachrichten;     /* SondNachricht */
	gchar *gespraech;           /* Gruppe oder Kürzel, NULL: keins gewählt */
	gchar *az;                  /* angezeigte Akte, NULL: keine */
	guint laden_quelle, lesen_quelle;

	GtkWidget *wurzel, *gespraeche, *titel, *verlauf, *rollen, *akte, *eingabe, *senden, *meldung;
	gboolean fuellt;            /* die Auswahl ändert sich durch das Füllen */
	GtkWindow *fenster;
} Leiste;

static void verlauf_zeigen(Leiste *l);
static void spaeter_laden(Leiste *l);

static const gchar* ich(const Leiste *l) {
	return l->ich ? l->ich->sb.kuerzel : NULL;
}

static void melden(Leiste *l, const gchar *text) {
	gtk_label_set_text(GTK_LABEL(l->meldung), text);
	gtk_widget_set_visible(l->meldung, text && *text);
}

static void fehler_melden(Leiste *l, const gchar *was, GError *error) {
	g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
	g_autofree gchar *text = g_strdup_printf("%s: %s", was, grund);

	melden(l, text);
	g_clear_error(&error);
}

static void leeren(GtkWidget *box) {
	GtkWidget *kind = NULL;

	while ((kind = gtk_widget_get_first_child(box))) {
		if (GTK_IS_LIST_BOX(box))
			gtk_list_box_remove(GTK_LIST_BOX(box), kind);
		else
			gtk_box_remove(GTK_BOX(box), kind);
	}
}

static GtkWidget* text_label(const gchar *text, const gchar *klasse) {
	GtkWidget *label = gtk_label_new(text);

	gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
	gtk_label_set_wrap(GTK_LABEL(label), TRUE);
	gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
	if (klasse)
		gtk_widget_add_css_class(label, klasse);

	return label;
}

/* ---- Gespräche ---- */

static void gespraech_anhaengen(Leiste *l, const gchar *name) {
	GtkWidget *zeile = gtk_list_box_row_new();
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *label = text_label(name, NULL);
	guint neu = sond_nachricht_ungelesen(l->nachrichten, ich(l), name);

	gtk_widget_set_hexpand(label, TRUE);
	gtk_box_append(GTK_BOX(box), label);
	if (neu) {
		g_autofree gchar *anzahl = g_strdup_printf("%u", neu);

		gtk_widget_add_css_class(label, "heading");
		gtk_box_append(GTK_BOX(box), text_label(anzahl, "heading"));
	}
	gtk_widget_set_margin_start(box, 6);
	gtk_widget_set_margin_end(box, 6);
	gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(zeile), box);
	g_object_set_data_full(G_OBJECT(zeile), "name", g_strdup(name), g_free);
	gtk_list_box_append(GTK_LIST_BOX(l->gespraeche), zeile);
	if (!g_strcmp0(name, l->gespraech))
		gtk_list_box_select_row(GTK_LIST_BOX(l->gespraeche), GTK_LIST_BOX_ROW(zeile));
}

static void gespraeche_zeigen(Leiste *l) {
	l->fuellt = TRUE;
	leeren(l->gespraeche);
	if (l->ich) {
		gespraech_anhaengen(l, SOND_NACHRICHT_ALLE);
		gespraech_anhaengen(l, SOND_NACHRICHT_ANWAELTE);
		gespraech_anhaengen(l, SOND_NACHRICHT_SEKRETARIAT);
		for (guint i = 0; i < l->personen->len; i++) {
			const SondNachrichtPerson *p = g_ptr_array_index(l->personen, i);

			if (p != l->ich)
				gespraech_anhaengen(l, p->sb.kuerzel);
		}
	}
	l->fuellt = FALSE;
}

/* ---- Gelesen ---- */

static gboolean sichtbar(Leiste *l) {
	return gtk_widget_get_mapped(l->wurzel) && l->fenster && gtk_window_is_active(l->fenster);
}

static void anzahl_melden(Leiste *l) {
	l->ungelesen(sond_nachricht_ungelesen(l->nachrichten, ich(l), NULL), l->user_data);
}

static gboolean als_gelesen(gpointer user_data) {
	Leiste *l = user_data;
	g_autoptr(GArray) kanten = g_array_new(FALSE, FALSE, sizeof(gint64));
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *zeit = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M:%S");
	GError *error = NULL;
	gboolean ok = FALSE;

	l->lesen_quelle = 0;
	if (!sichtbar(l) || !l->gespraech || !l->ich || !l->nachrichten)
		return G_SOURCE_REMOVE;
	for (guint i = 0; i < l->nachrichten->len; i++) {
		const SondNachricht *n = g_ptr_array_index(l->nachrichten, i);

		if (n->ungelesen &&
				!g_strcmp0(sond_nachricht_gespraech(n, ich(l)), l->gespraech))
			g_array_append_val(kanten, n->kante_id);
	}
	if (!kanten->len)
		return G_SOURCE_REMOVE;

	sond_client_hintergrund_beginn(l->client);
	ok = sond_nachricht_server_gelesen(l->client, l->ich->id, kanten, zeit, &error);
	sond_client_hintergrund_ende(l->client);
	if (!ok) {
		fehler_melden(l, "Nicht als gelesen vermerkt", error);

		return G_SOURCE_REMOVE;
	}
	for (guint i = 0; i < l->nachrichten->len; i++) {
		SondNachricht *n = g_ptr_array_index(l->nachrichten, i);

		if (!g_strcmp0(sond_nachricht_gespraech(n, ich(l)), l->gespraech))
			n->ungelesen = FALSE;
	}
	gespraeche_zeigen(l);
	anzahl_melden(l);

	return G_SOURCE_REMOVE;
}

/* kurz warten: so ist die Nachricht erst zu sehen, dann gilt sie als gelesen */
static void spaeter_lesen(Leiste *l) {
	if (!l->lesen_quelle)
		l->lesen_quelle = g_timeout_add(1000, als_gelesen, l);
}

/* ---- Verlauf ---- */

static void on_in_akte(GtkButton *button, gpointer user_data) {
	Leiste *l = user_data;
	gint64 id = *(gint64*) g_object_get_data(G_OBJECT(button), "nachricht");
	const SondNachricht *n = NULL;
	g_autofree gchar *betreff = NULL;
	g_autofree gchar *text = NULL;
	SondDokument *d = NULL;
	GError *error = NULL;

	for (guint i = 0; !n && l->nachrichten && i < l->nachrichten->len; i++) {
		const SondNachricht *k = g_ptr_array_index(l->nachrichten, i);

		if (k->id == id)
			n = k;
	}
	if (!n)
		return;
	betreff = g_strdup_printf("Nachricht von %s", n->von);
	text = g_strdup_printf("An %s, %s\n\n%s", n->an, n->zeit, n->text);
	d = sond_dokument_notiz_new(betreff, text);
	d->von_name = g_strdup(sond_client_get_user_id(l->client));
	g_clear_pointer(&d->neu, g_free);       /* nicht in den Eingangskorb */
	if (sond_schriftverkehr_eintragen(l->client, n->akte_id, d, &error)) {
		melden(l, "In die E-Akte übernommen.");
		gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
	} else
		fehler_melden(l, "Nicht übernommen", error);
	sond_dokument_free(d);
}

static gboolean ans_ende(gpointer user_data) {
	GtkAdjustment *a = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(user_data));

	gtk_adjustment_set_value(a, gtk_adjustment_get_upper(a));

	return G_SOURCE_REMOVE;
}

static void nachricht_anhaengen(Leiste *l, const SondNachricht *n, const gchar *heute) {
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	g_autofree gchar *zeit = sond_nachricht_zeit_text(n->zeit, heute);
	g_autofree gchar *kopf = g_strdup_printf("%s · %s%s%s",
			!g_strcmp0(n->von, ich(l)) ? "Ich" : n->von, zeit,
			n->az ? " · Akte " : "", n->az ? n->az : "");
	GtkWidget *text = text_label(n->text, n->ungelesen ? "heading" : NULL);

	gtk_box_append(GTK_BOX(box), text_label(kopf, "dim-label"));
	gtk_label_set_selectable(GTK_LABEL(text), TRUE);
	gtk_box_append(GTK_BOX(box), text);
	if (n->akte_id > 0) {
		GtkWidget *knopf = gtk_button_new_with_label("In die E-Akte");

		gtk_widget_set_halign(knopf, GTK_ALIGN_START);
		gtk_widget_add_css_class(knopf, "flat");
		g_object_set_data_full(G_OBJECT(knopf), "nachricht",
				g_memdup2(&n->id, sizeof n->id), g_free);
		g_signal_connect(knopf, "clicked", G_CALLBACK(on_in_akte), l);
		gtk_box_append(GTK_BOX(box), knopf);
	}
	gtk_box_append(GTK_BOX(l->verlauf), box);
}

static void verlauf_zeigen(Leiste *l) {
	g_autoptr(GPtrArray) dazu = g_ptr_array_new();
	g_autofree gchar *heute = kal_heute_iso();
	gboolean bereit = l->ich && l->gespraech;

	leeren(l->verlauf);
	gtk_label_set_text(GTK_LABEL(l->titel), bereit ? l->gespraech : "Gespräch wählen");
	gtk_widget_set_sensitive(l->eingabe, bereit);
	gtk_widget_set_sensitive(l->senden, bereit);
	if (!bereit)
		return;
	for (guint i = 0; l->nachrichten && i < l->nachrichten->len; i++) {
		SondNachricht *n = g_ptr_array_index(l->nachrichten, i);

		if (!g_strcmp0(sond_nachricht_gespraech(n, ich(l)), l->gespraech))
			g_ptr_array_add(dazu, n);
	}
	for (guint i = dazu->len > HOECHSTENS ? dazu->len - HOECHSTENS : 0; i < dazu->len; i++)
		nachricht_anhaengen(l, g_ptr_array_index(dazu, i), heute);
	/* erst nach dem Anordnen steht die Höhe fest */
	g_timeout_add_full(G_PRIORITY_DEFAULT, 50, ans_ende, g_object_ref(l->rollen),
			g_object_unref);
	spaeter_lesen(l);
}

/* ---- Laden ---- */

static void laden(Leiste *l) {
	GError *error = NULL;

	sond_client_hintergrund_beginn(l->client);
	g_clear_pointer(&l->nachrichten, g_ptr_array_unref);
	g_clear_pointer(&l->personen, g_ptr_array_unref);
	l->ich = NULL;
	if (sond_client_is_logged_in(l->client)) {
		l->personen = sond_nachricht_server_personen(l->client, &l->ich, &error);
		if (l->ich)
			l->nachrichten = sond_nachricht_server_laden(l->client, l->ich->id, &error);
	}
	sond_client_hintergrund_ende(l->client);

	if (error)
		fehler_melden(l, "Nachrichten nicht geladen", error);
	else if (!sond_client_is_logged_in(l->client))
		melden(l, "Nicht angemeldet.");
	else if (!l->ich)
		melden(l, "Dem Konto ist kein Sachbearbeiter zugeordnet.");
	else
		melden(l, "");
	gespraeche_zeigen(l);
	verlauf_zeigen(l);
	anzahl_melden(l);
}

static gboolean jetzt_laden(gpointer user_data) {
	Leiste *l = user_data;

	l->laden_quelle = 0;
	laden(l);

	return G_SOURCE_REMOVE;
}

/* mehrere Meldungen zu einer Nachricht: einmal laden */
static void spaeter_laden(Leiste *l) {
	if (!l->laden_quelle)
		l->laden_quelle = g_timeout_add(300, jetzt_laden, l);
}

static void on_ereignis(const SondEreignis *e, gpointer user_data) {
	Leiste *l = user_data;

	if (!e)
		spaeter_laden(l);
	else if (!g_strcmp0(e->art, "edge") && l->ich && e->ziel == l->ich->id &&
			(!g_strcmp0(e->label, SOND_NACHRICHT_AN) ||
			!g_strcmp0(e->label, SOND_NACHRICHT_VON)))
		spaeter_laden(l);
}

/* ---- Eingabe ---- */

static void akte_zeigen(Leiste *l) {
	guint lfd = 0, jahr = 0;

	g_clear_pointer(&l->az, g_free);
	if (sond_client_get_current_akte(l->client, &lfd, &jahr))
		l->az = g_strdup_printf("%u/%02u", lfd, jahr % 100);
	gtk_widget_set_visible(l->akte, l->az != NULL);
	if (l->az) {
		g_autofree gchar *text = g_strdup_printf("Zur Akte %s", l->az);

		gtk_check_button_set_label(GTK_CHECK_BUTTON(l->akte), text);
	}
}

static void on_eingabe_fokus(GtkEventControllerFocus *fokus, gpointer user_data) {
	akte_zeigen(user_data);
}

static void senden(Leiste *l) {
	g_autofree gchar *text = g_strdup(gtk_editable_get_text(GTK_EDITABLE(l->eingabe)));
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
	g_autofree gchar *zeit = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M:%S");
	g_autofree gchar *az = NULL;
	g_autoptr(GPtrArray) empfaenger = NULL;
	SondNachricht n = { 0 };
	GPtrArray *sb = NULL;
	GError *error = NULL;

	g_strstrip(text);
	if (!*text || !l->ich || !l->gespraech)
		return;
	sb = g_ptr_array_new();
	for (guint i = 0; i < l->personen->len; i++)
		g_ptr_array_add(sb, g_ptr_array_index(l->personen, i));
	empfaenger = sond_nachricht_empfaenger(l->gespraech, sb, ich(l));
	g_ptr_array_unref(sb);
	if (!empfaenger->len) {
		melden(l, "Kein Empfänger in dieser Gruppe.");

		return;
	}
	n.text = text;
	n.von = l->ich->sb.kuerzel;
	n.an = l->gespraech;
	n.zeit = zeit;
	if (l->az && gtk_check_button_get_active(GTK_CHECK_BUTTON(l->akte))) {
		guint lfd = 0, jahr = 0;
		SondGraphNode *akte = NULL;

		if (sond_client_get_current_akte(l->client, &lfd, &jahr))
			akte = sond_akten_suche_node_by_regnr(l->client, lfd, jahr, &error);
		az = g_strdup_printf("%u/%02u", lfd, jahr % 100);
		/* seit der Anzeige kann eine andere Akte gewählt sein */
		if (!akte || g_strcmp0(az, l->az)) {
			if (error)
				fehler_melden(l, "Nicht gesendet", error);
			else
				melden(l, "Nicht gesendet: Die Akte hat gewechselt.");
			g_clear_object(&akte);
			akte_zeigen(l);

			return;
		}
		n.akte_id = sond_graph_node_get_id(akte);
		n.az = az;
		g_object_unref(akte);
	}

	if (!sond_nachricht_server_senden(l->client, &n, l->ich->id, l->personen, empfaenger,
			&error)) {
		fehler_melden(l, "Nicht gesendet", error);

		return;
	}
	melden(l, "");
	gtk_editable_set_text(GTK_EDITABLE(l->eingabe), "");
	gtk_check_button_set_active(GTK_CHECK_BUTTON(l->akte), FALSE);
	laden(l);
}

static void on_senden(GtkWidget *widget, gpointer user_data) {
	senden(user_data);
}

static void on_gespraech(GtkListBox *liste, GtkListBoxRow *zeile, gpointer user_data) {
	Leiste *l = user_data;

	if (l->fuellt || !zeile)
		return;
	g_free(l->gespraech);
	l->gespraech = g_strdup(g_object_get_data(G_OBJECT(zeile), "name"));
	akte_zeigen(l);
	verlauf_zeigen(l);
}

/* ---- Aufbau ---- */

static void on_aktiv(GObject *fenster, GParamSpec *pspec, gpointer user_data) {
	spaeter_lesen(user_data);
}

static void on_map(GtkWidget *widget, gpointer user_data) {
	Leiste *l = user_data;
	GtkRoot *wurzel = gtk_widget_get_root(widget);

	if (!l->fenster && GTK_IS_WINDOW(wurzel)) {
		l->fenster = GTK_WINDOW(wurzel);
		g_signal_connect(l->fenster, "notify::is-active", G_CALLBACK(on_aktiv), l);
	}
	akte_zeigen(l);
	spaeter_laden(l);   /* falls der Server keine Meldungen schickt */
}

static void leiste_free(gpointer data) {
	Leiste *l = data;

	sond_ereignisse_free(l->ereignisse);
	g_clear_handle_id(&l->laden_quelle, g_source_remove);
	g_clear_handle_id(&l->lesen_quelle, g_source_remove);
	if (l->fenster)
		g_signal_handlers_disconnect_by_data(l->fenster, l);
	g_clear_pointer(&l->nachrichten, g_ptr_array_unref);
	g_clear_pointer(&l->personen, g_ptr_array_unref);
	g_free(l->gespraech);
	g_free(l->az);
	g_object_unref(l->client);
	g_free(l);
}

static GtkWidget* rollbar(GtkWidget *kind) {
	GtkWidget *rollen = gtk_scrolled_window_new();

	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(rollen), GTK_POLICY_NEVER,
			GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(rollen), kind);
	gtk_scrolled_window_set_has_frame(GTK_SCROLLED_WINDOW(rollen), TRUE);

	return rollen;
}

GtkWidget* sond_nachricht_leiste_new(SondClient *client,
		void (*ungelesen)(guint anzahl, gpointer user_data), gpointer user_data) {
	Leiste *l = g_new0(Leiste, 1);
	GtkWidget *unten = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *oben = NULL;
	GtkEventController *fokus = gtk_event_controller_focus_new();

	l->client = g_object_ref(client);
	l->ungelesen = ungelesen;
	l->user_data = user_data;
	l->wurzel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_set_size_request(l->wurzel, 240, -1);
	gtk_widget_set_margin_start(l->wurzel, 6);
	gtk_widget_set_margin_end(l->wurzel, 6);
	gtk_widget_set_margin_top(l->wurzel, 6);
	gtk_widget_set_margin_bottom(l->wurzel, 6);

	l->gespraeche = gtk_list_box_new();
	g_signal_connect(l->gespraeche, "row-selected", G_CALLBACK(on_gespraech), l);
	oben = rollbar(l->gespraeche);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(oben), 180);
	gtk_box_append(GTK_BOX(l->wurzel), oben);

	l->titel = text_label("Gespräch wählen", "heading");
	gtk_box_append(GTK_BOX(l->wurzel), l->titel);
	l->verlauf = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_widget_set_margin_start(l->verlauf, 6);
	gtk_widget_set_margin_end(l->verlauf, 6);
	gtk_widget_set_margin_top(l->verlauf, 6);
	gtk_widget_set_margin_bottom(l->verlauf, 6);
	l->rollen = rollbar(l->verlauf);
	gtk_widget_set_vexpand(l->rollen, TRUE);
	gtk_box_append(GTK_BOX(l->wurzel), l->rollen);

	l->meldung = text_label("", "error");
	gtk_widget_set_visible(l->meldung, FALSE);
	gtk_box_append(GTK_BOX(l->wurzel), l->meldung);
	l->akte = gtk_check_button_new_with_label("Zur Akte");
	gtk_widget_set_visible(l->akte, FALSE);
	gtk_box_append(GTK_BOX(l->wurzel), l->akte);

	l->eingabe = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(l->eingabe), "Nachricht");
	gtk_widget_set_hexpand(l->eingabe, TRUE);
	g_signal_connect(l->eingabe, "activate", G_CALLBACK(on_senden), l);
	g_signal_connect(fokus, "enter", G_CALLBACK(on_eingabe_fokus), l);
	gtk_widget_add_controller(l->eingabe, fokus);
	l->senden = gtk_button_new_with_label("Senden");
	g_signal_connect(l->senden, "clicked", G_CALLBACK(on_senden), l);
	gtk_box_append(GTK_BOX(unten), l->eingabe);
	gtk_box_append(GTK_BOX(unten), l->senden);
	gtk_box_append(GTK_BOX(l->wurzel), unten);

	g_object_set_data_full(G_OBJECT(l->wurzel), "leiste", l, leiste_free);
	g_signal_connect(l->wurzel, "map", G_CALLBACK(on_map), l);
	verlauf_zeigen(l);
	l->ereignisse = sond_ereignisse_new(client, on_ereignis, l);

	return l->wurzel;
}
