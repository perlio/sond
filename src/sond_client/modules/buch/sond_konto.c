/*
 sond (sond_konto.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_konto.h"

#include <gio/gio.h>
#include <string.h>

const gchar *const sond_konto_arten[] = { SOND_KONTO_SACH, SOND_KONTO_BANK, SOND_KONTO_KASSE,
		SOND_KONTO_UMBUCHUNG, NULL };
const gchar *const sond_konto_spalten[] = { "", SOND_KONTO_HONORAR, SOND_KONTO_AUSLAGEN,
		SOND_KONTO_FREMDGELD, NULL };

gboolean sond_konto_vortrag_vorgabe(const gchar *nummer, const gchar *art) {
	if (g_strcmp0(art, SOND_KONTO_BANK) == 0 || g_strcmp0(art, SOND_KONTO_KASSE) == 0)
		return TRUE;

	return g_strcmp0(art, SOND_KONTO_SACH) == 0 && nummer && nummer[0]
			&& g_strcmp0(nummer, "1700") < 0;
}

SondKonto* sond_konto_new(const gchar *nummer, const gchar *name, const gchar *art) {
	SondKonto *k = g_new0(SondKonto, 1);

	k->nummer = g_strdup(nummer);
	k->name = g_strdup(name);
	k->art = g_strdup(art);

	k->vortrag = sond_konto_vortrag_vorgabe(k->nummer, k->art);

	return k;
}

void sond_konto_free(SondKonto *k) {
	if (!k)
		return;
	g_free(k->nummer);
	g_free(k->name);
	g_free(k->art);
	g_free(k->spalte);
	g_free(k->anfang_datum);
	g_free(k);
}

gboolean sond_konto_ist_geld(const SondKonto *k) {
	return g_strcmp0(k->art, SOND_KONTO_BANK) == 0 || g_strcmp0(k->art, SOND_KONTO_KASSE) == 0;
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert && wert[0])
		sond_graph_node_set_property_string(node, key, wert);
	else
		sond_graph_node_remove_property(node, key);
}

static void setzen_zahl(SondGraphNode *node, const gchar *key, gint64 wert) {
	g_autofree gchar *text = wert ? g_strdup_printf("%" G_GINT64_FORMAT, wert) : NULL;

	setzen(node, key, text);
}

static gint64 zahl(SondGraphNode *node, const gchar *key) {
	g_autofree gchar *text = sond_graph_node_get_property_string(node, key);

	return text ? g_ascii_strtoll(text, NULL, 10) : 0;
}

void sond_konto_in_knoten(const SondKonto *k, SondGraphNode *node) {
	gboolean geld = sond_konto_ist_geld(k);

	sond_graph_node_set_label(node, SOND_KONTO_LABEL);
	setzen(node, "nummer", k->nummer);
	setzen(node, "name", k->name);
	setzen(node, "art", k->art);
	setzen(node, "spalte", g_strcmp0(k->art, SOND_KONTO_SACH) == 0 ? k->spalte : NULL);
	setzen_zahl(node, "ust", k->ust);
	setzen_zahl(node, "anfang", geld ? k->anfang : 0);
	setzen(node, "anfang_datum", geld ? k->anfang_datum : NULL);
	setzen_zahl(node, "ausgeblendet", k->ausgeblendet ? 1 : 0);
	setzen_zahl(node, "vortrag", geld || k->vortrag ? 1 : 0);
}

SondKonto* sond_konto_aus_knoten(SondGraphNode *node) {
	SondKonto *k = g_new0(SondKonto, 1);

	k->id = sond_graph_node_get_id(node);
	k->nummer = sond_graph_node_get_property_string(node, "nummer");
	k->name = sond_graph_node_get_property_string(node, "name");
	k->art = sond_graph_node_get_property_string(node, "art");
	k->spalte = sond_graph_node_get_property_string(node, "spalte");
	k->ust = (gint) zahl(node, "ust");
	k->anfang = zahl(node, "anfang");
	k->anfang_datum = sond_graph_node_get_property_string(node, "anfang_datum");
	k->ausgeblendet = zahl(node, "ausgeblendet") != 0;
	{
		g_autofree gchar *v = sond_graph_node_get_property_string(node, "vortrag");

		k->vortrag = v ? g_strcmp0(v, "0") != 0 :
				sond_konto_vortrag_vorgabe(k->nummer, k->art);
	}

	return k;
}

static gboolean fehlt(GError **error, const gchar *text) {
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, text);

	return FALSE;
}

gboolean sond_konto_pruefen(const SondKonto *k, GPtrArray *alle, GError **error) {
	if (!k->nummer || strlen(k->nummer) != 4 || strspn(k->nummer, "0123456789") != 4)
		return fehlt(error, "Die Nummer muss aus vier Ziffern bestehen.");
	if (!k->name || !k->name[0])
		return fehlt(error, "Der Name fehlt.");
	if (!k->art || !g_strv_contains(sond_konto_arten, k->art))
		return fehlt(error, "Die Art fehlt.");
	if (k->ust != 0 && k->ust != 7 && k->ust != 19)
		return fehlt(error, "Der Steuersatz ist 0, 7 oder 19 %.");
	if (sond_konto_ist_geld(k) && k->anfang && !k->anfang_datum)
		return fehlt(error, "Zum Anfangsbestand fehlt das Datum.");
	for (guint i = 0; alle && i < alle->len; i++) {
		const SondKonto *anderes = g_ptr_array_index(alle, i);

		if (anderes->id != k->id && g_strcmp0(anderes->nummer, k->nummer) == 0) {
			g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
					"Die Nummer %s hat schon das Konto \"%s\".", k->nummer, anderes->name);

			return FALSE;
		}
	}

	return TRUE;
}

typedef struct {
	const gchar *nummer, *name, *art, *spalte;
	gint ust;
} Vorgabe;

#define B SOND_KONTO_BANK
#define S SOND_KONTO_SACH
#define H SOND_KONTO_HONORAR

static const Vorgabe vorgaben[] = {
	{ "0420", "Büroeinrichtung", S, NULL, 19 },
	{ "0480", "Geringwertige Wirtschaftsgüter", S, NULL, 19 },
	{ "1000", "Kasse", SOND_KONTO_KASSE },
	{ "1200", "Bank", B },
	{ "1360", "Geldtransit", S },
	/* Nummer mit dem Steuerberater abstimmen */
	{ "1399", "Umbuchungen", SOND_KONTO_UMBUCHUNG },
	{ "1590", "Durchlaufende Posten", S, SOND_KONTO_AUSLAGEN },
	{ "1592", "Fremdgeld", S, SOND_KONTO_FREMDGELD },
	{ "1780", "Umsatzsteuer-Vorauszahlungen", S },
	{ "1800", "Privatentnahmen", S },
	{ "1890", "Privateinlagen", S },
	{ "4120", "Gehälter", S },
	{ "4130", "Gesetzliche soziale Aufwendungen", S },
	{ "4210", "Miete", S },
	{ "4360", "Versicherungen", S },
	{ "4380", "Beiträge", S },
	{ "4530", "Laufende Fahrzeug-Betriebskosten", S, NULL, 19 },
	{ "4600", "Werbekosten", S, NULL, 19 },
	{ "4670", "Reisekosten Unternehmer", S, NULL, 19 },
	{ "4806", "Wartung Hard- und Software", S, NULL, 19 },
	{ "4910", "Porto", S },
	{ "4920", "Telefon", S, NULL, 19 },
	{ "4930", "Bürobedarf", S, NULL, 19 },
	{ "4940", "Zeitschriften, Bücher", S, NULL, 7 },
	{ "4945", "Fortbildungskosten", S, NULL, 19 },
	{ "4950", "Rechts- und Beratungskosten", S, NULL, 19 },
	{ "4955", "Buchführungskosten", S, NULL, 19 },
	{ "4970", "Nebenkosten des Geldverkehrs", S },
	{ "8100", "Steuerfreie Umsätze", S, H },
	{ "8300", "Erlöse 7 % USt", S, H, 7 },
	{ "8336", "Erlöse sonstige Leistungen EU-Ausland", S, H },
	{ "8338", "Erlöse Drittland", S, H },
	{ "8400", "Erlöse 19 % USt", S, H, 19 },
};

#undef B
#undef S
#undef H

GPtrArray* sond_konto_vorschlag(void) {
	GPtrArray *liste = g_ptr_array_new_with_free_func((GDestroyNotify) sond_konto_free);

	for (guint i = 0; i < G_N_ELEMENTS(vorgaben); i++) {
		const Vorgabe *v = &vorgaben[i];
		SondKonto *k = sond_konto_new(v->nummer, v->name, v->art);

		k->spalte = g_strdup(v->spalte);
		k->ust = v->ust;
		g_ptr_array_add(liste, k);
	}

	return liste;
}
