/*
 sond (sond_stapel.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_stapel.h"

#include <stdio.h>
#include <string.h>

void sond_stapel_punkt_free(SondStapelPunkt *p) {
	if (!p)
		return;
	g_free(p->datum);
	g_free(p->text);
	if (p->sb)
		g_ptr_array_unref(p->sb);
	g_free(p->von);
	g_free(p->bei);
	g_free(p);
}

/* "JJJJ-MM-TT" plus @tage (g_free); NULL bei ungültigem Datum */
static gchar* tag_plus(const gchar *iso, gint tage) {
	guint j = 0, m = 0, t = 0;
	GDate datum;

	if (!iso || sscanf(iso, "%4u-%2u-%2u", &j, &m, &t) != 3
			|| !g_date_valid_dmy(t, (GDateMonth) m, (GDateYear) j))
		return NULL;
	g_date_clear(&datum, 1);
	g_date_set_dmy(&datum, t, (GDateMonth) m, (GDateYear) j);
	g_date_add_days(&datum, tage);

	return g_strdup_printf("%04u-%02u-%02u", g_date_get_year(&datum),
			(guint) g_date_get_month(&datum), g_date_get_day(&datum));
}

gboolean sond_stapel_faellig(SondStapelArt art, const gchar *datum, const gchar *heute) {
	g_autofree gchar *grenze = tag_plus(heute,
			art == SOND_STAPEL_FRIST ? SOND_STAPEL_FRIST_VORLAUF : 0);

	return datum && grenze && strncmp(datum, grenze, 10) <= 0;
}

/* Ostersonntag (gregorianisch) */
static void ostern(guint jahr, GDate *datum) {
	guint a = jahr % 19, b = jahr / 100, c = jahr % 100;
	guint h = (19 * a + b - b / 4 - (b - (b + 8) / 25 + 1) / 3 + 15) % 30;
	guint l = (32 + 2 * (b % 4) + 2 * (c / 4) - h - c % 4) % 7;
	guint m = (a + 11 * h + 22 * l) / 451;

	g_date_set_dmy(datum, (h + l - 7 * m + 114) % 31 + 1,
			(GDateMonth) ((h + l - 7 * m + 114) / 31), (GDateYear) jahr);
}

gboolean sond_stapel_arbeitstag(const GDate *datum) {
	static const struct {
		guint tag, monat;
	} FEST[] = { { 1, 1 }, { 1, 5 }, { 3, 10 }, { 1, 11 }, { 25, 12 }, { 26, 12 } };
	/* Karfreitag, Ostermontag, Himmelfahrt, Pfingstmontag, Fronleichnam */
	static const gint NACH_OSTERN[] = { -2, 1, 39, 50, 60 };
	GDate oster;
	gint abstand = 0;

	if (g_date_get_weekday(datum) >= G_DATE_SATURDAY)
		return FALSE;
	for (guint i = 0; i < G_N_ELEMENTS(FEST); i++)
		if (g_date_get_day(datum) == FEST[i].tag
				&& (guint) g_date_get_month(datum) == FEST[i].monat)
			return FALSE;
	g_date_clear(&oster, 1);
	ostern(g_date_get_year(datum), &oster);
	abstand = g_date_days_between(&oster, datum);
	for (guint i = 0; i < G_N_ELEMENTS(NACH_OSTERN); i++)
		if (abstand == NACH_OSTERN[i])
			return FALSE;

	return TRUE;
}

gchar* sond_stapel_naechster_arbeitstag(const gchar *heute) {
	g_autofree gchar *tag = tag_plus(heute, 0);
	guint j = 0, m = 0, t = 0;
	GDate datum;

	if (!tag || sscanf(tag, "%4u-%2u-%2u", &j, &m, &t) != 3)
		return NULL;
	g_date_clear(&datum, 1);
	g_date_set_dmy(&datum, t, (GDateMonth) m, (GDateYear) j);
	do
		g_date_add_days(&datum, 1);
	while (!sond_stapel_arbeitstag(&datum));

	return g_strdup_printf("%04u-%02u-%02u", g_date_get_year(&datum),
			(guint) g_date_get_month(&datum), g_date_get_day(&datum));
}

gboolean sond_stapel_anlass(const SondStapelPunkt *p, const gchar *heute) {
	return sond_stapel_faellig(p->art, p->datum, heute);
}

gboolean sond_stapel_sperrt(const SondStapelPunkt *p, const gchar *heute) {
	g_autofree gchar *grenze = NULL;

	if (p->art == SOND_STAPEL_WIEDERVORLAGE)
		return sond_stapel_anlass(p, heute);
	grenze = sond_stapel_naechster_arbeitstag(heute);

	return p->datum && grenze && strncmp(p->datum, grenze, 10) <= 0;
}

static gboolean enthaelt(const GPtrArray *a, const gchar *text) {
	for (guint i = 0; i < a->len; i++)
		if (g_strcmp0(g_ptr_array_index((GPtrArray*) a, i), text) == 0)
			return TRUE;

	return FALSE;
}

gboolean sond_stapel_gehoert(const SondStapelPunkt *p, const GPtrArray *akte_sb, const gchar *sb) {
	if (p->sb && p->sb->len)
		return enthaelt(p->sb, sb);

	return !akte_sb || !akte_sb->len || enthaelt(akte_sb, sb);
}

/* ";<Termin>:<Datum>;" - eine verlegte Frist gilt als neue */
static gchar* kennung(const SondStapelPunkt *p) {
	return g_strdup_printf(";%" G_GINT64_FORMAT ":%s;", p->id, p->datum ? p->datum : "");
}

SondStapelTun sond_stapel_abgleich(gboolean kante, const gchar *weggelegt, const GPtrArray *punkte,
		const gchar *heute) {
	gboolean anlass = FALSE, neu = FALSE;

	for (guint i = 0; punkte && i < punkte->len; i++) {
		const SondStapelPunkt *p = g_ptr_array_index((GPtrArray*) punkte, i);

		if (!sond_stapel_anlass(p, heute))
			continue;
		anlass = TRUE;
		if (weggelegt && *weggelegt) {
			g_autofree gchar *k = kennung(p);

			neu = neu || sond_stapel_sperrt(p, heute) || !strstr(weggelegt, k);
		}
	}
	if (!kante)
		return anlass ? SOND_STAPEL_ANLEGEN : SOND_STAPEL_NICHTS;
	if (!weggelegt || !*weggelegt)
		return SOND_STAPEL_NICHTS;
	if (neu)
		return SOND_STAPEL_HERVORHOLEN;

	return anlass ? SOND_STAPEL_NICHTS : SOND_STAPEL_ENTFERNEN;
}

gboolean sond_stapel_liegt(gboolean kante, const gchar *weggelegt, SondStapelTun tun) {
	if (tun == SOND_STAPEL_ANLEGEN || tun == SOND_STAPEL_HERVORHOLEN)
		return TRUE;

	return tun == SOND_STAPEL_NICHTS && kante && (!weggelegt || !*weggelegt);
}

gchar* sond_stapel_merkmal(const GPtrArray *punkte, const gchar *heute) {
	GString *s = g_string_new(NULL);

	for (guint i = 0; punkte && i < punkte->len; i++) {
		const SondStapelPunkt *p = g_ptr_array_index((GPtrArray*) punkte, i);

		if (p->art == SOND_STAPEL_FRIST && sond_stapel_anlass(p, heute)) {
			g_autofree gchar *k = kennung(p);

			g_string_append(s, s->len ? k + 1 : k);
		}
	}

	return g_string_free(s, s->len == 0);
}

/* Fristen vor allem anderen, dann nach Datum */
static gint nach_datum(const SondStapelPunkt *a, const SondStapelPunkt *b) {
	gint cmp = (b->art == SOND_STAPEL_FRIST) - (a->art == SOND_STAPEL_FRIST);

	if (!cmp)
		cmp = g_strcmp0(a->datum, b->datum);
	if (!cmp)
		cmp = (gint) a->art - (gint) b->art;

	return cmp ? cmp : (a->id > b->id) - (a->id < b->id);
}

/* erst nach dem ersten Punkt der Akte, dann innerhalb */
static gint nach_akte(gconstpointer a, gconstpointer b, gpointer fruehestes) {
	const SondStapelPunkt *x = *(SondStapelPunkt* const*) a;
	const SondStapelPunkt *y = *(SondStapelPunkt* const*) b;
	gint cmp = 0;

	if (x->akte_id == y->akte_id)
		return nach_datum(x, y);
	cmp = nach_datum(g_hash_table_lookup(fruehestes, &x->akte_id),
			g_hash_table_lookup(fruehestes, &y->akte_id));

	return cmp ? cmp : (x->akte_id > y->akte_id) - (x->akte_id < y->akte_id);
}

void sond_stapel_ordnen(GPtrArray *punkte) {
	GHashTable *fruehestes = g_hash_table_new(g_int64_hash, g_int64_equal);

	for (guint i = 0; i < punkte->len; i++) {
		SondStapelPunkt *p = g_ptr_array_index(punkte, i);
		SondStapelPunkt *bisher = g_hash_table_lookup(fruehestes, &p->akte_id);

		if (!bisher || nach_datum(p, bisher) < 0)
			g_hash_table_insert(fruehestes, &p->akte_id, p);
	}
	g_ptr_array_sort_with_data(punkte, nach_akte, fruehestes);
	g_hash_table_destroy(fruehestes);
}
