/*
 sond (sond_module_buch.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_module_buch.h"
#include "sond_konten_seite.h"
#include "sond_buchen_seite.h"
#include "sond_journal_seite.h"

GtkWidget* sond_module_buch_new(SondClient *client) {
	GtkWidget *notebook = gtk_notebook_new();

	GtkWidget *buchen = sond_buchen_seite_new(client);

	gtk_notebook_append_page(GTK_NOTEBOOK(notebook), buchen, gtk_label_new("Buchen"));
	gtk_notebook_append_page(GTK_NOTEBOOK(notebook),
			sond_journal_seite_new(client, buchen, notebook), gtk_label_new("Journal"));
	gtk_notebook_append_page(GTK_NOTEBOOK(notebook), sond_konten_seite_new(client),
			gtk_label_new("Konten"));

	return notebook;
}
