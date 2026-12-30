/*
 sond (sond_schriftverkehr_server.h) - Akten, Beweisstücke, Unterlagen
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

/* Schriftverkehr im Graph. Ohne GTK. */

#ifndef SOND_SCHRIFTVERKEHR_SERVER_H
#define SOND_SCHRIFTVERKEHR_SERVER_H

#include "../../sond_client.h"
#include "sond_dokument.h"

G_BEGIN_DECLS

#define SOND_SCHRIFTVERKEHR_BIBLIOTHEK_STANDARD "Kanzlei"
#define SOND_SCHRIFTVERKEHR_VORLAGEN "Vorlagen"    /* Ordner in der Bibliothek */

/* Seafile-Bibliothek der Vorlagen (g_free), NULL bei Fehler */
gchar* sond_schriftverkehr_bibliothek(SondClient *client, GError **error);
gboolean sond_schriftverkehr_bibliothek_speichern(SondClient *client, const gchar *name,
		GError **error);

/* Knoten "Dokument" mit den Kanten zu Akte, Empfänger und Absender anlegen; alles oder nichts */
gboolean sond_schriftverkehr_eintragen(SondClient *client, gint64 akte_id, SondDokument *d,
		GError **error);

/* E-Mail als Dokument anlegen (id 0) oder den Entwurf neu schreiben: Stand, Dateien, die Kante
 * "An" laut erstem Eintrag in @d->empfaenger und die Anlagen. Scheitert, wenn das vorhandene
 * kein Entwurf mehr ist. */
gboolean sond_schriftverkehr_mail_speichern(SondClient *client, gint64 akte_id, SondDokument *d,
		GError **error);

/* Die Schreiben der Akte, neueste zuerst (element-type SondDokument) */
GPtrArray* sond_schriftverkehr_liste(SondClient *client, gint64 akte_id, GError **error);

/* den Eingang @d verfügen: @verfuegungen (SondVerfuegung) hält fest, was nichts auszuführen hat,
 * @aufgaben (SondAufgabe, mit akte_id) werden angelegt. Alles oder nichts; scheitert, wenn schon
 * verfügt. @d wird nachgeführt. */
gboolean sond_schriftverkehr_verfuegen(SondClient *client, SondDokument *d,
		GPtrArray *aufgaben, GError **error);

/* Eingang an eine andere Akte hängen; die Dateien sind schon kopiert, @dateien sind ihre Pfade
 * dort. Er ist neu zu verfügen: offene Punkte entfallen, ausgeführte bleiben. @vermerk kommt in
 * den Verlauf. */
gboolean sond_schriftverkehr_verschieben(SondClient *client, gint64 dokument_id, gint64 alte_akte,
		gint64 neue_akte, const gchar *const *dateien, const gchar *vermerk, GError **error);

/* Entwurf -> Ausfertigung: @pdf (relativ) wird die erste Datei, @pdf_ohne (nullable) die ohne
 * Briefkopf, @datum "JJJJ-MM-TT", @wege
 * (SOND_WEG_...) die vorgesehenen Versandwege; die Anlagen aus @d werden gespeichert */
gboolean sond_schriftverkehr_ausfertigen(SondClient *client, SondDokument *d, const gchar *pdf,
		const gchar *pdf_ohne, const gchar *datum, guint wege, GError **error);

/* die noch zu sendende E-Mail (relativ) zum Schreiben legen; @d wird nachgeführt */
gboolean sond_schriftverkehr_mail_anhaengen(SondClient *client, SondDokument *d,
		const gchar *eml, GError **error);

/* die Eingangsbestätigung steht in @e; speichern */
gboolean sond_schriftverkehr_bestaetigung(SondClient *client, gint64 dokument_id,
		SondEmpfaenger *e, GError **error);

/* weitere Versandwege eines ausgefertigten oder versandten Schreibens */
gboolean sond_schriftverkehr_wege(SondClient *client, SondDokument *d, guint wege,
		GError **error);

/* wieder Entwurf und ohne Wege; scheitert, wenn schon an jemanden versandt ist. PDF und E-Mail
 * löscht der Aufrufer. */
gboolean sond_schriftverkehr_zuruecknehmen(SondClient *client, SondDokument *d, GError **error);

/* den Knoten samt Kanten löschen; die Dateien löscht der Aufrufer */
gboolean sond_schriftverkehr_loeschen(SondClient *client, gint64 dokument_id, GError **error);

/* Versand vermerken: @versand (SondEmpfaenger mit Weg und Datum), bei kante_id 0 ein neuer
 * Empfänger. Danach "versandt", wenn an alle versandt ist. @d wird nachgeführt. */
gboolean sond_schriftverkehr_versenden(SondClient *client, SondDokument *d, GPtrArray *versand,
		GError **error);

/* die gesendete E-Mail des Schreibens @d bekommt einen eigenen Eintrag der E-Akte; @d wird
 * nachgeführt */
gboolean sond_schriftverkehr_begleitmail(SondClient *client, gint64 akte_id, SondDokument *d,
		const SondEmpfaenger *an, const gchar *betreff, GError **error);

/* ein Dokument samt Empfängern (frisch) */
SondDokument* sond_schriftverkehr_laden_dokument(SondClient *client, gint64 id, GError **error);

/* Entwürfe, Ausgefertigtes, das noch nicht an alle versandt ist, und Versandtes ohne
 * beA-Eingangsbestätigung (element-type SondKorbEintrag), älteste zuerst */
GPtrArray* sond_schriftverkehr_postausgang(SondClient *client, GError **error);

/* Ausgangsbuch: je versandtem Empfänger ein Eintrag mit Datum in [@von, @bis], neueste zuerst */
GPtrArray* sond_schriftverkehr_ausgangsbuch(SondClient *client, const gchar *von,
		const gchar *bis, GError **error);

/* Eintrag einer der Listen */
typedef struct {
	gint64 akte_id;             /* 0 = ohne Akte */
	SondDokument *dokument;
	SondEmpfaenger *empfaenger; /* nur Ausgangsbuch */
} SondKorbEintrag;

void sond_korb_eintrag_free(SondKorbEintrag *e);

/* (element-type SondKorbEintrag), älteste zuerst */
GPtrArray* sond_schriftverkehr_zu_verfuegen(SondClient *client, GError **error);

/* die Frist oder Wiedervorlage @termin_id hat das Dokument ausgelöst */
gboolean sond_schriftverkehr_anlass(SondClient *client, gint64 dokument_id, gint64 termin_id,
		GError **error);
/* das auslösende Dokument des Termins setzen bzw. ersetzen, 0 löst es; wer ruft, hält die
 * Sperre auf dem Termin */
gboolean sond_schriftverkehr_anlass_setzen(SondClient *client, gint64 termin_id,
		gint64 dokument_id, GError **error);

/* das Zustelldatum ("JJJJ-MM-TT") eines Eingangs nachtragen */
gboolean sond_schriftverkehr_zugestellt(SondClient *client, SondDokument *d,
		const gchar *datum, GError **error);

G_END_DECLS

#endif
