/*
 sond (sond_auftrag_maske.h) - Akten, Beweisstücke, Unterlagen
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

/* Die Maske, mit der Aufträge erteilt werden. Ein Diktat oder sonstiger Auftrag kann offene
 * Fristen der Akte wahren; die lädt sie selbst */

#ifndef SOND_AUFTRAG_MASKE_H
#define SOND_AUFTRAG_MASKE_H

#include <gtk/gtk.h>

#include "../../sond_client.h"
#include "sond_aufgabe.h"

G_BEGIN_DECLS

typedef struct _SondAuftragMaske SondAuftragMaske;

/* @dokument_id > 0: der Eingang, um den es geht. Eine Durchschrift gibt es nur mit Bezug zu einem
 * Eingang: diesem oder einem der mit sond_auftrag_maske_eingang genannten */
SondAuftragMaske* sond_auftrag_maske_new(SondClient *client, gint64 akte_id, guint lfd_nr,
		guint year, gint64 dokument_id);
void sond_auftrag_maske_free(SondAuftragMaske *m);

/* das Dokument ist keine PDF: keine Durchschrift davon; vor der ersten Zeile anzugeben */
void sond_auftrag_maske_ohne_durchschrift(SondAuftragMaske *m);

/* eine Zeile anfügen, wie "+ Auftrag" */
void sond_auftrag_maske_zeile(SondAuftragMaske *m);

/* eine Zeile "Vorlage", an den Sachbearbeiter der Akte, sonst an den Angemeldeten */
void sond_auftrag_maske_vorlage(SondAuftragMaske *m);

/* die Fristen der Akte haben sich geändert */
void sond_auftrag_maske_fristen_neu(SondAuftragMaske *m);

/* die Zeilen samt "+ Auftrag"; gehört dem, der es einbaut */
GtkWidget* sond_auftrag_maske_widget(SondAuftragMaske *m);

/* Eingang, von dem eine Durchschrift gehen kann; vor der ersten Zeile anzugeben */
void sond_auftrag_maske_eingang(SondAuftragMaske *m, gint64 dokument_id, const gchar *name);

/* je Zeile eine Aufgabe an @aufgaben anhängen; FALSE mit @fehler bei unvollständiger Zeile */
gboolean sond_auftrag_maske_sammeln(SondAuftragMaske *m, GPtrArray *aufgaben,
		const gchar **fehler);

/* die gewählten Tondateien in die Library der Akte kopieren (Ordner "Diktate") und in den
 * Aufgaben vermerken; vor dem Speichern aufzurufen */
gboolean sond_auftrag_maske_ablegen(SondAuftragMaske *m, GPtrArray *aufgaben, GError **error);

G_END_DECLS

#endif
