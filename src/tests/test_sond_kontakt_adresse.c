/*
 sond (test_sond_kontakt_adresse.c) - Akten, Beweisstücke, Unterlagen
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

#include <glib.h>

#include "../sond_client/modules/kontakt/sond_kontakt_adresse.h"

static const KontaktEmpfaenger MANN = { TRUE, "m", "Dr.", "Max", NULL, "Muster", NULL, NULL };
static const KontaktEmpfaenger FRAU = { TRUE, "w", NULL, "Erika", "von", "Muster", NULL, NULL };
static const KontaktPost POST = { "Musterweg 1", "53111", "Bonn", "D", "12 34", "53001", NULL };

static void pruefen(gchar *ist, const gchar *soll) {
    g_assert_cmpstr(ist, ==, soll);
    g_free(ist);
}

static void test_person(void) {
    pruefen(kontakt_adressblock(&MANN, 1, NULL, NULL, NULL, NULL, &POST, FALSE, NULL),
            "Herrn\nDr. Max Muster\nMusterweg 1\n53111 Bonn");
    pruefen(kontakt_briefanrede(&MANN, 1), "Sehr geehrter Herr Dr. Muster,");
}

static void test_postfach(void) {
    pruefen(kontakt_adressblock(&FRAU, 1, "Einschreiben", NULL, NULL, NULL, &POST, TRUE, NULL),
            "Einschreiben\nFrau\nErika von Muster\nPostfach 12 34\n53001 Bonn");
}

static void test_bei(void) {
    static const KontaktPost ausland = { "Rue 1", "1000", "Brüssel", "Belgien", NULL, NULL, NULL };

    pruefen(kontakt_adressblock(&MANN, 1, NULL, NULL, "Zelle 3", "c/o Erika Muster", &ausland, TRUE, NULL),
            "Herrn\nDr. Max Muster\nZelle 3\nc/o Erika Muster\nRue 1\n1000 Brüssel\nBelgien");
}

static void test_gemeinsam(void) {
    const KontaktEmpfaenger beide[] = { MANN, FRAU };

    pruefen(kontakt_adressblock(beide, 2, NULL, NULL, NULL, NULL, &POST, FALSE, NULL),
            "Frau\nErika von Muster\nHerrn\nDr. Max Muster\nMusterweg 1\n53111 Bonn");
    pruefen(kontakt_briefanrede(beide, 2), "Sehr geehrte Frau von Muster, sehr geehrter Herr Dr. Muster,");
}

static void test_organisation(void) {
    static const KontaktEmpfaenger amt = { FALSE, NULL, NULL, NULL, NULL, NULL, NULL,
            "Amtsgericht Musterstadt\nGrundbuchamt" };

    pruefen(kontakt_adressblock(&amt, 1, NULL, NULL, NULL, NULL, NULL, FALSE, NULL),
            "Amtsgericht Musterstadt\nGrundbuchamt");
    pruefen(kontakt_briefanrede(&amt, 1), "Sehr geehrte Damen und Herren,");
    pruefen(kontakt_adressblock(&amt, 1, NULL, "An das\nAmtsgericht", NULL, NULL, NULL, FALSE, NULL),
            "An das\nAmtsgericht");
}

static void test_anwalt(void) {
    static const KontaktEmpfaenger ra = { TRUE, "w", NULL, "Erika", NULL, "Muster", "Rechtsanwältin", NULL };
    static const KontaktEmpfaenger ohne = { TRUE, NULL, NULL, "Kim", NULL, "Muster", NULL, NULL };

    pruefen(kontakt_adressblock(&ra, 1, NULL, NULL, NULL, NULL, NULL, FALSE, NULL),
            "Frau Rechtsanwältin\nErika Muster");
    pruefen(kontakt_briefanrede(&ohne, 1), "Guten Tag Kim Muster,");
}

static void test_ansprechpartner(void) {
    static const KontaktEmpfaenger firma = { FALSE, NULL, NULL, NULL, NULL, NULL, NULL, "Muster AG" };

    pruefen(kontakt_adressblock(&firma, 1, NULL, NULL, NULL, NULL, &POST, FALSE, &FRAU),
            "Muster AG\nz. Hd. Frau Erika von Muster\nMusterweg 1\n53111 Bonn");
}

static void test_anrede_ansprechpartner(void) {
    pruefen(kontakt_anrede_ansprechpartner("w", "Erika Muster"), "sehr geehrte Frau Muster,");
    pruefen(kontakt_anrede_ansprechpartner("m", "Dr. Max von der  Muster"),
            "sehr geehrter Herr Dr. von der Muster,");
    pruefen(kontakt_anrede_ansprechpartner("m", "Muster"), "sehr geehrter Herr Muster,");
    g_assert_null(kontakt_anrede_ansprechpartner("", "Poststelle"));
    g_assert_null(kontakt_anrede_ansprechpartner("w", " "));
}

void test_sond_kontakt_adresse_register(void) {
    g_test_add_func("/sond_kontakt_adresse/anrede_ansprechpartner", test_anrede_ansprechpartner);
    g_test_add_func("/sond_kontakt_adresse/ansprechpartner", test_ansprechpartner);
    g_test_add_func("/sond_kontakt_adresse/person", test_person);
    g_test_add_func("/sond_kontakt_adresse/postfach", test_postfach);
    g_test_add_func("/sond_kontakt_adresse/bei", test_bei);
    g_test_add_func("/sond_kontakt_adresse/gemeinsam", test_gemeinsam);
    g_test_add_func("/sond_kontakt_adresse/organisation", test_organisation);
    g_test_add_func("/sond_kontakt_adresse/anwalt", test_anwalt);
}
