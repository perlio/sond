/*
 sond (sond_rvg_konto.c) - Akten, Beweisstücke, Unterlagen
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


#include "sond_rvg_konto.h"

#include "../schriftverkehr/sond_dokument.h"
#include "../buch/sond_buchung.h"
#include "sond_rvg.h"

void sond_rechnung_free(SondRechnung *r) {
	if (!r)
		return;
	g_free(r->nummer);
	g_free(r->datum);
	g_free(r->empfaenger);
	g_free(r->eingaben);
	g_free(r->datei);
	g_free(r->bezug);
	g_free(r->storniert);
	g_free(r->abgezogen);
	g_free(r);
}

gint64 sond_rechnung_brutto(const SondRechnung *r) {
	return r->netto + r->ust + r->durchlaufend;
}

static void setzen(SondGraphNode *node, const gchar *key, const gchar *wert) {
	if (wert && wert[0])
		sond_graph_node_set_property_string(node, key, wert);
	else
		sond_graph_node_remove_property(node, key);
}

static void setzen_zahl(SondGraphNode *node, const gchar *key, gint64 wert) {
	g_autofree gchar *text = g_strdup_printf("%" G_GINT64_FORMAT, wert);

	setzen(node, key, text);
}

static gint64 zahl(SondGraphNode *node, const gchar *key) {
	g_autofree gchar *text = sond_graph_node_get_property_string(node, key);

	return text ? g_ascii_strtoll(text, NULL, 10) : 0;
}

void sond_rechnung_in_knoten(const SondRechnung *r, SondGraphNode *node) {
	sond_graph_node_set_label(node, SOND_RECHNUNG_LABEL);
	setzen(node, "nummer", r->nummer);
	setzen(node, "datum", r->datum);
	setzen(node, "empfaenger", r->empfaenger);
	setzen_zahl(node, "an_id", r->an_id);
	setzen(node, "eingaben", r->eingaben);
	setzen(node, "datei", r->datei);
	setzen(node, "bezug", r->bezug);
	setzen(node, "storniert", r->storniert);
	setzen(node, "abgezogen", r->abgezogen);
	setzen_zahl(node, "netto", r->netto);
	setzen_zahl(node, "gebuehren", r->gebuehren);
	setzen_zahl(node, "ust", r->ust);
	setzen_zahl(node, "durchlaufend", r->durchlaufend);
	setzen_zahl(node, "akonto", r->akonto);
	setzen_zahl(node, "ust_prozent", r->ust_prozent);
}

SondRechnung* sond_rechnung_aus_knoten(SondGraphNode *node) {
	SondRechnung *r = g_new0(SondRechnung, 1);

	r->id = sond_graph_node_get_id(node);
	r->nummer = sond_graph_node_get_property_string(node, "nummer");
	r->datum = sond_graph_node_get_property_string(node, "datum");
	r->empfaenger = sond_graph_node_get_property_string(node, "empfaenger");
	r->an_id = zahl(node, "an_id");
	r->eingaben = sond_graph_node_get_property_string(node, "eingaben");
	r->datei = sond_graph_node_get_property_string(node, "datei");
	r->bezug = sond_graph_node_get_property_string(node, "bezug");
	r->storniert = sond_graph_node_get_property_string(node, "storniert");
	r->abgezogen = sond_graph_node_get_property_string(node, "abgezogen");
	r->netto = zahl(node, "netto");
	r->gebuehren = zahl(node, "gebuehren");
	r->ust = zahl(node, "ust");
	r->durchlaufend = zahl(node, "durchlaufend");
	r->akonto = zahl(node, "akonto");
	r->ust_prozent = (gint) zahl(node, "ust_prozent");

	return r;
}

gboolean sond_rechnung_abziehbar(const SondRechnung *r) {
	return !r->bezug && !r->storniert;
}

gchar* sond_rechnung_storno_hindernis(const SondRechnung *r, GPtrArray *alle) {
	if (r->bezug)
		return g_strdup("Eine Stornorechnung wird nicht storniert.");
	if (r->storniert)
		return g_strdup_printf("Die Rechnung ist schon mit %s storniert.", r->storniert);
	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *s = g_ptr_array_index(alle, i);
		g_auto(GStrv) nummern = NULL;

		if (!sond_rechnung_abziehbar(s) || !s->abgezogen)
			continue;
		nummern = g_strsplit(s->abgezogen, "\n", -1);
		if (g_strv_contains((const gchar* const*) nummern, r->nummer))
			return g_strdup_printf("Rechnung %s zieht diese ab. Bitte zuerst jene stornieren.",
					s->nummer);
	}

	return NULL;
}

static gint nach_text(gconstpointer a, gconstpointer b) {
	return g_strcmp0(*(const gchar* const*) a, *(const gchar* const*) b);
}

gchar* sond_rechnung_stand(GPtrArray *alle, const gchar *ohne) {
	g_autoptr(GPtrArray) nummern = g_ptr_array_new();
	GString *s = g_string_new(NULL);

	for (guint i = 0; i < alle->len; i++) {
		const SondRechnung *r = g_ptr_array_index(alle, i);

		if (r->nummer && g_strcmp0(r->nummer, ohne) != 0)
			g_ptr_array_add(nummern, r->nummer);
	}
	g_ptr_array_sort(nummern, nach_text);
	for (guint i = 0; i < nummern->len; i++)
		g_string_append_printf(s, "%s\n", (const gchar*) g_ptr_array_index(nummern, i));

	return g_string_free(s, FALSE);
}

#define GRUPPE "Rechnung"

gchar* sond_rechnung_entwurf_text(const SondRechnung *r, const gchar *stand) {
	g_autoptr(GKeyFile) kf = g_key_file_new();

	g_key_file_set_int64(kf, GRUPPE, "netto", r->netto);
	g_key_file_set_int64(kf, GRUPPE, "gebuehren", r->gebuehren);
	g_key_file_set_int64(kf, GRUPPE, "ust", r->ust);
	g_key_file_set_int64(kf, GRUPPE, "durchlaufend", r->durchlaufend);
	g_key_file_set_int64(kf, GRUPPE, "akonto", r->akonto);
	g_key_file_set_integer(kf, GRUPPE, "ust_prozent", r->ust_prozent);
	g_key_file_set_string(kf, GRUPPE, "bezug", r->bezug ? r->bezug : "");
	g_key_file_set_string(kf, GRUPPE, "abgezogen", r->abgezogen ? r->abgezogen : "");
	g_key_file_set_string(kf, GRUPPE, "stand", stand ? stand : "");

	return g_key_file_to_data(kf, NULL, NULL);
}

SondRechnung* sond_rechnung_aus_entwurf(const gchar *text, gchar **stand) {
	g_autoptr(GKeyFile) kf = g_key_file_new();
	SondRechnung *r = NULL;

	if (!text || !g_key_file_load_from_data(kf, text, (gsize) -1, G_KEY_FILE_NONE, NULL)
			|| !g_key_file_has_key(kf, GRUPPE, "netto", NULL))
		return NULL;
	r = g_new0(SondRechnung, 1);
	r->netto = g_key_file_get_int64(kf, GRUPPE, "netto", NULL);
	r->gebuehren = g_key_file_get_int64(kf, GRUPPE, "gebuehren", NULL);
	r->ust = g_key_file_get_int64(kf, GRUPPE, "ust", NULL);
	r->durchlaufend = g_key_file_get_int64(kf, GRUPPE, "durchlaufend", NULL);
	r->akonto = g_key_file_get_int64(kf, GRUPPE, "akonto", NULL);
	r->ust_prozent = g_key_file_get_integer(kf, GRUPPE, "ust_prozent", NULL);
	r->bezug = g_key_file_get_string(kf, GRUPPE, "bezug", NULL);
	r->abgezogen = g_key_file_get_string(kf, GRUPPE, "abgezogen", NULL);
	if (r->bezug && !r->bezug[0])
		g_clear_pointer(&r->bezug, g_free);
	if (stand)
		*stand = g_key_file_get_string(kf, GRUPPE, "stand", NULL);

	return r;
}

static void zeile_free(gpointer data) {
	SondKontoZeile *z = data;

	g_free(z->datum);
	g_free(z->text);
	g_free(z);
}

/* die erste Zeile der Anschrift, die kein Versandvermerk ist */
static gchar* name_aus(const gchar *anschrift) {
	g_auto(GStrv) zeilen = NULL;
	g_autofree gchar *vermerk = NULL;

	if (!anschrift)
		return NULL;
	zeilen = g_strsplit(anschrift, "\n", -1);
	vermerk = sond_versandvermerk(anschrift);
	for (guint i = vermerk ? 1 : 0; zeilen[i]; i++)
		if (zeilen[i][0])
			return g_strdup(zeilen[i]);

	return NULL;
}

static gchar* text_zu(const SondRechnung *r) {
	GString *s = g_string_new(NULL);
	g_autofree gchar *name = name_aus(r->empfaenger);

	if (r->bezug)
		g_string_append_printf(s, "Stornorechnung %s zu %s", r->nummer ? r->nummer : "",
				r->bezug);
	else
		g_string_append_printf(s, "Rechnung %s", r->nummer ? r->nummer : "");
	if (name)
		g_string_append_printf(s, " an %s", name);
	if (r->abgezogen && r->abgezogen[0] && !r->bezug) {
		g_auto(GStrv) nummern = g_strsplit(r->abgezogen, "\n", -1);
		g_autoptr(GString) liste = g_string_new(NULL);

		for (guint i = 0; nummern[i]; i++)
			if (nummern[i][0])
				g_string_append_printf(liste, "%s%s", liste->len ? ", " : "", nummern[i]);
		g_string_append_printf(s, " (abzüglich %s)", liste->str);
	}
	if (r->storniert)
		g_string_append_printf(s, " – storniert durch %s", r->storniert);

	return g_string_free(s, FALSE);
}

/* nach Datum, am selben Tag in der Reihenfolge der Buchung */
static gint aelteste_zuerst(gconstpointer a, gconstpointer b) {
	const SondKontoZeile *x = *(SondKontoZeile* const*) a, *y = *(SondKontoZeile* const*) b;
	gint c = g_strcmp0(x->datum, y->datum);
	/* am selben Tag erst die Rechnungen, dann die Zahlungen */
	if (!c && !x->rechnung != !y->rechnung)
		return x->rechnung ? -1 : 1;

	return c ? c : (x->folge > y->folge) - (x->folge < y->folge);
}

GPtrArray* sond_konto_zeilen(GPtrArray *rechnungen) {
	GPtrArray *zeilen = g_ptr_array_new_with_free_func(zeile_free);

	for (guint i = 0; i < rechnungen->len; i++) {
		const SondRechnung *r = g_ptr_array_index(rechnungen, i);
		SondKontoZeile *z = g_new0(SondKontoZeile, 1);

		z->rechnung = r;
		z->datum = g_strdup(r->datum);
		z->text = text_zu(r);
		z->honorar = -(r->netto + r->ust);
		z->folge = r->id;
		if (r->durchlaufend) {
			g_autofree gchar *betrag = sond_rvg_betrag_text(ABS(r->durchlaufend));
			gchar *mit = g_strdup_printf("%s, dazu %s € durchlaufende Posten", z->text,
					betrag);

			g_free(z->text);
			z->text = mit;
		}
		g_ptr_array_add(zeilen, z);
	}
	g_ptr_array_sort(zeilen, aelteste_zuerst);

	return zeilen;
}

static const SondKonto* konto_mit(GPtrArray *konten, const gchar *nummer) {
	for (guint i = 0; i < konten->len; i++) {
		const SondKonto *k = g_ptr_array_index(konten, i);

		if (g_strcmp0(k->nummer, nummer) == 0)
			return k;
	}

	return NULL;
}

static gint nach_alter(gconstpointer a, gconstpointer b, gpointer rechnungen) {
	const SondRechnung *x = g_ptr_array_index((GPtrArray*) rechnungen, *(const guint*) a);
	const SondRechnung *y = g_ptr_array_index((GPtrArray*) rechnungen, *(const guint*) b);
	gint c = g_strcmp0(x->datum, y->datum);

	return c ? c : (x->id > y->id) - (x->id < y->id);
}

void sond_konto_offen(GPtrArray *rechnungen, GPtrArray *buchungen, GPtrArray *konten,
		gint64 *offen) {
	guint n = rechnungen->len;
	g_autofree gint64 *gezahlt = g_new0(gint64, n + 1);
	g_autofree guint *folge = g_new0(guint, n + 1);
	gint64 rest = 0;

	for (guint i = 0; i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);
		const SondKonto *gegen = konto_mit(konten, b->gegenkonto);
		guint k = 0;

		if (!gegen || g_strcmp0(gegen->spalte, SOND_KONTO_HONORAR) != 0
				|| !sond_buchung_gilt(b))
			continue;
		for (k = 0; k < n; k++) {
			const SondRechnung *r = g_ptr_array_index(rechnungen, k);

			if (b->rechnung_id && r->id == b->rechnung_id && sond_rechnung_abziehbar(r))
				break;
		}
		if (k < n)
			gezahlt[k] += b->betrag;
		else
			rest += b->betrag;
	}
	for (guint i = 0; i < n; i++) {
		const SondRechnung *r = g_ptr_array_index(rechnungen, i);
		gint64 soll = sond_rechnung_abziehbar(r) ? MAX(r->netto + r->ust, 0) : 0;
		gint64 passt = CLAMP(gezahlt[i], 0, soll);

		rest += gezahlt[i] - passt;    /* zu viel bzw. mehr zurück als gezahlt */
		gezahlt[i] = passt;
		offen[i] = soll;
		folge[i] = i;
	}
	g_sort_array(folge, n, sizeof(guint), nach_alter, rechnungen);
	for (guint i = 0; i < n && rest > 0; i++) {
		guint k = folge[i];
		gint64 teil = MIN(rest, offen[k] - gezahlt[k]);

		gezahlt[k] += teil;
		rest -= teil;
	}
	/* Rückzahlung ohne Angabe: von der jüngsten her */
	for (guint i = n; i > 0 && rest < 0; i--) {
		guint k = folge[i - 1];
		gint64 teil = MIN(-rest, gezahlt[k]);

		gezahlt[k] -= teil;
		rest += teil;
	}
	for (guint i = 0; i < n; i++)
		offen[i] -= gezahlt[i];
}

/* "bezahlt" oder "offen 300,00 €" an jede Rechnung */
static void stand_anfuegen(GPtrArray *zeilen, GPtrArray *buchungen, GPtrArray *konten) {
	g_autoptr(GPtrArray) rechnungen = g_ptr_array_new();
	g_autoptr(GPtrArray) ihre = g_ptr_array_new();
	g_autofree gint64 *offen = NULL;

	for (guint i = 0; i < zeilen->len; i++) {
		SondKontoZeile *z = g_ptr_array_index(zeilen, i);

		if (z->rechnung) {
			g_ptr_array_add(rechnungen, (gpointer) z->rechnung);
			g_ptr_array_add(ihre, z);
		}
	}
	offen = g_new0(gint64, rechnungen->len + 1);
	sond_konto_offen(rechnungen, buchungen, konten, offen);
	for (guint i = 0; i < rechnungen->len; i++) {
		SondKontoZeile *z = g_ptr_array_index(ihre, i);
		g_autofree gchar *betrag = NULL;
		gchar *text = NULL;

		if (!sond_rechnung_abziehbar(z->rechnung) || z->rechnung->netto <= 0)
			continue;
		betrag = sond_rvg_betrag_text(offen[i]);
		text = offen[i] ? g_strdup_printf("%s – offen %s €", z->text, betrag) :
				g_strconcat(z->text, " – bezahlt", NULL);
		g_free(z->text);
		z->text = text;
	}
}

void sond_konto_buchungen(GPtrArray *zeilen, GPtrArray *buchungen, GPtrArray *konten) {
	for (guint i = 0; i < buchungen->len; i++) {
		const SondBuchung *b = g_ptr_array_index(buchungen, i);
		const SondKonto *gegen = konto_mit(konten, b->gegenkonto);
		const SondKonto *konto = konto_mit(konten, b->konto);
		SondKontoZeile *z = NULL;

		/* auch Storniertes und Gegenbuchungen stehen da; sie heben sich auf */
		if (!gegen || !gegen->spalte)
			continue;
		z = g_new0(SondKontoZeile, 1);
		z->datum = g_strdup(b->datum);
		z->grau = !sond_buchung_gilt(b);
		g_autofree gchar *nummer = sond_buchung_nummer_text(b);
		z->text = g_strdup_printf("%s (%s, Nr. %s%s%s)%s", b->text ? b->text : "",
				konto ? konto->name : b->konto, nummer, b->rechnung ? ", auf " : "",
				b->rechnung ? b->rechnung : "", b->storniert ? " – storniert" : "");
		z->folge = (gint64) b->nummer * 1000 + b->unter;
		/* aus Sicht der Bank wie im Konto: Eingang Plus, Ausgang Minus */
		if (g_str_equal(gegen->spalte, SOND_KONTO_HONORAR))
			z->honorar = b->betrag;
		else if (g_str_equal(gegen->spalte, SOND_KONTO_AUSLAGEN))
			z->auslagen = b->betrag;
		else
			z->fremdgeld = b->betrag;
		g_ptr_array_add(zeilen, z);
	}
	stand_anfuegen(zeilen, buchungen, konten);
	g_ptr_array_sort(zeilen, aelteste_zuerst);
}

void sond_konto_saldo(GPtrArray *zeilen, gint64 *honorar, gint64 *auslagen, gint64 *fremdgeld) {
	*honorar = *auslagen = *fremdgeld = 0;
	for (guint i = 0; i < zeilen->len; i++) {
		const SondKontoZeile *z = g_ptr_array_index(zeilen, i);

		*honorar += z->honorar;
		*auslagen += z->auslagen;
		*fremdgeld += z->fremdgeld;
	}
}

gchar* sond_konto_betrag_text(gint64 cent) {
	g_autofree gchar *betrag = sond_rvg_betrag_text(cent);

	return g_strconcat(cent > 0 ? "+" : "", betrag, NULL);
}
