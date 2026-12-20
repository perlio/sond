/*
 sond (gtk4/sond_datum_feld.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_datum_feld.h"

#include <stdio.h>

#define POPOVER_KEY "sond-datum-popover"
#define KALENDER_KEY "sond-datum-kalender"

gboolean sond_datum_feld_parse(const gchar *text, GDate *datum) {
    gint t, m, j = 0;
    gint n;

    if (text == NULL)
        return FALSE;

    n = sscanf(text, " %d.%d.%d", &t, &m, &j);
    if (n == 2) {
        GDateTime *jetzt = g_date_time_new_now_local();

        j = g_date_time_get_year(jetzt);
        g_date_time_unref(jetzt);
    } else if (n != 3) {
        return FALSE;
    }
    if (j < 100)
        j += 2000;
    if (!g_date_valid_dmy((GDateDay)t, (GDateMonth)m, (GDateYear)j))
        return FALSE;

    g_date_set_dmy(datum, (GDateDay)t, (GDateMonth)m, (GDateYear)j);

    return TRUE;
}

/* Kalender auf das Datum im Feld stellen, ohne die Wahl auszulösen */
static void kalender_synchronisieren(GtkWidget *entry) {
    GtkWidget *kalender = g_object_get_data(G_OBJECT(entry), KALENDER_KEY);
    GDate *d = g_date_new();
    GDateTime *dt = NULL;

    if (sond_datum_feld_parse(gtk_editable_get_text(GTK_EDITABLE(entry)), d))
        dt = g_date_time_new_local((gint)g_date_get_year(d), (gint)g_date_get_month(d), (gint)g_date_get_day(d),
                12, 0, 0);
    else
        dt = g_date_time_new_now_local();

    if (dt != NULL) {
        g_signal_handlers_block_matched(kalender, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, entry);
        gtk_calendar_select_day(GTK_CALENDAR(kalender), dt);
        g_signal_handlers_unblock_matched(kalender, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, entry);
        g_date_time_unref(dt);
    }
    g_date_free(d);
}

static void on_tag_gewaehlt(GtkCalendar *kalender, gpointer user_data) {
    GtkWidget *entry = user_data;
    GDateTime *dt = gtk_calendar_get_date(kalender);
    GtkWidget *popover = g_object_get_data(G_OBJECT(entry), POPOVER_KEY);
    gchar *text;

    if (dt == NULL)
        return;
    text = g_strdup_printf("%02d.%02d.%04d", g_date_time_get_day_of_month(dt), g_date_time_get_month(dt),
            g_date_time_get_year(dt));
    g_date_time_unref(dt);
    gtk_editable_set_text(GTK_EDITABLE(entry), text);
    g_free(text);
    gtk_popover_popdown(GTK_POPOVER(popover));
    g_signal_emit_by_name(entry, "activate");
}

static void on_icon_press(GtkEntry *entry, GtkEntryIconPosition position, gpointer user_data) {
    GtkWidget *popover = g_object_get_data(G_OBJECT(entry), POPOVER_KEY);

    if (position != GTK_ENTRY_ICON_SECONDARY)
        return;
    kalender_synchronisieren(GTK_WIDGET(entry));
    gtk_popover_popup(GTK_POPOVER(popover));
}

static void on_entry_destroy(GtkWidget *entry, gpointer user_data) {
    GtkWidget *popover = g_object_get_data(G_OBJECT(entry), POPOVER_KEY);

    if (popover != NULL)
        gtk_widget_unparent(popover);
}

GtkWidget* sond_datum_feld_new(void) {
    GtkWidget *entry = gtk_entry_new();
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *kalender = gtk_calendar_new();

    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "TT.MM.JJJJ");
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 11);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, "x-office-calendar-symbolic");
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(entry), GTK_ENTRY_ICON_SECONDARY, "Kalender");

    gtk_popover_set_child(GTK_POPOVER(popover), kalender);
    gtk_widget_set_parent(popover, entry);
    g_object_set_data(G_OBJECT(entry), POPOVER_KEY, popover);
    g_object_set_data(G_OBJECT(entry), KALENDER_KEY, kalender);

    g_signal_connect(kalender, "day-selected", G_CALLBACK(on_tag_gewaehlt), entry);
    g_signal_connect(entry, "icon-press", G_CALLBACK(on_icon_press), NULL);
    g_signal_connect(entry, "destroy", G_CALLBACK(on_entry_destroy), NULL);

    return entry;
}
