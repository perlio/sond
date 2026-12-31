/*
 sond (sond_rvg_beleg.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_rvg_beleg.h"

#include <glib/gstdio.h>

#include "../../../sond_graph/sond_graph_node.h"
#include "../../../sond_file_helper.h"
#include "../sond_import.h"
#include "../kalender/sond_kalender_hilfen.h"
#include "../schriftverkehr/sond_ausfertigen.h"
#include "../schriftverkehr/sond_mail_fenster.h"
#include "../schriftverkehr/sond_schreiben_fenster.h"
#include "../akte/sond_akte_beteiligte_fenster.h"
#include "../sond_akten.h"
#include "../schriftverkehr/sond_schriftverkehr_server.h"
#include "sond_rvg_konto_server.h"
#include "sond_rvg_nummer.h"
#include "sond_vormerkung_server.h"
#include "sond_rvg_posten.h"
#include "sond_rvg_datei.h"

static gboolean fehler(GError **error, const gchar *text) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, text);

	return FALSE;
}

gchar* sond_rvg_beleg_vorlage(SondClient *client, gint64 akte_id, gchar **akte_dir,
		gboolean *neu, GError **error) {
	g_autofree gchar *vorlagen_dir = NULL;
	gchar *vorlage = NULL;

	*neu = FALSE;
	if (!sond_mail_verzeichnisse(client, akte_id, akte_dir, &vorlagen_dir, error))
		return NULL;
	if (!vorlagen_dir) {
		fehler(error, "Der Ordner \"Vorlagen\" ist nicht erreichbar.");

		return NULL;
	}
	vorlage = g_build_filename(vorlagen_dir, SOND_BRIEFVORLAGE, NULL);
	if (!g_file_test(vorlage, G_FILE_TEST_EXISTS)) {
		if (!sond_mkdir_with_parents(vorlagen_dir, error)
				|| !sond_ausfertigen_vorlage_anlegen(vorlage, error)) {
			g_free(vorlage);

			return NULL;
		}
		*neu = TRUE;
	}

	return vorlage;
}

/* Anrede, Betreffzeilen und Zeichen, wie beim Schreiben (g_free); was fehlt, bleibt leer */
static void briefangaben(SondClient *client, gint64 akte_id, gint64 an_id, gchar **anrede,
		gchar **betreff, gchar **zeichen, gchar **regnr, gchar **kurzbez) {
	g_autoptr(SondGraphNode) akte = sond_client_load_node(client, akte_id, NULL);
	g_autoptr(GPtrArray) beteiligte = an_id ?
			sond_client_load_edges(client, akte_id, "Beteiligter", FALSE, NULL) : NULL;
	GPtrArray *nr = akte ? sond_graph_node_get_property(akte, "regnr") : NULL;
	GPtrArray *sb = akte ? sond_graph_node_get_property(akte, "sb") : NULL;
	GString *s = g_string_new(NULL);

	if (nr && nr->len >= 2) {
		*regnr = sond_akten_regnr_anzeige(
				(guint) g_ascii_strtoull(g_ptr_array_index(nr, 1), NULL, 10),
				(guint) g_ascii_strtoull(g_ptr_array_index(nr, 0), NULL, 10));
		g_string_append(s, *regnr);
	}
	for (guint i = 0; sb && i < sb->len; i++) {
		g_string_append(s, i ? "/" : " ");
		g_string_append(s, g_ptr_array_index(sb, i));
	}
	if (nr)
		g_ptr_array_unref(nr);
	if (sb)
		g_ptr_array_unref(sb);
	*zeichen = g_string_free(s, FALSE);
	*kurzbez = akte ? sond_graph_node_get_property_string(akte, "kurzb") : NULL;

	for (guint i = 0; beteiligte && i < beteiligte->len; i++) {
		SondClientEdgeNode *en = g_ptr_array_index(beteiligte, i);
		g_autofree gchar *name = NULL, *block = NULL;

		if (sond_graph_node_get_id(en->node) != an_id)
			continue;
		*betreff = sond_schreiben_betreffzeilen(en->edge);
		sond_akte_beteiligte_anschreiben(client, an_id, en->edge, &name, &block, anrede, NULL);
		break;
	}
	/* frei eingetragener Empfänger */
	if (!*anrede)
		*anrede = g_strdup("Sehr geehrte Damen und Herren,");
}

/* freier Pfad in Entwürfe/; @relativ bekommt den Teil ab der Bibliothek */
static gchar* ziel_bilden(const gchar *akte_dir, const gchar *name, gchar **relativ) {
	for (guint i = 1; ; i++) {
		g_autofree gchar *datei = i == 1 ? g_strdup(name) :
				sond_filename_add_counter(name, i, TRUE);
		gchar *pfad = g_build_filename(akte_dir, SOND_DOKUMENT_ORDNER, datei, NULL);

		if (!sond_exists(pfad)) {
			*relativ = g_strconcat(SOND_DOKUMENT_ORDNER, "/", datei, NULL);

			return pfad;
		}
		g_free(pfad);
	}
}

gboolean sond_rvg_beleg_entwurf(SondClient *client, gint64 akte_id, const gchar *vorlage,
		const gchar *akte_dir, const SondRechnung *r, const gchar *stand,
		const SondRvgRechnung *kopf, const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg,
		const gchar *eingaben, gchar **datei, GError **error) {
	g_autofree gchar *ordner = g_build_filename(akte_dir, SOND_DOKUMENT_ORDNER, NULL);
	g_autofree gchar *name = NULL, *relativ = NULL, *ziel = NULL, *tag = NULL;
	g_auto(GStrv) zeilen = g_strsplit(r->empfaenger ? r->empfaenger : "", "\n", -1);
	const gchar *an = NULL;
	g_autofree gchar *block = NULL, *anrede = NULL, *betreffzeilen = NULL, *zeichen = NULL,
			*regnr = NULL, *kurzbez = NULL;
	SondRvgRechnung werte = *kopf;
	SondDokument *d = NULL;
	gboolean ok = FALSE;

	/* der Name ist die erste Zeile, die kein Versandvermerk ist */
	for (guint i = 0; zeilen[i] && !an; i++) {
		g_autofree gchar *vermerk = i ? NULL : sond_versandvermerk(r->empfaenger);

		if (!vermerk && zeilen[i][0])
			an = zeilen[i];
	}
	if (!sond_import_ordner_anlegen(akte_dir, error) || !sond_mkdir_with_parents(ordner, error))
		return FALSE;
	/* eine Vorlage ohne {{vermerk}} behält den Vermerk in der Anschrift */
	if (sond_ausfertigen_hat_feld(vorlage, "vermerk") && werte.empfaenger) {
		block = sond_anschrift_ohne_vermerk(werte.empfaenger);
		werte.empfaenger = block;
	}
	d = sond_dokument_new();
	d->datum = sond_zeitpunkt_jetzt();
	tag = sond_zeitpunkt_tag(d->datum);
	d->betreff = r->bezug ? g_strdup_printf("Stornorechnung zu Nr. %s", r->bezug) :
			g_strdup("Rechnung");
	d->an_id = r->an_id;
	d->an_name = g_strdup(an);
	d->anschrift = g_strdup(r->empfaenger);
	d->rechnung = sond_rechnung_entwurf_text(r, stand);
	d->rechnungseingaben = g_strdup(eingaben);
	briefangaben(client, akte_id, r->an_id, &anrede, &betreffzeilen, &zeichen, &regnr, &kurzbez);
	werte.regnr = regnr;
	werte.kurzbez = kurzbez;
	werte.anrede = anrede;
	werte.betreffzeilen = betreffzeilen;
	werte.unser_zeichen = zeichen;
	name = sond_dokument_dateiname(tag, an, d->betreff);
	ziel = ziel_bilden(akte_dir, name, &relativ);
	sond_dokument_datei_anhaengen(d, relativ);
	if (sond_rvg_odt_erstellen(vorlage, ziel, &werte, abr, erg, error)) {
		ok = sond_schriftverkehr_eintragen(client, akte_id, d, error);
		if (!ok)
			sond_remove(ziel, NULL);
	}
	if (ok && datei)
		*datei = g_steal_pointer(&ziel);
	sond_dokument_free(d);

	return ok;
}

gboolean sond_rvg_beleg_storno(SondClient *client, gint64 akte_id, const gchar *akte,
		const SondRechnung *alt, gchar **meldung, GError **error) {
	g_autofree gchar *akte_dir = NULL, *vorlage = NULL, *stand = NULL, *datum = NULL,
			*text = NULL;
	g_autoptr(GPtrArray) alle = NULL;
	SondRvgAbrechnung *abr = NULL;
	SondRvgErgebnis *erg = NULL;
	SondRvgRechnung kopf = { .empfaenger = alt->empfaenger, .akte = akte, .storno = TRUE };
	SondRechnung r = { .empfaenger = alt->empfaenger, .an_id = alt->an_id, .bezug = alt->nummer,
			.netto = -alt->netto, .ust = -alt->ust,
			.gebuehren = -alt->gebuehren, .durchlaufend = -alt->durchlaufend,
			.ust_prozent = alt->ust_prozent };
	gboolean neu = FALSE, ok = FALSE;

	vorlage = sond_rvg_beleg_vorlage(client, akte_id, &akte_dir, &neu, error);
	if (!vorlage)
		return FALSE;
	alle = sond_rvg_konto_liste(client, akte_id, error);
	if (!alle)
		return FALSE;
	stand = sond_rechnung_stand(alle, NULL);
	datum = kal_datum_anzeige(alt->datum);
	text = g_strdup_printf("Storno der Rechnung Nr. %s vom %s", alt->nummer, datum);
	abr = sond_rvg_abrechnung_new();
	abr->ust_prozent = alt->ust_prozent;
	erg = sond_rvg_storno(text, alt->netto, alt->ust, alt->durchlaufend);
	ok = sond_rvg_beleg_entwurf(client, akte_id, vorlage, akte_dir, &r, stand, &kopf, abr, erg,
			NULL, NULL, error);
	if (ok)
		*meldung = g_strdup_printf("Der Entwurf der Stornorechnung liegt in der E-Akte. Storniert "
				"ist erst, wenn sie ausgefertigt ist.%s", neu ?
				" Neu angelegt wurde " SOND_BRIEFVORLAGE " im Ordner \"Vorlagen\"." : "");
	sond_rvg_ergebnis_free(erg);
	sond_rvg_abrechnung_free(abr);

	return ok;
}

/* die stornierte Rechnung in @alle */
static const SondRechnung* mit_nummer(GPtrArray *alle, const gchar *nummer) {
	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *r = g_ptr_array_index(alle, i);

		if (g_strcmp0(r->nummer, nummer) == 0)
			return r;
	}

	return NULL;
}

gchar* sond_rvg_beleg_nummer(SondClient *client, gint64 akte_id, SondDokument *d, guint jahr,
		GError **error) {
	g_autofree gchar *stand = NULL, *jetzt = NULL;
	g_autoptr(GPtrArray) alle = NULL;
	SondRechnung *r = sond_rechnung_aus_entwurf(d->rechnung, &stand);
	SondGraphNode *node = NULL;
	gchar *nummer = NULL;
	gboolean ok = FALSE;

	if (!r) {
		fehler(error, "Die Beträge des Entwurfs sind nicht lesbar.");

		return NULL;
	}
	alle = sond_rvg_konto_liste(client, akte_id, error);
	if (!alle)
		goto ende;
	jetzt = sond_rechnung_stand(alle, d->rechnungsnummer);
	if (g_strcmp0(stand, jetzt) != 0) {
		fehler(error, "Seit dem Entwurf kam eine Rechnung oder ein Storno dazu. Bitte den "
				"Entwurf neu erstellen.");
		goto ende;
	}
	if (r->bezug) {
		const SondRechnung *alt = mit_nummer(alle, r->bezug);
		g_autofree gchar *grund = alt ? sond_rechnung_storno_hindernis(alt, alle) :
				g_strdup("Die zu stornierende Rechnung fehlt im Aktenkonto.");

		if (grund) {
			fehler(error, grund);
			goto ende;
		}
	}
	if (d->rechnungsnummer) {
		nummer = g_strdup(d->rechnungsnummer);
		goto ende;
	}
	nummer = sond_rvg_nummer_vergeben(client, jahr, error);
	if (!nummer)
		goto ende;
	/* am Entwurf merken, falls sie sich später nicht zurückgeben lässt */
	if (sond_client_lock_node(client, d->id, "Rechnungsnummer", error)) {
		node = sond_client_load_node(client, d->id, error);
		if (node) {
			sond_graph_node_set_property_string(node, "rechnungsnummer", nummer);
			ok = sond_client_save_node(client, node, error);
			g_object_unref(node);
		}
		sond_client_unlock_node(client, d->id, NULL);
	}
	if (ok)
		d->rechnungsnummer = g_strdup(nummer);
	else {
		sond_rvg_nummer_zurueckgeben(client, jahr, nummer);
		g_clear_pointer(&nummer, g_free);
	}

ende:
	sond_rechnung_free(r);

	return nummer;
}

void sond_rvg_beleg_nummer_zurueck(SondClient *client, gint64 akte_id, SondDokument *d,
		guint jahr) {
	g_autoptr(GPtrArray) alle = NULL;
	SondGraphNode *node = NULL;

	if (!d->rechnungsnummer)
		return;
	/* schon gebucht: dann bleibt sie */
	alle = sond_rvg_konto_liste(client, akte_id, NULL);
	if (!alle || mit_nummer(alle, d->rechnungsnummer)
			|| !sond_rvg_nummer_zurueckgeben(client, jahr, d->rechnungsnummer))
		return;
	if (sond_client_lock_node(client, d->id, "Rechnungsnummer", NULL)) {
		node = sond_client_load_node(client, d->id, NULL);
		if (node) {
			sond_graph_node_remove_property(node, "rechnungsnummer");
			sond_client_save_node(client, node, NULL);
			g_object_unref(node);
		}
		sond_client_unlock_node(client, d->id, NULL);
	}
	g_clear_pointer(&d->rechnungsnummer, g_free);
}

gboolean sond_rvg_beleg_buchen(SondClient *client, gint64 akte_id, const SondDokument *d,
		const gchar *datum, const gchar *datei, GError **error) {
	g_autoptr(GPtrArray) alle = NULL;
	SondRechnung *r = sond_rechnung_aus_entwurf(d->rechnung, NULL);
	const SondRechnung *alt = NULL;
	gboolean ok = FALSE;

	if (!r || !d->rechnungsnummer) {
		sond_rechnung_free(r);

		return fehler(error, "Die Rechnung ist unvollständig.");
	}
	r->nummer = g_strdup(d->rechnungsnummer);
	r->datum = g_strdup(datum);
	r->datei = g_strdup(datei);
	r->empfaenger = g_strdup(d->anschrift);
	r->an_id = d->an_id;
	r->eingaben = g_strdup(d->rechnungseingaben);
	alle = sond_rvg_konto_liste(client, akte_id, error);
	if (!alle)
		goto ende;
	ok = mit_nummer(alle, r->nummer) || sond_rvg_konto_buchen(client, akte_id, r, error);
	if (ok && r->bezug && (alt = mit_nummer(alle, r->bezug)) && !alt->storniert) {
		ok = sond_client_lock_node(client, alt->id, "Storno", error);
		if (ok) {
			ok = sond_rvg_konto_storniert(client, alt->id, r->nummer, error);
			sond_client_unlock_node(client, alt->id, NULL);
		}
	}

	/* das Kostenblatt: die Rechnung an ihre Posten hängen */
	if (ok && !r->bezug && r->eingaben) {
		const SondRechnung *da = mit_nummer(alle, r->nummer);
		SondRvgDatei *eingaben = sond_rvg_datei_aus_text(r->eingaben, error);

		ok = eingaben != NULL;
		if (ok) {
			g_autoptr(GArray) ids = sond_rvg_posten_ids(eingaben->abr);

			ok = sond_vormerkung_abrechnen(client, akte_id, ids, da ? da->id : r->id, error);
		}
		sond_rvg_datei_free(eingaben);
	}

ende:
	sond_rechnung_free(r);

	return ok;
}
