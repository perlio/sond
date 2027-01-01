/*
 sond (test_main.c) - Akten, Beweisstücke, Unterlagen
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

/*
 * Zentrales main() fuer alle GLib-Testing-Unit-Tests (Makefile-Target
 * "test"). Jede test_*.c-Datei bringt nur noch eine *_register()-Funktion
 * mit (kein eigenes main() mehr) - hier eintragen, wenn eine neue
 * Test-Datei hinzukommt.
 */

#include <glib.h>

void test_sond_graph_property_register(void);
void test_sond_graph_node_register(void);
void test_sond_graph_db_filter_register(void);
void test_sond_mime_register(void);
void test_sond_text_extract_register(void);
void test_dbase_zond_register(void);
void test_anbindung_register(void);
void test_anbindung_zaehlung_register(void);
void test_tvfm_item_register(void);
void test_tvfm_search_register(void);
void test_tvfm_container_register(void);
void test_viewer_pdf_document_register(void);
void test_projekt_pflege_register(void);
void test_tvfm_index_sync_register(void);
void test_sond_password_register(void);
void test_tvfm_passwort_register(void);
void test_tvfm_status_register(void);
void test_akte_lease_register(void);
void test_projekt_index_register(void);
void test_index_nodes_register(void);
void test_tvfm_fileparts_register(void);
void test_process_teile_register(void);
void test_akten_merkliste_register(void);
void test_fileparts_root_register(void);
void test_sond_rvg_register(void);
void test_sond_vormerkung_register(void);
void test_sond_konto_register(void);
void test_sond_buchung_register(void);
void test_sond_kontakt_adresse_register(void);
void test_sond_dokument_register(void);
void test_sond_aufgabe_register(void);
void test_sond_posteingang_register(void);
void test_sond_imap_register(void);
void test_sond_mail_register(void);
void test_sond_nachricht_register(void);

int
main(int argc, char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    test_sond_graph_property_register();
    test_sond_graph_node_register();
    test_sond_graph_db_filter_register();
    test_sond_mime_register();
    test_sond_text_extract_register();
    test_dbase_zond_register();
    test_anbindung_register();
    test_anbindung_zaehlung_register();
    test_tvfm_item_register();
    test_tvfm_search_register();
    test_tvfm_container_register();
    test_viewer_pdf_document_register();
    test_projekt_pflege_register();
    test_tvfm_index_sync_register();
    test_sond_password_register();
    test_tvfm_passwort_register();
    test_tvfm_status_register();
    test_akte_lease_register();
    test_projekt_index_register();
    test_index_nodes_register();
    test_tvfm_fileparts_register();
    test_process_teile_register();
    test_akten_merkliste_register();
    test_fileparts_root_register();
    test_sond_rvg_register();
    test_sond_vormerkung_register();
    test_sond_konto_register();
    test_sond_buchung_register();
    test_sond_kontakt_adresse_register();
    test_sond_dokument_register();
    test_sond_aufgabe_register();
    test_sond_posteingang_register();
    test_sond_imap_register();
    test_sond_mail_register();
    test_sond_nachricht_register();

    return g_test_run();
}
