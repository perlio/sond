/*
 sond (sond_sb_haken.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_sb_haken.h"

#include "../kalender/sond_kalender_hilfen.h"

typedef struct {
	GtkWidget *alle;
	GPtrArray *einzeln;     /* GtkCheckButton, Label = Kürzel */
	gboolean fest;          /* Vorgabe ist gesetzt */
	gboolean setzt;         /* Haken werden gerade gesetzt */
	SondSbHakenGeaendert geaendert;
	gpointer user_data;
} Haken;

static void haken_free(gpointer data) {
	Haken *h = data;

	g_ptr_array_unref(h->einzeln);
	g_free(h);
}

/* "Alle" setzt oder löscht alle Haken, ein einzelner führt "Alle" nach */
static void on_haken(GtkCheckButton *haken, gpointer user_data) {
	Haken *h = user_data;
	gboolean alle = TRUE;

	if (h->setzt)
		return;
	h->setzt = TRUE;
	if (GTK_WIDGET(haken) == h->alle) {
		alle = gtk_check_button_get_active(haken);
		for (guint i = 0; i < h->einzeln->len; i++)
			gtk_check_button_set_active(g_ptr_array_index(h->einzeln, i), alle);
	} else {
		for (guint i = 0; alle && i < h->einzeln->len; i++)
			alle = gtk_check_button_get_active(g_ptr_array_index(h->einzeln, i));
		gtk_check_button_set_active(GTK_CHECK_BUTTON(h->alle), alle);
	}
	h->setzt = FALSE;
	h->geaendert(h->user_data);
}

GtkWidget* sond_sb_haken_new(SondSbHakenGeaendert geaendert, gpointer user_data) {
	Haken *h = g_new0(Haken, 1);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

	h->einzeln = g_ptr_array_new();
	h->geaendert = geaendert;
	h->user_data = user_data;
	h->alle = gtk_check_button_new_with_label("Alle");
	g_signal_connect(h->alle, "toggled", G_CALLBACK(on_haken), h);
	gtk_box_append(GTK_BOX(box), h->alle);
	g_object_set_data_full(G_OBJECT(box), "haken", h, haken_free);

	return box;
}

void sond_sb_haken_fuellen(GtkWidget *haken, SondClient *client) {
	Haken *h = g_object_get_data(G_OBJECT(haken), "haken");
	g_autofree gchar *eigenes = NULL;
	GPtrArray *anwaelte = NULL;
	gboolean ich = FALSE;

	if (h->fest)
		return;
	anwaelte = kal_sb_laden(client, &eigenes, NULL, TRUE);
	if (!anwaelte->len) {   /* nicht geladen: beim nächsten Mal wieder */
		g_ptr_array_unref(anwaelte);

		return;
	}
	for (guint i = 0; i < anwaelte->len; i++)
		ich = ich || g_strcmp0(g_ptr_array_index(anwaelte, i), eigenes) == 0;
	h->setzt = TRUE;
	for (guint i = 0; i < anwaelte->len; i++) {
		const gchar *kuerzel = g_ptr_array_index(anwaelte, i);
		GtkWidget *einer = gtk_check_button_new_with_label(kuerzel);

		gtk_check_button_set_active(GTK_CHECK_BUTTON(einer),
				!ich || g_strcmp0(kuerzel, eigenes) == 0);
		g_signal_connect(einer, "toggled", G_CALLBACK(on_haken), h);
		g_ptr_array_add(h->einzeln, einer);
		gtk_box_append(GTK_BOX(haken), einer);
	}
	gtk_check_button_set_active(GTK_CHECK_BUTTON(h->alle), !ich || anwaelte->len == 1);
	h->setzt = FALSE;
	h->fest = TRUE;
	g_ptr_array_unref(anwaelte);
}

gboolean sond_sb_haken_hat(GtkWidget *haken, const gchar *kuerzel) {
	Haken *h = g_object_get_data(G_OBJECT(haken), "haken");

	if (gtk_check_button_get_active(GTK_CHECK_BUTTON(h->alle)))
		return TRUE;
	for (guint i = 0; i < h->einzeln->len; i++) {
		GtkCheckButton *einer = g_ptr_array_index(h->einzeln, i);

		if (gtk_check_button_get_active(einer)
				&& g_strcmp0(kuerzel, gtk_check_button_get_label(einer)) == 0)
			return TRUE;
	}

	return FALSE;
}

gboolean sond_sb_haken_passt(GtkWidget *haken, const GPtrArray *sb) {
	if (!sb || !sb->len)
		return TRUE;
	for (guint i = 0; i < sb->len; i++)
		if (sond_sb_haken_hat(haken, g_ptr_array_index((GPtrArray*) sb, i)))
			return TRUE;

	return FALSE;
}
