/*
 sond (sond_kalender_frist.c) - Akten, Beweisstücke, Unterlagen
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

#include "../../../sond_eingang_zettel.h"
#include "sond_kalender_frist.h"
#include "sond_kalender_hilfen.h"
#include "../vorrat/sond_aufgabe_server.h"
#include "../vorrat/sond_aufgabe.h"
#include "../schriftverkehr/sond_schriftverkehr.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"
#include "../../../gtk4/sond_datum_feld.h"
#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_graph/sond_graph_edge.h"

#include <string.h>
#include <stdio.h>

#define LOCK_GRUND "Bearbeitung"

typedef struct {
    SondClient *client;
    GtkWidget *fenster;
    gint64 id;                  /* 0 = neu */
    SondGraphNode *node;
    gboolean gesperrt;
    gboolean frist;             /* sonst Wiedervorlage */
    gint64 akte_id;
    gint64 edge_id;
    gchar *ende_alt;
    gchar *beginn_alt;
    GtkWidget *dd_sb;           /* genau ein Sachbearbeiter */
    GPtrArray *sb_namen;        /* Kürzel der Auswahl von dd_sb */
    gchar *akte_sb;             /* Sachbearbeiter der Akte, wird vorgeschlagen */

    GtkWidget *l_akte;
    GtkWidget *e_beginn;        /* nur Frist: Fristbeginn */
    GtkWidget *e_ende_datum;
    GtkWidget *e_ende_zeit;     /* nur Frist */
    GtkWidget *chk_tagesende;   /* nur Frist */
    GtkWidget *e_grund;
    GtkWidget *e_ausloeser;     /* nur Frist */
    GtkWidget *l_meldung;
    GtkWidget *btn_ok;
    gint erledigen;             /* nur Frist, beim Speichern: 1 erledigt, -1 wieder offen */

    KalenderTerminFertig fertig;
    gpointer fertig_data;
    gint64 anlass_id;           /* Dokument, das einen neuen Termin ausgelöst hat, sonst 0 */
    gboolean anlass_loesen;     /* beim Speichern die Verbindung zum Dokument lösen */
    guint lfd_nr, year;         /* der Akte */
    gchar *datei;               /* des auslösenden Dokuments */
    GtkWidget *l_anlass, *btn_oeffnen, *btn_entfernen;
    GArray *neue;               /* gint64: hier die Knoten-ID eines neuen Termins anhängen */
} Dlg;

static void meldung(Dlg *d, const gchar *text, gboolean fehler) {
    gtk_label_set_text(GTK_LABEL(d->l_meldung), text ? text : "");
    if (fehler)
        gtk_widget_add_css_class(d->l_meldung, "error");
    else
        gtk_widget_remove_css_class(d->l_meldung, "error");
}

static void entsperren(Dlg *d) {
    if (d->gesperrt && d->id > 0) {
        GError *error = NULL;

        if (!sond_client_unlock_node(d->client, d->id, &error))
            g_warning("Termin %" G_GINT64_FORMAT " nicht entsperrt: %s", d->id, error ? error->message : "?");
        g_clear_error(&error);
        d->gesperrt = FALSE;
    }
}

static void on_destroy(GtkWidget *w, gpointer user_data) {
    Dlg *d = user_data;

    entsperren(d);
    if (d->node)
        g_object_unref(d->node);
    g_free(d->ende_alt);
    g_free(d->beginn_alt);
    if (d->sb_namen)
        g_ptr_array_unref(d->sb_namen);
    if (d->neue)
        g_array_unref(d->neue);
    g_free(d->akte_sb);
    g_free(d->datei);
    g_free(d);
}

static void fertig_schliessen(Dlg *d, gboolean aenderung) {
    KalenderTerminFertig fertig = aenderung ? d->fertig : NULL;
    gpointer daten = d->fertig_data;

    entsperren(d);
    gtk_window_destroy(GTK_WINDOW(d->fenster));
    if (fertig)
        fertig(daten);
}

static GPtrArray* sb_gewaehlt(Dlg *d) {
    GPtrArray *liste = g_ptr_array_new_with_free_func(g_free);

    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d->dd_sb));

    if (i != GTK_INVALID_LIST_POSITION && i < d->sb_namen->len)
        g_ptr_array_add(liste, g_strdup(g_ptr_array_index(d->sb_namen, i)));

    return liste;
}

static gchar* datum_in_tagen(gint tage) {
    GDateTime *jetzt = g_date_time_new_now_local();
    GDate *datum = g_date_new_dmy((GDateDay)g_date_time_get_day_of_month(jetzt),
            (GDateMonth)g_date_time_get_month(jetzt), (GDateYear)g_date_time_get_year(jetzt));
    gchar *iso;

    g_date_add_days(datum, (guint)tage);
    iso = g_strdup_printf("%04d-%02d-%02d", (gint)g_date_get_year(datum), (gint)g_date_get_month(datum),
            (gint)g_date_get_day(datum));
    g_date_free(datum);
    g_date_time_unref(jetzt);

    return iso;
}

/* ========================================================================
 * Speichern
 * ======================================================================== */

/* die Kanten eines neuen Termins: von der Akte und, wenn es eines gibt, zum auslösenden Dokument */
static gboolean kanten_anlegen(SondClient *client, gint64 id, gint64 akte_id, gint64 anlass_id,
        gint64 *edge_id, GError **error) {
    SondGraphEdge *kante = sond_graph_edge_new();
    gboolean ok;

    sond_graph_edge_set_label(kante, "Termin");
    sond_graph_edge_set_source_id(kante, akte_id);
    sond_graph_edge_set_target_id(kante, id);
    ok = sond_client_save_edge(client, kante, error);
    if (ok && edge_id)
        *edge_id = sond_graph_edge_get_id(kante);
    g_object_unref(kante);
    if (ok && anlass_id > 0) {
        kante = sond_graph_edge_new();
        sond_graph_edge_set_label(kante, "Anlass");
        sond_graph_edge_set_source_id(kante, id);
        sond_graph_edge_set_target_id(kante, anlass_id);
        ok = sond_client_save_edge(client, kante, error);
        g_object_unref(kante);
    }

    return ok;
}

static void on_ok_clicked(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    GPtrArray *sb = NULL;
    gchar *ende_datum = NULL, *beginn_datum = NULL, *zeit = NULL, *beginn = NULL, *ende = NULL;
    gchar *heute = kal_heute_iso();
    gint erledigen = d->erledigen;

    d->erledigen = 0;
    meldung(d, "", FALSE);

    ende_datum = kal_datum_zu_iso(gtk_editable_get_text(GTK_EDITABLE(d->e_ende_datum)));
    if (ende_datum == NULL) {
        meldung(d, d->frist ? "Fristablauf: Das Datum ist nicht lesbar (TT.MM.JJJJ)."
                : "Das Datum ist nicht lesbar (TT.MM.JJJJ).", TRUE);
        goto ende;
    }

    if (d->frist) {
        beginn_datum = kal_datum_zu_iso(gtk_editable_get_text(GTK_EDITABLE(d->e_beginn)));
        if (beginn_datum == NULL) {
            meldung(d, "Fristbeginn: Das Datum ist nicht lesbar (TT.MM.JJJJ).", TRUE);
            goto ende;
        }
        if (gtk_check_button_get_active(GTK_CHECK_BUTTON(d->chk_tagesende))) {
            zeit = g_strdup("23:59");
        } else {
            zeit = kal_zeit_zu_text(gtk_editable_get_text(GTK_EDITABLE(d->e_ende_zeit)));
            if (zeit == NULL) {
                meldung(d, "Fristablauf: Die Uhrzeit ist nicht lesbar (HH:MM).", TRUE);
                goto ende;
            }
        }
        beginn = g_strdup_printf("%sT00:00", beginn_datum);
        ende = g_strdup_printf("%sT%s", ende_datum, zeit);
        if (strcmp(ende, beginn) < 0) {
            meldung(d, "Der Fristablauf liegt vor dem Fristbeginn.", TRUE);
            goto ende;
        }
    } else {
        ende = g_strdup_printf("%sT23:59", ende_datum);
        /* Beginn: bei einer neuen Wiedervorlage der Tag selbst, sonst der bisherige, solange er nicht
         * nach dem neuen Ende liegt */
        if (d->beginn_alt != NULL && d->beginn_alt[0] != '\0' && strncmp(d->beginn_alt, ende_datum, 10) <= 0)
            beginn = g_strdup(d->beginn_alt);
        else
            beginn = g_strdup_printf("%sT00:00", ende_datum);

        /* Ein neues oder geändertes Datum darf nicht vergangen sein; heute heißt "vorlegen" */
        if (g_strcmp0(ende, d->ende_alt) != 0 && strncmp(ende_datum, heute, 10) < 0) {
            meldung(d, "Eine Wiedervorlage darf nicht in der Vergangenheit liegen.", TRUE);
            goto ende;
        }
    }

    SondGraphNode *node = d->node ? d->node : sond_graph_node_new();

    sb = sb_gewaehlt(d);
    sond_graph_node_set_label(node, "Termin");
    kal_eigenschaft_setzen(node, "typ", d->frist ? "Frist" : "Wiedervorlage");
    kal_eigenschaft_setzen(node, "beginn", beginn);
    kal_eigenschaft_setzen(node, "ende", ende);

    gchar *grund = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_grund))));

    kal_eigenschaft_setzen(node, "grund", grund);
    g_free(grund);
    sond_graph_node_remove_property(node, "titel");
    if (d->frist) {
        gchar *ausloeser = g_strstrip(g_strdup(gtk_editable_get_text(GTK_EDITABLE(d->e_ausloeser))));

        kal_eigenschaft_setzen(node, "ausloeser", ausloeser);
        g_free(ausloeser);
    } else {
        sond_graph_node_remove_property(node, "ausloeser");
    }
    if (sb->len > 0)
        sond_graph_node_set_property(node, "sb", (const gchar**)sb->pdata, sb->len);
    else
        sond_graph_node_remove_property(node, "sb");

    /* der Vermerk bleibt an der Frist, sie wird nicht gelöscht */
    if (erledigen > 0) {
        g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();
        g_autofree gchar *wann = g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");

        kal_eigenschaft_setzen(node, "erledigt_am", wann);
        kal_eigenschaft_setzen(node, "erledigt_von", sond_client_get_user_id(d->client));
    } else if (erledigen < 0) {
        sond_graph_node_remove_property(node, "erledigt_am");
        sond_graph_node_remove_property(node, "erledigt_von");
    }

    gboolean ok;

    if (d->node == NULL) {
        /* wer vorlegt, steht auf dem Schreibtisch dabei */
        if (!d->frist)
            kal_eigenschaft_setzen(node, "angelegt_von", sond_client_get_user_id(d->client));
        ok = sond_client_create_and_lock_node(d->client, node, LOCK_GRUND, &error);
        if (ok) {
            d->node = node;
            d->id = sond_graph_node_get_id(node);
            d->gesperrt = TRUE;
            ok = kanten_anlegen(d->client, d->id, d->akte_id, d->anlass_id, &d->edge_id,
                    &error);
            if (ok && d->neue)
                g_array_append_val(d->neue, d->id);
            if (!ok) {
                /* Ohne Akte bliebe ein Eintrag zurück, den niemand findet: wieder entfernen */
                GError *e2 = NULL;

                sond_client_delete_node(d->client, node, &e2);
                g_clear_error(&e2);
                d->gesperrt = FALSE;
                g_object_unref(d->node);
                d->node = NULL;
                d->id = 0;
            }
        } else {
            g_object_unref(node);
        }
    } else {
        ok = sond_client_save_node(d->client, node, &error);
        if (ok && d->anlass_loesen)
            ok = sond_schriftverkehr_anlass_setzen(d->client, d->id, 0, &error);
    }

    if (!ok) {
        gchar *m = kal_fehlertext(error);

        meldung(d, m, TRUE);
        g_free(m);
        g_clear_error(&error);
        /* ein späteres "Speichern" soll den Vermerk nicht mitnehmen */
        if (erledigen > 0 && d->node)
            sond_graph_node_remove_property(d->node, "erledigt_am");
        goto ende;
    }
    fertig_schliessen(d, TRUE);

ende:
    if (sb)
        g_ptr_array_unref(sb);
    g_free(ende_datum);
    g_free(beginn_datum);
    g_free(zeit);
    g_free(beginn);
    g_free(ende);
    g_free(heute);
}

/* "@frage" samt den offenen Aufträgen, die an der Frist hängen (g_free); NULL: keine */
static gchar* mit_auftraegen(Dlg *d, const gchar *frage, const gchar *folge) {
    GError *error = NULL;
    g_autofree gchar *liste = sond_aufgabe_server_wahrende(d->client, d->id, &error);

    if (error) {
        g_clear_error(&error);

        return g_strdup_printf("%s\n\nOb Aufträge daran hängen, ließ sich nicht prüfen.", frage);
    }
    if (!liste)
        return NULL;

    return g_strdup_printf("%s\n\nDaran hängen offene Aufträge:\n%s\n\n%s", frage, liste, folge);
}

static void on_erledigt_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl != 0)
        return;
    d->erledigen = 1;
    on_ok_clicked(NULL, d);
}

static void on_erledigt_clicked(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    gint wert = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "wert"));
    g_autofree gchar *frage = wert > 0 ? mit_auftraegen(d, "Frist als erledigt vermerken?",
            "Sie bleiben offen, ohne Frist.") : NULL;

    if (frage) {
        GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", frage);
        const gchar *knoepfe[] = { "Trotzdem erledigen", "Abbrechen", NULL };

        gtk_alert_dialog_set_buttons(dialog, knoepfe);
        gtk_alert_dialog_set_default_button(dialog, 1);
        gtk_alert_dialog_set_cancel_button(dialog, 1);
        gtk_alert_dialog_choose(dialog, GTK_WINDOW(d->fenster), NULL, on_erledigt_antwort, d);
        g_object_unref(dialog);

        return;
    }
    d->erledigen = wert;
    on_ok_clicked(button, d);
}

static void on_loeschen_antwort(GObject *quelle, GAsyncResult *res, gpointer user_data) {
    Dlg *d = user_data;
    GError *error = NULL;
    gint wahl = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(quelle), res, &error);

    g_clear_error(&error);
    if (wahl != 0)
        return;
    if (!sond_client_delete_node(d->client, d->node, &error)) {
        gchar *m = kal_fehlertext(error);

        meldung(d, m, TRUE);
        g_free(m);
        g_clear_error(&error);

        return;
    }
    d->gesperrt = FALSE;
    fertig_schliessen(d, TRUE);
}

static void on_loeschen_clicked(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;
    const gchar *frage = d->frist ?
            "Falsch eingetragene Frist löschen? Eine erledigte Frist bitte nicht löschen, sondern "
            "mit \"Erledigt\" vermerken." : "Diese Wiedervorlage löschen?";
    g_autofree gchar *mehr = d->frist ?
            mit_auftraegen(d, frage, "Sie bleiben offen, ohne Frist.") : NULL;
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", mehr ? mehr : frage);
    const gchar *knoepfe[] = { "Löschen", "Abbrechen", NULL };

    gtk_alert_dialog_set_buttons(dialog, knoepfe);
    gtk_alert_dialog_set_default_button(dialog, 1);
    gtk_alert_dialog_set_cancel_button(dialog, 1);
    gtk_alert_dialog_choose(dialog, GTK_WINDOW(d->fenster), NULL, on_loeschen_antwort, d);
    g_object_unref(dialog);
}

static void on_abbrechen_clicked(GtkButton *button, gpointer user_data) {
    fertig_schliessen(user_data, FALSE);
}

/* ========================================================================
 * Maske
 * ======================================================================== */

static void on_tagesende_toggled(GtkCheckButton *button, gpointer user_data) {
    Dlg *d = user_data;

    gtk_widget_set_sensitive(d->e_ende_zeit, !gtk_check_button_get_active(button));
}

static void zeile(GtkWidget *grid, gint reihe, const gchar *text, GtkWidget *widget) {
    GtkWidget *l = gtk_label_new(text);

    gtk_label_set_xalign(GTK_LABEL(l), 1.0f);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    gtk_grid_attach(GTK_GRID(grid), l, 0, reihe, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, reihe, 1, 1);
    gtk_widget_set_hexpand(widget, TRUE);
}

static GtkWidget* entry_neu(const gchar *platzhalter, gint breite) {
    GtkWidget *e = gtk_entry_new();

    if (platzhalter)
        gtk_entry_set_placeholder_text(GTK_ENTRY(e), platzhalter);
    if (breite > 0)
        gtk_editable_set_width_chars(GTK_EDITABLE(e), breite);

    return e;
}

static void akte_anzeigen(Dlg *d, SondGraphNode *akte) {
    gchar *text = kal_akte_text(akte);

    d->akte_id = sond_graph_node_get_id(akte);
    g_free(d->akte_sb);
    d->akte_sb = sond_graph_node_get_property_string(akte, "sb");
    gtk_label_set_text(GTK_LABEL(d->l_akte), text);
    g_free(text);
}

static void on_anlass_oeffnen(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;

    sond_schriftverkehr_datei_oeffnen(GTK_WINDOW(d->fenster), d->client, d->lfd_nr, d->year,
            d->datei);
}

/* wirkt erst beim Speichern; ein neuer Termin wird dann gar nicht erst verbunden */
static void on_anlass_entfernen(GtkButton *button, gpointer user_data) {
    Dlg *d = user_data;

    if (d->id > 0)
        d->anlass_loesen = TRUE;
    else
        d->anlass_id = 0;
    gtk_label_set_text(GTK_LABEL(d->l_anlass), "keines (wird beim Speichern gelöst)");
    gtk_widget_set_sensitive(d->btn_oeffnen, FALSE);
    gtk_widget_set_sensitive(d->btn_entfernen, FALSE);
}

/* die Zeile "Ausgelöst durch", nur wenn es ein Dokument gibt */
static void anlass_zeile(Dlg *d, SondGraphNode *akte, GtkWidget *grid, gint reihe) {
    SondDokument *dok = NULL;

    if (d->id > 0) {
        GPtrArray *kanten = sond_client_load_edges(d->client, d->id, SOND_AUFGABE_KANTE_ANLASS,
                FALSE, NULL);

        if (kanten && kanten->len) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, 0);

            dok = sond_dokument_aus_knoten(en->node);
        }
        if (kanten)
            g_ptr_array_unref(kanten);
    } else if (d->anlass_id > 0)
        dok = sond_schriftverkehr_laden_dokument(d->client, d->anlass_id, NULL);
    if (!dok)
        return;

    GPtrArray *regnr = akte ? sond_graph_node_get_property(akte, "regnr") : NULL;

    /* Jahr, laufende Nummer */
    if (regnr && regnr->len >= 2) {
        d->year = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 0), NULL, 10);
        d->lfd_nr = (guint) g_ascii_strtoull(g_ptr_array_index(regnr, 1), NULL, 10);
    }
    if (regnr)
        g_ptr_array_unref(regnr);
    d->datei = dok->dateien ? g_strdup(dok->dateien[0]) : NULL;

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    d->l_anlass = gtk_label_new(sond_dokument_titel(dok));
    gtk_label_set_xalign(GTK_LABEL(d->l_anlass), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(d->l_anlass), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(d->l_anlass, TRUE);
    d->btn_oeffnen = gtk_button_new_with_label("Öffnen");
    gtk_widget_set_sensitive(d->btn_oeffnen, d->datei && d->lfd_nr);
    g_signal_connect(d->btn_oeffnen, "clicked", G_CALLBACK(on_anlass_oeffnen), d);
    d->btn_entfernen = gtk_button_new_with_label("Entfernen");
    gtk_widget_set_tooltip_text(d->btn_entfernen,
            "Die Verbindung zum Dokument lösen; das Dokument bleibt");
    g_signal_connect(d->btn_entfernen, "clicked", G_CALLBACK(on_anlass_entfernen), d);
    gtk_box_append(GTK_BOX(box), d->l_anlass);
    gtk_box_append(GTK_BOX(box), d->btn_oeffnen);
    gtk_box_append(GTK_BOX(box), d->btn_entfernen);
    zeile(grid, reihe, "Ausgelöst durch", box);
    sond_dokument_free(dok);
}

static void maske_fuellen(Dlg *d, GPtrArray *sb_alle, const gchar *eigenes) {
    gchar *beginn = NULL, *ende = NULL, *grund = NULL, *ausloeser = NULL, *titel = NULL;
    GPtrArray *sb = NULL;
    gchar *s;

    if (d->node != NULL) {
        beginn = sond_graph_node_get_property_string(d->node, "beginn");
        ende = sond_graph_node_get_property_string(d->node, "ende");
        grund = sond_graph_node_get_property_string(d->node, "grund");
        ausloeser = sond_graph_node_get_property_string(d->node, "ausloeser");
        titel = sond_graph_node_get_property_string(d->node, "titel");
        sb = sond_graph_node_get_property(d->node, "sb");
        if (ende == NULL || ende[0] == '\0')
            ende = g_strdup(beginn);
        d->ende_alt = g_strdup(ende);
        d->beginn_alt = g_strdup(beginn);

        /* Eintrag aus dem Import: der Text stand im Titel, "Wiedervorlage" sagt nichts */
        if ((grund == NULL || grund[0] == '\0') && titel != NULL && g_strcmp0(titel, "Wiedervorlage") != 0 &&
                g_strcmp0(titel, "Frist") != 0) {
            g_free(grund);
            grund = g_strdup(titel);
        }
    } else {
        gchar *heute = kal_heute_iso();

        d->ende_alt = g_strdup("");
        d->beginn_alt = g_strdup("");
        beginn = g_strdup_printf("%sT00:00", heute);
        ende = g_strdup_printf("%sT23:59", heute);
        g_free(heute);
    }

    /* Fällige oder überfällige Wiedervorlage: auf morgen vorschlagen, "Speichern" trägt sie vor */
    if (d->node != NULL && !d->frist && ende != NULL) {
        gchar *heute = kal_heute_iso();

        if (strncmp(ende, heute, 10) <= 0) {
            gchar *morgen = datum_in_tagen(1);

            g_free(ende);
            ende = g_strdup_printf("%sT23:59", morgen);
            g_free(morgen);
            gchar *alt_anzeige = kal_datum_anzeige(d->ende_alt);
            gchar *neu_anzeige = kal_datum_anzeige(ende);
            gchar *text = g_strdup_printf("Fällig seit %s. \"Vortragen\" setzt diese Wiedervorlage auf den %s "
                    "(Datum oben änderbar); \"Löschen\" erledigt sie.", alt_anzeige, neu_anzeige);

            meldung(d, text, FALSE);
            gtk_button_set_label(GTK_BUTTON(d->btn_ok), "Vortragen");
            g_free(text);
            g_free(alt_anzeige);
            g_free(neu_anzeige);
        }
        g_free(heute);
    }

    if (d->frist) {
        s = kal_datum_anzeige(beginn);
        gtk_editable_set_text(GTK_EDITABLE(d->e_beginn), s);
        g_free(s);
        s = kal_zeit_anzeige(ende);
        gtk_editable_set_text(GTK_EDITABLE(d->e_ende_zeit), s);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(d->chk_tagesende), g_strcmp0(s, "23:59") == 0);
        g_free(s);
        on_tagesende_toggled(GTK_CHECK_BUTTON(d->chk_tagesende), d);
        gtk_editable_set_text(GTK_EDITABLE(d->e_ausloeser), ausloeser ? ausloeser : "");
    }
    s = kal_datum_anzeige(ende);
    gtk_editable_set_text(GTK_EDITABLE(d->e_ende_datum), s);
    g_free(s);
    gtk_editable_set_text(GTK_EDITABLE(d->e_grund), grund ? grund : "");

    /* Vorbelegung: bei einem vorhandenen Eintrag seine Sachbearbeiter, sonst der Sachbearbeiter der Akte,
     * ersatzweise das eigene Kürzel */
    const gchar *vorschlag = (d->akte_sb != NULL && d->akte_sb[0] != '\0') ? d->akte_sb : eigenes;

    const gchar *wunsch = (d->node != NULL && sb != NULL && sb->len > 0) ? g_ptr_array_index(sb, 0) : vorschlag;

    for (guint i = 0; wunsch != NULL && i < d->sb_namen->len; i++) {
        if (g_strcmp0(g_ptr_array_index(d->sb_namen, i), wunsch) == 0)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(d->dd_sb), i);
    }

    g_free(beginn);
    g_free(ende);
    g_free(grund);
    g_free(ausloeser);
    g_free(titel);
    if (sb)
        g_ptr_array_unref(sb);
}

static void fehler_zeigen(GtkWindow *parent, const gchar *text) {
    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", text);

    gtk_alert_dialog_show(dialog, parent);
    g_object_unref(dialog);
}

static void dialog_zeigen(GtkWindow *parent, SondClient *client, gint64 termin_id, gboolean frist,
        gint64 akte_id, gint64 anlass_id, GArray *neue, KalenderTerminFertig fertig,
        gpointer user_data, const gchar *zugestellt) {
    Dlg *d = g_new0(Dlg, 1);
    GError *error = NULL;
    SondGraphNode *akte = NULL;

    d->client = client;
    d->id = termin_id;
    d->frist = frist;
    d->fertig = fertig;
    d->fertig_data = user_data;
    d->anlass_id = anlass_id;

    if (termin_id > 0) {
        /* Vorhandenen Eintrag sperren, frisch laden und seine Akte suchen */
        gchar *von = NULL;

        if (!sond_client_lock_node_ex(client, termin_id, LOCK_GRUND, &von, NULL, NULL, &error)) {
            gchar *text = (von != NULL && von[0] != '\0') ? g_strdup_printf("Wird gerade von %s bearbeitet.", von)
                    : g_strdup(error ? error->message : "Der Eintrag ist gesperrt.");

            fehler_zeigen(parent, text);
            g_free(text);
            g_free(von);
            g_clear_error(&error);
            g_free(d);

            return;
        }
        g_free(von);
        d->gesperrt = TRUE;
        d->node = sond_client_load_node(client, termin_id, &error);
        if (d->node == NULL) {
            fehler_zeigen(parent, error ? error->message : "Eintrag nicht lesbar.");
            g_clear_error(&error);
            entsperren(d);
            g_free(d);

            return;
        }
        gchar *typ = sond_graph_node_get_property_string(d->node, "typ");

        d->frist = g_strcmp0(typ, "Frist") == 0;
        g_free(typ);

        GPtrArray *kanten = sond_client_load_edges(client, termin_id, "Termin", TRUE, NULL);

        if (kanten != NULL && kanten->len > 0) {
            SondClientEdgeNode *en = g_ptr_array_index(kanten, 0);

            akte = g_object_ref(en->node);
            d->edge_id = sond_graph_edge_get_id(en->edge);
        }
        if (kanten != NULL)
            g_ptr_array_unref(kanten);
    } else {
        akte = akte_id > 0 ? sond_client_load_node(client, akte_id, &error) : NULL;
        g_clear_error(&error);
        if (akte == NULL) {
            fehler_zeigen(parent, "Die Akte ist nicht lesbar.");
            g_free(d);

            return;
        }
    }

    d->neue = neue ? g_array_ref(neue) : NULL;
    d->fenster = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(d->fenster), d->frist ? (termin_id > 0 ? "Frist" : "Neue Frist")
            : (termin_id > 0 ? "Wiedervorlage" : "Neue Wiedervorlage"));
    gtk_window_set_modal(GTK_WINDOW(d->fenster), TRUE);
    gtk_window_set_transient_for(GTK_WINDOW(d->fenster), parent);
    gtk_window_set_default_size(GTK_WINDOW(d->fenster), 480, -1);
    g_signal_connect(d->fenster, "destroy", G_CALLBACK(on_destroy), d);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *grid = gtk_grid_new();

    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);

    gint r = 0;

    d->l_akte = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(d->l_akte), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(d->l_akte), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(d->l_akte, "heading");
    zeile(grid, r++, "Akte", d->l_akte);

    d->e_ende_datum = sond_datum_feld_new();
    if (d->frist) {
        GtkWidget *ende_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

        d->e_ende_zeit = entry_neu("HH:MM", 6);
        d->chk_tagesende = gtk_check_button_new_with_label("bis Tagesende");
        g_signal_connect(d->chk_tagesende, "toggled", G_CALLBACK(on_tagesende_toggled), d);
        gtk_box_append(GTK_BOX(ende_box), d->e_ende_datum);
        gtk_box_append(GTK_BOX(ende_box), d->e_ende_zeit);
        gtk_box_append(GTK_BOX(ende_box), d->chk_tagesende);
        zeile(grid, r++, "Fristablauf", ende_box);
        d->e_beginn = sond_datum_feld_new();
        zeile(grid, r++, "Fristbeginn", d->e_beginn);
    } else {
        zeile(grid, r++, "Wiedervorlage am", d->e_ende_datum);
    }

    d->e_grund = entry_neu(d->frist ? "z. B. Revisionsbegründung, Einspruch, Klage" : "z. B. Akte da?", 0);
    zeile(grid, r++, d->frist ? "Grund" : "Grund (optional)", d->e_grund);
    if (d->frist) {
        d->e_ausloeser = entry_neu("z. B. Urteilszustellung am 23.12.2026", 0);
        zeile(grid, r++, "Auslöser", d->e_ausloeser);
    }

    gchar *eigenes = NULL;
    GPtrArray *sb_alle = kal_sb_kuerzel_laden(client, &eigenes);
    GtkWidget *sb_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

    /* Jeweils genau ein Sachbearbeiter; für mehrere gibt es mehrere Einträge */
    GtkStringList *namen = gtk_string_list_new(NULL);

    d->sb_namen = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; i < sb_alle->len; i++) {
        gtk_string_list_append(namen, g_ptr_array_index(sb_alle, i));
        g_ptr_array_add(d->sb_namen, g_strdup(g_ptr_array_index(sb_alle, i)));
    }
    /* Ehemaliger Sachbearbeiter eines vorhandenen Eintrags bleibt wählbar */
    if (d->node != NULL) {
        gchar *alt = sond_graph_node_get_property_string(d->node, "sb");

        if (alt != NULL && alt[0] != '\0') {
            gboolean da = FALSE;

            for (guint i = 0; i < d->sb_namen->len; i++)
                da = da || g_strcmp0(g_ptr_array_index(d->sb_namen, i), alt) == 0;
            if (!da) {
                gtk_string_list_append(namen, alt);
                g_ptr_array_add(d->sb_namen, g_strdup(alt));
            }
        }
        g_free(alt);
    }
    d->dd_sb = gtk_drop_down_new(G_LIST_MODEL(namen), NULL);
    gtk_box_append(GTK_BOX(sb_box), d->dd_sb);

    zeile(grid, r++, d->frist ? "Sachbearbeiter" : "Vorlage an", sb_box);
    anlass_zeile(d, akte, grid, r++);
    gtk_box_append(GTK_BOX(box), grid);

    d->l_meldung = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(d->l_meldung), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(d->l_meldung), TRUE);
    gtk_box_append(GTK_BOX(box), d->l_meldung);

    GtkWidget *knoepfe = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *btn_loeschen = gtk_button_new_with_label("Löschen");

    gtk_widget_set_sensitive(btn_loeschen, termin_id > 0);
    g_signal_connect(btn_loeschen, "clicked", G_CALLBACK(on_loeschen_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), btn_loeschen);

    if (d->frist && termin_id > 0 && d->node != NULL) {
        g_autofree gchar *am = sond_graph_node_get_property_string(d->node, "erledigt_am");
        GtkWidget *btn = gtk_button_new_with_label(am ? "Wieder öffnen" : "Erledigt");

        g_object_set_data(G_OBJECT(btn), "wert", GINT_TO_POINTER(am ? -1 : 1));
        g_signal_connect(btn, "clicked", G_CALLBACK(on_erledigt_clicked), d);
        gtk_box_append(GTK_BOX(knoepfe), btn);
        if (am) {
            g_autofree gchar *von = sond_graph_node_get_property_string(d->node, "erledigt_von");
            g_autofree gchar *tag = kal_datum_anzeige(am);
            GHashTable *konten = kal_sb_konten_laden(client);
            const gchar *kuerzel = von ? g_hash_table_lookup(konten, von) : NULL;
            g_autofree gchar *text = g_strdup_printf("Erledigt am %s%s%s", tag,
                    von ? " von " : "", kuerzel ? kuerzel : (von ? von : ""));

            meldung(d, text, FALSE);
            g_hash_table_destroy(konten);
        }
    }

    GtkWidget *abstand = gtk_label_new("");

    gtk_widget_set_hexpand(abstand, TRUE);
    gtk_box_append(GTK_BOX(knoepfe), abstand);

    GtkWidget *btn_abbrechen = gtk_button_new_with_label("Abbrechen");

    g_signal_connect(btn_abbrechen, "clicked", G_CALLBACK(on_abbrechen_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), btn_abbrechen);
    d->btn_ok = gtk_button_new_with_label("Speichern");
    gtk_widget_add_css_class(d->btn_ok, "suggested-action");
    g_signal_connect(d->btn_ok, "clicked", G_CALLBACK(on_ok_clicked), d);
    gtk_box_append(GTK_BOX(knoepfe), d->btn_ok);
    gtk_box_append(GTK_BOX(box), knoepfe);

    gtk_window_set_child(GTK_WINDOW(d->fenster), box);
    gtk_window_set_default_widget(GTK_WINDOW(d->fenster), d->btn_ok);

    if (akte != NULL) {
        akte_anzeigen(d, akte);
        g_object_unref(akte);
    } else {
        gtk_label_set_text(GTK_LABEL(d->l_akte), "(Akte nicht gefunden)");
    }
    maske_fuellen(d, sb_alle, eigenes);
    g_ptr_array_unref(sb_alle);
    g_free(eigenes);
    if (zugestellt && d->frist && !termin_id) {
        g_autofree gchar *tag = sond_eingang_datum_anzeige(zugestellt);
        g_autofree gchar *ausloeser = g_strdup_printf("Zustellung am %s", tag);

        gtk_editable_set_text(GTK_EDITABLE(d->e_beginn), tag);
        gtk_editable_set_text(GTK_EDITABLE(d->e_ausloeser), ausloeser);
    }

    gtk_window_present(GTK_WINDOW(d->fenster));
}

void kalender_wvfrist_dialog(GtkWindow *parent, SondClient *client, gint64 termin_id, gboolean frist,
        gint64 akte_id, KalenderTerminFertig fertig, gpointer user_data) {
    dialog_zeigen(parent, client, termin_id, frist, akte_id, 0, NULL, fertig, user_data, NULL);
}

void kalender_wvfrist_dialog_anlass(GtkWindow *parent, SondClient *client, gboolean frist,
        gint64 akte_id, gint64 dokument_id, const gchar *zugestellt, GArray *neue,
        KalenderTerminFertig fertig, gpointer user_data) {
    /* nur eine Frist bezieht sich auf ein Dokument */
    dialog_zeigen(parent, client, 0, frist, akte_id, frist ? dokument_id : 0, neue, fertig,
            user_data, zugestellt);
}
