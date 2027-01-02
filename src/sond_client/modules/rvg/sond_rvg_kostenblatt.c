/*
 sond (sond_rvg_kostenblatt.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_rvg_kostenblatt.h"

#include "../kalender/sond_kalender_hilfen.h"
#include "sond_rvg_posten.h"
#include "sond_vormerkung_server.h"

typedef struct {
	SondRvgAbrechnung *abr;
	GtkWidget *fenster, *liste, *takt, *ziel, *status;
	void (*fertig)(gpointer);
	gpointer data;
} Wahl;

static void melden(GtkWindow *parent, const gchar *text) {
	GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

	gtk_alert_dialog_show(dialog, parent);
	g_object_unref(dialog);
}

static void on_uebernehmen(GtkButton *button, gpointer user_data) {
	Wahl *w = user_data;
	g_autoptr(GPtrArray) gewaehlt = g_ptr_array_new();
	g_autofree gchar *takt = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(w->takt))));
	GError *error = NULL;
	SondRvgAngelegenheit *ang = NULL;
	gchar *ende = NULL;
	guint64 minuten = 0;
	guint nr = 0;

	for (GtkWidget *row = gtk_widget_get_first_child(w->liste); row;
			row = gtk_widget_get_next_sibling(row)) {
		GtkWidget *haken = gtk_list_box_row_get_child(GTK_LIST_BOX_ROW(row));

		if (gtk_check_button_get_active(GTK_CHECK_BUTTON(haken)))
			g_ptr_array_add(gewaehlt, g_object_get_data(G_OBJECT(haken), "posten"));
	}
	if (!gewaehlt->len) {
		gtk_label_set_text(GTK_LABEL(w->status), "Nichts angehakt.");

		return;
	}
	if (takt[0]) {
		minuten = g_ascii_strtoull(takt, &ende, 10);
		if (*ende || !minuten || minuten > 480) {
			gtk_label_set_text(GTK_LABEL(w->status), "Takt: volle Minuten, z. B. 5.");

			return;
		}
	}
	if (w->ziel)
		nr = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->ziel));
	if (!sond_rvg_anzahl(w->abr))
		sond_rvg_angelegenheit_new(w->abr, NULL);
	if (nr >= sond_rvg_anzahl(w->abr))
		nr = 0;
	ang = g_ptr_array_index(w->abr->angelegenheiten, nr);
	if (!sond_rvg_posten_uebernehmen(w->abr, ang, gewaehlt, (guint) minuten, &error)) {
		gtk_label_set_text(GTK_LABEL(w->status), error->message);
		g_clear_error(&error);

		return;
	}
	w->fertig(w->data);
	gtk_window_destroy(GTK_WINDOW(w->fenster));
}

static void wahl_free(gpointer data) {
	g_free(data);
}

void sond_rvg_kostenblatt_fenster(GtkWindow *parent, SondClient *client, gint64 akte_id,
		SondRvgAbrechnung *abr, void (*fertig)(gpointer), gpointer data) {
	GError *error = NULL;
	g_autoptr(GPtrArray) alle = sond_vormerkung_liste(client, akte_id, &error);
	g_autoptr(GPtrArray) offen = g_ptr_array_new();
	gboolean zeit = FALSE;
	Wahl *w = NULL;
	GtkWidget *box, *scroll, *zeile, *fuss, *ja, *nein;

	if (!alle) {
		g_autofree gchar *grund = error ? kal_fehlertext(error) : g_strdup("unbekannter Fehler");
		g_autofree gchar *text = g_strdup_printf("Kostenblatt nicht geladen: %s", grund);

		melden(parent, text);
		g_clear_error(&error);

		return;
	}
	/* die Liste ist neueste zuerst: in der Rechnung stehen die ältesten oben */
	for (guint i = alle->len; i > 0; i--) {
		SondVormerkung *v = g_ptr_array_index(alle, i - 1);

		if (!v->rechnung && !v->laeuft && !sond_rvg_posten_enthalten(abr, v->id))
			g_ptr_array_add(offen, v);
	}
	if (!offen->len) {
		melden(parent, "Im Kostenblatt ist kein offener Posten, der nicht schon in der "
				"Abrechnung steht.");

		return;
	}

	w = g_new0(Wahl, 1);
	w->abr = abr;
	w->fertig = fertig;
	w->data = data;
	w->liste = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(w->liste), GTK_SELECTION_NONE);
	for (guint i = 0; i < offen->len; i++) {
		SondVormerkung *v = g_ptr_array_index(offen, i);
		g_autofree gchar *datum = v->datum ? kal_datum_anzeige(v->datum) : g_strdup("");
		g_autofree gchar *angabe = sond_vormerkung_angabe(v);
		g_autofree gchar *text = g_strdup_printf("%s  %s  %s: %s%s%s", datum,
				v->bearbeiter ? v->bearbeiter : "", v->art ? v->art : "", angabe,
				v->text && v->text[0] ? ", " : "", v->text ? v->text : "");
		GtkWidget *haken = gtk_check_button_new_with_label(text);

		gtk_check_button_set_active(GTK_CHECK_BUTTON(haken), !v->ohne_haken);
		zeit |= g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0;
		/* der Posten geht an den Haken, nicht mehr mit der Liste */
		{
			guint wo = 0;

			if (g_ptr_array_find(alle, v, &wo))
				g_ptr_array_steal_index(alle, wo);
		}
		g_object_set_data_full(G_OBJECT(haken), "posten", v,
				(GDestroyNotify) sond_vormerkung_free);
		gtk_list_box_append(GTK_LIST_BOX(w->liste), haken);
	}

	w->fenster = gtk_window_new();
	gtk_window_set_title(GTK_WINDOW(w->fenster), "Aus dem Kostenblatt");
	gtk_window_set_default_size(GTK_WINDOW(w->fenster), 620, 420);
	gtk_window_set_transient_for(GTK_WINDOW(w->fenster), parent);
	gtk_window_set_modal(GTK_WINDOW(w->fenster), TRUE);
	gtk_window_set_destroy_with_parent(GTK_WINDOW(w->fenster), TRUE);
	g_object_set_data_full(G_OBJECT(w->fenster), "wahl", w, wahl_free);

	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_widget_set_margin_start(box, 12);
	gtk_widget_set_margin_end(box, 12);
	gtk_widget_set_margin_top(box, 12);
	gtk_widget_set_margin_bottom(box, 12);
	scroll = gtk_scrolled_window_new();
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), w->liste);
	gtk_widget_set_vexpand(scroll, TRUE);
	gtk_box_append(GTK_BOX(box), scroll);

	zeile = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	w->takt = gtk_entry_new();
	gtk_editable_set_width_chars(GTK_EDITABLE(w->takt), 5);
	if (zeit) {
		gtk_box_append(GTK_BOX(zeile), gtk_label_new("Takt (Minuten):"));
		gtk_box_append(GTK_BOX(zeile), w->takt);
	} else {
		g_object_ref_sink(w->takt);
		g_object_set_data_full(G_OBJECT(w->fenster), "takt", w->takt, g_object_unref);
	}
	if (sond_rvg_anzahl(abr) > 1) {
		GtkStringList *namen = gtk_string_list_new(NULL);

		for (guint i = 0; i < sond_rvg_anzahl(abr); i++) {
			const SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);
			g_autofree gchar *name = g_strdup_printf("%u %s", i + 1,
					a->bezeichnung ? a->bezeichnung : "");

			gtk_string_list_append(namen, name);
		}
		w->ziel = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
		gtk_box_append(GTK_BOX(zeile), gtk_label_new("Zeiten und Kopien in Angelegenheit:"));
		gtk_box_append(GTK_BOX(zeile), w->ziel);
	}
	gtk_box_append(GTK_BOX(box), zeile);

	w->status = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(w->status), 0.0f);
	gtk_widget_add_css_class(w->status, "error");
	gtk_box_append(GTK_BOX(box), w->status);

	fuss = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_halign(fuss, GTK_ALIGN_END);
	nein = gtk_button_new_with_label("Abbrechen");
	g_signal_connect_swapped(nein, "clicked", G_CALLBACK(gtk_window_destroy), w->fenster);
	ja = gtk_button_new_with_label("Übernehmen");
	gtk_widget_add_css_class(ja, "suggested-action");
	g_signal_connect(ja, "clicked", G_CALLBACK(on_uebernehmen), w);
	gtk_box_append(GTK_BOX(fuss), nein);
	gtk_box_append(GTK_BOX(fuss), ja);
	gtk_box_append(GTK_BOX(box), fuss);
	gtk_window_set_child(GTK_WINDOW(w->fenster), box);
	gtk_window_set_default_widget(GTK_WINDOW(w->fenster), ja);
	gtk_window_present(GTK_WINDOW(w->fenster));
}
