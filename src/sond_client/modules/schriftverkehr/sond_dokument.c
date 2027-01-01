/*
 sond (sond_dokument.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_dokument.h"

#include <stdio.h>

#include <string.h>
#include <gio/gio.h>

#include "../../../sond_file_helper.h"

#define BETREFF_MAX 60      /* Zeichen je Teil des Dateinamens */

SondDokument* sond_dokument_new(void) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->kennung = g_uuid_string_random();
	d->richtung = g_strdup("ausgang");
	d->stand = g_strdup(SOND_DOKUMENT_ENTWURF);

	return d;
}

static void anlage_free(gpointer data) {
	SondAnlage *a = data;

	g_free(a->datei);
	g_free(a);
}

void sond_dokument_anlage_anhaengen(SondDokument *d, gint64 id, const gchar *datei) {
	SondAnlage *a = g_new0(SondAnlage, 1);

	a->id = id;
	a->datei = g_strdup(datei);
	if (!d->anlagen)
		d->anlagen = g_ptr_array_new_with_free_func(anlage_free);
	g_ptr_array_add(d->anlagen, a);
}

void sond_dokument_free(SondDokument *d) {
	if (!d)
		return;
	if (d->anlagen)
		g_ptr_array_unref(d->anlagen);
	g_free(d->kennung);
	g_free(d->richtung);
	g_free(d->datum);
	g_free(d->rechnung);
	g_free(d->rechnungsnummer);
	g_free(d->rechnungseingaben);
	g_free(d->betreff);
	g_free(d->text);
	g_free(d->stand);
	g_free(d->ausgefertigt_am);
	g_free(d->ausgefertigt_von);
	g_strfreev(d->dateien);
	g_free(d->weg);
	g_free(d->neu);
	g_free(d->zustellung);
	g_free(d->zugestellt_am);
	g_free(d->verfuegt_am);
	g_free(d->verfuegt_von);
	g_free(d->fristen_geprueft_am);
	g_free(d->fristen_geprueft_von);
	g_free(d->verschoben);
	g_free(d->von_name);
	g_free(d->begleitmail);
	g_free(d->an_name);
	g_free(d->anschrift);
	if (d->empfaenger)
		g_ptr_array_unref(d->empfaenger);
	g_free(d);
}

SondDokument* sond_dokument_eingang_new(void) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->kennung = g_uuid_string_random();
	d->richtung = g_strdup("eingang");
	d->neu = g_strdup(SOND_DOKUMENT_NEU);

	return d;
}

SondDokument* sond_dokument_notiz_new(const gchar *betreff, const gchar *text) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->kennung = g_uuid_string_random();
	d->richtung = g_strdup(SOND_DOKUMENT_INTERN);
	d->neu = g_strdup(SOND_DOKUMENT_NEU);
	d->datum = sond_zeitpunkt_jetzt();
	d->betreff = g_strdup(betreff);
	d->text = g_strdup(text);

	return d;
}

const gchar* sond_dokument_titel(const SondDokument *d) {
	const gchar *strich = NULL;

	if (d->betreff && d->betreff[0])
		return d->betreff;
	if (!d->dateien || !d->dateien[0])
		return "";
	strich = strrchr(d->dateien[0], '/');

	return strich ? strich + 1 : d->dateien[0];
}

void sond_dokument_datei_anhaengen(SondDokument *d, const gchar *pfad) {
	guint n = d->dateien ? g_strv_length(d->dateien) : 0;

	d->dateien = g_renew(gchar*, d->dateien, n + 2);
	d->dateien[n] = g_strdup(pfad);
	d->dateien[n + 1] = NULL;
}

typedef struct {
	const gchar *name;
	gsize offset;
} Feld;

/* Name an der Kante, Lage in SondEmpfaenger */
static const Feld EMPFAENGER[] = {
		{ "name", G_STRUCT_OFFSET(SondEmpfaenger, name) },
		{ "anschrift", G_STRUCT_OFFSET(SondEmpfaenger, anschrift) },
		{ "weg", G_STRUCT_OFFSET(SondEmpfaenger, weg) },
		{ "datum", G_STRUCT_OFFSET(SondEmpfaenger, datum) },
		{ "von", G_STRUCT_OFFSET(SondEmpfaenger, von) },
		{ "ausfertigungen", G_STRUCT_OFFSET(SondEmpfaenger, ausfertigungen) },
		{ "abschriften", G_STRUCT_OFFSET(SondEmpfaenger, abschriften) },
		{ "bestaetigung", G_STRUCT_OFFSET(SondEmpfaenger, bestaetigung) } };

static gchar** feld(gconstpointer d, const Feld *f) {
	return &G_STRUCT_MEMBER(gchar*, (gpointer) d, f->offset);
}

void sond_empfaenger_free(SondEmpfaenger *e) {
	if (!e)
		return;
	for (guint i = 0; i < G_N_ELEMENTS(EMPFAENGER); i++)
		g_free(*feld(e, &EMPFAENGER[i]));
	g_free(e);
}

SondGraphEdge* sond_empfaenger_in_kante(const SondEmpfaenger *e, gint64 dokument_id) {
	SondGraphEdge *edge = sond_graph_edge_new();

	if (e->kante_id > 0)
		sond_graph_edge_set_id(edge, e->kante_id);
	sond_graph_edge_set_label(edge, SOND_DOKUMENT_KANTE_AN);
	sond_graph_edge_set_source_id(edge, dokument_id);
	sond_graph_edge_set_target_id(edge, e->an_id);
	for (guint i = 0; i < G_N_ELEMENTS(EMPFAENGER); i++) {
		const gchar *wert = *feld(e, &EMPFAENGER[i]);

		if (wert && wert[0])
			sond_graph_edge_set_property_string(edge, EMPFAENGER[i].name, wert);
	}

	return edge;
}

SondEmpfaenger* sond_empfaenger_aus_kante(SondGraphEdge *edge) {
	SondEmpfaenger *e = g_new0(SondEmpfaenger, 1);

	e->kante_id = sond_graph_edge_get_id(edge);
	e->an_id = sond_graph_edge_get_target_id(edge);
	for (guint i = 0; i < G_N_ELEMENTS(EMPFAENGER); i++) {
		GPtrArray *wert = sond_graph_edge_get_property(edge, EMPFAENGER[i].name);

		if (wert && wert->len)
			*feld(e, &EMPFAENGER[i]) = g_strdup(g_ptr_array_index(wert, 0));
		if (wert)
			g_ptr_array_unref(wert);
	}

	return e;
}

gboolean sond_empfaenger_alle_versandt(const GPtrArray *empfaenger) {
	for (guint i = 0; empfaenger && i < empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(empfaenger, i);

		if (!e->datum)
			return FALSE;
	}

	return empfaenger && empfaenger->len;
}

gboolean sond_empfaenger_versandt_an_einen(const GPtrArray *empfaenger) {
	for (guint i = 0; empfaenger && i < empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(empfaenger, i);

		if (e->datum)
			return TRUE;
	}

	return FALSE;
}

static const gchar* datei_mit_endung(const SondDokument *d, const gchar *endung) {
	for (guint i = 0; d->dateien && d->dateien[i]; i++) {
		g_autofree gchar *klein = g_ascii_strdown(d->dateien[i], -1);

		if (g_str_has_suffix(klein, endung))
			return d->dateien[i];
	}

	return NULL;
}

SondEmpfaenger* sond_dokument_bestaetigung_offen(const SondDokument *d) {
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (e->datum && !e->bestaetigung && g_strcmp0(e->weg, "beA") == 0)
			return e;
	}

	return NULL;
}

const gchar* sond_dokument_bestaetigung(const SondDokument *d) {
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (e->bestaetigung)
			return e->bestaetigung;
	}

	return NULL;
}

const gchar* sond_dokument_entwurf(const SondDokument *d) {
	return datei_mit_endung(d, ".odt");
}

const gchar* sond_dokument_pdf(const SondDokument *d) {
	return datei_mit_endung(d, ".pdf");
}

const gchar* sond_dokument_pdf_ohne(const SondDokument *d) {
	for (guint i = 0; d->dateien && d->dateien[i]; i++)
		if (g_str_has_suffix(d->dateien[i], SOND_PDF_OHNE))
			return d->dateien[i];

	return NULL;
}

const gchar *const sond_weg_namen[] = { "beA", "Post", "Fax", "E-Mail", "Übergabe", NULL };

gboolean sond_empfaenger_offen(const SondEmpfaenger *e) {
	return e->weg && !e->datum;
}

GPtrArray* sond_empfaenger_planen(SondDokument *d, guint wege) {
	GPtrArray *geplant = g_ptr_array_new();
	g_autoptr(GArray) adressaten = g_array_new(FALSE, FALSE, sizeof(guint));
	guint bisher = d->empfaenger ? d->empfaenger->len : 0;

	/* je Adressat die erste seiner Kanten */
	for (guint i = 0; i < bisher; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);
		gboolean da = FALSE;

		for (guint k = 0; !da && k < adressaten->len; k++)
			da = ((SondEmpfaenger*) g_ptr_array_index(d->empfaenger,
					g_array_index(adressaten, guint, k)))->an_id == e->an_id;
		if (!da)
			g_array_append_val(adressaten, i);
	}
	for (guint a = 0; a < adressaten->len; a++) {
		SondEmpfaenger *adressat = g_ptr_array_index(d->empfaenger,
				g_array_index(adressaten, guint, a));

		for (guint w = 0; w < SOND_WEGE; w++) {
			SondEmpfaenger *leer = NULL;
			gboolean schon = FALSE;

			if (!(wege & (1u << w)))
				continue;
			for (guint k = 0; k < d->empfaenger->len; k++) {
				SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, k);

				if (e->an_id != adressat->an_id)
					continue;
				if (sond_empfaenger_offen(e)
						&& g_strcmp0(e->weg, sond_weg_namen[w]) == 0)
					schon = TRUE;
				else if (!leer && !e->weg && !e->datum)
					leer = e;
			}
			if (schon)
				continue;
			if (!leer) {
				leer = g_new0(SondEmpfaenger, 1);
				leer->an_id = adressat->an_id;
				leer->name = g_strdup(adressat->name);
				leer->anschrift = g_strdup(adressat->anschrift);
				g_ptr_array_add(d->empfaenger, leer);
			}
			leer->weg = g_strdup(sond_weg_namen[w]);
			g_ptr_array_add(geplant, leer);
		}
	}

	return geplant;
}

const gchar* sond_dokument_mail(const SondDokument *d) {
	const gchar *mail = NULL;

	for (guint i = 0; d->dateien && d->dateien[i]; i++) {
		g_autofree gchar *klein = g_ascii_strdown(d->dateien[i], -1);

		if (g_str_has_suffix(klein, ".eml"))
			mail = d->dateien[i];
	}

	return mail;
}

SondDokument* sond_dokument_begleitmail(SondDokument *brief, const SondEmpfaenger *an,
		const gchar *betreff) {
	const gchar *mail = sond_dokument_mail(brief);
	SondDokument *d = NULL;
	SondGraphEdge *edge = NULL;
	SondEmpfaenger *e = NULL;
	guint n = 0;

	if (!mail || !an)
		return NULL;
	d = sond_dokument_new();
	g_free(d->stand);
	d->stand = g_strdup(SOND_DOKUMENT_VERSANDT);
	d->begleitmail = g_strdup("1");
	d->betreff = g_strdup(betreff && betreff[0] ? betreff : brief->betreff);
	d->datum = g_strdup(an->datum);
	d->ausgefertigt_am = g_strdup(an->datum);
	d->ausgefertigt_von = g_strdup(an->von);
	d->an_id = an->an_id;
	d->an_name = g_strdup(an->name);
	/* eine eigene Kante "An", nicht die des Schreibens */
	edge = sond_empfaenger_in_kante(an, 0);
	e = sond_empfaenger_aus_kante(edge);
	g_object_unref(edge);
	e->kante_id = 0;
	e->an_id = an->an_id;
	d->empfaenger = g_ptr_array_new_with_free_func((GDestroyNotify) sond_empfaenger_free);
	g_ptr_array_add(d->empfaenger, e);
	sond_dokument_datei_anhaengen(d, mail);
	/* beim Schreiben bleiben PDF und Entwurf */
	for (guint i = 0; brief->dateien[i]; i++)
		if (g_strcmp0(brief->dateien[i], d->dateien[0]) != 0)
			brief->dateien[n++] = brief->dateien[i];
		else
			g_free(brief->dateien[i]);
	brief->dateien[n] = NULL;

	return d;
}

gboolean sond_dokument_mail_offen(const SondDokument *d) {
	if (!sond_dokument_mail(d))
		return FALSE;
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (sond_empfaenger_offen(e)
				&& g_strcmp0(e->weg, sond_weg_namen[3]) == 0)
			return TRUE;
	}

	return FALSE;
}

gchar* sond_dokument_art_text(const SondDokument *d) {
	gboolean entwurf = g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0;

	if (g_strcmp0(d->richtung, SOND_DOKUMENT_INTERN) == 0)
		return g_strdup("Aktenvermerk");
	if (d->rechnung)
		return entwurf || !d->rechnungsnummer ? g_strdup("Entwurf Rechnung") :
				g_strdup_printf("Rechnung Nr. %s", d->rechnungsnummer);
	if (entwurf)
		return g_strdup(sond_dokument_entwurf(d) ? "Entwurf Schreiben" : "Entwurf E-Mail");
	if (g_strcmp0(d->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0)
		return g_strdup("Ausfertigung");

	return g_strdup(sond_dokument_mail(d) && !sond_dokument_entwurf(d) ? "E-Mail" : "Schreiben");
}

gboolean sond_dokument_unversandt(const SondDokument *d) {
	return (sond_dokument_entwurf(d) || sond_dokument_mail_offen(d))
			&& (g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0
					|| g_strcmp0(d->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0)
			&& !sond_empfaenger_versandt_an_einen(d->empfaenger);
}

gchar* sond_zeitpunkt(const gchar *datum, const gchar *zeit) {
	if (!datum)
		return NULL;

	return (zeit && zeit[0]) ? g_strconcat(datum, "T", zeit, NULL) : g_strdup(datum);
}

gchar* sond_zeitpunkt_jetzt(void) {
	g_autoptr(GDateTime) jetzt = g_date_time_new_now_local();

	return g_date_time_format(jetzt, "%Y-%m-%dT%H:%M");
}

gchar* sond_zeitpunkt_tag(const gchar *zeitpunkt) {
	return zeitpunkt ? g_strndup(zeitpunkt, 10) : NULL;
}

SondVerfuegung* sond_verfuegung_new(const gchar *art, const gchar *fuer) {
	SondVerfuegung *v = g_new0(SondVerfuegung, 1);

	v->kennung = g_uuid_string_random();
	v->art = g_strdup(art);
	v->fuer = (fuer && fuer[0]) ? g_strdup(fuer) : NULL;
	v->stand = g_strdup(v->fuer ? SOND_VERFUEGUNG_OFFEN : SOND_VERFUEGUNG_AUSGEFUEHRT);

	return v;
}

void sond_verfuegung_free(SondVerfuegung *v) {
	if (!v)
		return;
	g_free(v->kennung);
	g_free(v->art);
	g_free(v->text);
	g_free(v->fuer);
	g_free(v->faellig);
	g_free(v->stand);
	g_free(v->ausgefuehrt_am);
	g_free(v->ausgefuehrt_von);
	g_free(v);
}

SondVerfuegung* sond_verfuegung_aus_aufgabe(const SondAufgabe *a) {
	SondVerfuegung *v = g_new0(SondVerfuegung, 1);

	v->id = a->id;
	v->kennung = g_strdup(a->kennung);
	v->art = g_strdup(a->art);
	v->text = g_strdup(a->text);
	v->fuer = g_strdup(a->fuer);
	v->faellig = g_strdup(a->faellig);
	v->stand = g_strdup(sond_aufgabe_offen(a) ? SOND_VERFUEGUNG_OFFEN :
			g_strcmp0(a->stand, SOND_AUFGABE_ERLEDIGT) == 0 ?
					SOND_VERFUEGUNG_AUSGEFUEHRT : a->stand);
	v->ausgefuehrt_am = g_strdup(a->erledigt_am);
	v->ausgefuehrt_von = g_strdup(a->erledigt_von);

	return v;
}

SondVerfuegung* sond_verfuegung_aus_termin(SondGraphNode *node) {
	SondVerfuegung *v = g_new0(SondVerfuegung, 1);
	g_autofree gchar *ende = sond_graph_node_get_property_string(node, "ende");

	v->id = sond_graph_node_get_id(node);
	v->art = sond_graph_node_get_property_string(node, "typ");
	v->text = sond_graph_node_get_property_string(node, "grund");
	if (!v->text)
		v->text = sond_graph_node_get_property_string(node, "titel");
	v->faellig = ende ? g_strndup(ende, 10) : NULL;
	v->ausgefuehrt_am = sond_graph_node_get_property_string(node, "erledigt_am");
	v->stand = g_strdup(v->ausgefuehrt_am ?
			SOND_VERFUEGUNG_AUSGEFUEHRT : SOND_VERFUEGUNG_OFFEN);

	return v;
}

/* "JJJJ-MM-TT" -> "TT.MM.JJJJ"; sonst unverändert */
static gchar* datum_deutsch(const gchar *iso) {
	guint j = 0, m = 0, t = 0;

	if (iso && sscanf(iso, "%4u-%2u-%2u", &j, &m, &t) == 3)
		return g_strdup_printf("%02u.%02u.%04u", t, m, j);

	return g_strdup(iso ? iso : "");
}

/* die Wege, die @zeile nennt; @vermerk: die Zeile ist ein Versandvermerk */
static guint zeile_wege(const gchar *zeile, gboolean *vermerk, gboolean *vorab) {
	g_autofree gchar *klein = g_utf8_strdown(zeile, -1);
	g_auto(GStrv) woerter = NULL;
	guint wege = 0;

	*vermerk = FALSE;
	*vorab = FALSE;
	/* "E-Mail" soll ein Wort sein */
	for (gchar *c = klein; (c = strstr(c, "e-mail")); )
		memcpy(c, " email", 6);
	woerter = g_strsplit_set(klein, " \t/,;.:!+&()-", -1);
	for (guint i = 0; woerter[i]; i++) {
		const gchar *w = woerter[i];

		if (!strcmp(w, "per") || !strcmp(w, "via"))
			*vermerk = TRUE;
		else if (!strcmp(w, "vorab"))
			*vermerk = *vorab = TRUE;
		else if (!strcmp(w, "bea"))
			wege |= SOND_WEG_BEA;
		else if (!strcmp(w, "fax") || !strcmp(w, "telefax"))
			wege |= SOND_WEG_FAX;
		else if (!strcmp(w, "email") || !strcmp(w, "mail"))
			wege |= SOND_WEG_EMAIL;
		else if (!strcmp(w, "post"))
			wege |= SOND_WEG_POST;
		else if (g_str_has_prefix(w, "einschreiben") || !strcmp(w, "einwurfeinschreiben")
				|| !strcmp(w, "zustellungsurkunde")) {
			wege |= SOND_WEG_POST;
			*vermerk = TRUE;
		} else if (!strcmp(w, "boten") || !strcmp(w, "bote") || !strcmp(w, "übergabe")) {
			wege |= SOND_WEG_UEBERGABE;
			*vermerk = TRUE;
		}
	}

	return wege;
}

gchar* sond_versandvermerk(const gchar *anschrift) {
	gchar *zeile = NULL;
	gboolean vermerk = FALSE, vorab = FALSE;

	if (!anschrift)
		return NULL;
	zeile = g_strstrip(g_strndup(anschrift, strcspn(anschrift, "\n")));
	/* ohne "per" u. ä. ist es der Name, auch wenn er "Post" enthält */
	zeile_wege(zeile, &vermerk, &vorab);
	if (!vermerk)
		g_clear_pointer(&zeile, g_free);

	return zeile;
}

guint sond_versandwege(const gchar *anschrift) {
	g_autofree gchar *zeile = sond_versandvermerk(anschrift);
	gboolean vermerk = FALSE, vorab = FALSE;
	guint wege = 0;

	if (zeile)
		wege = zeile_wege(zeile, &vermerk, &vorab);
	if (!wege)
		return SOND_WEG_POST;
	/* "vorab per Fax" allein: das Original folgt mit der Post */
	if (vorab && !(wege & (wege - 1)))
		wege |= SOND_WEG_POST;

	return wege;
}

/* Nur eine Zeile, die so anfängt, wird aus der Anschrift genommen oder ersetzt: "Herrn Per
 * Olsen" ist ein Name. */
static gboolean ist_vermerkzeile(const gchar *zeile) {
	static const gchar *const anfaenge[] = { "per ", "via ", "vorab ", "durch boten",
			"einschreiben", "einwurf", "zustellungsurkunde" };
	g_autofree gchar *klein = g_utf8_strdown(zeile, -1);

	for (guint i = 0; i < G_N_ELEMENTS(anfaenge); i++)
		if (g_str_has_prefix(klein, anfaenge[i]))
			return TRUE;

	return FALSE;
}

gchar* sond_anschrift_ohne_vermerk(const gchar *anschrift) {
	g_autofree gchar *vermerk = sond_versandvermerk(anschrift);
	const gchar *rest = NULL;

	if (!vermerk || !ist_vermerkzeile(vermerk))
		return g_strdup(anschrift ? anschrift : "");
	rest = anschrift + strcspn(anschrift, "\n");
	while (*rest == '\n' || *rest == '\r')
		rest++;

	return g_strdup(rest);
}

gchar* sond_vermerk_bilden(guint wege, const gchar *anschrift) {
	static const struct {
		guint weg;
		const gchar *text;
	} namen[] = { { SOND_WEG_BEA, "per beA" }, { SOND_WEG_FAX, "per Telefax" },
			{ SOND_WEG_EMAIL, "per E-Mail" }, { SOND_WEG_UEBERGABE, "per Boten" } };
	g_autofree gchar *alt = sond_versandvermerk(anschrift);
	g_autoptr(GString) s = g_string_new(NULL);

	/* die Wege des Vermerks in der Anschrift: sein Wortlaut bleibt ("per Einschreiben") */
	if (alt && ist_vermerkzeile(alt) && wege == sond_versandwege(anschrift))
		return g_steal_pointer(&alt);
	for (guint i = 0; i < G_N_ELEMENTS(namen); i++)
		if (wege & namen[i].weg)
			g_string_append_printf(s, "%s%s", s->len ? " und " : "", namen[i].text);
	/* neben der Post kommt das andere vorweg */
	if (s->len && (wege & SOND_WEG_POST))
		g_string_prepend(s, "vorab ");

	return g_strdup(s->str);
}

gchar* sond_zeitpunkt_anzeige(const gchar *zeitpunkt) {
	g_autofree gchar *tag = datum_deutsch(zeitpunkt);
	gboolean mit_zeit = zeitpunkt && strlen(zeitpunkt) >= 16 && zeitpunkt[10] == 'T';

	return mit_zeit ? g_strdup_printf("%s %.5s", tag, zeitpunkt + 11) : g_strdup(tag);
}

gchar* sond_verfuegung_text(const SondVerfuegung *v) {
	GString *s = NULL;

	s = g_string_new(v->art ? v->art : "");
	if (v->text)
		g_string_append_printf(s, ": %s", v->text);
	if (v->fuer)
		g_string_append_printf(s, ", %s", v->fuer);
	if (v->faellig) {
		g_autofree gchar *tag = datum_deutsch(v->faellig);

		g_string_append_printf(s, ", bis %s", tag);
	}
	/* ohne Empfänger (Termin, Schrank) steht nur eine Erledigung da */
	if (!v->fuer && v->ausgefuehrt_am) {
		g_autofree gchar *tag = datum_deutsch(v->ausgefuehrt_am);

		g_string_append_printf(s, " (erledigt %s)", tag);
	}
	if (v->fuer) {
		if (g_strcmp0(v->stand, SOND_VERFUEGUNG_AUSGEFUEHRT) == 0) {
			g_autofree gchar *tag = sond_zeitpunkt_anzeige(v->ausgefuehrt_am);

			g_string_append_printf(s, " (ausgeführt %s%s%s)", tag,
					v->ausgefuehrt_von ? " von " : "",
					v->ausgefuehrt_von ? v->ausgefuehrt_von : "");
		} else if (g_strcmp0(v->stand, SOND_VERFUEGUNG_OFFEN) == 0)
			g_string_append(s, " (offen)");
		else
			g_string_append_printf(s, " (%s)", v->stand);
	}

	return g_string_free(s, FALSE);
}

gchar* sond_dokument_offen_text(const SondDokument *d, const GPtrArray *punkte,
		const gchar *heute, gboolean *ueberfaellig) {
	GString *s = NULL;

	if (ueberfaellig)
		*ueberfaellig = FALSE;
	if (d->neu)
		return g_strdup("zu verfügen");
	if (g_strcmp0(d->stand, SOND_DOKUMENT_ENTWURF) == 0)
		return g_strdup("Entwurf");
	if (g_strcmp0(d->stand, SOND_DOKUMENT_AUSGEFERTIGT) == 0)
		return g_strdup("zu versenden");
	for (guint i = 0; punkte && i < punkte->len; i++) {
		const SondVerfuegung *v = g_ptr_array_index(punkte, i);

		if (g_strcmp0(v->stand, SOND_VERFUEGUNG_OFFEN) != 0)
			continue;
		if (!s)
			s = g_string_new("offen: ");
		else
			g_string_append(s, "; ");
		g_string_append(s, v->art ? v->art : "");
		if (v->fuer || v->faellig) {
			g_autofree gchar *tag = v->faellig ? datum_deutsch(v->faellig) : NULL;

			g_string_append_printf(s, " (%s%s%s%s)", v->fuer ? v->fuer : "",
					v->fuer && tag ? ", " : "", tag ? "bis " : "", tag ? tag : "");
		}
		if (ueberfaellig && heute && v->faellig && g_strcmp0(v->faellig, heute) < 0)
			*ueberfaellig = TRUE;
	}

	return s ? g_string_free(s, FALSE) : NULL;
}

static const gchar* kuerzel_fuer(GHashTable *kuerzel, const gchar *benutzer) {
	const gchar *k = (kuerzel && benutzer) ? g_hash_table_lookup(kuerzel, benutzer) : NULL;

	return k ? k : benutzer;
}

gboolean sond_dokument_eb_offen(const SondDokument *d) {
	return g_strcmp0(d->zustellung, SOND_ZUSTELLUNG_EB) == 0 && !d->zugestellt_am;
}

gchar* sond_dokument_zustellung_text(const SondDokument *d) {
	if (!d->zustellung)
		return NULL;
	if (!d->zugestellt_am)
		return g_strdup_printf("%s offen", d->zustellung);

	g_autofree gchar *tag = datum_deutsch(d->zugestellt_am);

	return g_strdup_printf("zugestellt %s (%s)", tag, d->zustellung);
}

const gchar* const* sond_zustellung_wege(const gchar *zustellung) {
	static const gchar *const pzu[] = { "Post", NULL };
	static const gchar *const eb[] = { "Post", "Fax", "beA", "Persönlich übergeben", NULL };

	if (g_strcmp0(zustellung, SOND_ZUSTELLUNG_PZU) == 0)
		return pzu;

	return g_strcmp0(zustellung, SOND_ZUSTELLUNG_EB) == 0 ? eb : NULL;
}

gchar* sond_dokument_verlauf(const SondDokument *d, const GPtrArray *punkte,
		GHashTable *kuerzel) {
	GString *s = g_string_new(NULL);
	g_autofree gchar *datum = datum_deutsch(d->datum);

	if (g_strcmp0(d->richtung, SOND_DOKUMENT_INTERN) == 0) {
		g_autofree gchar *wann = sond_zeitpunkt_anzeige(d->datum);

		g_string_append_printf(s, "Aktenvermerk vom %s\n%s", wann, d->text ? d->text : "");
		if (d->verfuegt_am) {
			g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->verfuegt_am);
			const gchar *wer = kuerzel_fuer(kuerzel, d->verfuegt_von);

			g_string_append_printf(s, "\nErledigt %s%s%s", tag, wer ? " von " : "",
					wer ? wer : "");
		}

		return g_string_free(s, FALSE);
	}
	if (g_strcmp0(d->richtung, "eingang") == 0) {
		g_autofree gchar *wann = sond_zeitpunkt_anzeige(d->datum);

		g_string_append_printf(s, "Eingegangen %s%s%s", wann, d->weg ? " per " : "",
				d->weg ? d->weg : "");
		if (d->zustellung) {
			g_autofree gchar *zugestellt = sond_dokument_zustellung_text(d);

			g_string_append_printf(s, "\n%s", zugestellt);
		}
	} else
		g_string_append_printf(s, "%s vom %s", sond_dokument_mail(d)
				&& !sond_dokument_entwurf(d) && !sond_dokument_pdf(d) ? "E-Mail" : "Schreiben",
				datum);
	if (d->ausgefertigt_am) {
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->ausgefertigt_am);
		const gchar *wer = kuerzel_fuer(kuerzel, d->ausgefertigt_von);

		g_string_append_printf(s, "\nAusgefertigt %s%s%s", tag, wer ? " von " : "",
				wer ? wer : "");
	}
	if (d->verschoben)
		g_string_append_printf(s, "\n%s", d->verschoben);
	for (guint i = 0; d->empfaenger && i < d->empfaenger->len; i++) {
		const SondEmpfaenger *e = g_ptr_array_index(d->empfaenger, i);

		if (!e->datum)
			continue;
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(e->datum);
		const gchar *wer = kuerzel_fuer(kuerzel, e->von);

		g_string_append_printf(s, "\nVersandt an %s%s%s am %s%s%s%s",
				e->name ? e->name : "?", e->weg ? " per " : "", e->weg ? e->weg : "", tag,
				wer ? " (" : "", wer ? wer : "", wer ? ")" : "");
		if (e->bestaetigung)
			g_string_append_printf(s, "\nEingangsbestätigung: %s", e->bestaetigung);
	}
	if (d->fristen_geprueft_am) {
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->fristen_geprueft_am);
		const gchar *wer = kuerzel_fuer(kuerzel, d->fristen_geprueft_von);

		g_string_append_printf(s, "\nAuf Fristen geprüft %s%s%s", tag, wer ? " von " : "",
				wer ? wer : "");
	}
	if (d->verfuegt_am) {
		g_autofree gchar *tag = sond_zeitpunkt_anzeige(d->verfuegt_am);
		const gchar *wer = kuerzel_fuer(kuerzel, d->verfuegt_von);

		/* die Punkte folgen darunter */
		g_string_append_printf(s, "\nVerfügt %s%s%s%s", tag, wer ? " von " : "",
				wer ? wer : "", punkte && punkte->len ? ":" : "");
	}
	for (guint i = 0; punkte && i < punkte->len; i++) {
		SondVerfuegung v = *(SondVerfuegung*) g_ptr_array_index(punkte, i);
		g_autofree gchar *zeile = NULL;

		/* flache Kopie, nur für den Namen in der Zeile */
		v.ausgefuehrt_von = (gchar*) kuerzel_fuer(kuerzel, v.ausgefuehrt_von);
		zeile = sond_verfuegung_text(&v);
		g_string_append_printf(s, "\n  %s", zeile);
	}
	if (d->dateien && d->dateien[0]) {
		g_autofree gchar *alle = g_strjoinv(", ", d->dateien);

		g_string_append_printf(s, "\nDateien: %s", alle);
	}
	for (guint i = 0; d->anlagen && i < d->anlagen->len; i++) {
		const SondAnlage *a = g_ptr_array_index(d->anlagen, i);

		g_string_append_printf(s, "\nAnlage: %s", a->datei ? a->datei : "?");
	}

	return g_string_free(s, FALSE);
}

/* Name im Knoten, Lage in SondDokument */
static const Feld FELDER[] = {
		{ "kennung", G_STRUCT_OFFSET(SondDokument, kennung) },
		{ "richtung", G_STRUCT_OFFSET(SondDokument, richtung) },
		{ "datum", G_STRUCT_OFFSET(SondDokument, datum) },
		{ "betreff", G_STRUCT_OFFSET(SondDokument, betreff) },
		{ "text", G_STRUCT_OFFSET(SondDokument, text) },
		{ "stand", G_STRUCT_OFFSET(SondDokument, stand) },
		{ "ausgefertigt_am", G_STRUCT_OFFSET(SondDokument, ausgefertigt_am) },
		{ "ausgefertigt_von", G_STRUCT_OFFSET(SondDokument, ausgefertigt_von) },
		{ "weg", G_STRUCT_OFFSET(SondDokument, weg) },
		{ "neu", G_STRUCT_OFFSET(SondDokument, neu) },
		{ "zustellung", G_STRUCT_OFFSET(SondDokument, zustellung) },
		{ "zugestellt_am", G_STRUCT_OFFSET(SondDokument, zugestellt_am) },
		{ "verfuegt_am", G_STRUCT_OFFSET(SondDokument, verfuegt_am) },
		{ "verfuegt_von", G_STRUCT_OFFSET(SondDokument, verfuegt_von) },
		{ "fristen_geprueft_am", G_STRUCT_OFFSET(SondDokument, fristen_geprueft_am) },
		{ "fristen_geprueft_von", G_STRUCT_OFFSET(SondDokument, fristen_geprueft_von) },
		{ "verschoben", G_STRUCT_OFFSET(SondDokument, verschoben) },
		{ "von_name", G_STRUCT_OFFSET(SondDokument, von_name) },
		{ "begleitmail", G_STRUCT_OFFSET(SondDokument, begleitmail) },
		{ "rechnung", G_STRUCT_OFFSET(SondDokument, rechnung) },
		{ "rechnungsnummer", G_STRUCT_OFFSET(SondDokument, rechnungsnummer) },
		{ "rechnungseingaben", G_STRUCT_OFFSET(SondDokument, rechnungseingaben) } };

void sond_dokument_in_knoten(const SondDokument *d, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_DOKUMENT_LABEL);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++) {
		const gchar *wert = *feld(d, &FELDER[i]);

		if (wert && wert[0])
			sond_graph_node_set_property_string(node, FELDER[i].name, wert);
	}
	if (d->dateien && d->dateien[0])
		sond_graph_node_set_property(node, "datei", (const gchar**) d->dateien,
				g_strv_length(d->dateien));
}

SondDokument* sond_dokument_aus_knoten(SondGraphNode *node) {
	SondDokument *d = g_new0(SondDokument, 1);

	d->id = sond_graph_node_get_id(node);
	for (guint i = 0; i < G_N_ELEMENTS(FELDER); i++)
		*feld(d, &FELDER[i]) = sond_graph_node_get_property_string(node, FELDER[i].name);

	GPtrArray *dateien = sond_graph_node_get_property(node, "datei");

	for (guint i = 0; dateien && i < dateien->len; i++)
		sond_dokument_datei_anhaengen(d, g_ptr_array_index(dateien, i));
	if (dateien)
		g_ptr_array_unref(dateien);

	return d;
}

static gchar* gekuerzt(const gchar *text) {
	glong laenge = text ? g_utf8_strlen(text, -1) : 0;

	return g_strstrip(g_utf8_substring(text ? text : "", 0, MIN(laenge, BETREFF_MAX)));
}

gchar* sond_dokument_dateiname(const gchar *datum, const gchar *name, const gchar *betreff) {
	g_autofree gchar *n = gekuerzt(name);
	g_autofree gchar *b = gekuerzt(betreff);
	g_autofree gchar *roh = g_strconcat(datum, n[0] ? " " : "", n, b[0] ? " - " : "", b, NULL);
	g_autofree gchar *mit = NULL;

	g_strdelimit(roh, "\n\r\t", ' ');
	mit = g_strconcat(roh, ".odt", NULL);

	return sond_sanitize_filename(mit);
}
