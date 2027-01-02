/*
 sond (sond_uhr.c) - Akten, Beweisstücke, Unterlagen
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

/*
 sond (sond_uhr.c) - Akten, Beweisstücke, Unterlagen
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

/* Die laufende Uhr ist ein Zeitposten mit "laeuft" ohne "bis" auf dem Server; so übersteht sie
 * einen Neustart des Clients. Je Sachbearbeiter läuft höchstens eine. */

#include "sond_uhr.h"

#include "../../../sond_graph/sond_graph_db.h"
#include "../../sond_client_ereignisse.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "sond_rvg.h"
#include "sond_vormerkung_server.h"

#define KNOPF "sond-uhr"    /* qdata am SondClient */

typedef struct {
	SondClient *client;
	GtkWidget *knopf;
	SondVormerkung *laufend;
	gint64 akte_id;
	gchar *akte;            /* "69/26 Kurzbezeichnung" */
	SondEreignisse *ereignisse;
	guint takt, quelle;
} Uhr;

static gchar* uhrzeit_jetzt(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

	return g_date_time_format(jetzt, "%H:%M");
}

static void zeigen(Uhr *u) {
	gtk_widget_set_visible(u->knopf, u->laufend != NULL);
	if (!u->laufend)
		return;

	g_autofree gchar *heute = kal_heute_iso();
	g_autofree gchar *jetzt = uhrzeit_jetzt();
	gint min = sond_vormerkung_laufzeit(u->laufend, heute, jetzt);
	g_autofree gchar *dauer = sond_rvg_dauer_text(min);
	/* in der Leiste nur die Nummer, der Rest im Tooltip */
	gchar **teile = g_strsplit(u->akte, " ", 2);
	g_autofree gchar *text = g_strdup_printf("● %s · %s", teile[0] ? teile[0] : "?", dauer);
	g_autofree gchar *hinweis = g_strdup_printf("%s, seit %s – zum Stoppen klicken", u->akte,
			u->laufend->von ? u->laufend->von : "?");

	g_strfreev(teile);
	gtk_button_set_label(GTK_BUTTON(u->knopf), text);
	gtk_widget_set_tooltip_text(u->knopf, hinweis);
}

/* das eigene Kürzel; NULL ohne Anmeldung oder Sachbearbeiter */
static gchar* eigenes_kuerzel(SondClient *client) {
	gchar *eigenes = NULL;
	GPtrArray *kuerzel = NULL;

	if (!sond_client_is_logged_in(client))
		return NULL;
	kuerzel = kal_sb_kuerzel_laden(client, &eigenes);
	if (kuerzel)
		g_ptr_array_unref(kuerzel);

	return eigenes;
}

static void laden(Uhr *u) {
	g_autofree gchar *kuerzel = NULL;
	SondGraphNode *akte = NULL;
	GError *error = NULL;
	SondVormerkung *v = NULL;
	gint64 akte_id = 0;

	/* im Hintergrund nie nach der Anmeldung fragen */
	sond_client_hintergrund_beginn(u->client);
	kuerzel = eigenes_kuerzel(u->client);
	if (kuerzel)
		v = sond_vormerkung_laufend(u->client, kuerzel, &akte_id, &akte, &error);
	sond_client_hintergrund_ende(u->client);
	/* bei einem Fehler bleibt die Anzeige, wie sie ist */
	if (error) {
		g_clear_error(&error);

		return;
	}
	g_clear_pointer(&u->laufend, sond_vormerkung_free);
	g_clear_pointer(&u->akte, g_free);
	u->laufend = v;
	u->akte_id = akte_id;
	u->akte = akte ? kal_akte_text(akte) : g_strdup("");
	g_clear_object(&akte);
	zeigen(u);
}

static gboolean laden_gleich(gpointer user_data) {
	Uhr *u = user_data;

	u->quelle = 0;
	laden(u);

	return G_SOURCE_REMOVE;
}

static void planen(Uhr *u) {
	if (!u->quelle)
		u->quelle = g_timeout_add(500, laden_gleich, u);
}

static void on_ereignis(const SondEreignis *e, gpointer user_data) {
	Uhr *u = user_data;

	/* beim Löschen kommt kein Label mit */
	if (!e || g_strcmp0(e->label, SOND_VORMERKUNG_LABEL) == 0
			|| (u->laufend && e->id == u->laufend->id))
		planen(u);
}

static gboolean on_takt(gpointer user_data) {
	zeigen(user_data);

	return G_SOURCE_CONTINUE;
}

static void on_zustand(SondClient *client, gpointer user_data) {
	planen(g_object_get_data(user_data, "uhr"));
}

static void geaendert(gpointer knopf) {
	laden(g_object_get_data(knopf, "uhr"));
}

static void on_klick(GtkButton *button, gpointer user_data) {
	Uhr *u = user_data;
	GtkRoot *root = gtk_widget_get_root(u->knopf);

	/* kann inzwischen woanders gestoppt sein */
	laden(u);
	if (!u->laufend)
		return;
	sond_vormerkung_fenster(GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL, u->client,
			u->akte_id, u->laufend, u->akte, geaendert, g_object_ref(u->knopf), g_object_unref);
}

static void uhr_free(gpointer data) {
	Uhr *u = data;

	sond_ereignisse_free(u->ereignisse);
	g_clear_handle_id(&u->takt, g_source_remove);
	g_clear_handle_id(&u->quelle, g_source_remove);
	g_object_set_data(G_OBJECT(u->client), KNOPF, NULL);
	g_clear_pointer(&u->laufend, sond_vormerkung_free);
	g_free(u->akte);
	g_object_unref(u->client);
	g_free(u);
}

GtkWidget* sond_uhr_knopf_new(SondClient *client) {
	Uhr *u = g_new0(Uhr, 1);

	u->client = g_object_ref(client);
	u->knopf = gtk_button_new();
	gtk_widget_add_css_class(u->knopf, "suggested-action");
	gtk_widget_set_visible(u->knopf, FALSE);
	g_object_set_data_full(G_OBJECT(u->knopf), "uhr", u, uhr_free);
	g_object_set_data(G_OBJECT(client), KNOPF, u->knopf);
	g_signal_connect(u->knopf, "clicked", G_CALLBACK(on_klick), u);
	g_signal_connect_object(client, "zustand", G_CALLBACK(on_zustand), u->knopf,
			G_CONNECT_DEFAULT);
	u->ereignisse = sond_ereignisse_new(client, on_ereignis, u);
	u->takt = g_timeout_add_seconds(10, on_takt, u);
	planen(u);

	return u->knopf;
}

/* ---- Starten -------------------------------------------------------------------------------- */

typedef struct {
	SondClient *client;
	GtkWindow *parent;      /* mit Referenz, darf NULL sein */
	gint64 akte_id;
	gchar *satz;
	SondVormerkungFertig fertig;
	gpointer data;
	GDestroyNotify data_free;
} Start;

static void start_free(gpointer data) {
	Start *s = data;

	if (s->data_free)
		s->data_free(s->data);
	g_clear_object(&s->parent);
	g_object_unref(s->client);
	g_free(s->satz);
	g_free(s);
}

static void melden(GtkWindow *parent, const gchar *text) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
}

static void anzeige_neu(SondClient *client) {
	GtkWidget *knopf = g_object_get_data(G_OBJECT(client), KNOPF);

	if (knopf)
		laden(g_object_get_data(G_OBJECT(knopf), "uhr"));
}

static void anlegen(Start *s, const gchar *kuerzel) {
	SondVormerkung *v = sond_vormerkung_new(SOND_VORMERKUNG_ZEIT);
	GError *error = NULL;

	v->datum = kal_heute_iso();
	v->bearbeiter = g_strdup(kuerzel);
	v->von = uhrzeit_jetzt();
	v->laeuft = TRUE;
	if (!sond_rvg_betrag_lesen(s->satz, &v->satz))
		v->satz = 0;
	if (!sond_vormerkung_speichern(s->client, s->akte_id, v, &error)) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Uhr nicht gestartet: %s", grund);

		melden(s->parent, text);
		g_clear_error(&error);
	} else {
		anzeige_neu(s->client);
		if (s->fertig)
			s->fertig(s->data);
	}
	sond_vormerkung_free(v);
}

/* nach dem Stoppen der alten Uhr */
static void weiter(gpointer data) {
	Start *s = data;
	g_autofree gchar *kuerzel = eigenes_kuerzel(s->client);

	anzeige_neu(s->client);
	if (kuerzel)
		anlegen(s, kuerzel);
}

void sond_uhr_starten(SondClient *client, GtkWindow *parent, gint64 akte_id, const gchar *satz,
		SondVormerkungFertig fertig, gpointer data, GDestroyNotify data_free) {
	Start *s = g_new0(Start, 1);
	g_autofree gchar *kuerzel = NULL;
	SondVormerkung *laufend = NULL;
	SondGraphNode *akte = NULL;
	GError *error = NULL;
	gint64 wo = 0;

	s->client = g_object_ref(client);
	s->parent = parent ? g_object_ref(parent) : NULL;
	s->akte_id = akte_id;
	s->satz = g_strdup(satz ? satz : "");
	s->fertig = fertig;
	s->data = data;
	s->data_free = data_free;

	if (akte_id <= 0 || !sond_client_login(client, NULL)) {
		start_free(s);

		return;
	}
	kuerzel = eigenes_kuerzel(client);
	if (!kuerzel) {
		melden(parent, "Ihrer Anmeldung ist kein Sachbearbeiter zugeordnet.");
		start_free(s);

		return;
	}
	laufend = sond_vormerkung_laufend(client, kuerzel, &wo, &akte, &error);
	if (error) {
		g_autofree gchar *grund = kal_fehlertext(error);
		g_autofree gchar *text = g_strdup_printf("Uhr nicht gestartet: %s", grund);

		melden(parent, text);
		g_clear_error(&error);
		start_free(s);

		return;
	}
	if (!laufend) {
		anlegen(s, kuerzel);
		start_free(s);
	} else if (wo == akte_id) {
		melden(parent, "Die Uhr läuft in dieser Akte schon.");
		start_free(s);
	} else {
		/* Abbrechen lässt die alte weiterlaufen und startet nichts */
		g_autofree gchar *name = akte ? kal_akte_text(akte) : g_strdup("einer anderen Akte");
		g_autofree gchar *hinweis = g_strdup_printf("Es läuft noch die Uhr zu %s. Nach dem "
				"Speichern startet die neue.", name);

		sond_vormerkung_fenster(parent, client, wo, laufend, hinweis, weiter, s, start_free);
	}
	sond_vormerkung_free(laufend);
	g_clear_object(&akte);
}
