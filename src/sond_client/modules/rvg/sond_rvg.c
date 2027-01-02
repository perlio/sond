/*
 sond (sond_rvg.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_rvg.h"

#include <string.h>

#define RECHT_AB 20250601
#define MINDESTGEBUEHR 1500
#define WERT_MAX G_GINT64_CONSTANT(3000000000) /* 30 Mio. €, § 22 Abs. 2 */
#define ERHOEHUNG_SATZ 300
#define ERHOEHUNG_MAX 2000
#define ANRECHNUNG_SATZ_MAX 750
#define ANRECHNUNG_BETRAG_MAX 22500

G_DEFINE_QUARK(sond-rvg-error-quark, sond_rvg_error)

/* ---------------------------------------------------------------------------------------- */
/* Vergütungsverzeichnis                                                                    */

#define SATZ(nr, art, s, gr, text) \
	{ nr, text, SOND_RVG_TYP_SATZ, SOND_RVG_ART_##art, s, s, 0, 0, gr }
#define SRAHMEN(nr, art, von, bis, gr, text) \
	{ nr, text, SOND_RVG_TYP_SATZRAHMEN, SOND_RVG_ART_##art, von, bis, 0, 0, gr }
#define BRAHMEN(nr, art, von, bis, text) \
	{ nr, text, SOND_RVG_TYP_BETRAGSRAHMEN, SOND_RVG_ART_##art, 0, 0, (von) * 100, (bis) * 100, NULL }
#define FEST(nr, art, euro, text) \
	{ nr, text, SOND_RVG_TYP_FESTBETRAG, SOND_RVG_ART_##art, 0, 0, (euro) * 100, (euro) * 100, NULL }
/* Teile 4 und 5: Rahmen für den Wahlanwalt und Festgebühr des bestellten, in Cent */
#define STRAF(nr, typ, art, von, bis, best, text) \
	{ nr, text, SOND_RVG_TYP_##typ, SOND_RVG_ART_##art, 0, 0, von, bis, NULL, best }
#define SONDER(nr, typ, art, text) \
	{ nr, text, SOND_RVG_TYP_##typ, SOND_RVG_ART_##art, 0, 0, 0, 0, NULL }

static const SondRvgVV katalog[] = {
	SATZ("1000", EINIGUNG, 1500, "E", "Einigungsgebühr"),
	SATZ("1000.2", EINIGUNG, 700, "E", "Einigungsgebühr (Zahlungsvereinbarung)"),
	SATZ("1001", EINIGUNG, 1500, "E", "Aussöhnungsgebühr"),
	SATZ("1002", EINIGUNG, 1500, "E", "Erledigungsgebühr"),
	SATZ("1003", EINIGUNG, 1000, "E", "Einigungsgebühr, Gegenstand gerichtlich anhängig"),
	SATZ("1004", EINIGUNG, 1300, "E", "Einigungsgebühr, Rechtsmittelverfahren anhängig"),
	SONDER("1005", FREIBETRAG, EINIGUNG, "Einigung/Erledigung sozialrechtlich (Höhe der Geschäftsgebühr)"),
	SONDER("1006", FREIBETRAG, EINIGUNG, "Einigung/Erledigung sozialrechtlich (Höhe der Verfahrensgebühr)"),
	SONDER("1008", ERHOEHUNG, SONSTIGE, "Erhöhung für weitere Auftraggeber"),
	SONDER("1009", HEBEGEBUEHR, SONSTIGE, "Hebegebühr"),
	SATZ("1010", SONSTIGE, 300, NULL, "Zusatzgebühr für besonders umfangreiche Beweisaufnahme"),

	SRAHMEN("2100", PRUEFUNG, 500, 1000, NULL, "Prüfung der Erfolgsaussicht eines Rechtsmittels"),
	SATZ("2101", PRUEFUNG, 1300, NULL, "Prüfung der Erfolgsaussicht mit Gutachten"),
	BRAHMEN("2102", PRUEFUNG, 39, 419, "Prüfung der Erfolgsaussicht (Betragsrahmen)"),
	BRAHMEN("2103", PRUEFUNG, 65, 719, "Prüfung der Erfolgsaussicht mit Gutachten (Betragsrahmen)"),
	SRAHMEN("2200", GESCHAEFT, 100, 3000, NULL, "Geschäftsgebühr Einvernehmen nach § 28 EuRAG"),
	SRAHMEN("2201", GESCHAEFT, 100, 500, NULL, "Einvernehmen wird nicht hergestellt"),
	SRAHMEN("2300", GESCHAEFT, 500, 2500, NULL, "Geschäftsgebühr"),
	SATZ("2301", GESCHAEFT, 300, NULL, "Geschäftsgebühr, Schreiben einfacher Art"),
	BRAHMEN("2302", GESCHAEFT, 65, 837, "Geschäftsgebühr (Betragsrahmen)"),
	SATZ("2303", GESCHAEFT, 1500, NULL, "Geschäftsgebühr Güte- und Schlichtungsverfahren"),
	FEST("2500", SONSTIGE, 15, "Beratungshilfegebühr"),
	FEST("2501", BERATUNG, 42, "Beratungshilfe: Beratungsgebühr"),
	FEST("2502", BERATUNG, 84, "Beratungshilfe: Beratung zur Schuldenbereinigung"),
	FEST("2503", GESCHAEFT, 102, "Beratungshilfe: Geschäftsgebühr"),
	FEST("2504", GESCHAEFT, 324, "Beratungshilfe: Schuldenbereinigung bis 5 Gläubiger"),
	FEST("2505", GESCHAEFT, 486, "Beratungshilfe: Schuldenbereinigung 6 bis 10 Gläubiger"),
	FEST("2506", GESCHAEFT, 647, "Beratungshilfe: Schuldenbereinigung 11 bis 15 Gläubiger"),
	FEST("2507", GESCHAEFT, 810, "Beratungshilfe: Schuldenbereinigung über 15 Gläubiger"),
	FEST("2508", EINIGUNG, 180, "Beratungshilfe: Einigungs- und Erledigungsgebühr"),

	SATZ("3100", VERFAHREN, 1300, "V1", "Verfahrensgebühr"),
	SATZ("3101", VERFAHREN, 800, "V1", "Verfahrensgebühr, vorzeitige Beendigung"),
	BRAHMEN("3102", VERFAHREN, 65, 719, "Verfahrensgebühr Sozialgericht"),
	SATZ("3104", TERMIN, 1200, "T1", "Terminsgebühr"),
	SATZ("3105", TERMIN, 500, "T1", "Terminsgebühr bei Säumnis"),
	BRAHMEN("3106", TERMIN, 65, 665, "Terminsgebühr Sozialgericht"),
	SATZ("3200", VERFAHREN, 1600, "V2", "Verfahrensgebühr Berufung"),
	SATZ("3201", VERFAHREN, 1100, "V2", "Verfahrensgebühr Berufung, vorzeitige Beendigung"),
	SATZ("3202", TERMIN, 1200, "T2", "Terminsgebühr Berufung"),
	SATZ("3203", TERMIN, 500, "T2", "Terminsgebühr Berufung bei Säumnis"),
	BRAHMEN("3204", VERFAHREN, 78, 889, "Verfahrensgebühr Landessozialgericht"),
	BRAHMEN("3205", TERMIN, 65, 665, "Terminsgebühr Landessozialgericht"),
	SATZ("3206", VERFAHREN, 1600, "V3", "Verfahrensgebühr Revision"),
	SATZ("3207", VERFAHREN, 1100, "V3", "Verfahrensgebühr Revision, vorzeitige Beendigung"),
	SATZ("3208", VERFAHREN, 2300, "V3", "Verfahrensgebühr Revision (BGH-Anwalt)"),
	SATZ("3209", VERFAHREN, 1800, "V3", "Verfahrensgebühr Revision (BGH-Anwalt), vorzeitige Beendigung"),
	SATZ("3210", TERMIN, 1500, "T3", "Terminsgebühr Revision"),
	SATZ("3211", TERMIN, 800, "T3", "Terminsgebühr Revision bei Säumnis"),
	BRAHMEN("3212", VERFAHREN, 105, 1151, "Verfahrensgebühr Bundessozialgericht"),
	BRAHMEN("3213", TERMIN, 105, 1079, "Terminsgebühr Bundessozialgericht"),
	SATZ("3300", VERFAHREN, 1600, "VB", "Verfahrensgebühr besondere erstinstanzliche Verfahren"),
	SATZ("3301", VERFAHREN, 1000, "VB", "Besondere erstinstanzliche Verfahren, vorzeitige Beendigung"),
	SATZ("3305", VERFAHREN, 1000, "VM", "Verfahrensgebühr Mahnverfahren (Antragsteller)"),
	SATZ("3306", VERFAHREN, 500, "VM", "Mahnverfahren, vorzeitige Beendigung"),
	SATZ("3307", VERFAHREN, 500, "VM", "Verfahrensgebühr Mahnverfahren (Antragsgegner)"),
	SATZ("3308", VERFAHREN, 500, NULL, "Verfahrensgebühr Vollstreckungsbescheid"),
	SATZ("3309", VERFAHREN, 300, NULL, "Verfahrensgebühr Zwangsvollstreckung"),
	SATZ("3310", TERMIN, 300, NULL, "Terminsgebühr Zwangsvollstreckung"),
	SATZ("3311", VERFAHREN, 400, NULL, "Verfahrensgebühr Zwangsversteigerung/-verwaltung"),
	SATZ("3312", TERMIN, 400, NULL, "Terminsgebühr Versteigerungstermin"),
	SATZ("3313", VERFAHREN, 1000, NULL, "Insolvenzeröffnungsverfahren (Schuldner)"),
	SATZ("3314", VERFAHREN, 500, NULL, "Insolvenzeröffnungsverfahren (Gläubiger)"),
	SATZ("3315", VERFAHREN, 1500, NULL, "Schuldner, auch Schuldenbereinigungsplan"),
	SATZ("3316", VERFAHREN, 1000, NULL, "Gläubiger, auch Schuldenbereinigungsplan"),
	SATZ("3317", VERFAHREN, 1000, NULL, "Verfahrensgebühr Insolvenzverfahren"),
	SATZ("3318", VERFAHREN, 1000, NULL, "Verfahrensgebühr Insolvenzplan"),
	SATZ("3319", VERFAHREN, 3000, NULL, "Insolvenzplan, vom Schuldner vorgelegt"),
	SATZ("3320", VERFAHREN, 500, NULL, "Anmeldung einer Insolvenzforderung"),
	SATZ("3321", VERFAHREN, 500, NULL, "Versagung/Widerruf der Restschuldbefreiung"),
	SATZ("3322", VERFAHREN, 500, NULL, "Zulassung der Zwangsvollstreckung nach SVertO"),
	SATZ("3323", VERFAHREN, 500, NULL, "Aufhebung von Vollstreckungsmaßregeln nach SVertO"),
	SATZ("3324", VERFAHREN, 1000, NULL, "Verfahrensgebühr Aufgebotsverfahren"),
	SATZ("3325", VERFAHREN, 750, NULL, "Freigabeverfahren (AktG, UmwG)"),
	SATZ("3326", VERFAHREN, 750, NULL, "Einzelne Entscheidungen der Arbeitsgerichte"),
	SATZ("3327", VERFAHREN, 750, NULL, "Gerichtliche Verfahren zum Schiedsverfahren"),
	SATZ("3328", VERFAHREN, 500, NULL, "Einstellung/Aufhebung der Zwangsvollstreckung"),
	SATZ("3329", VERFAHREN, 500, NULL, "Vollstreckbarerklärung nicht angefochtener Urteilsteile"),
	SRAHMEN("3330", VERFAHREN, 100, 500, NULL, "Verfahrensgebühr Gehörsrüge"),
	SRAHMEN("3331", TERMIN, 100, 500, NULL, "Terminsgebühr Gehörsrüge"),
	SATZ("3332", TERMIN, 500, NULL, "Terminsgebühr in Verfahren nach 3324 bis 3329"),
	SATZ("3333", VERFAHREN, 400, NULL, "Verteilungsverfahren"),
	SATZ("3334", VERFAHREN, 1000, NULL, "Räumungsfrist"),
	SRAHMEN("3335", VERFAHREN, 100, 1000, NULL, "Verfahren über die Prozesskostenhilfe"),
	SRAHMEN("3337", VERFAHREN, 100, 500, NULL, "Vorzeitige Beendigung (3324 bis 3327, 3334, 3335)"),
	SATZ("3338", VERFAHREN, 800, NULL, "Anmeldung zum Musterverfahren"),
	SATZ("3339", VERFAHREN, 500, NULL, "Umsetzungsverfahren nach dem VDuG"),
	SRAHMEN("3400", VERFAHREN, 100, 1000, NULL, "Verkehrsanwalt"),
	SRAHMEN("3401", VERFAHREN, 100, 1500, NULL, "Terminsvertreter: Verfahrensgebühr"),
	SRAHMEN("3402", TERMIN, 100, 1500, NULL, "Terminsvertreter: Terminsgebühr"),
	SATZ("3403", VERFAHREN, 800, NULL, "Verfahrensgebühr Einzeltätigkeit"),
	SATZ("3404", VERFAHREN, 300, NULL, "Schreiben einfacher Art"),
	SRAHMEN("3405", VERFAHREN, 100, 500, NULL, "Vorzeitige Beendigung (3400, 3401, 3403)"),
	BRAHMEN("3406", VERFAHREN, 39, 445, "Einzeltätigkeit Sozialgerichtsbarkeit"),
	SATZ("3500", VERFAHREN, 500, NULL, "Verfahrensgebühr Beschwerde/Erinnerung"),
	BRAHMEN("3501", VERFAHREN, 26, 275, "Beschwerde/Erinnerung Sozialgericht"),
	SATZ("3502", VERFAHREN, 1000, NULL, "Verfahrensgebühr Rechtsbeschwerde"),
	SATZ("3503", VERFAHREN, 500, NULL, "Rechtsbeschwerde, vorzeitige Beendigung"),
	SATZ("3504", VERFAHREN, 1600, NULL, "Nichtzulassungsbeschwerde Berufung"),
	SATZ("3505", VERFAHREN, 1000, NULL, "Nichtzulassungsbeschwerde Berufung, vorzeitige Beendigung"),
	SATZ("3506", VERFAHREN, 1600, NULL, "Nichtzulassungsbeschwerde Revision"),
	SATZ("3507", VERFAHREN, 1100, NULL, "Nichtzulassungsbeschwerde Revision, vorzeitige Beendigung"),
	SATZ("3508", VERFAHREN, 2300, NULL, "Nichtzulassungsbeschwerde Revision (BGH-Anwalt)"),
	SATZ("3509", VERFAHREN, 1800, NULL, "Nichtzulassungsbeschwerde (BGH-Anwalt), vorzeitige Beendigung"),
	SATZ("3510", VERFAHREN, 1300, NULL, "Beschwerde vor dem Bundespatentgericht"),
	BRAHMEN("3511", VERFAHREN, 78, 889, "Nichtzulassungsbeschwerde Berufung (LSG)"),
	BRAHMEN("3512", VERFAHREN, 105, 1151, "Nichtzulassungsbeschwerde Revision (BSG)"),
	SATZ("3513", TERMIN, 500, NULL, "Terminsgebühr Beschwerde/Erinnerung"),
	SATZ("3514", TERMIN, 1200, NULL, "Terminsgebühr Beschwerde Arrest/einstweilige Verfügung"),
	BRAHMEN("3515", TERMIN, 26, 275, "Terminsgebühr zu 3501"),
	SATZ("3516", TERMIN, 1200, NULL, "Terminsgebühr zu 3502, 3504, 3506, 3510"),
	BRAHMEN("3517", TERMIN, 65, 665, "Terminsgebühr zu 3511"),
	BRAHMEN("3518", TERMIN, 78, 863, "Terminsgebühr zu 3512"),

	STRAF("4100", BETRAGSRAHMEN, SONSTIGE, 4800, 43200, 19200,
			"Grundgebühr"),
	STRAF("4101", BETRAGSRAHMEN, SONSTIGE, 4800, 54000, 23500,
			"Grundgebühr mit Zuschlag"),
	STRAF("4102", BETRAGSRAHMEN, TERMIN, 4800, 36000, 16300,
			"Terminsgebühr außerhalb der Hauptverhandlung"),
	STRAF("4103", BETRAGSRAHMEN, TERMIN, 4800, 45000, 19900,
			"Terminsgebühr außerhalb der Hauptverhandlung mit Zuschlag"),
	STRAF("4104", BETRAGSRAHMEN, VERFAHREN, 4800, 34800, 15800,
			"Verfahrensgebühr vorbereitendes Verfahren"),
	STRAF("4105", BETRAGSRAHMEN, VERFAHREN, 4800, 43500, 19300,
			"Verfahrensgebühr vorbereitendes Verfahren mit Zuschlag"),
	STRAF("4106", BETRAGSRAHMEN, VERFAHREN, 4800, 34800, 15800,
			"Verfahrensgebühr Amtsgericht"),
	STRAF("4107", BETRAGSRAHMEN, VERFAHREN, 4800, 43500, 19300,
			"Verfahrensgebühr Amtsgericht mit Zuschlag"),
	STRAF("4108", BETRAGSRAHMEN, TERMIN, 8400, 57600, 26400,
			"Terminsgebühr Amtsgericht"),
	STRAF("4109", BETRAGSRAHMEN, TERMIN, 8400, 71900, 32100,
			"Terminsgebühr Amtsgericht mit Zuschlag"),
	STRAF("4110", FESTBETRAG, SONSTIGE, 0, 0, 13200,
			"Zusätzliche Gebühr, mehr als 5 bis 8 Stunden (zu 4108, 4109)"),
	STRAF("4111", FESTBETRAG, SONSTIGE, 0, 0, 26400,
			"Zusätzliche Gebühr, mehr als 8 Stunden (zu 4108, 4109)"),
	STRAF("4112", BETRAGSRAHMEN, VERFAHREN, 6000, 38400, 17800,
			"Verfahrensgebühr Strafkammer"),
	STRAF("4113", BETRAGSRAHMEN, VERFAHREN, 6000, 48000, 21600,
			"Verfahrensgebühr Strafkammer mit Zuschlag"),
	STRAF("4114", BETRAGSRAHMEN, TERMIN, 9600, 67100, 30700,
			"Terminsgebühr Strafkammer"),
	STRAF("4115", BETRAGSRAHMEN, TERMIN, 9600, 83900, 37400,
			"Terminsgebühr Strafkammer mit Zuschlag"),
	STRAF("4116", FESTBETRAG, SONSTIGE, 0, 0, 15400,
			"Zusätzliche Gebühr, mehr als 5 bis 8 Stunden (zu 4114, 4115)"),
	STRAF("4117", FESTBETRAG, SONSTIGE, 0, 0, 30700,
			"Zusätzliche Gebühr, mehr als 8 Stunden (zu 4114, 4115)"),
	STRAF("4118", BETRAGSRAHMEN, VERFAHREN, 12000, 82700, 37900,
			"Verfahrensgebühr OLG/Schwurgericht"),
	STRAF("4119", BETRAGSRAHMEN, VERFAHREN, 12000, 103400, 46200,
			"Verfahrensgebühr OLG/Schwurgericht mit Zuschlag"),
	STRAF("4120", BETRAGSRAHMEN, TERMIN, 15600, 111500, 50800,
			"Terminsgebühr OLG/Schwurgericht"),
	STRAF("4121", BETRAGSRAHMEN, TERMIN, 15600, 139400, 62000,
			"Terminsgebühr OLG/Schwurgericht mit Zuschlag"),
	STRAF("4122", FESTBETRAG, SONSTIGE, 0, 0, 25400,
			"Zusätzliche Gebühr, mehr als 5 bis 8 Stunden (zu 4120, 4121)"),
	STRAF("4123", FESTBETRAG, SONSTIGE, 0, 0, 50800,
			"Zusätzliche Gebühr, mehr als 8 Stunden (zu 4120, 4121)"),
	STRAF("4124", BETRAGSRAHMEN, VERFAHREN, 9600, 67100, 30700,
			"Verfahrensgebühr Berufung (Straf)"),
	STRAF("4125", BETRAGSRAHMEN, VERFAHREN, 9600, 83900, 37400,
			"Verfahrensgebühr Berufung (Straf) mit Zuschlag"),
	STRAF("4126", BETRAGSRAHMEN, TERMIN, 9600, 67100, 30700,
			"Terminsgebühr Berufung (Straf)"),
	STRAF("4127", BETRAGSRAHMEN, TERMIN, 9600, 83900, 37400,
			"Terminsgebühr Berufung (Straf) mit Zuschlag"),
	STRAF("4128", FESTBETRAG, SONSTIGE, 0, 0, 15400,
			"Zusätzliche Gebühr, mehr als 5 bis 8 Stunden (zu 4126, 4127)"),
	STRAF("4129", FESTBETRAG, SONSTIGE, 0, 0, 30700,
			"Zusätzliche Gebühr, mehr als 8 Stunden (zu 4126, 4127)"),
	STRAF("4130", BETRAGSRAHMEN, VERFAHREN, 14400, 133100, 59000,
			"Verfahrensgebühr Revision (Straf)"),
	STRAF("4131", BETRAGSRAHMEN, VERFAHREN, 14400, 166400, 72300,
			"Verfahrensgebühr Revision (Straf) mit Zuschlag"),
	STRAF("4132", BETRAGSRAHMEN, TERMIN, 14400, 67100, 32600,
			"Terminsgebühr Revision (Straf)"),
	STRAF("4133", BETRAGSRAHMEN, TERMIN, 14400, 83900, 39300,
			"Terminsgebühr Revision (Straf) mit Zuschlag"),
	STRAF("4134", FESTBETRAG, SONSTIGE, 0, 0, 16300,
			"Zusätzliche Gebühr, mehr als 5 bis 8 Stunden (zu 4132, 4133)"),
	STRAF("4135", FESTBETRAG, SONSTIGE, 0, 0, 32600,
			"Zusätzliche Gebühr, mehr als 8 Stunden (zu 4132, 4133)"),
	STRAF("4136.1", BETRAGSRAHMEN, GESCHAEFT, 4800, 34800, 15800,
			"Wiederaufnahme: Vorbereitung des Antrags (AG)"),
	STRAF("4136.2", BETRAGSRAHMEN, GESCHAEFT, 6000, 38400, 17800,
			"Wiederaufnahme: Vorbereitung des Antrags (Strafkammer)"),
	STRAF("4136.3", BETRAGSRAHMEN, GESCHAEFT, 12000, 82700, 37900,
			"Wiederaufnahme: Vorbereitung des Antrags (OLG/Schwurgericht)"),
	STRAF("4137.1", BETRAGSRAHMEN, VERFAHREN, 4800, 34800, 15800,
			"Wiederaufnahme: Zulässigkeit (AG)"),
	STRAF("4137.2", BETRAGSRAHMEN, VERFAHREN, 6000, 38400, 17800,
			"Wiederaufnahme: Zulässigkeit (Strafkammer)"),
	STRAF("4137.3", BETRAGSRAHMEN, VERFAHREN, 12000, 82700, 37900,
			"Wiederaufnahme: Zulässigkeit (OLG/Schwurgericht)"),
	STRAF("4138.1", BETRAGSRAHMEN, VERFAHREN, 4800, 34800, 15800,
			"Wiederaufnahme: weiteres Verfahren (AG)"),
	STRAF("4138.2", BETRAGSRAHMEN, VERFAHREN, 6000, 38400, 17800,
			"Wiederaufnahme: weiteres Verfahren (Strafkammer)"),
	STRAF("4138.3", BETRAGSRAHMEN, VERFAHREN, 12000, 82700, 37900,
			"Wiederaufnahme: weiteres Verfahren (OLG/Schwurgericht)"),
	STRAF("4139.1", BETRAGSRAHMEN, VERFAHREN, 4800, 34800, 15800,
			"Wiederaufnahme: Beschwerdeverfahren (AG)"),
	STRAF("4139.2", BETRAGSRAHMEN, VERFAHREN, 6000, 38400, 17800,
			"Wiederaufnahme: Beschwerdeverfahren (Strafkammer)"),
	STRAF("4139.3", BETRAGSRAHMEN, VERFAHREN, 12000, 82700, 37900,
			"Wiederaufnahme: Beschwerdeverfahren (OLG/Schwurgericht)"),
	STRAF("4140.1", BETRAGSRAHMEN, TERMIN, 8400, 57600, 26400,
			"Wiederaufnahme: Terminsgebühr (AG)"),
	STRAF("4140.2", BETRAGSRAHMEN, TERMIN, 9600, 67100, 30700,
			"Wiederaufnahme: Terminsgebühr (Strafkammer)"),
	STRAF("4140.3", BETRAGSRAHMEN, TERMIN, 15600, 111500, 50800,
			"Wiederaufnahme: Terminsgebühr (OLG/Schwurgericht)"),
	STRAF("4141.1", FESTBETRAG, SONSTIGE, 19800, 19800, 15800,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (vorbereitendes Verfahren)"),
	STRAF("4141.2", FESTBETRAG, SONSTIGE, 19800, 19800, 15800,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (Amtsgericht)"),
	STRAF("4141.3", FESTBETRAG, SONSTIGE, 22200, 22200, 17800,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (Strafkammer)"),
	STRAF("4141.4", FESTBETRAG, SONSTIGE, 47350, 47350, 37900,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (OLG/Schwurgericht)"),
	STRAF("4141.5", FESTBETRAG, SONSTIGE, 38350, 38350, 30700,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (Berufung)"),
	STRAF("4141.6", FESTBETRAG, SONSTIGE, 73750, 73750, 59000,
			"Zusätzliche Gebühr, Hauptverhandlung entbehrlich (Revision)"),
	SATZ("4142", VERFAHREN, 1000, NULL, "Verfahrensgebühr Einziehung (Straf)"),
	SATZ("4143", VERFAHREN, 2000, NULL, "Vermögensrechtliche Ansprüche (Adhäsion), erster Rechtszug"),
	SATZ("4144", VERFAHREN, 2500, NULL, "Vermögensrechtliche Ansprüche, Berufung und Revision"),
	SATZ("4145", VERFAHREN, 500, NULL, "Beschwerde nach § 406 Abs. 5 StPO"),
	SATZ("4146", VERFAHREN, 1500, NULL, "Antrag auf gerichtliche Entscheidung (StrRehaG)"),
	SONDER("4147", FREIBETRAG, EINIGUNG, "Einigungsgebühr Privatklage (Höhe der Verfahrensgebühr)"),
	STRAF("4200", BETRAGSRAHMEN, VERFAHREN, 7200, 80300, 35000,
			"Strafvollstreckung: Verfahrensgebühr Maßregel/Aussetzung/Widerruf"),
	STRAF("4201", BETRAGSRAHMEN, VERFAHREN, 7200, 100400, 43000,
			"Strafvollstreckung: Verfahrensgebühr Maßregel/Aussetzung/Widerruf mit Zuschlag"),
	STRAF("4202", BETRAGSRAHMEN, TERMIN, 7200, 36000, 17300,
			"Strafvollstreckung: Terminsgebühr Maßregel/Aussetzung/Widerruf"),
	STRAF("4203", BETRAGSRAHMEN, TERMIN, 7200, 45000, 20900,
			"Strafvollstreckung: Terminsgebühr Maßregel/Aussetzung/Widerruf mit Zuschlag"),
	STRAF("4204", BETRAGSRAHMEN, VERFAHREN, 3600, 36000, 15800,
			"Strafvollstreckung: sonstige Verfahrensgebühr"),
	STRAF("4205", BETRAGSRAHMEN, VERFAHREN, 3600, 45000, 19400,
			"Strafvollstreckung: sonstige Verfahrensgebühr mit Zuschlag"),
	STRAF("4206", BETRAGSRAHMEN, TERMIN, 3600, 36000, 15800,
			"Strafvollstreckung: sonstige Terminsgebühr"),
	STRAF("4207", BETRAGSRAHMEN, TERMIN, 3600, 45000, 19400,
			"Strafvollstreckung: sonstige Terminsgebühr mit Zuschlag"),
	STRAF("4300", BETRAGSRAHMEN, VERFAHREN, 7200, 80300, 35000,
			"Einzeltätigkeit: Revisionsbegründung u.a."),
	STRAF("4301", BETRAGSRAHMEN, VERFAHREN, 4800, 55200, 24000,
			"Einzeltätigkeit: Berufungsbegründung, Beistand u.a."),
	STRAF("4302", BETRAGSRAHMEN, VERFAHREN, 3600, 34800, 15400,
			"Einzeltätigkeit: Rechtsmitteleinlegung, Anträge u.a."),
	STRAF("4303", BETRAGSRAHMEN, VERFAHREN, 3600, 36000, 0,
			"Gnadensache"),
	STRAF("4304", FESTBETRAG, SONSTIGE, 0, 0, 419700,
			"Kontaktperson (§ 34a EGGVG)"),
	STRAF("5100", BETRAGSRAHMEN, SONSTIGE, 3600, 20400, 9600,
			"Grundgebühr Bußgeldsache"),
	STRAF("5101", BETRAGSRAHMEN, VERFAHREN, 2400, 13200, 6200,
			"Verwaltungsbehörde, Geldbuße unter 80 €: Verfahrensgebühr"),
	STRAF("5102", BETRAGSRAHMEN, TERMIN, 2400, 13200, 6200,
			"Verwaltungsbehörde, Geldbuße unter 80 €: Terminsgebühr"),
	STRAF("5103", BETRAGSRAHMEN, VERFAHREN, 3600, 34800, 15400,
			"Verwaltungsbehörde, 80 bis 5.000 €: Verfahrensgebühr"),
	STRAF("5104", BETRAGSRAHMEN, TERMIN, 3600, 34800, 15400,
			"Verwaltungsbehörde, 80 bis 5.000 €: Terminsgebühr"),
	STRAF("5105", BETRAGSRAHMEN, VERFAHREN, 4800, 36000, 16300,
			"Verwaltungsbehörde, über 5.000 €: Verfahrensgebühr"),
	STRAF("5106", BETRAGSRAHMEN, TERMIN, 4800, 36000, 16300,
			"Verwaltungsbehörde, über 5.000 €: Terminsgebühr"),
	STRAF("5107", BETRAGSRAHMEN, VERFAHREN, 2400, 13200, 6200,
			"Gericht, Geldbuße unter 80 €: Verfahrensgebühr"),
	STRAF("5108", BETRAGSRAHMEN, TERMIN, 2400, 28800, 12500,
			"Gericht, Geldbuße unter 80 €: Terminsgebühr"),
	STRAF("5109", BETRAGSRAHMEN, VERFAHREN, 3600, 34800, 15400,
			"Gericht, 80 bis 5.000 €: Verfahrensgebühr"),
	STRAF("5110", BETRAGSRAHMEN, TERMIN, 4800, 56400, 24500,
			"Gericht, 80 bis 5.000 €: Terminsgebühr"),
	STRAF("5111", BETRAGSRAHMEN, VERFAHREN, 6000, 42000, 19200,
			"Gericht, über 5.000 €: Verfahrensgebühr"),
	STRAF("5112", BETRAGSRAHMEN, TERMIN, 9600, 67100, 30700,
			"Gericht, über 5.000 €: Terminsgebühr"),
	STRAF("5113", BETRAGSRAHMEN, VERFAHREN, 9600, 67100, 30700,
			"Rechtsbeschwerde: Verfahrensgebühr"),
	STRAF("5114", BETRAGSRAHMEN, TERMIN, 9600, 67100, 30700,
			"Rechtsbeschwerde: Terminsgebühr"),
	STRAF("5115.1", FESTBETRAG, SONSTIGE, 7800, 7800, 6200,
			"Zusätzliche Gebühr, Erledigung (Behörde, unter 80 €)"),
	STRAF("5115.2", FESTBETRAG, SONSTIGE, 19200, 19200, 15400,
			"Zusätzliche Gebühr, Erledigung (Behörde, 80 bis 5.000 €)"),
	STRAF("5115.3", FESTBETRAG, SONSTIGE, 20400, 20400, 16300,
			"Zusätzliche Gebühr, Erledigung (Behörde, über 5.000 €)"),
	STRAF("5115.4", FESTBETRAG, SONSTIGE, 7800, 7800, 6200,
			"Zusätzliche Gebühr, Erledigung (Gericht, unter 80 €)"),
	STRAF("5115.5", FESTBETRAG, SONSTIGE, 19200, 19200, 15400,
			"Zusätzliche Gebühr, Erledigung (Gericht, 80 bis 5.000 €)"),
	STRAF("5115.6", FESTBETRAG, SONSTIGE, 24000, 24000, 19200,
			"Zusätzliche Gebühr, Erledigung (Gericht, über 5.000 €)"),
	STRAF("5115.7", FESTBETRAG, SONSTIGE, 38350, 38350, 30700,
			"Zusätzliche Gebühr, Erledigung (Rechtsbeschwerde)"),
	SATZ("5116", VERFAHREN, 1000, NULL, "Verfahrensgebühr Einziehung (Bußgeld)"),
	STRAF("5200", BETRAGSRAHMEN, VERFAHREN, 2400, 13200, 6200,
			"Bußgeldsache: Einzeltätigkeit"),

	SONDER("7000", DOKUMENTE, AUSLAGE, "Dokumentenpauschale"),
	SONDER("7000.2", DATEIEN, AUSLAGE, "Dokumentenpauschale, elektronische Dateien"),
	SONDER("7001", AUSLAGE, AUSLAGE, "Post- und Telekommunikationsentgelte"),
	SONDER("7002", PAUSCHALE, AUSLAGE, "Post- und Telekommunikationspauschale"),
	SONDER("7003", KILOMETER, AUSLAGE, "Fahrtkosten eigenes Kraftfahrzeug"),
	SONDER("7004", AUSLAGE, AUSLAGE, "Fahrtkosten anderes Verkehrsmittel"),
	SONDER("7005", ABWESENHEIT, AUSLAGE, "Tage- und Abwesenheitsgeld"),
	SONDER("7006", AUSLAGE, AUSLAGE, "Sonstige Auslagen der Geschäftsreise"),
	SONDER("7007", AUSLAGE, AUSLAGE, "Haftpflichtversicherungsprämie"),
};

const SondRvgVV* sond_rvg_vv_katalog(guint *anzahl) {
	if (anzahl)
		*anzahl = G_N_ELEMENTS(katalog);

	return katalog;
}

const SondRvgVV* sond_rvg_vv_suchen(const gchar *nummer) {
	for (guint i = 0; i < G_N_ELEMENTS(katalog); i++) {
		if (g_strcmp0(katalog[i].nummer, nummer) == 0)
			return &katalog[i];
	}

	return NULL;
}

/* ---------------------------------------------------------------------------------------- */
/* Gebührentabellen                                                                         */

/* § 13 Abs. 1: je angefangene Stufe kommt ein Zuschlag hinzu */
static const struct {
	gint64 bis, stufe, zuschlag;
} stufen13[] = {
	{ 200000, 50000, 4150 },
	{ 1000000, 100000, 5950 },
	{ 2500000, 300000, 5500 },
	{ 5000000, 500000, 8600 },
	{ 20000000, 1500000, 9950 },
	{ 50000000, 3000000, 14000 },
	{ G_MAXINT64, 5000000, 17500 },
};

/* § 49, über 4.000 € */
static const struct {
	gint64 bis, gebuehr;
} stufen49[] = {
	{ 500000, 31900 }, { 600000, 33000 }, { 700000, 34100 }, { 800000, 35200 },
	{ 900000, 36300 }, { 1000000, 37400 }, { 1300000, 38900 }, { 1600000, 40400 },
	{ 1900000, 41900 }, { 2200000, 43400 }, { 2500000, 44900 }, { 3000000, 48800 },
	{ 3500000, 52700 }, { 4000000, 56600 }, { 4500000, 60500 }, { 5000000, 64400 },
	{ 6500000, 69200 }, { 8000000, 73900 }, { G_MAXINT64, 78600 },
};

gint64 sond_rvg_wertgebuehr(gint64 wert, gboolean pkh) {
	gint64 gebuehr = 5150; /* bis 500 € */
	gint64 von = 50000;

	wert = MIN(wert, WERT_MAX);

	if (pkh && wert > 400000) {
		guint i = 0;

		while (wert > stufen49[i].bis)
			i++;

		return stufen49[i].gebuehr;
	}

	for (guint i = 0; i < G_N_ELEMENTS(stufen13) && wert > von; i++) {
		gint64 teil = MIN(wert, stufen13[i].bis) - von;

		gebuehr += (teil + stufen13[i].stufe - 1) / stufen13[i].stufe * stufen13[i].zuschlag;
		von = stufen13[i].bis;
	}

	return gebuehr;
}

static gint64 anteil(gint64 betrag, gint64 zaehler, gint64 nenner) {
	return (betrag * zaehler + nenner / 2) / nenner;
}

gint64 sond_rvg_gebuehr(gint64 wert, gint satz, gboolean pkh) {
	gint64 gebuehr = anteil(sond_rvg_wertgebuehr(wert, pkh), satz, 1000);

	return MAX(gebuehr, MINDESTGEBUEHR);
}

/* ---------------------------------------------------------------------------------------- */
/* Aufbau                                                                                   */

static void anrechnung_free(gpointer data) {
	SondRvgAnrechnung *a = data;

	g_free(a->quelle_vv);
	g_free(a->quelle_hinweis);
	g_free(a);
}

static void position_free(gpointer data) {
	SondRvgPosition *p = data;

	g_free(p->text);
	g_free(p->posten);
	g_free(p->tag);
	g_free(p->gruppe);
	g_free(p->bearbeiter);
	g_ptr_array_unref(p->anrechnungen);
	g_free(p);
}

static void angelegenheit_free(gpointer data) {
	SondRvgAngelegenheit *a = data;

	g_free(a->bezeichnung);
	g_ptr_array_unref(a->positionen);
	g_free(a);
}

SondRvgAbrechnung* sond_rvg_abrechnung_new(void) {
	SondRvgAbrechnung *abr = g_new0(SondRvgAbrechnung, 1);

	abr->angelegenheiten = g_ptr_array_new_with_free_func(angelegenheit_free);
	abr->ust_prozent = 19;

	return abr;
}

void sond_rvg_abrechnung_free(SondRvgAbrechnung *abr) {
	if (!abr)
		return;

	g_ptr_array_unref(abr->angelegenheiten);
	g_free(abr);
}

SondRvgAngelegenheit* sond_rvg_angelegenheit_new(SondRvgAbrechnung *abr,
		const gchar *bezeichnung) {
	SondRvgAngelegenheit *ang = g_new0(SondRvgAngelegenheit, 1);

	ang->bezeichnung = g_strdup(bezeichnung);
	ang->pauschale = TRUE;
	ang->positionen = g_ptr_array_new_with_free_func(position_free);
	/* vor die Anlage */
	g_ptr_array_insert(abr->angelegenheiten, sond_rvg_anzahl(abr), ang);

	return ang;
}

guint sond_rvg_anzahl(const SondRvgAbrechnung *abr) {
	guint n = abr->angelegenheiten->len;

	if (n && ((SondRvgAngelegenheit*) g_ptr_array_index(abr->angelegenheiten, n - 1))->anlage)
		n--;

	return n;
}

SondRvgAngelegenheit* sond_rvg_anlage(SondRvgAbrechnung *abr) {
	SondRvgAngelegenheit *ang = NULL;

	if (sond_rvg_anzahl(abr) < abr->angelegenheiten->len)
		return g_ptr_array_index(abr->angelegenheiten, abr->angelegenheiten->len - 1);
	ang = sond_rvg_angelegenheit_new(abr, NULL);
	ang->anlage = TRUE;
	ang->pauschale = FALSE;

	return ang;
}

static SondRvgPosition* position_anlegen(GPtrArray *liste, const SondRvgVV *vv) {
	SondRvgPosition *pos = g_new0(SondRvgPosition, 1);

	pos->vv = vv;
	pos->anrechnungen = g_ptr_array_new_with_free_func(anrechnung_free);
	g_ptr_array_add(liste, pos);

	return pos;
}

SondRvgPosition* sond_rvg_position_new(SondRvgAngelegenheit *ang, const gchar *nummer) {
	const SondRvgVV *vv = NULL;

	if (nummer) {
		vv = sond_rvg_vv_suchen(nummer);
		if (!vv)
			return NULL;
	}

	return position_anlegen(ang->positionen, vv);
}

SondRvgAnrechnung* sond_rvg_anrechnung_new(SondRvgPosition *ziel, SondRvgPosition *quelle) {
	SondRvgAnrechnung *a = g_new0(SondRvgAnrechnung, 1);

	a->quelle = quelle;
	g_ptr_array_add(ziel->anrechnungen, a);

	return a;
}

static gboolean ist_wertgebuehr(const SondRvgVV *vv) {
	return vv && (vv->typ == SOND_RVG_TYP_SATZ || vv->typ == SOND_RVG_TYP_SATZRAHMEN);
}

gint64 sond_rvg_wert_vorschlag(const SondRvgAbrechnung *abr, const SondRvgPosition *pos) {
	gint64 frueher = 0;

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);
		gint64 erster = 0, letzter = 0;

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(ang->positionen, k);

			if (p == pos)
				return erster ? erster : frueher;
			if (ist_wertgebuehr(p->vv) && p->wert) {
				if (!erster)
					erster = p->wert;
				letzter = p->wert;
			}
		}
		if (letzter)
			frueher = letzter;
	}

	return 0;
}

/* Werte, die bisher aus einer anderen Position kamen */
static GHashTable* werte_merken(const SondRvgAbrechnung *abr) {
	GHashTable *werte = g_hash_table_new_full(NULL, NULL, NULL, g_free);

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(ang->positionen, k);
			gint64 wert = 0;

			if (!ist_wertgebuehr(p->vv) || p->wert)
				continue;
			wert = sond_rvg_wert_vorschlag(abr, p);
			g_hash_table_insert(werte, p, g_memdup2(&wert, sizeof(wert)));
		}
	}

	return werte;
}

/* nach dem Entfernen: wer dadurch einen anderen Wert bekäme, behält den bisherigen */
static void werte_festhalten(const SondRvgAbrechnung *abr, GHashTable *werte) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(ang->positionen, k);
			gint64 *wert = g_hash_table_lookup(werte, p);

			if (wert && sond_rvg_wert_vorschlag(abr, p) != *wert)
				p->wert = *wert;
		}
	}
	g_hash_table_unref(werte);
}

static void anrechnungen_loesen(SondRvgAbrechnung *abr, const SondRvgPosition *quelle) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *pos = g_ptr_array_index(ang->positionen, k);

			for (guint n = pos->anrechnungen->len; n > 0; n--) {
				SondRvgAnrechnung *a = g_ptr_array_index(pos->anrechnungen, n - 1);

				if (a->quelle == quelle)
					g_ptr_array_remove_index(pos->anrechnungen, n - 1);
			}
		}
	}
}

void sond_rvg_position_entfernen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang,
		SondRvgPosition *pos) {
	GHashTable *werte = werte_merken(abr);

	anrechnungen_loesen(abr, pos);
	g_hash_table_remove(werte, pos);
	g_ptr_array_remove(ang->positionen, pos);
	werte_festhalten(abr, werte);
}

void sond_rvg_angelegenheit_entfernen(SondRvgAbrechnung *abr, SondRvgAngelegenheit *ang) {
	GHashTable *werte = werte_merken(abr);

	for (guint i = 0; i < ang->positionen->len; i++) {
		anrechnungen_loesen(abr, g_ptr_array_index(ang->positionen, i));
		g_hash_table_remove(werte, g_ptr_array_index(ang->positionen, i));
	}
	g_ptr_array_remove(abr->angelegenheiten, ang);
	werte_festhalten(abr, werte);
}

/* ---------------------------------------------------------------------------------------- */
/* Ein- und Ausgabe von Beträgen und Sätzen                                                 */

/* Ziffern mit höchstens "stellen" Nachkommastellen; punkt_tausender: "." gliedert */
static gboolean zahl_lesen(const gchar *text, gint stellen, gboolean punkt_tausender,
		gint64 *wert) {
	GString *s = g_string_new(NULL);
	const gchar *komma = NULL;
	gint64 ganz = 0, bruch = 0;
	gboolean ok = TRUE;
	gint n = 0;

	*wert = 0;
	for (const gchar *p = text ? text : ""; *p; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);

		if (g_unichar_isspace(c) || c == 0x20AC) /* € */
			continue;
		g_string_append_unichar(s, c);
	}
	if (s->len == 0) {
		g_string_free(s, TRUE);

		return TRUE;
	}

	komma = strchr(s->str, ',');
	if (!komma) {
		const gchar *punkt = strrchr(s->str, '.');

		/* ein einzelner Punkt, der nicht gliedern kann, ist das Dezimalzeichen */
		if (punkt && (!punkt_tausender
				|| (punkt == strchr(s->str, '.') && strlen(punkt + 1) != 3)))
			komma = punkt;
	}

	for (const gchar *p = s->str; ok && *p; p++) {
		if (p == komma)
			continue;
		if (*p == '.' && punkt_tausender && (!komma || p < komma))
			continue;
		if (!g_ascii_isdigit(*p))
			ok = FALSE;
		else if (komma && p > komma) {
			bruch = bruch * 10 + (*p - '0');
			ok = ++n <= stellen;
		} else {
			ganz = ganz * 10 + (*p - '0');
			ok = ganz < G_GINT64_CONSTANT(1000000000000);
		}
	}

	if (ok) {
		for (gint i = 0; i < stellen; i++) {
			ganz *= 10;
			if (i >= n)
				bruch *= 10;
		}
		*wert = ganz + bruch;
	}
	g_string_free(s, TRUE);

	return ok;
}

gboolean sond_rvg_betrag_lesen(const gchar *text, gint64 *cent) {
	return zahl_lesen(text, 2, TRUE, cent);
}

gboolean sond_rvg_satz_lesen(const gchar *text, gint *satz) {
	gint64 wert = 0;
	gboolean ok = zahl_lesen(text, 3, FALSE, &wert) && wert <= 100000;

	*satz = ok ? (gint) wert : 0;

	return ok;
}

gchar* sond_rvg_betrag_text(gint64 cent) {
	GString *s = g_string_new(NULL);
	guint64 abs = cent < 0 ? -cent : cent;
	gchar *euro = g_strdup_printf("%" G_GUINT64_FORMAT, abs / 100);
	gsize len = strlen(euro);

	if (cent < 0)
		g_string_append_c(s, '-');
	for (gsize i = 0; i < len; i++) {
		if (i && (len - i) % 3 == 0)
			g_string_append_c(s, '.');
		g_string_append_c(s, euro[i]);
	}
	g_string_append_printf(s, ",%02u", (guint) (abs % 100));
	g_free(euro);

	return g_string_free(s, FALSE);
}

gchar* sond_rvg_satz_text(gint satz) {
	gchar *s = g_strdup_printf("%d,%03d", satz / 1000, satz % 1000);
	gsize len = strlen(s);

	/* mindestens eine Nachkommastelle */
	while (s[len - 1] == '0' && s[len - 2] != ',')
		s[--len] = '\0';

	return s;
}

guint sond_rvg_anrechnungen_vorschlagen(SondRvgAbrechnung *abr) {
	SondRvgPosition *quelle = NULL; /* zuletzt entstandene (Vorbem. 3 Abs. 4 S. 3) */
	guint quelle_ang = 0;
	guint neu = 0;

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *pos = g_ptr_array_index(ang->positionen, k);
			const gchar *nr = pos->vv ? pos->vv->nummer : "";
			gboolean ziel = pos->vv && (g_strcmp0(pos->vv->gruppe, "V1") == 0
					|| g_strcmp0(pos->vv->gruppe, "VM") == 0);
			gboolean ist_quelle = g_str_has_prefix(nr, "230") || g_str_has_prefix(nr, "330");

			/* ohne Anrechnungsvorschrift */
			if (g_strcmp0(nr, "3300") == 0 || g_strcmp0(nr, "3301") == 0
					|| g_strcmp0(nr, "3308") == 0)
				ist_quelle = FALSE;

			if (ziel && quelle && quelle_ang != i && pos->anrechnungen->len == 0) {
				sond_rvg_anrechnung_new(pos, quelle);
				neu++;
			}

			if (ist_quelle) {
				quelle = pos;
				quelle_ang = i;
			}
		}
	}

	return neu;
}

/* ---------------------------------------------------------------------------------------- */
/* Berechnung                                                                               */

/* Ergebnis der Gebühr einer Position vor Anrechnung */
typedef struct {
	gint64 wert;        /* nur Wertgebühren */
	gint satz;          /* ohne Erhöhung */
	gint satz_erh;      /* 1008 */
	gint64 erh_wert;
	gint64 grund;       /* Gebühr ohne Erhöhung */
	gint64 erhoehung;
} Basis;

static gboolean ist_gebuehr(const SondRvgVV *vv) {
	return vv && vv->art != SOND_RVG_ART_AUSLAGE;
}

static gboolean ist_strafsache(const SondRvgVV *vv) {
	return vv && (vv->nummer[0] == '4' || vv->nummer[0] == '5');
}

/* das Übliche, sonst die Obergrenze des Rahmens */
gint sond_rvg_satz_vorschlag(const SondRvgVV *vv) {
	if (g_strcmp0(vv->nummer, "2300") == 0)
		return 1300;
	if (vv->satz_min == vv->satz_max)
		return vv->satz_min;
	if (g_strcmp0(vv->nummer, "2100") == 0)
		return 750;
	if (g_strcmp0(vv->nummer, "2200") == 0)
		return 1300;
	if (g_strcmp0(vv->nummer, "2201") == 0)
		return 300;
	if (g_strcmp0(vv->nummer, "3401") == 0) /* Hälfte von 1,3 */
		return 650;
	if (g_strcmp0(vv->nummer, "3402") == 0)
		return 1200;

	return vv->satz_max;
}

static gint64 hebegebuehr(gint64 betrag) {
	gint64 g = MIN(betrag, 250000) * 4; /* in Vierhundertsteln: 1 % */

	g += CLAMP(betrag - 250000, 0, 750000) * 2; /* 0,5 % */
	g += MAX(betrag - 1000000, 0);              /* 0,25 % */

	return MAX(anteil(g, 1, 400), 100);
}

static gboolean fehler(GError **error, SondRvgError code, const SondRvgVV *vv,
		const gchar *text) {
	g_set_error(error, SOND_RVG_ERROR, code, "VV %s: %s", vv ? vv->nummer : "-", text);

	return FALSE;
}

/* Gebühren (nicht Auslagen) */
static gboolean basis_ermitteln(const SondRvgAbrechnung *abr, const SondRvgAngelegenheit *ang,
		const SondRvgPosition *pos, Basis *b, GError **error) {
	const SondRvgVV *vv = pos->vv;

	*b = (Basis) { 0 };

	if (vv->typ == SOND_RVG_TYP_ERHOEHUNG)
		return fehler(error, SOND_RVG_ERROR_VV, vv,
				"wird bei der Geschäfts- oder Verfahrensgebühr angegeben");
	if (pos->weitere_auftraggeber && vv->art != SOND_RVG_ART_GESCHAEFT
			&& vv->art != SOND_RVG_ART_VERFAHREN)
		return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
				"Nr. 1008 erhöht nur Geschäfts- und Verfahrensgebühren");

	switch (vv->typ) {
	case SOND_RVG_TYP_SATZ:
	case SOND_RVG_TYP_SATZRAHMEN:
		b->wert = pos->wert ? pos->wert : sond_rvg_wert_vorschlag(abr, pos);
		if (b->wert <= 0)
			return fehler(error, SOND_RVG_ERROR_EINGABE, vv, "Gegenstandswert fehlt");
		if ((g_strcmp0(vv->nummer, "4142") == 0 || g_strcmp0(vv->nummer, "5116") == 0)
				&& b->wert < 3000)
			return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
					"entsteht erst ab einem Gegenstandswert von 30 €");
		b->satz = pos->satz ? pos->satz : sond_rvg_satz_vorschlag(vv);
		if (b->satz < vv->satz_min || b->satz > vv->satz_max)
			return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
					"Satz liegt außerhalb des Rahmens");
		b->grund = sond_rvg_gebuehr(b->wert, b->satz, ang->pkh);
		if (pos->weitere_auftraggeber) {
			b->satz_erh = MIN(pos->weitere_auftraggeber * ERHOEHUNG_SATZ, ERHOEHUNG_MAX);
			b->erh_wert = pos->erhoehung_wert ? pos->erhoehung_wert : b->wert;
			b->erhoehung = anteil(sond_rvg_wertgebuehr(b->erh_wert, ang->pkh),
					b->satz_erh, 1000);
		}
		return TRUE;

	case SOND_RVG_TYP_BETRAGSRAHMEN:
	case SOND_RVG_TYP_FESTBETRAG: {
		/* 30 % je weiterer Person, höchstens das Doppelte zusätzlich */
		gint64 prozent = MIN((gint64) pos->weitere_auftraggeber * 30, 200);
		gint64 von = vv->betrag_min, bis = vv->betrag_max;
		gint64 min = 0, max = 0, gesamt = 0;
		gboolean rahmen = vv->typ == SOND_RVG_TYP_BETRAGSRAHMEN;

		if (ist_strafsache(vv)) {
			if (ang->pkh) {
				if (!vv->betrag_best)
					return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
							"gibt es nur für den Wahlanwalt");
				von = bis = vv->betrag_best;
				rahmen = FALSE;
			} else if (!vv->betrag_max)
				return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
						"gibt es nur für den bestellten Anwalt (Haken „Bestellung“)");
		}
		min = von + anteil(von, prozent, 100);
		max = bis + anteil(bis, prozent, 100);
		gesamt = min;

		if (rahmen) {
			gesamt = pos->betrag ? pos->betrag : (min + max) / 2;
			if (gesamt < min || gesamt > max)
				return fehler(error, SOND_RVG_ERROR_EINGABE, vv,
						"Betrag liegt außerhalb des Rahmens");
		}
		b->grund = gesamt;

		return TRUE;
	}

	case SOND_RVG_TYP_FREIBETRAG:
	case SOND_RVG_TYP_HEBEGEBUEHR:
		if (pos->betrag <= 0)
			return fehler(error, SOND_RVG_ERROR_EINGABE, vv, "Betrag fehlt");
		b->grund = vv->typ == SOND_RVG_TYP_HEBEGEBUEHR ?
				hebegebuehr(pos->betrag) : pos->betrag;
		return TRUE;

	default:
		return fehler(error, SOND_RVG_ERROR_VV, vv, "keine Gebühr");
	}
}

typedef enum {
	REGEL_KEINE,
	REGEL_VOLL,
	REGEL_HAELFTE,          /* 2503 */
	REGEL_DRITTEL,          /* 4143 */
	REGEL_HAELFTE_GEDECKELT /* höchstens 0,75 bzw. 225 € */
} Regel;

static Regel anrechnungsregel(const SondRvgVV *q, const SondRvgVV *z) {
	if (!q || !z || !ist_gebuehr(z))
		return REGEL_KEINE;
	/* Teile 4 und 5 haben nur eigene Vorschriften */
	if (ist_strafsache(q) || ist_strafsache(z)) {
		/* Anm. Abs. 2 zu 4143: auf den Zivilprozess */
		if (g_strcmp0(q->nummer, "4143") == 0)
			return z->nummer[0] == '3' && z->art == SOND_RVG_ART_VERFAHREN ?
					REGEL_DRITTEL : REGEL_KEINE;
		/* Anm. zu 4100 und 5100 */
		if ((g_strcmp0(q->nummer, "4100") == 0 && g_strcmp0(z->nummer, "5100") == 0)
				|| (g_strcmp0(q->nummer, "5100") == 0 && g_strcmp0(z->nummer, "4100") == 0))
			return REGEL_VOLL;
		/* Einzeltätigkeit vor Übertragung der Verteidigung: Vorbem. 4.3 Abs. 4, 5200 */
		if (g_str_has_prefix(q->nummer, "43") && z->nummer[0] == '4'
				&& !g_str_has_prefix(z->nummer, "43"))
			return REGEL_VOLL;
		if (g_strcmp0(q->nummer, "5200") == 0 && z->nummer[0] == '5'
				&& g_strcmp0(z->nummer, "5200") != 0)
			return REGEL_VOLL;
		return REGEL_KEINE;
	}
	if (g_strcmp0(q->nummer, "2503") == 0)
		return REGEL_HAELFTE;

	switch (q->art) {
	case SOND_RVG_ART_BERATUNG:
		return REGEL_VOLL;
	case SOND_RVG_ART_PRUEFUNG:
		return z->art == SOND_RVG_ART_VERFAHREN ? REGEL_VOLL : REGEL_KEINE;
	case SOND_RVG_ART_GESCHAEFT:
		if (z->art == SOND_RVG_ART_VERFAHREN)
			return REGEL_HAELFTE_GEDECKELT;
		/* Vorbem. 2.3 Abs. 4 */
		if ((g_strcmp0(q->nummer, "2300") == 0 || g_strcmp0(q->nummer, "2302") == 0)
				&& (g_strcmp0(z->nummer, "2300") == 0 || g_strcmp0(z->nummer, "2302") == 0))
			return REGEL_HAELFTE_GEDECKELT;
		/* Vorbem. 2.3 Abs. 6 */
		if (g_strcmp0(q->nummer, "2300") == 0 && g_strcmp0(z->nummer, "2303") == 0)
			return REGEL_HAELFTE_GEDECKELT;
		return REGEL_KEINE;
	case SOND_RVG_ART_VERFAHREN:
		return z->art == SOND_RVG_ART_VERFAHREN ? REGEL_VOLL : REGEL_KEINE;
	case SOND_RVG_ART_TERMIN:
		return z->art == SOND_RVG_ART_TERMIN ? REGEL_VOLL : REGEL_KEINE;
	default:
		return REGEL_KEINE;
	}
}

static void abzug_free(gpointer data) {
	SondRvgAbzug *a = data;

	g_free(a->nummer);
	g_free(a->datum);
	g_free(a);
}

static void zeile_free(gpointer data) {
	SondRvgZeile *z = data;

	g_free(z->text);
	g_free(z);
}

static SondRvgZeile* zeile_new(SondRvgErgebnis *erg, SondRvgZeilenArt art, guint ang,
		const gchar *nummer, const gchar *text, gint64 betrag) {
	SondRvgZeile *z = g_new0(SondRvgZeile, 1);

	z->art = art;
	z->angelegenheit = ang;
	if (nummer && strchr(nummer, '.')) { /* "4141.2": die Variante gehört nicht zur VV-Nummer */
		gchar *ohne = g_strndup(nummer, strcspn(nummer, "."));

		z->nummer = g_intern_string(ohne);
		g_free(ohne);
	} else
		z->nummer = nummer;
	z->text = g_strdup(text);
	z->betrag = betrag;
	g_ptr_array_add(erg->zeilen, z);

	return z;
}

static void hinweis(SondRvgErgebnis *erg, const gchar *format, ...) G_GNUC_PRINTF(2, 3);

static void hinweis(SondRvgErgebnis *erg, const gchar *format, ...) {
	va_list args;

	va_start(args, format);
	g_ptr_array_add(erg->hinweise, g_strdup_vprintf(format, args));
	va_end(args);
}

static const SondRvgAngelegenheit* angelegenheit_von(const SondRvgAbrechnung *abr,
		const SondRvgPosition *pos) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

		if (g_ptr_array_find(ang->positionen, pos, NULL))
			return ang;
	}

	return NULL;
}

gchar* sond_rvg_nummer_text(const gchar *format, guint jahr, guint nummer) {
	GString *s = g_string_new(NULL);

	for (const gchar *p = format; *p; ) {
		if (g_str_has_prefix(p, "JJJJ")) {
			g_string_append_printf(s, "%u", jahr);
			p += 4;
		} else if (g_str_has_prefix(p, "JJ")) {
			g_string_append_printf(s, "%02u", jahr % 100);
			p += 2;
		} else if (*p == 'N') {
			gsize n = strspn(p, "N");

			g_string_append_printf(s, "%0*u", (int) n, nummer);
			p += n;
		} else
			g_string_append_c(s, *p++);
	}

	return g_string_free(s, FALSE);
}

gchar* sond_rvg_position_nummer(const SondRvgAbrechnung *abr, const SondRvgPosition *pos) {
	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);
		guint k = 0;

		if (g_ptr_array_find(ang->positionen, pos, &k))
			return g_strdup_printf("%u.%u", i + 1, k + 1);
	}

	return NULL;
}

gboolean sond_rvg_anrechnung_moeglich(const SondRvgAbrechnung *abr, const SondRvgPosition *quelle,
		const SondRvgPosition *ziel) {
	return ist_gebuehr(quelle->vv) && quelle != ziel
			/* in Straf- und Bußgeldsachen auch innerhalb einer Angelegenheit */
			&& (angelegenheit_von(abr, quelle) != angelegenheit_von(abr, ziel)
					|| (ist_strafsache(quelle->vv) && ist_strafsache(ziel->vv)))
			&& anrechnungsregel(quelle->vv, ziel->vv) != REGEL_KEINE;
}

gboolean sond_rvg_anrechnung_frueher(const SondRvgVV *ziel) {
	static const gchar *auch[] = { "2300", "2302", "2303", "3104", NULL };

	if (!ziel)
		return FALSE;
	/* Straf- und Bußgeldsachen: Grundgebühr und die Verfahrensgebühren der Verteidigung */
	if (ist_strafsache(ziel)) {
		if (g_strcmp0(ziel->nummer, "4100") == 0 || g_strcmp0(ziel->nummer, "5100") == 0)
			return TRUE;

		return ziel->art == SOND_RVG_ART_VERFAHREN
				&& ((strcmp(ziel->nummer, "4104") >= 0 && strcmp(ziel->nummer, "4131") <= 0)
				|| (strcmp(ziel->nummer, "5101") >= 0 && strcmp(ziel->nummer, "5113") <= 0));
	}

	return ziel->art == SOND_RVG_ART_VERFAHREN || g_strv_contains(auch, ziel->nummer);
}

/* Einzeltätigkeit vor Übertragung der Verteidigung: was auf die Zielgebühr nicht passt, geht
 * auf die übrigen Verteidigergebühren */
static gboolean ist_einzeltaetigkeit(const SondRvgVV *vv) {
	return g_str_has_prefix(vv->nummer, "43") || g_strcmp0(vv->nummer, "5200") == 0;
}

static gboolean ist_verteidigergebuehr(const SondRvgVV *vv, gchar teil) {
	return ist_gebuehr(vv) && vv->nummer[0] == teil && !ist_einzeltaetigkeit(vv);
}

typedef struct {
	gconstpointer quelle;       /* Position bzw. Anrechnung von Hand */
	gchar *text;
	gint64 rest;                /* noch nicht angerechnet */
	guint angelegenheit;        /* der Zielgebühr */
	gchar teil;                 /* '4' oder '5' */
} Uebertrag;

static void uebertrag_free(gpointer data) {
	Uebertrag *u = data;

	g_free(u->text);
	g_free(u);
}

static Uebertrag* uebertrag_holen(GPtrArray *liste, gconstpointer quelle, gint64 betrag) {
	Uebertrag *u = NULL;

	for (guint i = 0; i < liste->len; i++) {
		u = g_ptr_array_index(liste, i);
		if (u->quelle == quelle)
			return u;
	}
	u = g_new0(Uebertrag, 1);
	u->quelle = quelle;
	u->rest = betrag;
	g_ptr_array_add(liste, u);

	return u;
}

/* Zeilen der Anrechnungen auf pos (Gebührenbetrag: gebuehr) */
static gboolean anrechnen(const SondRvgAbrechnung *abr, guint i_ang, const SondRvgPosition *pos,
		const Basis *ziel, gint64 gebuehr, SondRvgErgebnis *erg, GPtrArray *uebertraege,
		GError **error) {
	const SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i_ang);
	gint64 rest = gebuehr;
	gint64 summe = 0, summe_wert = 0, summe_rahmen = 0;
	gint satz_max = 0;

	for (guint i = 0; i < pos->anrechnungen->len; i++) {
		const SondRvgAnrechnung *a = g_ptr_array_index(pos->anrechnungen, i);
		const SondRvgVV *qvv = NULL;
		gint64 qwert = 0, qbetrag = 0, betrag = 0, wert = 0;
		gint qsatz = 0, satz = 0;
		gchar *text = NULL;
		Regel regel;
		Uebertrag *u = NULL;

		if (a->quelle) {
			const SondRvgAngelegenheit *qang = angelegenheit_von(abr, a->quelle);
			Basis q;

			if (!qang || !a->quelle->vv)
				return fehler(error, SOND_RVG_ERROR_EINGABE, pos->vv,
						"Anrechnung verweist auf keine Gebühr der Abrechnung");
			if (!basis_ermitteln(abr, qang, a->quelle, &q, error))
				return FALSE;
			qvv = a->quelle->vv;
			qwert = q.wert;
			qsatz = q.satz + q.satz_erh;
			qbetrag = q.grund + q.erhoehung;
		} else if (a->quelle_vv) {
			qvv = sond_rvg_vv_suchen(a->quelle_vv);
			if (!qvv)
				return fehler(error, SOND_RVG_ERROR_VV, pos->vv,
						"Anrechnung nennt eine unbekannte Gebühr");
			qwert = a->quelle_wert;
			qsatz = a->quelle_satz;
			qbetrag = a->quelle_betrag;
			if (ist_wertgebuehr(qvv)) {
				if (a->betrag_fest <= 0 && (qwert <= 0 || qsatz <= 0))
					return fehler(error, SOND_RVG_ERROR_EINGABE, pos->vv,
							"Anrechnung ohne Wert oder Satz");
				qbetrag = sond_rvg_gebuehr(qwert, qsatz, ang->pkh);
			}
		} else if (a->betrag_fest <= 0)
			return fehler(error, SOND_RVG_ERROR_EINGABE, pos->vv, "Anrechnung ohne Angaben");

		if (a->quelle_erledigt_jahr && ang->auftrag
				&& (gint) (ang->auftrag / 10000) - a->quelle_erledigt_jahr > 2) {
			hinweis(erg, "VV %s: keine Anrechnung, früherer Auftrag seit mehr als zwei "
					"Kalenderjahren erledigt (§ 15 Abs. 5 S. 2)", pos->vv->nummer);
			continue;
		}

		if (a->betrag_fest > 0) {
			betrag = MIN(a->betrag_fest, rest);
			text = g_strdup("Anrechnung");
		} else {
			regel = anrechnungsregel(qvv, pos->vv);
			if (regel == REGEL_KEINE) {
				hinweis(erg, "VV %s: keine Vorschrift, VV %s anzurechnen - unberücksichtigt",
						pos->vv->nummer, qvv->nummer);
				continue;
			}

			if (ist_wertgebuehr(qvv)) {
				satz = qsatz;
				if (regel != REGEL_VOLL)
					satz = qsatz / 2;
				if (regel == REGEL_HAELFTE_GEDECKELT)
					satz = MIN(satz, ANRECHNUNG_SATZ_MAX);

				wert = qwert;
				if (a->wert_uebergegangen)
					wert = MIN(wert, a->wert_uebergegangen);
				if (ziel->wert)
					wert = MIN(wert, ziel->wert);

				betrag = anteil(sond_rvg_wertgebuehr(wert, ang->pkh), satz, 1000);
				if (regel == REGEL_DRITTEL) { /* ein Drittel, ohne Rundung des Satzes */
					satz = (qsatz + 2) / 3; /* aufgerundet, sonst kappt § 15a Abs. 2 */
					betrag = anteil(sond_rvg_wertgebuehr(wert, ang->pkh), qsatz, 3000);
				}
				betrag = MIN(betrag, qbetrag);

				summe_wert += wert;
				satz_max = MAX(satz_max, satz);
			} else {
				betrag = regel == REGEL_VOLL ? qbetrag : anteil(qbetrag, 1, 2);
				if (regel == REGEL_HAELFTE_GEDECKELT) {
					/* § 15a Abs. 2 S. 2: auch zusammen höchstens 225 € */
					betrag = MIN(betrag, ANRECHNUNG_BETRAG_MAX - summe_rahmen);
					summe_rahmen += MAX(betrag, 0);
				}
			}
			if (ist_einzeltaetigkeit(qvv) && ist_strafsache(pos->vv)) {
				u = uebertrag_holen(uebertraege, a->quelle ? (gconstpointer) a->quelle : a,
						betrag);
				betrag = u->rest;
			}
			betrag = CLAMP(betrag, 0, rest);
			if (u) {
				u->rest -= betrag;
				u->angelegenheit = i_ang;
				u->teil = pos->vv->nummer[0];
			}
			if (a->quelle) {
				gchar *nr = sond_rvg_position_nummer(abr, a->quelle);

				text = g_strdup_printf("Anrechnung VV %s (Pos. %s)", qvv->nummer, nr);
				g_free(nr);
			} else
				text = g_strdup_printf("Anrechnung VV %s%s%s", qvv->nummer,
						a->quelle_hinweis ? ", " : "",
						a->quelle_hinweis ? a->quelle_hinweis : "");
			if (u && !u->text)
				u->text = g_strdup(text);
		}

		if (betrag > 0) {
			SondRvgZeile *z = zeile_new(erg, SOND_RVG_ZEILE_ANRECHNUNG, i_ang,
					pos->vv->nummer, text, -betrag);

			z->wert = wert;
			z->satz = satz;
			rest -= betrag;
			if (wert)
				summe += betrag;
		}
		g_free(text);
	}

	/* § 15a Abs. 2 S. 1: mehrere Anrechnungen aus Wertgebühren */
	if (summe_wert) {
		gint64 wert = ziel->wert ? MIN(summe_wert, ziel->wert) : summe_wert;
		gint64 grenze = anteil(sond_rvg_wertgebuehr(wert, ang->pkh), satz_max, 1000);

		if (summe > grenze)
			zeile_new(erg, SOND_RVG_ZEILE_KAPPUNG, i_ang, pos->vv->nummer,
					"Begrenzung der Anrechnung (§ 15a Abs. 2)", summe - grenze);
	}

	if (ang->pkh && pos->anrechnungen->len)
		hinweis(erg, "VV %s: Anrechnung bei Prozesskostenhilfe prüfen (§ 55 Abs. 5 RVG)",
				pos->vv->nummer);

	return TRUE;
}

/* § 15 Abs. 3: verschiedene Sätze auf Teile des Gegenstands */
static void kappen(const SondRvgAngelegenheit *ang, guint i_ang, GArray *basen,
		SondRvgErgebnis *erg) {
	for (guint i = 0; i < ang->positionen->len; i++) {
		SondRvgPosition *pos = g_ptr_array_index(ang->positionen, i);
		gint64 summe = 0, wert = 0, grenze = 0;
		gint satz_max = 0, satz_min = G_MAXINT;
		gboolean erste = TRUE;

		if (!pos->vv || !pos->vv->gruppe)
			continue;

		for (guint k = 0; k < ang->positionen->len; k++) {
			SondRvgPosition *p = g_ptr_array_index(ang->positionen, k);
			Basis *b = &g_array_index(basen, Basis, k);

			if (!p->vv || g_strcmp0(p->vv->gruppe, pos->vv->gruppe) != 0)
				continue;
			if (k < i)
				erste = FALSE;
			summe += b->grund + b->erhoehung;
			wert += b->wert;
			satz_max = MAX(satz_max, b->satz + b->satz_erh);
			satz_min = MIN(satz_min, b->satz + b->satz_erh);
		}

		if (!erste || satz_max == satz_min)
			continue;

		grenze = sond_rvg_gebuehr(wert, satz_max, ang->pkh);
		if (summe > grenze) {
			SondRvgZeile *z = zeile_new(erg, SOND_RVG_ZEILE_KAPPUNG, i_ang, pos->vv->nummer,
					"Kürzung nach § 15 Abs. 3", grenze - summe);

			z->wert = wert;
			z->satz = satz_max;
		}
	}
}

/* Auslagen außer der Pauschale 7002 */
static gboolean auslage(const SondRvgPosition *pos, guint i_ang, SondRvgErgebnis *erg,
		GError **error) {
	const SondRvgVV *vv = pos->vv;
	const gchar *text = pos->text ? pos->text : vv->text;
	gint64 betrag = 0;

	switch (vv->typ) {
	case SOND_RVG_TYP_DOKUMENTE:
		/* die ersten 50 Seiten je Farbart zum höheren Satz */
		betrag = MIN(pos->menge, 50) * 50 + (pos->menge > 50 ? (pos->menge - 50) * 15 : 0)
				+ MIN(pos->menge_farbe, 50) * 100
				+ (pos->menge_farbe > 50 ? (pos->menge_farbe - 50) * 30 : 0);
		break;
	case SOND_RVG_TYP_DATEIEN:
		betrag = MIN((gint64) pos->menge * 150, 500);
		break;
	case SOND_RVG_TYP_KILOMETER:
		betrag = (gint64) pos->menge * 42;
		break;
	case SOND_RVG_TYP_ABWESENHEIT:
		betrag = pos->menge == 0 ? 0 : pos->menge <= 240 ? 3000 :
				pos->menge <= 480 ? 5000 : 8000;
		if (pos->ausland)
			betrag += betrag / 2;
		break;
	case SOND_RVG_TYP_AUSLAGE:
		betrag = pos->betrag;
		break;
	default:
		return fehler(error, SOND_RVG_ERROR_VV, vv, "keine Auslage");
	}

	if (betrag <= 0)
		return fehler(error, SOND_RVG_ERROR_EINGABE, vv, "Menge oder Betrag fehlt");

	zeile_new(erg, SOND_RVG_ZEILE_AUSLAGE, i_ang, vv->nummer, text, betrag)->ohne_ust =
			pos->ohne_ust;

	return TRUE;
}

static void positionieren(SondRvgErgebnis *erg, guint *ab, guint position) {
	for (; *ab < erg->zeilen->len; (*ab)++)
		((SondRvgZeile*) g_ptr_array_index(erg->zeilen, *ab))->position = position;
}

gchar* sond_rvg_dauer_text(guint minuten) {
	return g_strdup_printf("%u:%02u", minuten / 60, minuten % 60);
}

static gchar* leistung_text(const SondRvgPosition *pos) {
	g_autofree gchar *dauer = sond_rvg_dauer_text(pos->minuten);
	g_autofree gchar *satz = sond_rvg_betrag_text(pos->stundensatz);
	GString *text = g_string_new("Zeitvergütung");

	if (pos->tag && pos->tag[0])
		g_string_append_printf(text, " %s", pos->tag);
	if (pos->bearbeiter && pos->bearbeiter[0])
		g_string_append_printf(text, " (%s)", pos->bearbeiter);
	g_string_append_printf(text, ": %s Std. zu %s €", dauer, satz);
	if (pos->text && pos->text[0])
		g_string_append_printf(text, ", %s", pos->text);

	return g_string_free(text, FALSE);
}

static gboolean angelegenheit_berechnen(const SondRvgAbrechnung *abr, guint i_ang,
		SondRvgErgebnis *erg, GPtrArray *uebertraege, GError **error) {
	const SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i_ang);
	GArray *basen = g_array_new(FALSE, TRUE, sizeof(Basis));
	const SondRvgVV *pauschale = sond_rvg_vv_suchen("7002");
	gboolean begrenzt = FALSE;
	gint64 gebuehren = 0;
	gboolean ret = FALSE;
	guint nummeriert = 0;

	if (ang->auftrag && ang->auftrag < RECHT_AB) {
		g_set_error_literal(error, SOND_RVG_ERROR, SOND_RVG_ERROR_RECHTSSTAND,
				"Für Aufträge vor dem 01.06.2025 ist keine Gebührentabelle hinterlegt");
		goto ende;
	}
	g_array_set_size(basen, ang->positionen->len);
	nummeriert = erg->zeilen->len;

	for (guint i = 0; i < ang->positionen->len; i++) {
		const SondRvgPosition *pos = g_ptr_array_index(ang->positionen, i);
		Basis *b = &g_array_index(basen, Basis, i);
		SondRvgZeile *z = NULL;

		/* die Zeilen seit dem letzten Durchlauf gehören zur vorigen Position */
		positionieren(erg, &nummeriert, i);

		if (!pos->vv) { /* freie Position */
			if ((!pos->minuten && !pos->text) || pos->betrag == 0) {
				fehler(error, SOND_RVG_ERROR_EINGABE, NULL, "Text oder Betrag fehlt");
				goto ende;
			}
			g_autofree gchar *leistung = pos->minuten ? leistung_text(pos) : NULL;

			z = zeile_new(erg, pos->auslage ? SOND_RVG_ZEILE_AUSLAGE : SOND_RVG_ZEILE_FREI,
					i_ang, pos->auslage ? pos->gruppe : NULL,
					leistung ? leistung : pos->text, pos->betrag);
			z->ohne_ust = pos->ohne_ust;
			z->leistung = pos->minuten ? pos : NULL;
			continue;
		}
		if (pos->vv->typ == SOND_RVG_TYP_PAUSCHALE
				|| g_strcmp0(pos->vv->nummer, "7001") == 0) {
			fehler(error, SOND_RVG_ERROR_VV, pos->vv, "wird nicht als Position erfasst");
			goto ende;
		}
		if (pos->vv->art == SOND_RVG_ART_AUSLAGE) {
			if (!auslage(pos, i_ang, erg, error))
				goto ende;
			continue;
		}

		if (!basis_ermitteln(abr, ang, pos, b, error))
			goto ende;

		z = zeile_new(erg, SOND_RVG_ZEILE_GEBUEHR, i_ang, pos->vv->nummer,
				pos->text ? pos->text : pos->vv->text, b->grund);
		z->wert = b->wert;
		z->satz = b->satz;

		if (b->erhoehung) {
			z = zeile_new(erg, SOND_RVG_ZEILE_GEBUEHR, i_ang, "1008",
					"Erhöhung für weitere Auftraggeber", b->erhoehung);
			z->wert = b->erh_wert;
			z->satz = b->satz_erh;
		}

		if (g_strcmp0(pos->vv->nummer, "2300") == 0 && b->satz > 1300)
			hinweis(erg, "VV 2300: mehr als 1,3 nur, wenn die Tätigkeit umfangreich oder "
					"schwierig war");

		if (!anrechnen(abr, i_ang, pos, b, b->grund + b->erhoehung, erg, uebertraege,
				error))
			goto ende;
	}

	positionieren(erg, &nummeriert, ang->positionen->len);

	kappen(ang, i_ang, basen, erg);

	if (ang->pauschale) {
		/* Bemessungsgrundlage: die Gebühren vor Anrechnung, denn entstanden sind sie ganz */
		for (guint i = 0; i < erg->zeilen->len; i++) {
			SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

			if (z->angelegenheit != i_ang)
				continue;
			/* neben der Beratungshilfegebühr keine Auslagen */
			if ((z->art == SOND_RVG_ZEILE_GEBUEHR && g_strcmp0(z->nummer, "2500") != 0)
					|| (z->art == SOND_RVG_ZEILE_KAPPUNG
							&& g_str_has_prefix(z->text, "Kürzung")))
				gebuehren += z->betrag;
		}
		if (gebuehren > 0)
			zeile_new(erg, SOND_RVG_ZEILE_AUSLAGE, i_ang, pauschale->nummer, pauschale->text,
					MIN(anteil(gebuehren, 20, 100), 2000));
	}

	for (guint i = 0; i < basen->len; i++)
		begrenzt |= g_array_index(basen, Basis, i).wert > WERT_MAX;
	if (begrenzt)
		hinweis(erg, "Gegenstandswert auf 30 Mio. € begrenzt (§ 22 Abs. 2)");

	ret = TRUE;

ende:
	g_array_unref(basen);

	return ret;
}

/* die Reste auf die Verteidigergebühren ab der Angelegenheit der Zielgebühr verteilen */
static void uebertraege_verteilen(const SondRvgAbrechnung *abr, GPtrArray *uebertraege,
		SondRvgErgebnis *erg) {
	for (guint n = 0; n < uebertraege->len; n++) {
		Uebertrag *u = g_ptr_array_index(uebertraege, n);

		for (guint i = u->angelegenheit; u->rest > 0 && i < abr->angelegenheiten->len; i++) {
			const SondRvgAngelegenheit *ang = g_ptr_array_index(abr->angelegenheiten, i);

			for (guint k = 0; u->rest > 0 && k < ang->positionen->len; k++) {
				const SondRvgPosition *pos = g_ptr_array_index(ang->positionen, k);
				gint64 offen = 0, betrag = 0;
				guint hinter = 0;
				SondRvgZeile *z = NULL;

				if (!pos->vv || !ist_verteidigergebuehr(pos->vv, u->teil))
					continue;
				for (guint m = 0; m < erg->zeilen->len; m++) {
					SondRvgZeile *alt = g_ptr_array_index(erg->zeilen, m);

					if (alt->angelegenheit == i && alt->position == k + 1) {
						offen += alt->betrag;
						hinter = m + 1;
					}
				}
				betrag = MIN(u->rest, offen);
				if (betrag <= 0)
					continue;
				z = zeile_new(erg, SOND_RVG_ZEILE_ANRECHNUNG, i, pos->vv->nummer, u->text,
						-betrag);
				z->position = k + 1;
				/* hinter die übrigen Zeilen der Position */
				g_ptr_array_steal_index(erg->zeilen, erg->zeilen->len - 1);
				g_ptr_array_insert(erg->zeilen, hinter, z);
				u->rest -= betrag;
			}
		}
	}
}

/* VV 7001 statt 7002, wenn die tatsächlichen Entgelte höher sind als alle Pauschalen */
static void entgelte_vergleichen(const SondRvgAbrechnung *abr, SondRvgErgebnis *erg) {
	gint64 pauschalen = 0;

	for (guint i = 0; i < erg->zeilen->len; i++) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		if (g_strcmp0(z->nummer, "7002") == 0)
			pauschalen += z->betrag;
	}
	/* ohne angesetzte Pauschale werden auch keine Entgelte berechnet */
	if (!pauschalen || abr->entgelte <= pauschalen)
		return;

	for (guint i = erg->zeilen->len; i > 0; i--) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i - 1);

		if (g_strcmp0(z->nummer, "7002") == 0)
			g_ptr_array_remove_index(erg->zeilen, i - 1);
	}
	zeile_new(erg, SOND_RVG_ZEILE_AUSLAGE, SOND_RVG_GESAMTMANDAT, "7001",
			sond_rvg_vv_suchen("7001")->text, abr->entgelte);
}

gboolean sond_rvg_position_betrag(const SondRvgAbrechnung *abr, const SondRvgPosition *pos,
		gint64 *wert, gint *satz, gint64 *betrag) {
	const SondRvgAngelegenheit *ang = angelegenheit_von(abr, pos);
	Basis b = { 0 };

	*wert = 0;
	*satz = 0;
	*betrag = 0;
	if (!ang)
		return FALSE;

	if (!pos->vv)
		*betrag = pos->betrag;
	else if (pos->vv->art == SOND_RVG_ART_AUSLAGE) {
		SondRvgErgebnis erg = { .zeilen = g_ptr_array_new_with_free_func(zeile_free) };
		gboolean ok = auslage(pos, 0, &erg, NULL);

		if (ok)
			*betrag = ((SondRvgZeile*) g_ptr_array_index(erg.zeilen, 0))->betrag;
		g_ptr_array_unref(erg.zeilen);
	} else if (basis_ermitteln(abr, ang, pos, &b, NULL)) {
		*wert = b.wert;
		*satz = b.satz + b.satz_erh;
		*betrag = b.grund + b.erhoehung;
	}

	return *betrag != 0;
}

void sond_rvg_ergebnis_free(SondRvgErgebnis *erg) {
	if (!erg)
		return;

	g_ptr_array_unref(erg->zeilen);
	g_ptr_array_unref(erg->hinweise);
	g_ptr_array_unref(erg->abzuege);
	g_free(erg);
}

void sond_rvg_abziehen(SondRvgErgebnis *erg, const gchar *nummer, const gchar *datum,
		gint64 netto, gint64 ust, gint64 durchlaufend, gint64 offen) {
	SondRvgAbzug *a = g_new0(SondRvgAbzug, 1);

	a->nummer = g_strdup(nummer);
	a->datum = g_strdup(datum);
	a->netto = netto;
	a->ust = ust;
	a->durchlaufend = durchlaufend;
	a->offen = offen;
	g_ptr_array_add(erg->abzuege, a);

	erg->netto -= netto;
	erg->ust -= ust;
	erg->durchlaufend -= durchlaufend;
	erg->brutto -= netto + ust + durchlaufend;
	erg->zahlbetrag -= netto + ust + durchlaufend;
	erg->offen += offen;
}

SondRvgErgebnis* sond_rvg_storno(const gchar *text, gint64 netto, gint64 ust,
		gint64 durchlaufend) {
	SondRvgErgebnis *erg = g_new0(SondRvgErgebnis, 1);

	erg->zeilen = g_ptr_array_new_with_free_func(zeile_free);
	erg->hinweise = g_ptr_array_new_with_free_func(g_free);
	erg->abzuege = g_ptr_array_new_with_free_func(abzug_free);
	zeile_new(erg, SOND_RVG_ZEILE_FREI, SOND_RVG_GESAMTMANDAT, NULL, text, -netto);
	if (durchlaufend) {
		zeile_new(erg, SOND_RVG_ZEILE_FREI, SOND_RVG_GESAMTMANDAT, NULL,
				"Durchlaufende Posten", -durchlaufend)->ohne_ust = TRUE;
	}
	erg->netto = erg->netto_voll = -netto;
	erg->ust = -ust;
	erg->durchlaufend = -durchlaufend;
	erg->brutto = erg->zahlbetrag = -(netto + ust + durchlaufend);

	return erg;
}

gboolean sond_rvg_zeile_ist_auslage(const SondRvgZeile *z) {
	return z->art == SOND_RVG_ZEILE_AUSLAGE && !z->ohne_ust;
}

static void auslage_free(gpointer data) {
	SondRvgAuslage *a = data;

	g_ptr_array_unref(a->zeilen);
	g_free(a->eigener_text);
	g_free(a);
}

static gint nach_nummer(gconstpointer a, gconstpointer b) {
	const SondRvgAuslage *x = *(const SondRvgAuslage *const *) a;
	const SondRvgAuslage *y = *(const SondRvgAuslage *const *) b;

	/* was keine Nummer hat (Vorb. 7), steht hinten */
	if (!x->nummer != !y->nummer)
		return x->nummer ? -1 : 1;

	return g_strcmp0(x->nummer, y->nummer);
}

GPtrArray* sond_rvg_auslagen(const SondRvgAbrechnung *abr, const SondRvgErgebnis *erg) {
	static const gchar *reise[] = { "7003", "7004", "7005", "7006", NULL };
	GPtrArray *auslagen = g_ptr_array_new_with_free_func(auslage_free);

	gboolean zeit = FALSE, gebuehr = FALSE;

	for (guint i = 0; i < erg->zeilen->len; i++) {
		const SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		zeit |= z->leistung != NULL;
		gebuehr |= z->art == SOND_RVG_ZEILE_GEBUEHR;
	}
	/* bei reiner Zeitvergütung beruft sich die Rechnung nicht auf das VV */
	const gchar *grund = zeit && !gebuehr ? "§§ 675, 670 BGB" :
			"Vorb. 7 Abs. 1 S. 2 VV RVG";

	for (guint i = 0; i < erg->zeilen->len; i++) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);
		SondRvgAuslage *a = NULL;

		if (!sond_rvg_zeile_ist_auslage(z))
			continue;
		for (guint k = 0; k < auslagen->len && !a; k++) {
			SondRvgAuslage *da = g_ptr_array_index(auslagen, k);

			if (g_strcmp0(da->nummer, z->nummer) == 0)
				a = da;
		}
		if (!a) {
			a = g_new0(SondRvgAuslage, 1);
			a->nummer = z->nummer;
			a->zeilen = g_ptr_array_new();
			g_ptr_array_add(auslagen, a);
		}
		g_ptr_array_add(a->zeilen, z);
		a->betrag += z->betrag;
	}
	for (guint i = 0; i < auslagen->len; i++) {
		SondRvgAuslage *a = g_ptr_array_index(auslagen, i);
		const SondRvgVV *vv = a->nummer ? sond_rvg_vv_suchen(a->nummer) : NULL;
		const SondRvgZeile *erste = g_ptr_array_index(a->zeilen, 0);

		a->anlage = a->zeilen->len > 1 || sond_rvg_anzahl(abr) > 1
				|| (a->nummer && g_strv_contains(reise, a->nummer));
		a->text = vv && (a->zeilen->len > 1 || a->anlage) ? vv->text : erste->text;
		/* ohne VV-Nummer: Aufwendungsersatz, mit Rechtsgrundlage */
		if (!a->nummer) {
			a->eigener_text = a->anlage ? g_strdup_printf("Auslagen nach %s", grund) :
					g_strdup_printf("%s (%s)", erste->text, grund);
			a->text = a->eigener_text;
		}
	}
	g_ptr_array_sort(auslagen, nach_nummer);

	return auslagen;
}

SondRvgErgebnis* sond_rvg_berechnen(const SondRvgAbrechnung *abr, GError **error) {
	SondRvgErgebnis *erg = g_new0(SondRvgErgebnis, 1);

	erg->zeilen = g_ptr_array_new_with_free_func(zeile_free);
	erg->hinweise = g_ptr_array_new_with_free_func(g_free);
	erg->abzuege = g_ptr_array_new_with_free_func(abzug_free);

	GPtrArray *uebertraege = g_ptr_array_new_with_free_func(uebertrag_free);

	for (guint i = 0; i < abr->angelegenheiten->len; i++) {
		if (!angelegenheit_berechnen(abr, i, erg, uebertraege, error)) {
			sond_rvg_ergebnis_free(erg);
			g_ptr_array_unref(uebertraege);

			return NULL;
		}
	}
	uebertraege_verteilen(abr, uebertraege, erg);
	g_ptr_array_unref(uebertraege);

	entgelte_vergleichen(abr, erg);

	for (guint i = 0; i < erg->zeilen->len; i++) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		if (z->ohne_ust)
			erg->durchlaufend += z->betrag;
		else
			erg->netto += z->betrag;
	}
	erg->ust = anteil(erg->netto, abr->ust_prozent, 100);
	erg->netto_voll = erg->netto;
	for (guint i = 0; i < erg->zeilen->len; i++) {
		SondRvgZeile *z = g_ptr_array_index(erg->zeilen, i);

		if (!z->ohne_ust && !sond_rvg_zeile_ist_auslage(z))
			erg->gebuehren += z->betrag;
	}
	erg->brutto = erg->netto + erg->ust + erg->durchlaufend;
	erg->zahlbetrag = erg->brutto - abr->vorschuss;

	return erg;
}
