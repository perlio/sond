/*
 sond (sond_kontakt_nummer.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_nummer.h"

#include <string.h>

static gchar* nur_ziffern(const gchar *text) {
    GString *s = g_string_new(NULL);

    for (const gchar *p = text; *p != '\0'; p++) {
        if (g_ascii_isdigit(*p))
            g_string_append_c(s, *p);
    }

    return g_string_free(s, FALSE);
}

gboolean kontakt_nummer_zerlegen(const gchar *text, gchar **stamm, gchar **durchwahl) {
    GString *s = g_string_new(text != NULL ? text : "");
    gchar *dw = NULL;

    *stamm = NULL;
    *durchwahl = NULL;

    /* Halbgeviertstrich wie Bindestrich; "(0)" in "+49 (0)228" entfällt */
    g_string_replace(s, "\xE2\x80\x93", "-", 0);
    g_strstrip(s->str);
    s->len = strlen(s->str);
    if (s->str[0] == '+' || g_str_has_prefix(s->str, "00"))
        g_string_replace(s, "(0)", "", 0);

    if (s->len == 0 || strspn(s->str, "0123456789 /().-+") != s->len || strchr(s->str + 1, '+') != NULL) {
        g_string_free(s, TRUE);

        return FALSE;
    }

    gchar *strich = strrchr(s->str, '-');

    if (strich != NULL) {
        gchar *links = g_strchomp(g_strndup(s->str, strich - s->str));
        gchar *ziffern = nur_ziffern(links);
        const gchar *rechts = strich + 1;

        if (rechts[0] != '\0' && strspn(rechts, "0123456789 ") == strlen(rechts) &&
                (strcmp(rechts, "0") == 0 || strlen(ziffern) >= 7 || g_regex_match_simple("\\d[\\s/)]+\\d", links, 0, 0))) {
            dw = nur_ziffern(rechts);
            g_string_truncate(s, strich - s->str);
        }
        g_free(ziffern);
        g_free(links);
    }

    gchar *ziffern = nur_ziffern(s->str);
    gchar *nummer = NULL;

    if (s->str[0] == '+')
        nummer = g_strconcat("+", ziffern, NULL);
    else if (g_str_has_prefix(ziffern, "00"))
        nummer = g_strconcat("+", ziffern + 2, NULL);
    else if (ziffern[0] == '0')
        nummer = g_strconcat("+49", ziffern + 1, NULL);
    g_free(ziffern);
    g_string_free(s, TRUE);

    if (nummer == NULL || strlen(nummer) < 7) {
        g_free(nummer);
        g_free(dw);

        return FALSE;
    }
    *stamm = nummer;
    *durchwahl = dw != NULL ? dw : g_strdup("");

    return TRUE;
}
