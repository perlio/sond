/*
 sond (viewer_kurztext.h) - Akten, Beweisstücke, Unterlagen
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

#ifndef VIEWER_KURZTEXT_H_INCLUDED
#define VIEWER_KURZTEXT_H_INCLUDED

#include <glib.h>
#include <mariadb/mysql.h>

#include "../sond_graph/sond_graph_node.h"
#include "../sond_graph/sond_graph_property.h"

G_BEGIN_DECLS

/* Kurztext eines Knotens je nach Label ("Akte: 168/23 Name") */
gchar* viewer_kurztext_node(SondGraphNode *node);

/* Kurztexte zu mehreren Knoten, bei Kontakten, die Teil einer Einheit sind, mit der
 * übergeordneten Behörde. Schlüssel: gint64* (g_int64_hash), Wert: gchar*. Fehlende
 * Knoten stehen nicht in der Tabelle. */
GHashTable* viewer_kurztexte(MYSQL *conn, const gint64 *ids, guint n_ids);

/* Properties als eine Zeile: "schluessel=wert; schluessel=wert (unter=wert)" */
gchar* viewer_props_text(GPtrArray *props);

G_END_DECLS

#endif /* VIEWER_KURZTEXT_H_INCLUDED */
