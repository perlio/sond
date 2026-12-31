/*
 sond (sond_rvg_posten.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_rvg_posten.h"

#include <string.h>

gint sond_rvg_takt_minuten(gint minuten, guint takt) {
	return (gint) ((minuten + takt - 1) / takt * takt);
}

gint64 sond_rvg_zeitbetrag(gint minuten, gint64 satz) {
	return (satz * minuten + 30) / 60;
}

GArray* sond_rvg_posten_ids(const SondRvgAbrechnung *abr) {
	GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		const SondRvgAngelegenheit *a = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < a->positionen->len; k++) {
			const SondRvgPosition *p = g_ptr_array_index(a->positionen, k);
			g_auto(GStrv) teile = p->posten ? g_strsplit(p->posten, ",", -1) : NULL;

			for (guint n = 0; teile && teile[n]; n++) {
				gint64 id = g_ascii_strtoll(teile[n], NULL, 10);

				if (id > 0)
					g_array_append_val(ids, id);
			}
		}
	}

	return ids;
}

gboolean sond_rvg_posten_enthalten(const SondRvgAbrechnung *abr, gint64 id) {
	g_autoptr(GArray) ids = sond_rvg_posten_ids(abr);

	for (guint i = 0; i < ids->len; i++)
		if (g_array_index(ids, gint64, i) == id)
			return TRUE;

	return FALSE;
}

static void merken(SondRvgPosition *p, gint64 id) {
	gchar *neu = p->posten ? g_strdup_printf("%s,%" G_GINT64_FORMAT, p->posten, id) :
			g_strdup_printf("%" G_GINT64_FORMAT, id);

	g_free(p->posten);
	p->posten = neu;
}

/* die Position @vv der Angelegenheit, sonst eine neue */
static SondRvgPosition* sammelposition(SondRvgAngelegenheit *ang, const gchar *vv) {
	for (guint i = 0; i < ang->positionen->len; i++) {
		SondRvgPosition *p = g_ptr_array_index(ang->positionen, i);

		if (p->vv && strcmp(p->vv->nummer, vv) == 0)
			return p;
	}

	return sond_rvg_position_new(ang, vv);
}

/* "TT.MM.JJJJ" aus "JJJJ-MM-TT" */
static gchar* tag(const gchar *iso) {
	if (!iso || strlen(iso) != 10)
		return g_strdup(iso ? iso : "");

	return g_strdup_printf("%.2s.%.2s.%.4s", iso + 8, iso + 5, iso);
}

static void zeit(SondRvgAngelegenheit *ang, const SondVormerkung *v, guint takt) {
	SondRvgPosition *p = sond_rvg_position_new(ang, NULL);
	gint min = sond_rvg_takt_minuten(MAX(sond_vormerkung_minuten(v), 0), takt);
	g_autofree gchar *datum = tag(v->datum), *satz = sond_rvg_betrag_text(v->satz);
	GString *text = g_string_new("Zeitvergütung ");

	g_string_append(text, datum);
	if (v->bearbeiter && v->bearbeiter[0])
		g_string_append_printf(text, " (%s)", v->bearbeiter);
	g_string_append_printf(text, ": %d:%02d Std. zu %s €", min / 60, min % 60, satz);
	if (v->text && v->text[0])
		g_string_append_printf(text, ", %s", v->text);
	g_free(p->text);
	p->text = g_string_free(text, FALSE);
	p->betrag = sond_rvg_zeitbetrag(min, v->satz);
	merken(p, v->id);
}

/* "Fahrtkosten ... am 23.05.2026, LG Bonn" */
static gchar* auslage_text(const SondRvgVV *vv, const gchar *datum, const gchar *zusatz) {
	return g_strconcat(vv->text, " am ", datum, zusatz && zusatz[0] ? ", " : "",
			zusatz ? zusatz : "", NULL);
}

static void abwesenheit(SondRvgAngelegenheit *ang, const SondVormerkung *v) {
	/* Minuten in der Mitte bzw. jenseits der Stufen der Nr. 7005 */
	static const guint minuten[] = { 240, 480, 481 };
	SondRvgPosition *p = sond_rvg_position_new(ang, "7005");
	g_autofree gchar *datum = tag(v->datum);

	g_free(p->text);
	p->text = auslage_text(p->vv, datum, v->text);
	p->menge = minuten[CLAMP(v->menge, 1, 3) - 1];
	merken(p, v->id);
}

/* gezahlte Auslage aus dem Journal: netto, einzeln */
static void gezahlt(SondRvgAngelegenheit *ang, const SondVormerkung *v) {
	SondRvgPosition *p = sond_rvg_position_new(ang, NULL);
	g_autofree gchar *datum = tag(v->datum);

	g_free(p->text);
	p->text = g_strdup_printf("%s %s", datum, v->text ? v->text : "Auslage");
	p->betrag = v->betrag;
	p->auslage = TRUE;
	merken(p, v->id);
}

static void fahrt(SondRvgAngelegenheit *ang, const SondVormerkung *v) {
	SondRvgPosition *p = sond_rvg_position_new(ang, "7003");
	g_autofree gchar *datum = tag(v->datum), *text = NULL;

	text = auslage_text(p->vv, datum, v->text);
	g_free(p->text);
	p->text = g_strdup_printf("%s (%" G_GINT64_FORMAT " km)", text, v->menge);
	p->menge = (guint) v->menge;
	merken(p, v->id);
}

gboolean sond_rvg_posten_uebernehmen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang,
		GPtrArray *posten, guint takt, GError **error) {
	for (guint i = 0; i < posten->len && !takt; i++) {
		const SondVormerkung *v = g_ptr_array_index(posten, i);

		if (g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0) {
			g_set_error_literal(error, SOND_RVG_ERROR, SOND_RVG_ERROR_EINGABE,
					"Bitte den Takt in Minuten angeben.");

			return FALSE;
		}
	}
	for (guint i = 0; i < posten->len; i++) {
		const SondVormerkung *v = g_ptr_array_index(posten, i);

		if (sond_rvg_posten_enthalten(abr, v->id))
			continue;
		if (g_strcmp0(v->art, SOND_VORMERKUNG_ZEIT) == 0)
			zeit(ang, v, takt);
		else if (g_strcmp0(v->art, SOND_VORMERKUNG_ABWESENHEIT) == 0)
			abwesenheit(sond_rvg_anlage(abr), v);
		else if (g_strcmp0(v->art, SOND_VORMERKUNG_KILOMETER) == 0)
			fahrt(sond_rvg_anlage(abr), v);
		else if (g_strcmp0(v->art, SOND_VORMERKUNG_AUSLAGE) == 0)
			gezahlt(sond_rvg_anlage(abr), v);
		else {
			SondRvgPosition *p = sammelposition(ang, "7000");

			p->menge += (guint) v->menge;
			merken(p, v->id);
		}
	}

	return TRUE;
}
