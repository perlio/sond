/*
 sond (sond_bearbeiten_fenster.h) - Akten, Beweisstücke, Unterlagen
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

/* Das Fenster "Akte bearbeiten": Anlass, Fristen und Wiedervorlagen, Aufträge. Alle Einstiege
 * (Verfügen, Stapel, Seite "Aufträge") nutzen es; sie füllen den Anlass und
 * bestimmen die Knöpfe. Fristen werden sofort gespeichert, Aufträge erst mit einem Knopf. */

#ifndef SOND_BEARBEITEN_FENSTER_H
#define SOND_BEARBEITEN_FENSTER_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_auftrag_maske.h"
#include "../schriftverkehr/sond_dokument.h"

G_BEGIN_DECLS

typedef struct _SondBearbeiten SondBearbeiten;

/* speichert die Aufträge aus der Maske (@aufgaben darf ergänzt werden); FALSE mit @error: das
 * Fenster bleibt offen und zeigt die Meldung */
typedef gboolean (*SondBearbeitenHandlung)(SondBearbeiten *b, GPtrArray *aufgaben,
		gpointer data, GError **error);

/* @dokument_id > 0: das Dokument, um das es geht; neue Fristen beziehen sich darauf.
 * Oben stehen Aktenzeichen und Kurzbezeichnung, darunter @zusatz (nullable). Wird mit dem Fenster
 * freigegeben. */
SondBearbeiten* sond_bearbeiten_new(SondClient *client, gint64 akte_id, guint lfd_nr,
		guint year, gint64 dokument_id, const gchar *zusatz);

GtkWindow* sond_bearbeiten_fenster(SondBearbeiten *b);
/* leere Box unter dem Kopf, für den Anlass */
GtkWidget* sond_bearbeiten_anlass(SondBearbeiten *b);
SondAuftragMaske* sond_bearbeiten_maske(SondBearbeiten *b);

/* "12/26 Müller ./. Meier" (g_free) */
gchar* sond_anlass_akte_zeile(SondClient *client, gint64 akte_id, guint lfd_nr, guint year);
/* zeigt das Dokument in @box: Herkunft, Dateien zum Öffnen, bei einem Eingang den
 * Fristenvermerk und die Zustellung. @oeffenbar: die Akte ist bekannt; @zustellung (nullable)
 * ersetzt den Zustellungstext */
void sond_anlass_dokument(GtkWidget *box, SondClient *client, guint lfd_nr, guint year,
		gboolean oeffenbar, const SondDokument *d, GtkWidget *zustellung);

/* der Zustelltag (g_free), mit dem eine neue Frist vorbelegt wird */
void sond_bearbeiten_set_zugestellt(SondBearbeiten *b, gchar* (*tag)(gpointer), gpointer data);
/* nach jeder Änderung an einer Frist oder Wiedervorlage */
void sond_bearbeiten_set_geaendert(SondBearbeiten *b, void (*geaendert)(gpointer),
		gpointer data);

/* die Sachbearbeiter-Häkchen der Stapel-Seite; ohne sie gilt die Vorgabe */
void sond_bearbeiten_set_haken(SondBearbeiten *b, GtkWidget *haken);
/* die Akte liegt vor: @nehmen erledigt nach dem Speichern, was bei den Gründen angehakt ist,
 * und liefert, was dazu zu melden ist (nullable, g_free) */
void sond_bearbeiten_set_stapel(SondBearbeiten *b, gchar* (*nehmen)(gpointer), gpointer data);

/* die Knöpfe in der Reihenfolge des Anlegens; "Abbrechen" folgt von selbst */
void sond_bearbeiten_knopf(SondBearbeiten *b, const gchar *text, const gchar *tooltip,
		SondBearbeitenHandlung handlung, gpointer data);

/* @unten (nullable): tritt an die Stelle der Auftragsmaske, die er selbst einbaut; ohne ihn
 * erscheint, warum die Akte vorliegt */
void sond_bearbeiten_zeigen(SondBearbeiten *b, GtkWindow *parent, GtkWidget *unten);

/* die Aufgaben samt Tondateien anlegen, alles oder nichts */
gboolean sond_bearbeiten_anlegen(SondBearbeiten *b, GPtrArray *aufgaben, GError **error);
/* eine Handlung dafür */
gboolean sond_bearbeiten_speichern(SondBearbeiten *b, GPtrArray *aufgaben, gpointer data,
		GError **error);

G_END_DECLS

#endif
