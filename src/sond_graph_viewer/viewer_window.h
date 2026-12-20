/*
 sond (viewer_window.h) - Akten, Beweisstücke, Unterlagen
 Copyright (C) 2026 pelo america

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

#ifndef VIEWER_WINDOW_H_INCLUDED
#define VIEWER_WINDOW_H_INCLUDED

#include <gtk/gtk.h>
#include <mariadb/mysql.h>

G_BEGIN_DECLS

typedef struct _GraphViewer GraphViewer;

/* Legt das Fenster an und zeigt es. Der Viewer übernimmt die Verbindung und
 * schließt sie mit dem Fenster. Die Sitzung ist schon schreibgeschützt. */
GraphViewer* graph_viewer_new(GtkApplication *app, MYSQL *conn, const gchar *info);

/* Zeigt den Knoten mit dieser ID */
void graph_viewer_show_node(GraphViewer *viewer, gint64 node_id);

G_END_DECLS

#endif /* VIEWER_WINDOW_H_INCLUDED */
