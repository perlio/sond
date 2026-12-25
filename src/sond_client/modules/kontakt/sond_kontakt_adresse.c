/*
 sond (sond_kontakt_adresse.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_kontakt_adresse.h"

#include <string.h>

static gboolean leer(const gchar *s) {
    return s == NULL || s[0] == '\0';
}

static void zeile(GString *s, const gchar *text) {
    if (leer(text))
        return;
    if (s->len > 0)
        g_string_append_c(s, '\n');
    g_string_append(s, text);
}

/* Die nichtleeren Teile mit Leerzeichen */
static gchar* verbinden(const gchar *a, const gchar *b, const gchar *c, const gchar *d) {
    const gchar *teile[] = { a, b, c, d };
    GString *s = g_string_new(NULL);

    for (guint i = 0; i < G_N_ELEMENTS(teile); i++) {
        if (leer(teile[i]))
            continue;
        if (s->len > 0)
            g_string_append_c(s, ' ');
        g_string_append(s, teile[i]);
    }

    return g_string_free(s, FALSE);
}

/* Frauen zuerst, sonst in der gegebenen Reihenfolge */
static GPtrArray* reihenfolge(const KontaktEmpfaenger *e, guint n) {
    GPtrArray *liste = g_ptr_array_new();

    for (gint frauen = 1; frauen >= 0; frauen--)
        for (guint i = 0; i < n; i++)
            if ((e[i].person && g_strcmp0(e[i].geschlecht, "w") == 0) == (frauen == 1))
                g_ptr_array_add(liste, (gpointer)&e[i]);

    return liste;
}

static const gchar* anredezeile(const KontaktEmpfaenger *e) {
    gboolean anwalt = e->beruf != NULL && g_str_has_prefix(e->beruf, "Rechtsanw");

    if (g_strcmp0(e->geschlecht, "m") == 0)
        return anwalt ? "Herrn Rechtsanwalt" : "Herrn";
    if (g_strcmp0(e->geschlecht, "w") == 0)
        return anwalt ? "Frau Rechtsanwältin" : "Frau";

    return NULL;
}

gchar* kontakt_adressblock(const KontaktEmpfaenger *e, guint n, const gchar *vermerk, const gchar *adressat,
        const gchar *zusatz, const gchar *bei, const KontaktPost *post, gboolean postfach,
        const KontaktEmpfaenger *vertreter) {
    GString *s = g_string_new(NULL);

    zeile(s, vermerk);
    if (!leer(adressat))
        zeile(s, adressat);
    else {
        GPtrArray *liste = reihenfolge(e, n);

        for (guint i = 0; i < liste->len; i++) {
            const KontaktEmpfaenger *x = g_ptr_array_index(liste, i);

            if (x->person) {
                g_autofree gchar *name = verbinden(x->titel, x->vorname, x->adel, x->name);

                zeile(s, anredezeile(x));
                zeile(s, name);
            } else
                zeile(s, x->organisation);
        }
        g_ptr_array_unref(liste);
    }
    if (vertreter != NULL) {
        g_autofree gchar *name = verbinden(vertreter->titel, vertreter->vorname, vertreter->adel, vertreter->name);
        g_autofree gchar *an = verbinden("z. Hd.", anredezeile(vertreter), name, NULL);

        zeile(s, an);
    }
    zeile(s, zusatz);
    zeile(s, bei);

    if (post != NULL) {
        gboolean fach = !leer(post->pf_nr) && (postfach || leer(post->strasse));
        g_autofree gchar *erste = fach ? verbinden("Postfach", post->pf_nr, NULL, NULL) : g_strdup(post->strasse);
        g_autofree gchar *stadt = verbinden(fach && !leer(post->pf_plz) ? post->pf_plz : post->plz,
                fach && !leer(post->pf_ort) ? post->pf_ort : post->ort, NULL, NULL);

        zeile(s, erste);
        zeile(s, stadt);
        if (!leer(post->land) && g_ascii_strcasecmp(post->land, "D") != 0 &&
                g_ascii_strcasecmp(post->land, "DE") != 0 && g_ascii_strcasecmp(post->land, "Deutschland") != 0)
            zeile(s, post->land);
    }

    return g_string_free(s, FALSE);
}

gchar* kontakt_briefanrede(const KontaktEmpfaenger *e, guint n) {
    static const gchar *allgemein = "Sehr geehrte Damen und Herren,";
    GString *s = g_string_new(NULL);
    GPtrArray *liste = reihenfolge(e, n);

    for (guint i = 0; i < liste->len; i++) {
        const KontaktEmpfaenger *x = g_ptr_array_index(liste, i);
        const gchar *wie = NULL;

        if (!x->person) {
            g_ptr_array_unref(liste);
            g_string_free(s, TRUE);

            return g_strdup(allgemein);
        }
        if (g_strcmp0(x->geschlecht, "w") == 0)
            wie = s->len == 0 ? "Sehr geehrte Frau" : "sehr geehrte Frau";
        else if (g_strcmp0(x->geschlecht, "m") == 0)
            wie = s->len == 0 ? "Sehr geehrter Herr" : "sehr geehrter Herr";

        /* ohne Geschlecht mit vollem Namen */
        g_autofree gchar *teil = wie != NULL ? verbinden(wie, x->titel, x->adel, x->name)
                : verbinden(s->len == 0 ? "Guten Tag" : "guten Tag", x->titel, x->vorname, x->name);

        if (s->len > 0)
            g_string_append(s, ", ");
        g_string_append(s, teil);
    }
    g_ptr_array_unref(liste);
    if (s->len == 0) {
        g_string_free(s, TRUE);

        return g_strdup(allgemein);
    }
    g_string_append_c(s, ',');

    return g_string_free(s, FALSE);
}

gchar* kontakt_anrede_ansprechpartner(const gchar *geschlecht, const gchar *name) {
    static const gchar *zusaetze[] = { "von", "van", "de", "der", "den", "zu", "vom", "zur", "le", "la" };
    gboolean frau = g_strcmp0(geschlecht, "w") == 0;

    if (leer(name) || (!frau && g_strcmp0(geschlecht, "m") != 0))
        return NULL;

    g_auto(GStrv) teile = g_strsplit(name, " ", -1);
    g_autoptr(GPtrArray) worte = g_ptr_array_new();

    for (guint i = 0; teile[i] != NULL; i++)
        if (teile[i][0] != '\0')
            g_ptr_array_add(worte, teile[i]);
    if (worte->len == 0)
        return NULL;

    /* Nachname: das letzte Wort und die Namenszusätze davor */
    guint erster = worte->len - 1;

    while (erster > 0) {
        gboolean zusatz = FALSE;

        for (guint k = 0; k < G_N_ELEMENTS(zusaetze); k++)
            zusatz = zusatz || strcmp(g_ptr_array_index(worte, erster - 1), zusaetze[k]) == 0;
        if (!zusatz)
            break;
        erster--;
    }

    GString *s = g_string_new(frau ? "sehr geehrte Frau" : "sehr geehrter Herr");

    for (guint i = 0; i < worte->len; i++) {
        const gchar *wort = g_ptr_array_index(worte, i);

        if (i >= erster || g_str_has_prefix(wort, "Dr.") || g_str_has_prefix(wort, "Prof."))
            g_string_append_printf(s, " %s", wort);
    }
    g_string_append_c(s, ',');

    return g_string_free(s, FALSE);
}
