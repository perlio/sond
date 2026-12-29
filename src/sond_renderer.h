/*
 * sond_renderer.h
 *
 *  Created on: 14.12.2025
 *      Author: pkrieger
 */

#ifndef SRC_SOND_RENDERER_H_
#define SRC_SOND_RENDERER_H_

#include <glib.h>

typedef struct _SondFilePart SondFilePart;
struct _GtkWindow;

gint sond_render(GBytes*, SondFilePart*, gchar const*, GError**);

/* eine E-Mail, die nicht als FilePart vorliegt; das Fenster liegt modal über @parent (nullable) */
gint sond_render_mail(GBytes* mail, gchar const* title, struct _GtkWindow* parent,
        GError** error);
gint sond_render_with_term(GBytes*, SondFilePart*, gchar const* title,
        gchar const* term, gint char_pos_in_doc, GError**);

/* Öffnet sfp im eigenen Viewer, wo es einen gibt, sonst extern (open_with: immer extern) */
gint sond_renderer_open_file_part(SondFilePart*, gboolean open_with, GError**);

/* Gibt es für sfp einen eigenen Viewer? */
gboolean sond_renderer_can_render(SondFilePart*);

#endif /* SRC_SOND_RENDERER_H_ */
