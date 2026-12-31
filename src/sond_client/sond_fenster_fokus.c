/*
 sond (sond_dokumente.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_fenster_fokus.h"

static void on_unmap(GtkWidget *fenster, gpointer user_data) {
	GtkWindow *ueber = gtk_window_get_transient_for(GTK_WINDOW(fenster));

	if (ueber && gtk_widget_get_mapped(GTK_WIDGET(ueber)))
		gtk_window_present(ueber);
}

static void on_fenster(GListModel *fenster, guint pos, guint weg, guint neu, gpointer user_data) {
	for (guint i = pos; i < pos + neu; i++) {
		g_autoptr(GObject) w = g_list_model_get_item(fenster, i);

		if (GTK_IS_WINDOW(w) && !g_object_get_data(w, "fokus-verbunden")) {
			g_object_set_data(w, "fokus-verbunden", GINT_TO_POINTER(1));
			g_signal_connect(w, "unmap", G_CALLBACK(on_unmap), NULL);
		}
	}
}

void sond_fenster_fokus_init(void) {
#ifdef G_OS_WIN32
	static gboolean verbunden = FALSE;

	if (verbunden)
		return;
	verbunden = TRUE;
	g_signal_connect(gtk_window_get_toplevels(), "items-changed", G_CALLBACK(on_fenster), NULL);
#endif
}
