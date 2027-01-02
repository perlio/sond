# TODO

Offene Punkte für zond. Erledigtes steht in [HISTORY.md](HISTORY.md), Hinweise zum Bauen in [BUILD.md](BUILD.md).

Neue Einträge werden ab #200 nummeriert, die nächste freie Nummer ist #305.

## Inhalt

Offen: #298, #299, #300, #301, #302, #303, #304
Zurückgestellt: #202, #220, #234, #236, #238, #239, #240, #241, #245, #247, #251, #252, #253, #259, #260, #289, #283, #284, #285, #286, #276, #262
Ideen: #167, #169, #205, #232, #233

## Offen

### #298 Schriftverkehr, E-Akte und Posteingang (Client)

Status: Konzept (24.12.2026, mit Nutzer besprochen). Stufe 1 gebaut (25.12.2026), ausprobiert
(26.12.2026): Seite "Schriftverkehr" in der Akte, "Neues Schreiben" aus Vorlage (Platzhalter
{{anschrift}}, {{anrede}}, {{betreffzeilen}} aus den Betreff-Feldern des Beteiligten, {{datum}},
{{unser_zeichen}}, {{akte}}),
Knoten "Dokument"; Vorlagen im Ordner "Vorlagen" der in der
Verwaltung eingestellten Bibliothek (Vorgabe "Kanzlei"). Später: eigene Vorlage für Gericht und
Staatsanwaltschaft (Betreffzeilen zentriert, ohne Anrede), Vorauswahl nach der Rolle des
Empfängers. Code: sond_client/modules/schriftverkehr/,
sond_client/modules/sond_odt.c (Vorlagenfüllung, auch für die Rechnung).

Ausgang: Aus dem Aktenmodul Schreiben anlegen: Adressat aus den Beteiligten, Vorlage wählen, Datei
sofort in Schriftverkehr/ der Aktenbibliothek speichern, Dokument-Knoten mit Kanten zu Akte,
Adressat und Anlagen, dann LibreOffice. Zustände: Entwurf, ausgefertigt (Knopf in sond:
Platzhalter, ggf. Rechnungsnummer, PDF, unveränderlich, im Ausgang), versandt (je Empfänger Datum
und Weg). Versand durch Anwalt und Sekretariat; einfache Signatur, deshalb Gerichtssachen per beA
nur durch den unterzeichnenden Anwalt selbst. Papier je nach Fall (dann Zahl der Ausfertigungen und
Abschriften). Ausgangsbuch kanzleiweit. Nachträgliches Zuordnen fremder Entwürfe nicht nötig.

Eingang: Grundlage ist der vorhandene Import (kopiert in die Aktenbibliothek, schreibt je Datei
Eingangsdatum und Art als Zettel). Es fehlen: Dokument-Knoten, Absender (aus den Beteiligten) und
Betreff, Zusammenfassen mehrerer Dateien zu einem Schreiben mit Anlagen, Stand offen/bearbeitet und
eine kanzleiweite Liste der nicht bearbeiteten Eingänge (Posteingang, nach Sachbearbeiter), damit
der Anwalt sieht, was das Sekretariat importiert hat. Die Zettel liegen je Aktenbibliothek und
taugen dafür nicht.

Aktennotiz (z.B. Anruf, Sachbearbeiter nicht da): zur Akte, mit Zeitpunkt, Verfasser, Anrufer
(Beteiligter oder freier Name), Text und "für" (Vorgabe: Sachbearbeiter der Akte). Sie kommt wie ein
Eingang in den Eingangskorb (Posteingang) und steht in der E-Akte. Kleines Fenster ohne
LibreOffice, Text in der Datenbank, Haken "Rückruf erbeten" mit Nummer. Auch ohne Akte möglich
(Neuanfragen): bleibt im Eingangskorb, bis eine Akte angelegt oder die Notiz verworfen wird.

Erledigt ist ein Eintrag im Eingangskorb erst durch einen ausdrücklichen Haken (wer, wann).
Ein gemeinsamer Eingangskorb (keine Kopien je Person) mit Ansichten: Meine (Vorgabe: eigene Akten
als Sachbearbeiter, an mich Adressiertes, bei Anwälten auch Unadressiertes ohne Akte), Ohne Akte,
Alle.

E-Akte: Ansicht im Aktenmodul mit allen Ein- und Ausgängen in zeitlicher Folge (Datum, Art,
Betreff, Von/An, Stand, Versand).

Rechnungen sind Dokumente mit Rechnungsnummer (RVG-Modul); der Rechnungsordner kann dann aus der
Datenbank kommen. Keine Nummernvergabe aus LibreOffice heraus.

Datenmodell (25.12.2026): ein Knoten "Dokument" je Schreiben, Eingang oder Aktennotiz. Die Datenbank führt
(Entscheidung 26.12.2026, #300); die Zettel unter .sond/schriftverkehr sind
entfallen (26.12.2026).

```text
richtung      eingang, ausgang, intern
datum         Eingangsdatum bzw. Datum des Schreibens
betreff
stand         nur Ausgang: entwurf, ausgefertigt, versandt
korb          "offen", solange im Eingangskorb
erledigt      wann, von wem
fuer          Kürzel; leer = Sachbearbeiter der Akte
datei         je Datei: Pfad in der Aktenbibliothek, Rolle (Haupt, PDF, Anlage), Prüfsumme
text, rueckruf   nur Notiz
rechnungsnr      nur Rechnung
```

Kanten: Akte -> Dokument ("Dokument", fehlt bei Notiz ohne Akte); Dokument -> Kontakt "Von"
(Unbekannte nur als Name am Knoten); Dokument -> Kontakt "An", je Empfänger mit Anschrift, Weg,
Versanddatum, Versender, Ausfertigungen (zusammen das Ausgangsbuch). Ein Schreiben gehört zu einer
Akte.

Dateien: Ausgang in Schriftverkehr/, Eingang dort, wo der Import ablegt (importierter Ordner = ein
Schreiben mit Anlagen, lose Dateien je eines, zusammenfassbar). Umbenannte oder verschobene Dateien
über die Prüfsumme wiederfinden und den Pfad berichtigen (nicht bei Entwürfen).

Abfragen: E-Akte = Kanten "Dokument" der Akte; Eingangskorb = korb "offen" ("Meine" über
Sachbearbeiter.konto).
"betreff" gibt es nur beim Ausgang; ein Eingang heißt wie seine erste Datei (28.12.2026).
"art" ist entfallen (28.12.2026), sie war immer "Schreiben". Kommen Rechnung oder Notiz als
Dokument dazu, braucht es wieder ein Unterscheidungsmerkmal.
Die Kante "Von" ist entfallen (28.12.2026): von_name ist ein freier Vermerk, ein Kontakt ist
nicht nötig. Datum und Uhrzeit stehen als ein Zeitpunkt in einer Property
("JJJJ-MM-TTTHH:MM", ohne Uhrzeit nur das Datum): datum, ausgefertigt_am, verfuegt_am,
fristen_geprueft_am, datum an der Kante "An", erledigt_am am Termin. Alte Testeinträge werden
nicht umgewandelt. Ebenso bei den Aufgaben: angelegt_am und erledigt_am.
Statt "korb" hat ein neuer, noch nicht verfügter Eingang "neu" = "true" (28.12.2026).
Die Kante "Anlass" geht immer zum Dokument, von der Aufgabe wie vom Termin (28.12.2026).

Eingangsstempel bleiben, datum ist eine Kopie. Gestempelte Dateien ohne Knoten zeigt die E-Akte als
"noch nicht erfasst" mit Nachtragen.

Eingang und Verfügung (25.12.2026, mit Nutzer besprochen; ersetzt oben "Stand offen/bearbeitet" und
"Erledigt ... durch einen ausdrücklichen Haken"):
- Alles Eingehende wird einer ersten Prüfung unterzogen (Durchsicht: was ist das, Frist, wer tut
  was). Die inhaltliche Auswertung ist etwas anderes und geschieht in zond; ihr Stand wird in sond
  nicht verfolgt.
- Sendung (wann, von wem, Weg) und Material (Dateien) trennen: ein Eintrag je Sendung, nicht je
  Datei. Fälle: Brief des Gegners; Übersendungsschreiben des Gerichts mit Ermittlungsakte (ZIP mit
  Strukturdatensatz); XLS der Staatsanwaltschaft mit der Auswertung eines Computers; Unterlagen des
  Mandanten ohne Schreiben.
- Wer prüft, verfügt; damit ist der Eingang bearbeitet. Verfügungen (mehrere zugleich möglich, Arten
  nicht fest verdrahten): zu den Akten; Wiedervorlage oder Frist (Kalender); Vorlage mit Akte an
  Person, heute oder zum Datum (auch für "auswerten"); Durchschrift an Mandant (Anschreiben aus
  Vorlage, Eingang als Anlage); Antwort (neues Schreiben); Freitext an Person.
- Korb mit zwei Listen: "Zu verfügen" (neue Eingänge) und "Auszuführen" (offene Aufgaben aus
  Verfügungen, je Person). Die Ausführung bleibt offen, auch wenn der Eingang verfügt ist. Die
  Verfügung bleibt am Dokument (wer, wann, was, ausgeführt von wem) und steht in der E-Akte.
- "Sekretariat" ist ein gemeinsamer Empfänger für Aufgaben; abgehakt wird mit dem Namen dessen,
  der es erledigt hat.
- Bau: (1) Datenschicht (gebaut 25.12.2026, ausprobiert 26.12.2026), (2) Import (gebaut 25.12.2026, ausprobiert; Haken "in den
  Eingangskorb" und Feld "Von" mit Auswahl aus den Beteiligten; die Art des Eingangsstempels ist
  der Weg; offline kein Korb-Eintrag),
  (3) Bereich "Eingang" mit "Zu verfügen" (gebaut
  25.12.2026, ausprobiert; "Meine" = Akten mit mir als Sachbearbeiter oder ohne; ein im
  Fenster "Verfügen" angelegter Kalendereintrag bleibt auch bei Abbrechen), (4) "Auszuführen" und Anzeige in der E-Akte (gebaut 25.12.2026,
  ausprobiert; "Durchschrift an Mandant" und "Antwort" bieten "Neues Schreiben" mit vorgewähltem
  Empfänger; die Anlage wird von Hand beigefügt, abgehakt wird von Hand).
- Mitarbeiter (26.12.2026): Knoten "Sachbearbeiter" mit "rolle" (Anwalt, Sekretariat; ohne Angabe
  Anwalt), in der Verwaltung "Mitarbeiter". Der SB der Akte wird im Aktenmodul angehakt (nur
  Anwälte, mehrere möglich). Verfügt wird an "Sekretariat" als gemeinsamen Empfänger; wer dazugehört,
  sieht unter "Auszuführen" vorab "Ich und Sekretariat". Gebaut und ausprobiert.
- SeaDrive (26.12.2026): Akten-, Vorlagen- und Rechnungs-Bibliotheken werden nur unter den
  Gruppen-Bibliotheken gesucht ("Für meine Gruppen" bzw. "Shared with groups"); sie müssen für die
  Gruppe freigegeben sein.
- E-Akte (26.12.2026, vorher Seite "Schriftverkehr"): Pfeil und Farbe für Ein- und Ausgang, rechts
  nur offene Punkte ("zu verfügen", offene Aufgaben, "Entwurf"; überfällig rot), Verlauf der
  Verfügung im Tooltip mit Kürzel statt Benutzername. Solange es kein Ausfertigen gibt, bleibt jedes
  eigene Schreiben "Entwurf". Gebaut und ausprobiert.
- Ablage in der Aktenbibliothek (26.12.2026): Eingang/JJJJ-MM-TT/ (Importtag), Intern/
  (Auswertungen, Tabellen, Grafiken; ohne Eintrag in der E-Akte), Entwürfe/ (ODT), Ausgang/
  (ausgefertigte PDF). Eine abgelegte Datei wird nie verschoben, Vorhandenes zieht nicht um. In der
  E-Akte Pfeile für Ein- und Ausgang, ein Punkt, solange ein Schreiben nicht versandt ist. Gebaut und
  ausprobiert.
- Entschieden (26.12.2026): Jeder Import in eine Akte (online) erzeugt Einträge in der E-Akte; der
  Haken "Muss verfügt werden" (vorab gesetzt) entscheidet nur über den Eingangskorb. Feld "Von" darf
  leer bleiben. Gebaut und ausprobiert 26.12.2026.
- Später mitdenken: Zustelldatum (kann vom Importtag abweichen); bei wiederholter Akteneinsicht,
  welche Seiten neu sind; Absender und Betreff aus Strukturdaten (XJustiz) lesen; Originale des
  Mandanten zurückgeben.

Stufen: (1) Knoten anlegen, lesen, speichern mit Tests; E-Akte; neues Schreiben mit Adressat und
Vorlage. Danach Eingangskorb, Ausfertigen/Ausgang, Benachrichtigung und Messenger (#299).

Ausfertigen und Ausgang (26.12.2026, gebaut, noch nicht ausprobiert):
- Stände eines Ausgangs: Entwurf, ausgefertigt, versandt. Ausfertigen (E-Akte): {{datum}} wird in
  einer Kopie eingesetzt, LibreOffice macht daraus die PDF in Ausgang/ (eigenes Profil; ist der
  Entwurf geöffnet, Abbruch). Die ODT bleibt in Entwürfe/. "Neues Schreiben" hat kein Datumsfeld mehr.
- Versand vermerken: nur an den Adressaten, Wege zum Ankreuzen (auch mehrere, z. B. vorab per Fax
  und per Post); je Weg eine Kante "An" (weg, datum, zeit, von, ausfertigungen, abschriften); ein
  weiterer Weg lässt sich später nachtragen. Offene "Antwort" und "Durchschrift an Mandant" der Akte
  lassen sich mit abhaken.
- Versandweg aus dem Vermerk (26.12.2026): die erste Adresszeile bestimmt die vorgekreuzten Wege
  (beA, Fax, E-Mail, Post/Einschreiben, Boten/Übergabe; auch Kombinationen wie "per beA/vorab per
  E-Mail"). "vorab per Fax" allein heißt Fax und Post, ohne Vermerk Post. Gelesen wird die beim
  Anlegen gespeicherte Anschrift, nicht eine später von Hand geänderte ODT.
- E-Mail (26.12.2026): ist "E-Mail" angekreuzt, öffnet "Vermerken" das Fenster "E-Mail senden"
  (An aus dem Kontakt, Betreff aus den Betreffzeilen, Text aus Vorlagen/E-Mail.txt, Anlagen PDF und
  Anlage). sond_server sendet (POST /mail/send) und setzt den Absender; Blindkopie an die
  Kanzleiadresse; die .eml liegt neben dem PDF. Server-Konfiguration, ohne Abschnitt ist E-Mail aus:
      [smtp]
      host=...  port=587  security=starttls (oder tls, 465)  from=...  user=...
      password_file=...
  (je Schlüssel eine Zeile). sond_server braucht dafür libcurl.
- Ideen (noch offen): Drucken aus sond nach dem Ausfertigen; Warnung, wenn der Vermerk in der ODT
  abweicht; Vermerk "per beA" verlangt Versand durch den Anwalt selbst oder qualifizierte Signatur.
- Uhrzeit (26.12.2026) in der ganzen Kette: Eingang (Import-Dialog), Verfügung, Ausführung,
  Anlegen, Ausfertigung, Versand. "Zu versenden" ordnet nach der Ausfertigung, "Auszuführen" ohne
  Fälligkeit nach der Verfügung; der Verlauf im Tooltip nennt alle Zeitpunkte.
- Zurücknehmen nur, solange an niemanden versandt ist; die PDF wird gelöscht.
- Bereich "Ausgang": "Zu versenden" und "Ausgangsbuch" (Zeitraum, je Empfänger eine Zeile).
- Durchschrift (26.12.2026): im Versandfenster "Durchschrift an" (Beteiligte, Mandanten zuerst).
  sond legt ein Anschreiben aus Vorlagen/Durchschrift.ott als Entwurf an ({{durchschrift_an}},
  {{durchschrift_vom}}); die PDF steht am Anschreiben als "anlage" und wird von Hand beigefügt.
- Offen: weitere Anlagen zum Schreiben, Rechnungen als Dokument, Ausfertigen ohne Server.

Kontakte (25.12.2026): Die Kante "Tätig bei" heißt "erreichbar über" (Kontakt -> Kontakt; von, bis,
Zimmer, Funktion, Durchwahlen). Ohne eigene Anschrift gilt die des Ziels: bei einer Person "c/o
Name", bei einer Organisation deren Name. Angezeigt werden alle Erreichbarkeiten ohne Vorrang.
Beteiligte lassen sich in der Akte hinzufügen, ändern und entfernen (samt Wahl der Anschrift).
Das Bearbeiten-Fenster zeigt das Anschriftfeld (sond_kontakt_adresse.c, mit Unit-Tests) und
schlägt die Briefanrede vor; Postfach vor Straße (abwählbar), "Herrn" in eigener Zeile. Bei
Organisationen Ansprechpartner je Akte als Text ("z. Hd.", zweite Anredezeile). Gemeinsames Anschreiben mehrerer Personen erst
beim Erstellen eines Schreibens.

- In andere Akte verschieben (27.12.2026, gebaut, noch nicht ausprobiert): Knopf in der E-Akte und
  unter "Eingang". Dateien kopieren, Eintrag umhängen, alte löschen, Eingangsstempel umsetzen. Der
  Eingang ist danach neu zu verfügen, offene Punkte entfallen. Warnung, wenn die Datei in zond
  angebunden ist. In Seafile bleibt die Datei im Verlauf der alten Bibliothek.
- Eingang (27.12.2026, gebaut): obere Liste heißt "Neu" mit Haken "für" (Alle und je Anwalt,
  statt "Meine"/"Alle"); "In andere Akte" auch unter "Auszuführen".

### #299 Benachrichtigung per WebSocket und Messenger (Client)

Status: WebSocket und Messenger gebaut (01.01.2027), gegen den echten Server nicht ausprobiert; der
Server muss in WSL neu gebaut werden.

- Server "/ws" (sond_server_ws.c): meldet Art, Aktion, ID, Label und bei Kanten Quelle und Ziel an
  alle angemeldeten Clients. save-with-edges meldet nur den Knoten. Hinter einem Reverse-Proxy
  muss er den WebSocket-Upgrade durchreichen.
- Client (sond_client_ereignisse.c): hält die Verbindung, verbindet nach Abbruch neu.
- Nachrichten (modules/nachricht): Knoten "Nachricht", Kanten "NachrichtVon" und "NachrichtAn"
  ("gelesen"). Leiste rechts, Knopf "Nachrichten" mit Zähler in der Titelleiste; offen und Breite
  in nachrichten.ini. Gruppen: Alle, Anwälte, Sekretariat; wer nicht dazugehört, bekommt die
  Antworten an die Gruppe nicht. "In die E-Akte" legt einen Aktenvermerk an.
- Eingangskorb, Stapel und Aufträge (Büro) laden sich bei Änderungen selbst neu, solange sie zu
  sehen sind; Auswahl und Rollstand bleiben (sond_client_auffrischen.c). Der Knopf
  "Aktualisieren" ist dort entfallen. Ebenso Aufträge in der Akte, Ausgang, Rechnungen,
  Kalender und Konten. Ist ein Fenster davor offen, wird erst nach dem Schließen geladen.
- Offen: Aktualisierung anderer Ansichten (E-Akte selbst, Journal, Sperren); die Leiste lädt
  immer alle Nachrichten (kein Zeitfilter).

Ursprüngliches Konzept (24.12.2026, mit Nutzer besprochen):

Eine WebSocket-Verbindung je angemeldetem Client. Gespeichert wird über die vorhandenen Aufrufe, der
WebSocket meldet nur, welcher Knoten welcher Art sich geändert hat; der Client entscheidet, ob es
ihn angeht. Nach einem Abbruch holt er nach, was seit dem letzten Stand hinzukam. Zuerst die
Benachrichtigung (Eingangskorb, #298: Zähler, Meldung bei "Rückruf erbeten"; später Ausgang,
Kalender, Aktensperren), darauf der Messenger.

Messenger: an Personen oder Gruppen, auf Wunsch mit Verweis auf eine Akte; eine Nachricht lässt sich
in die E-Akte übernehmen. Jeder sieht nur, was an ihn oder seine Gruppen geht; Vertraulichkeit
zwischen den Benutzern ist nicht verlangt (es genügt, im Client zu filtern). Nur im Client, keine App.

### #300 Schreiben und Eingänge offline (Client, zu #298)

Status: Konzept (25.12.2026, mit Nutzer besprochen), nichts gebaut.

Anlass: ohne Server Eingänge importieren, Schreiben entwerfen und ausfertigen (z.B. Antrag in der
Hauptverhandlung). Kein automatisches Offlinehalten der Aktenbibliotheken: Neues lässt sich auch in
Platzhalter-Verzeichnisse schreiben.

Ablage (Entscheidung 26.12.2026): Bei den Dateien bleibt nur, was zond ohne Server braucht:
Projektdatei, Suchindex und Eingangsstempel (.sond/eingang, liest und schreibt auch zond; wandern
mit der Bibliothek über SeaDrive). Alles Kanzleiwissen kommt aus der Datenbank und ihrer Kopie in
der SQLite. Offline Erfasstes steht dort in einer Ausgangsliste und wird beim Verbinden in der
Reihenfolge nachgetragen (ohne Doppeleinträge); die E-Akte geht offline aus der Lesekopie.
Es entfallen: die Zettel unter .sond/schriftverkehr (entfernt 26.12.2026) und,
erst wenn die SQLite gebaut ist, die Namensdateien unter .sond/akte (nur für die Aktensuche ohne
Server; bis dahin bleiben sie). Folge: ohne die Datenbank fehlen Absender, Verfügungen und Aufgaben,
auf ihre Sicherung kommt es an.

Lokale Kopie je Arbeitsplatz (%LOCALAPPDATA%/sond, SQLite und Vorlagen-Ordner), nur zum Lesen,
ganzer Bestand (klein): Akten, E-Akte, Beteiligte je Akte, Kontakte und Anschriften, Sachbearbeiter,
Vorlagen; keine Dokumente. Dazu die Ausgangsliste "noch nicht im Graph" (darf nicht verloren gehen).
Aktualisiert bei jedem Verbinden und über #299; der Server braucht dafür eine Abfrage "geändert oder
gelöscht seit X". Mandantendaten: Laptops verschlüsseln.

Ablauf Eingang: Akte aus der Merkliste, Dateien, Datum, Art, Absender, Betreff, bündeln; in die
Aktenbibliothek (Eingang/Datum/) kopieren; Eingangsstempel schreiben; in die Ausgangsliste.
Ablauf Ausgang: Adressat aus der Kopie, Vorlage, Datei nach Entwürfe/ (Name mit Kürzel),
Ausgangsliste, LibreOffice; als Anlage nur, was lokal vorhanden ist; Ausfertigen (Datum, PDF nach
Ausgang/); Versand per beA (Internet), Druck oder Übergabe in der Verhandlung, dann "versandt".

Grenzen: keine Rechnungsnummer offline (Rechnung bleibt Entwurf); Kollegen sehen Offline-Stände
erst nach der Verbindung; Konfliktkopien von SeaDrive anzeigen.

Offline in einem Stück bauen (29.12.2026): lokale Kopie, Ausgangsliste und Nachtragen
zusammen, keine Zwischenstände. Mit der Kopie sind Akte samt ID, Beteiligte und Fristen offline
da; die Ausgangsliste speichert die ID. Doppelte verhindert die Kennung des Dokuments. Die
Anmeldeprüfung im Eingangsfenster muss entfallen. Offen: beim Offline-Import eine Frist
erfassen können (sonst sehen Kollegen den Eingang erst nach dem Verbinden).

Vorher prüfen: Schreiben in einen nie geöffneten Ordner bei getrennter Verbindung; Start des
Clients ohne Anmeldung am Server.

### #301 Rechnungen, Gebührenberechnungen und Zeithonorar (Client, RVG-Modul)

Anforderungen (25.12.2026, Nutzer; noch nichts geplant oder gebaut):
- Rechnung im Sinne des UStG (nur sie bekommt eine Rechnungsnummer) ist nur die an den Schuldner
  der Gebühren gerichtete: in der Regel der Mandant, bei gerichtlicher Bestellung auch Gericht
  oder Staatsanwaltschaft.
- Alles andere (Rechtsschutzversicherung, Gegner usw.) ist eine Mitteilung der angefallenen
  Gebühren: eine Gebührenberechnung ohne Nummer, die in ein Schreiben aufgenommen werden kann.
- Neben RVG-Rechnungen auch Zeithonorarrechnungen: Zeiten aus der Zeiterfassung ziehen,
  Stundensatz und Takt (z. B. angefangene fünf Minuten) angeben.

Gebaut (26.12.2026): Die Akte hat eine eigene Seite "Abrechnung", vorerst nur mit dem Weg zum
RVG-Fenster.

Gedanken dazu (Vorschlag, nicht entschieden):
- Ein Rechenkern, zwei Ergebnisse. Die Gebührenberechnung darf nicht als zweite Rechnung mit
  Steuerausweis erscheinen. Platzhalter {{gebuehrenberechnung}} im Schreiben.
- Zeiterfassung an der Akte fehlt noch (Datum, Sachbearbeiter, Dauer, Tätigkeit, abgerechnet).
- Auslagen ebenso erfassen und "ziehen"; in RA-Micro (tblKosten) liegen Kilometer (KM), Stückzahlen
  (Fa) und sonstige Beträge (SO), Bedeutung der Schlüssel noch zu bestätigen.

Festgelegt (30.12.2026, Nutzer; noch nichts gebaut):

```text
Seite "Vormerkung" der Akte: Liste mit Neu, Ändern, Löschen. Jeder Posten einzeln, mit Datum,
Bearbeiter (Vorschlag: angemeldet), Text:
- Zeit: von, bis; Stundensatz je Eintrag, Vorschlag aus der Akte (neues Feld der Akte)
- Kilometer (VV 7003)
- Abwesenheit (VV 7005): bis 4 Stunden, mehr als 4 bis 8, mehr als 8
- Kopien (VV 7000): Seiten
Gezahlte Auslagen werden nie von Hand vorgemerkt, sie kommen aus dem Journal (30.12.2026):
- Eigene Auslagen (Bahn, Parken, Hotel, Aktenversendungspauschale): beim Buchen wird der
  gezahlte USt-Satz angegeben; eine Ausgabe mit Akte auf ein Konto ohne Spalte im Aktenkonto wird
  beim Buchen als Auslage vorgemerkt, ohne Rückfrage (31.12.2026).
- Im Kostenblatt steht die Buchung netto; dort nicht änderbar und nicht löschbar (01.01.2027).
- Storno der Buchung entfernt die Vormerkung; ist sie schon abgerechnet, Warnung.
- Mehrere USt-Sätze auf einem Beleg: mehrere Zeilen (Unter-ID). Beleg ohne USt: Satz 0.
- Durchlaufende Posten (Gerichtskostenvorschuss für den Mandanten): nur Aktenkonto, ohne USt.
Takt (und ob je Eintrag oder auf die Summe) wird erst beim Abrechnen gewählt.
Keine Schnellerfassung: Zeiten werden von Hand notiert und nachgetragen.

Seite "Aktenkonto" (ersetzt die Seite "Abrechnung"), mit Knopf "Abrechnung"; siehe #303.
Rechnungen werden dort gebucht (Knoten "Rechnung", nicht Journalzeile).

Jede weitere Rechnung zur Akte beachtet die früheren (§ 14c UStG). Im Abrechnungsfenster wird
angehakt, was abgezogen wird (eine Akte kann mehrere Angelegenheiten haben):
- Vorschussrechnungen: Netto und USt abziehen, ob bezahlt oder nicht.
- Akontozahlungen ohne Rechnung: nur vom Zahlbetrag abziehen. Die Rechnung merkt sich, welche
  sie verbraucht hat. Zahlungen auf eine Vorschussrechnung nicht noch einmal abziehen.
- Ist eine Vorschussrechnung noch offen: Standard "zuzüglich noch offen aus Vorschussrechnung
  Nr. x" (nur brutto, kein zweiter Steuerausweis) und "insgesamt noch zu zahlen"; stattdessen
  wählbar: Vorschussrechnung stornieren und alles berechnen.
Vor dem Journal trägt man Zahlungen und offene Beträge im Fenster von Hand ein.
Fehlerhafte Rechnungen werden mit eigener Nummer storniert, nicht gelöscht.

Damit braucht das Journal (#303) je Zeile den gezahlten USt-Satz.
Reihenfolge: 1. Vormerkung, 2. Aktenkonto mit Rechnungen und Abzug, 3. Zahlungen mit Journal.
```

Schritt 1 gebaut (30.12.2026, nicht in der App ausprobiert): Seite "Vormerkung" der Akte
(Neu, Ändern, Löschen; Knoten "Vormerkung", Kante von der Akte), Feld "Stundensatz €" an der
Akte. Geht wie die Aufträge auch ohne Sperre auf die Akte.

Die Seite heißt jetzt "Kostenblatt" (31.12.2026). Vorgewählt ist der Sachbearbeiter der Akte.
Übernahme in die Rechnung (31.12.2026, nicht in der App ausprobiert): im Abrechnungsfenster
"Aus Kostenblatt …"; Kilometer und Kopien zusammengezählt, Abwesenheiten einzeln, Zeiten als
freie Position "Zeitvergütung", je Eintrag auf den frei einzugebenden Takt aufgerundet.
Beim Ausfertigen entsteht die Kante "berechnet" von der Rechnung zum Posten; abgerechnet ist,
was eine nicht stornierte Rechnung berechnet.

Stoppuhr und Leistungsnachweis (01.01.2027, nicht in der App ausprobiert; ersetzt "Keine
Schnellerfassung"):
- "Uhr starten" im Kostenblatt legt einen Zeitposten mit "laeuft" ohne "bis" an. Je
  Sachbearbeiter läuft eine Uhr; Anzeige in der Titelleiste, Klick stoppt. Bei einer zweiten
  Akte wird erst die alte gestoppt. Laufende Posten werden nicht abgerechnet.
- Das Kostenblatt lädt sich bei Änderungen selbst neu.
- Gezahlte Auslagen in der Rechnung (02.01.2027): Konto hat "Auslage in Rechnung" (7004, 7006
  oder Vorb. 7); ohne Nummer steht "Vorb. 7 Abs. 1 S. 2 VV RVG" dabei, hinter den nummerierten.
- Kontoarten neu (02.01.2027, Fenster nicht angesehen): Bestand, Aufwand, Erlös; bei Beständen
  "Finanzkonto" (Bank, Kasse, Umbuchung). Salden wie gebucht, kein Vermögen/Schuld, Vortrag =
  Bestand. Umbuchung auch als Gegenkonto; Buchungen darauf ergeben 0 oder räumen Geparktes.
  Alte Konten werden beim Lesen zugeordnet, Anfangsbestände von Anlagen brauchen ein Minus.
- Erlöskonten sind immer Honorar im Aktenkonto (kein Feld mehr). Die Akte ist bei Erlösen
  freiwillig, beim Buchen ohne Akte kommt eine Rückfrage.
- Läuft sie über Mitternacht, ist "bis" beim Stoppen leer (Datum ggf. anpassen).
- Rechnung: Zeiten als Summe je Angelegenheit mit "Leistungsnachweis" als Anlage; Haken
  "Zeiten als Anlage" im Abrechnungsfenster. Knopf heißt "Abrechnung ...".
- Ohne Gebühr nach dem VV entfällt im Einleitungssatz "nach dem RVG".

Schritt 2 gebaut (30.12.2026, nicht in der App ausprobiert): Seite "Aktenkonto" ersetzt
"Abrechnung". Jede Rechnung wird als Knoten "Rechnung" an der Akte gebucht. Im Dialog "Rechnung
erstellen" werden frühere Rechnungen angehakt, je mit "noch offen €" (Pflichtfeld). Stornieren
nur im Aktenkonto (eigene Nummer, Vorlage "Storno.ott" im Rechnungsordner); wird eine Rechnung
von einer späteren abgezogen, zuerst jene stornieren. Akontozahlungen: Feld "Zahlungen ohne
Rechnung" im RVG-Fenster, von Hand. Abgezogen wird nur, wenn die neue Rechnung die alten
Positionen wieder enthält (Hinweis am Haken); ergibt der Abzug ein Guthaben, ist es zu
bestätigen.

Rechnung als dritte Art der E-Akte gebaut (31.12.2026, nicht in der App ausprobiert; ersetzt
Rechnungsordner und sofortige Buchung aus Schritt 2):
- Im Rechnungsdialog "In die E-Akte legen": Entwurf (ODT in "Entwürfe", Eingaben als JSON
  daneben) ohne Nummer. Vorlagen "Rechnung.ott" und "Storno.ott" im Ordner "Vorlagen", ohne
  eigenen Briefkopf (werden bei Bedarf angelegt; alte Vorlagen in "Rechnungen" gelten nicht).
- Erst "Ausfertigen" vergibt die Nummer und bucht ins Aktenkonto. Kam inzwischen eine Rechnung
  oder ein Storno dazu, ist der Entwurf neu zu erstellen. Scheitert das Ausfertigen, geht die
  Nummer an den Zähler zurück, solange keine weitere vergeben ist; sonst bleibt sie am Entwurf
  (Lücke nur, wenn er dann nie ausgefertigt wird; nach UStAE 14.5 Abs. 10 wohl unschädlich,
  mit dem Steuerberater bestätigen).
- Ausgefertigte Rechnungen lassen sich nicht zurücknehmen, nur stornieren (ebenfalls Entwurf,
  wirksam mit dem Ausfertigen).
- Kein Rechnungsordner und keine Bibliothek "Rechnungen" mehr.

Geändert am 31.12.2026 (nicht in der App ausprobiert):
- Eine Briefvorlage für Schreiben, Rechnung und Storno ("Schreiben.ott"; "Rechnung.ott" und
  "Storno.ott" entfallen): Tabelle und Zahlungssatz kommen nach einer Leerzeile hinter den
  Absatz mit {{anrede}}; Nummer und Leistungszeitraum sind weitere Zeilen in
  {{betreffzeilen}}. Aktennummer und Kurzbezeichnung stehen im Briefkopf über {{regnr}} und
  {{kurzbez}} (beide zusammen: {{akte}}), auch bei Schreiben; in vorhandenen Vorlagen selbst
  ergänzen.
  Anrede, Betreffzeilen und Zeichen wie beim Schreiben; IBAN/Steuernummer in Vorlage oder
  Briefbogen.
- Der Rechnungsdialog hat "In die E-Akte legen" und "Abbrechen", keinen Vor-Entwurf mehr (die
  Vorschau reicht); nach dem Ablegen schließen Dialog und Abrechnungsfenster.
- Die erfassten Positionen stehen als Property am Dokument ("rechnungseingaben") und am
  gebuchten Rechnungsknoten ("eingaben"), keine JSON-Datei mehr. "Laden …" bietet die
  Entwürfe und Rechnungen der Akte an (nicht mehr aus anderen Akten).

Offen: Rechnungsausgangsbuch im Büro (alle Akten, nach Nummer, PDF öffnen, PDFs eines
Zeitraums für den Steuerberater in einen Ordner kopieren); bei der Aktenvernichtung beachten,
dass Rechnungen 8 Jahre aufzubewahren sind, die Handakte nur 6 (§ 50 BRAO; beides prüfen);
überzählige Entwürfe löschen können;
Übernahme der vorgemerkten Posten in die Rechnung (dann Rechnungsnummer am Posten);
Abzug unbezahlter Vorschussrechnungen mit dem Steuerberater bestätigen; E-Rechnung an
Unternehmer (Übergangsfristen 2027/2028 prüfen).

### #302 Akte beim Anwählen sperren (Client)

Status: gebaut (26.12.2026), noch nicht ausprobiert

```text
Entweder alles bearbeitbar oder nichts (Nutzer): Beim Anwählen wird die Akte gesperrt und bleibt
es bis "Ok" oder "Abbrechen". "Bearbeiten" entfällt.
- Gesperrt: Stammdaten, Beteiligte, E-Akte und Termine bearbeitbar.
- Fremde Sperre oder Sperren gescheitert: nur Ansicht; Knopf "Sperre brechen ..." bzw.
  "Erneut versuchen".
- Offline: nur Nummer und Bezeichnung; Import und zond gehen.
- Abgelegt: nur lesbar, "Reaktivieren" möglich.
- "Ok" speichert nur, wenn sich Stammdaten geändert haben; "Abbrechen" nimmt Änderungen an
  Beteiligten, Terminen und E-Akte nicht zurück (die sind sofort gespeichert).
Anlass: Beteiligte speichern scheiterte ohne "Bearbeiten" an der fehlenden Sperre.
```

### #303 Aktenkonto und Journal (Client, Server, zu #301)

Status: Konzept (27.12.2026, Nutzer), noch nichts gebaut

Die Seite "Abrechnung" der Akte wird zur Seite "Aktenkonto"; die Abrechnung gehört dorthin.
Gebucht werden die Zahlungsflüsse (z. B. Versicherung zahlt, Fremdgeld wird ausgekehrt,
Mandant zahlt Gerichtskostenvorschuss zur Weiterleitung).

Journal (31.12.2026, Nutzer; ersetzt die eigene Tabelle vom 27.12.): Buchungen sind Knoten im
Graphen, ohne Änderungsschutz im Server. Der Server bleibt inhaltsblind.
- Angaben: Buchungsnummer (Zähler wie bei den Rechnungen), Unter-ID, Datum, Konto, Gegenkonto
  (je vierstellig), Betrag (brutto), USt-Satz (#301), Akte (Kante, darf fehlen), Text, Erfasst
  am und von (setzt der Client).
- Konto = Bank, Kasse, "Umbuchungen"; Gegenkonto = Sachkonto. Vorzeichen aus Sicht des Kontos:
  500 abgebucht = -500.
- Unter-ID: mehrere Zeilen eines Belegs (Aufteilung einer Zahlung; Verrechnung Fremdgeld mit
  Honorar als zwei Zeilen auf "Umbuchungen").
- Nur Geldbewegungen und Umbuchungen, keine Rechnungen (Ist-Versteuerung).
- Der Client bietet kein Ändern und kein Löschen an, nur das Storno als Gegenbuchung (der Text
  nennt die Buchungsnummer).
- Keine Angaben für Rechnungsnummer oder "Storno von"; eine Zahlung auf eine bestimmte Rechnung
  steht im Text.

Oberfläche (31.12.2026, Plan, noch nichts gebaut): eigenes Modul "Buchhaltung" im Hauptfenster.
- Register "Buchen" (je Konto), "Journal" (Filter Zeitraum, Konto, Akte; Storno, Berichtigen),
  "Konten" (Kontenplan, Saldo je Konto). Das Aktenkonto der Akte zeigt nur an.
- Eingegeben werden Bruttobetrag und USt-Satz wie auf Auszug und Beleg; Netto und Steuer rechnet
  sond, keine eigenen Zeilen für Vorsteuer und Umsatzsteuer.
- Bank: je Kontoauszug (Knoten "Auszug": Konto, Nummer, Datum, Anfangs- und Endsaldo).
  Anfangssaldo = Endsaldo des vorigen, Endsaldo wird abgetippt, "Buchen" erst bei Differenz 0,00.
  Der Auszug wird als Ganzes gespeichert (Knoten "Auszug" zuletzt). Eine Zeile lässt sich auf
  mehrere Gegenkonten oder Akten aufteilen. Abbrechen mit erfassten Zeilen warnt.
- Kasse: wie Bank mit gezähltem Bestand, nie negativ. Umbuchungen: ohne Endsaldo, Summe 0.
  Anfangsbestand je Geldkonto einmal beim Anlegen.
- Akte ist Pflicht bei Konten mit Spalte im Aktenkonto. Ausgaben mit Akte auf Konten
  ohne Spalte gehen beim Buchen netto ins Kostenblatt.
- Berichtigen = Storno und Neubuchung in einem Schritt; bei Geldkonten in Summe 0.
- Reihenfolge: 1. Konten, 2. Buchen mit Auszug, 3. Journal mit Storno und Berichtigen,
  4. Buchungen im Aktenkonto, offene Rechnungen. Später möglich: Auszüge als CAMT/CSV einlesen.

Kontenplan (31.12.2026): in der Datenbank, je Konto ein Knoten "Konto".
- Nummer (eindeutig), Name, Art (Bank, Kasse, Umbuchung, Sachkonto), Spalte im Aktenkonto
  (Honorar, Auslagen, Fremdgeld, keine), USt-Satz als Vorschlag,
  Anfangsbestand mit Datum (Bank, Kasse).
- Ist der Plan leer, "Vorschlag SKR03 anlegen" (Liste im Programm); ein neuer Programmstand
  überschreibt nichts.
- Sobald bebucht, setzt der Client durch: Nummer, Art und Spalte bleiben, kein Löschen (nur
  ausblenden), Name änderbar.
- Vorschlag: 1000 Kasse, 1200 Bank, 1360 Geldtransit, 1592 Fremdgeld (Spalte Fremdgeld), 1590
  Durchlaufende Posten (Auslagen), 8400, 8300, 8100, 8336, 8338 Erlöse (Honorar), 1780
  USt-Vorauszahlungen, 1800 und 1890 Privat, 4120, 4130 Personal, 4210, 4360, 4380, 4806, 4530,
  4600, 4670, 4910, 4920, 4930, 4940, 4945, 4950, 4955, 4970 Kosten, 0420, 0480 Anschaffungen.
- Mit dem Steuerberater klären: freie Nummer für "Umbuchungen", Nummer des Anderkontos.

Schritt 1 gebaut (31.12.2026, nicht in der App ausprobiert): Modul "Buchhaltung" mit Register
"Konten" (buch/); "Vorschlag SKR03 anlegen" bei leerem Plan, "Umbuchungen" vorläufig 1399.
Die Sperren für bebuchte Konten und der Saldo je Konto folgen mit den Buchungen (Schritt 2).

Schritt 2 gebaut (31.12.2026, nicht in der App ausprobiert): Register "Buchen" mit Auszug und
Saldoprüfung; Knoten "Buchung" (Kante von der Akte), "Auszug" (zuletzt, Buchungen ohne ihn
gelten nicht), "Buchungszaehler". Eine Nummer je Zeile, Aufteilung über "Teil der Zeile
darüber". Gegenkonto ist immer ein Sachkonto (Bank/Kasse über Geldtransit). Bebuchte Konten
behalten auch den Anfangsbestand. Saldo je Konto im Register "Konten".
Ins Kostenblatt (31.12.2026): jede Ausgabe mit Akte auf ein Sachkonto ohne Spalte im
Aktenkonto, als Art "Auslage" (netto, Buchungsnummer), direkt aus der Buchung gelesen, dort nicht
änderbar (01.01.2027). In der Rechnung einzeln in der Anlage als
gezahlte Auslage, mit Umsatzsteuer der Rechnung. Ein Haken "weiterberechenbar" am Konto entfällt.
Rückzahlungen: auf dasselbe Erlöskonto mit Minus und demselben USt-Satz.

Buchungen im Aktenkonto (31.12.2026, nicht in der App ausprobiert): die Buchungen der Akte auf
Konten mit Spalte stehen neben den Rechnungen, je Zeile eine. Die Rechnung steht seither ohne
durchlaufende Posten im Honorar (die stehen mit der Zahlung unter Auslagen); zahlt der Mandant
die Rechnung, ist deren durchlaufender Teil auf 1590 zu buchen ("Teil der Zeile darüber").
Zuordnung zu Rechnungen (31.12.2026): beim Buchen auf ein Erlöskonto mit Akte Wahl "Bezahlt auf"
(offene Rechnung oder "nach § 366 BGB"); Kante "bezahlt" von der Rechnung zur Buchung. Ohne Wahl
und für Überzahlungen gilt: älteste zuerst. Das Aktenkonto zeigt je Rechnung "bezahlt" oder
"offen", das Abrechnungsfenster belegt "noch offen €" vor (nicht bei durchlaufenden Posten).
Schritt 3 gebaut (31.12.2026, nicht in der App ausprobiert): Register "Journal" (Von/bis, Konto,
Akte) mit "Stornieren" und "Berichtigen".
- Storno: Gegenbuchung mit neuer Nummer und dem Datum des Originals, Text "Storno Nr. n: …",
  Kante "storniert" von der Gegenbuchung zum Original (ersetzt "keine Angabe Storno von").
  Betroffen sind alle Teile der Nummer, bei Umbuchungen der ganze Beleg.
- Storniertes und Gegenbuchungen stehen im Journal und im Aktenkonto grau; sie heben sich auf
  und zählen bei "bezahlt/offen" nicht.
- Berichtigen: die Zeilen kommen ins Register "Buchen" (ändern, aufteilen), die Summe bleibt.
- Keine Sperre wegen gestellter Rechnungen (01.01.2027): die Buchführung wird immer korrigiert,
  die Abrechnung ist der zweite Schritt. Ändert sich etwas an einer gestellten Rechnung
  (abgerechnete Auslage storniert oder geändert, offener Betrag anders), entsteht je Akte eine
  Aktenvermerk im Eingangskorb. Gleiches gilt später für Abrechnungen von Fremdgeld.
- Gezahlte Auslagen sind keine eigenen Knoten (01.01.2027): das Kostenblatt liest die Buchungen
  der Akte (Kostenkonto ohne Spalte), die Rechnung hängt ihre Kante "berechnet" an die Buchung.
  Nichts wird umgehängt: Original, Storno und Korrektur stehen so da, wie sie sind; Storniertes
  grau. Buchung und Storno, beide nicht abgerechnet, sind in der Übernahme nicht vorgewählt.
  Ist das Original abgerechnet, ist das Storno eine Gutschrift. Erstattungen sind negativ.
  Aktenvermerk nicht, wenn dieselbe Akte dasselbe Netto neu bekommt.
  Alte Knoten der Art "Auslage" (Testdaten) werden nicht mehr angezeigt.
- Aktenvermerk: "Dokument" mit richtung "intern" und "text"; im Eingangskorb "Ansehen" und
  "Erledigt", in der E-Akte von Anfang an sichtbar. Von Hand über "Neu" in der E-Akte (01.01.2027).
  Er hält eine Information fest; wer etwas tun soll, bekommt einen Auftrag. Adressat ist der
  Sachbearbeiter der Akte, ein Empfängerfeld gibt es nicht. Haken "Dem Sachbearbeiter vorlegen"
  (Eingangskorb) ist an, außer er schreibt selbst. Ändern geht nach dem Speichern nicht.
- Kasse (01.01.2027): "Gezählter Bestand" ist freiwillig; ohne Eingabe ergibt er sich aus den
  Zeilen. Eine Nummer je Zahlungsfluss; aufgeteilte Buchungen heißen 12.1, 12.2, sonst 12.
- Bestandskonten (01.01.2027): Sachkonto mit "bestand" Vermögen oder Schuld (vorbelegt nach
  SKR03-Nummer), mit Anfangsbestand und Vortrag; bei Vermögen dreht die Anzeige das Vorzeichen.
  Anlagen stehen netto (Vorsteuer aus Brutto und Satz gerechnet). Keine USt auf Klasse 1 und
  Schulden. Noch keine Vorsteuer-/USt-Auswertung. Neu im Vorschlag: 0550, 0630, 2120, 4830.
- Beteiligte: das Fenster öffnet direkt, der Kontakt wird darin gesucht oder über "Neuer Kontakt …" angelegt.
- Auszugnummer entfallen (01.01.2027). Buchungen ohne Knoten "Auszug" (abgebrochenes Speichern)
  werden beim nächsten Buchen oder Berichtigen auf demselben Konto gelöscht.
- Knöpfe (01.01.2027): In Fenstern heißt speichern und schließen "Ok", "Abbrechen" schließt ohne
  Speichern; "Speichern" nur, wo nichts geschlossen wird (Aktenmodul, Einstellungsseiten).
- Kontaktseite (01.01.2027): geteilt, links ein Suchfeld (Name, Vorname, Ort, Rufnummer) mit
  Treffern bzw. den zuletzt geöffneten (je Arbeitsplatz, Datei sond/kontakte_zuletzt), rechts die
  Kontaktansicht; dieselbe Ansicht im Kontaktfenster. "Neuer Kontakt …" ohne Zwischenfenster.
- Jahresabschluss (01.01.2027): Knoten "Abschluss" je Jahr mit den Salden als Properties
  ("saldo_1200"), keine Buchungen, keine Kanten. Saldo = letzter Abschluss + Buchungen danach; nur
  Konten mit Haken "Saldo ins neue Jahr übertragen" (Bank, Kasse, Nummern unter 1700), die anderen
  zählen je Jahr neu. Seite Konten: Jahreswahl. Abschließen legt fehlende Vorjahre mit an,
  Aufheben hebt auch alle späteren auf. Im abgeschlossenen Jahr wird weder gebucht noch
  berichtigt. Geladen wird nur das Nötige: ab dem Abschluss, Journal ab "Von", Aktenkonto und
  Kostenblatt nur die Akte; Stornokanten in Paketen.
- Nur noch "Berichtigen" (01.01.2027), "Stornieren" entfällt: Die Summe darf sich ändern, ohne
  Zeilen wird ersatzlos storniert. Rückfrage bei Saldoänderung, Wegfall oder abgerechneter
  Auslage. Das ersetzt frühere Angaben zum Storno und "Summe bleibt gleich".
- Filter im Journal (01.01.2027): "Geldkonto" und "Gegenkonto" mit Haken je Konto, "Alle",
  "Keines", beim Gegenkonto Haken je Kontenklasse; sichtbar ist, was auf beiden Seiten angehakt ist.
- Kostenblatt: Schalter "Abgerechnete ausblenden" (zunächst aus).
- Bricht Buchen oder Stornieren ab, werden die Buchungsnummern zurückgegeben, sofern seither
  niemand gebucht hat.
- Ist alles aus einem Auszug storniert, ist seine Nummer wieder frei.
- Buchung hat "sb" (Kürzel, freiwillig, aus der Akte vorbelegt; steht auch im
  Kostenblatt; Spalte und Filter im Journal). Die Akte steht nur noch in der Kante, nicht als
  Property.
Offen: Beim Schließen des Client warnt nichts vor erfassten, nicht gebuchten Zeilen.
Steuerberater fragen: Gegenbuchung mit dem Datum des Originals, auch wenn die
Umsatzsteuer-Voranmeldung für den Zeitraum schon abgegeben ist?

Im Graphen:
- Rechnung: Knoten (Nummer, Datum, Netto, USt, Brutto, Datei), Kante zur Akte, angelegt bei der
  Vergabe der Nummer; wird nicht geändert, sondern storniert. Heute gibt es Rechnungen nur als
  Dateien (ODT und JSON in der Bibliothek) und den Knoten "Rechnungszaehler".
- Konten: Knoten, siehe "Kontenplan".

Schritt A gebaut (31.12.2026): die Seite zeigt Datum, Text, Honorar, Auslagen, Fremdgeld mit
Saldo, bisher nur mit den Rechnungen. Schritt B (Journal, Konten, Buchungsmaske) folgt.

Aktenkonto: Rechnungen der Akte und ihre Journalzeilen nach Datum, Spalten Honorar, Auslagen,
Fremdgeld, je Spalte ein Saldo. Rechnungen mit Minus in Honorar; negativer Saldo = uns steht
etwas zu, positiver = liegt bei uns.

Vor dem ersten echten Einsatz mit dem Steuerberater klären: GoBD samt Verfahrensdokumentation.
Offen: Hinweis/Liste zu nicht weitergeleitetem Fremdgeld (Vorschlag).

### #304 Arbeitsvorrat: Verfügungen, Stapel, Fristen (Client, zu #298)

Status: Konzept (27.12.2026); gebaut ist nur der Erledigt-Vermerk für Fristen (nicht ausprobiert):
Knopf "Erledigt" bzw. "Wieder öffnen" im Fristfenster, Vermerk erledigt_am (Zeitpunkt) und erledigt_von am Termin;
im Kalender mit Haken, gedämpft, in der Akte "erledigt am".

Stapel (01.01.2027, gebaut, gegen den Server nicht ausprobiert; ersetzt, was sonst zu Stapel,
Vorlage und "weglegen" steht):
- Kante "Stapel" Sachbearbeiter -> Akte, Eigenschaft "weggelegt". Gesperrt wird dazu nur der
  Sachbearbeiter-Knoten. Code: modules/vorrat/sond_stapel*.
- Beim Aufruf (Schreibtisch, Akte, Fenster "Akte bearbeiten") bringen fällige Wiedervorlagen und
  Fristen bis 7 Tage vor Ablauf die Akte in den eigenen Stapel. Direkt hineinlegen kann man nur
  bei sich; eine Wiedervorlage geht an die in "Vorlage an" Genannten. "Weglegen" ist ein
  Abschlussknopf im Fenster "Akte bearbeiten", nur beim Aufruf vom Stapel; das Aktenmodul bietet
  nur "In meinen Stapel".
- Weglegen ist gesperrt bei fälliger Wiedervorlage und bei Fristen, die spätestens am nächsten
  Arbeitstag ablaufen. Bei einer anderen nahen Frist bleibt die Kante mit deren Kennung; eine neue
  oder verlegte Frist bzw. die Sperrzone holt die Akte zurück.
- Die Haken "löschen"/"weglegen" im Fenster "Akte bearbeiten" und weggelegt_fuer am Termin sind
  entfallen.

Vom Nutzer:
- Importiertes erscheint im Eingang und wird von dort verfügt. "Eingang" zeigt nur Neues, das
  Laufende bekommt ein eigenes Modul.
- Verfügungen: zu den Akten; Durchschrift an jemanden; Auftrag an jemanden; Akte muss vom Anwalt
  bearbeitet werden, sobald er Zeit hat (früher "Akte vorlegen").
- Fristenprüfung (im Sekretariat) und Wiedervorlagen sind davon unabhängig.
- Auf den Stapel kann auch etwas ohne Eingang; abgelaufene Wiedervorlagen und bald ablaufende
  Fristen (etwa eine Woche vorher) gehören dazu.
- Eine erledigte Frist wird als erledigt vermerkt (am, von), nicht gelöscht.

Aufbau (27.12.2026, mit Nutzer abgestimmt):
- Arten nach dem, was passieren muss: Abheften (sofort erledigt), Auftrag (kurz, wird
  abgehakt; Durchschrift mit Knopf fürs Anschreiben), Vorlage (Stapel des Anwalts).
  "Wiedervorlage" und "Frist" kommen beim Verfügen in einen Kalenderabschnitt statt als Art,
  "Antwort" geht in der Vorlage auf; Vermerk "auf Fristen geprüft" (Name, Datum) am Dokument.
- Modell: Knoten "Aufgabe" an der Akte (art, text, fuer, faellig, stand, angelegt_am/von,
  ausgefuehrt_am/von), Kante vom Dokument nur, wenn aus einem Eingang. Alte Verfügungen
  werden nicht übernommen.
- Stapel: Ansicht ohne Kopien, je Akte einmal: offene Vorlagen, fällige Wiedervorlagen, Fristen
  bis 7 Tage vor Ablauf; geordnet nach dem frühesten Datum.
- Modul "Schreibtisch" ("Mein Stapel", "Aufträge"), zwischen "Eingang" und "Ausgang".

Bauschritte: 1 Datenschicht (gebaut: modules/vorrat/sond_aufgabe*); 2 Verfügen-Fenster
(gebaut, nicht ausprobiert: Abheften, Akte vorlegen, Auftrag, Durchschrift an Beteiligten,
Wiedervorlage/Frist, "auf Fristen geprüft" mit Name und Zeit am Dokument; Vorlage, Auftrag und
Durchschrift werden Aufgaben, die bis Schritt 3 weiter unter "Auszuführen" und in der E-Akte
erscheinen; Verschieben löscht die offenen Aufgaben wie bisher die offenen Punkte); 3 Modul
"Schreibtisch" (gebaut, nicht ausprobiert: "Stapel" je Akte mit Vorlagen, fälligen
Wiedervorlagen und Fristen bis 7 Tage vorher, Anwälte wählbar; "Aufträge" mit Aufträgen und
Durchschriften; "Auszuführen" ist entfallen, alte offene Verfügungspunkte stehen nur noch in
der E-Akte); 4 Akte (gebaut, nicht ausprobiert: "Akte vorlegen …" auf der Seite E-Akte, offene
Aufgaben ohne Eingang über der Liste; Verschieben nimmt keine Aufgaben mit, die des Eingangs
entfallen beim Neuverfügen).

Nach der Erprobung umgebaut (27.12.2026, nicht ausprobiert): "auf Fristen geprüft" (freiwillig)
und "Frist anlegen" im Import-Dialog, unter "Neu" steht sonst "Fristen ungeprüft"; Verfügen:
Akte "in den Schrank" oder "vorlegen an" mit Stichworten ohne Datum (später heißt Schrank und
Wiedervorlage), darunter beliebig viele Aufträge (Sonstiges oder Durchschrift an).

Vom Nutzer bestätigt und umgebaut (nicht ausprobiert): Vorlegen ist mit dem Verfügen geschehen;
in der E-Akte steht "vorgelegt an ...", nichts "offen". Die Akte bleibt im Stapel, bis nichts
sie mehr hält. Akten mit Frist stehen oben (nächste zuerst), dann die am längsten
liegende. Liegt eine Akte im Stapel, stehen alle ihre offenen Fristen dabei, die nächste auch in
der Überschrift. Der Knopf heißt "Vorlage erledigt" (nur der Anlass entfällt; bleibt die Akte
wegen einer Frist liegen, sagt das eine Meldung). Im Stapel zählt bei Wiedervorlage und Frist das
Ende des Termins, nicht der Beginn.

Umbau Stapel (nicht ausprobiert): Zeilen als Sätze statt Spalten; nur "Bearbeiten …" bzw.
Doppelklick (Frist und Wiedervorlage ihr Fenster, Vorlage ein eigenes mit Öffnen, Neues
Schreiben, In andere Akte, Vorlage erledigt). "Akte vorlegen …" steht in der Akte neben
"Import …" statt auf der Seite E-Akte und geht auch ohne die Sperre der Akte. "Aufträge"
ebenso als Sätze mit "Bearbeiten …". Zeilen mit Eingang tragen den blauen Pfeil der E-Akte.

Vom Stapel und Auftrag (nicht ausprobiert; ersetzt "Vorlage erledigt" und "Diktat"): Je Akte
stehen in der Überschrift "Vom Stapel" und "Auftrag …". Beide erledigen die angezeigten
Vorlagewünsche und Wiedervorlagen. Fristen bleiben offen und kommen zwei Arbeitstage (ohne
NRW-Feiertage) vor Ablauf wieder. Der Auftrag (Text, an wen, Fristen, die er wahren soll) steht
unter "Aufträge"; die Fristen sind erst mit "Erledigt" am Auftrag oder dem Haken beim Vermerken
des Versands erledigt. "Zurück in den Stapel" macht aus dem Auftrag einen Vorlagewunsch an mich.
Stapelzeile: "Vorlagewunsch V am ...: Text [Eingang 'datei']", V = wer verfügt hat.

Fristenwarnung (nicht ausprobiert): Sobald angemeldet, und an jedem neuen Tag wieder, ein
Fenster mit allen nicht erledigten Fristen, die bis heute ablaufen, für alle Anwälte, mit
"Drucken …".

Akten-Fenster (nicht ausprobiert; ersetzt "Vom Stapel"/"Auftrag" in der Überschrift): Im Stapel
ist jede Akte ein Eintrag. Ein Klick öffnet ein Fenster mit den Gründen, den Aufträgen und
"+ Wiedervorlage"; "Ok" legt die Aufträge an und nimmt die Akte vom Stapel, auch ohne Auftrag.
Seit 28.12.2026 statt "Ok": "Vom Stapel nehmen" und "Auf dem Stapel lassen" (Aufträge anlegen,
Vorlage bleibt offen).
Die Aufgabenart "Schreiben" heißt seit 28.12.2026 "Diktat": beliebig viele Schreiben ("Ergebnis"),
auch keines; "Zur Durchsicht" legt je Entwurf eine Vorlage an. Arten: Vorlage, Durchschrift,
Auftrag (Freitext), Diktat.
Durchschrift: "Auftrag …" in der E-Akte; nur von einer PDF. "Durchschrift ausführen …" im
Auftragsfenster: per E-Mail (Mailtext "E-Mail Durchschrift.txt", PDF im Anhang, gesendete Mail
ist das Dokument) oder per Post (Anschreiben anlegen, ausfertigen, mit Anlage drucken,
Rückfrage); danach Versandvermerk und Auftrag erledigt.
Halbfertig: die Liste "Aufträge" zeigt den Stand des Anschreibens; wird es versandt, egal wo,
ist der Auftrag erledigt; wird der Auftrag anders erledigt, Rückfrage, ob das unversandte
Anschreiben (Knoten und Dateien) verworfen wird (nicht ausprobiert).
"Ausgang": "Drucken …" druckt Schreiben samt Anlagen, für Post und Fax (nicht ausprobiert).
Anlagen sind Kanten "Anlage" (Dokument -> Dokument) statt der Property "anlage"; Druck und Mail
folgen ihnen. Eine eml braucht keine, ihre Anhänge stecken darin.
Seit 29.12.2026 heißt ausgefertigt: alles für den Versand fertig (gebaut, nicht ausprobiert).
"Ausfertigen" wählt die Wege: E-Mail wird verfasst und als eml unter Ausgang abgelegt, Post, Fax
und Übergabe werden gedruckt, beA ist nur die PDF; bricht etwas ab, bleibt es Entwurf. Die Wege
stehen ohne "datum" an den Kanten "An". "Ausgang": je offenem Weg eine Zeile; E-Mail "Senden"
(sofort gefragt, sonst später, automatisch vermerkt), sonst "Versand vermerken". "Weiterer Weg"
bereitet nach. "Zurücknehmen" löscht PDF und ungesendete eml. Der Text einer erzeugten eml ist
nicht mehr änderbar (zurücknehmen, neu ausfertigen).
E-Akte "Neu": "Schreiben …" oder "E-Mail …" (29.12.2026, gebaut, nicht ausprobiert): an einen
Beteiligten, Anlagen aus den PDF-Dokumenten der Akte. "Als Entwurf speichern" (eml unter
Entwürfe, per Doppelklick weiterzuschreiben, "Verwerfen" löscht) oder "Senden" (eml unter
Ausgang, sofort versandt). Offen: "Antworten" auf eingegangene E-Mails.

Ausgang straffen (29.12.2026, Zielbild Ablauf_E-Akte_Ziel.svg): ein Ausgang entsteht nur durch
"Neu", die Durchschrift ist ein vorausgefülltes "Neu".
1. "Neu" (Schreiben oder E-Mail) auch in jeder Aufgabe, außer Durchschrift (gebaut, nicht
   ausprobiert); das Ergebnis hängt an der Aufgabe.
2. Durchschrift = vorausgefülltes "Neu" (gebaut, nicht ausprobiert); "Durchschrift ausführen"
   ist weg, der Versand erledigt die Aufgabe. Per Post: Entwurf, Ausfertigen, Versand.
3. Beim Ausfertigen per E-Mail "Neue E-Mail" mit PDF; "E-Mail verfassen" fällt weg.
4. "Weiterer Weg" im Versandfenster; "Durchschrift an" legt nur eine Aufgabe an.
5. Ein Import-Fenster; Büro und Aktenmodul öffnen beide dasselbe (gebaut 29.12.2026, nicht
   ausprobiert). Im Aktenmodul sitzt "Import" in der E-Akte neben "Neu", die Akte ist dort fest. Eine Mehrfachauswahl über die Knöpfe wird ganz
   durchgenommen ("Importieren und weiter" oder "Abbrechen"). Bis zum Offline-Block (#300) geht damit kein Import ohne Server mehr.
   Jeder Import kommt in den Eingangskorb, das Häkchen "muss verfügt werden" ist weg.
   Offen für die Übernahme von Altbeständen: ein eigener Weg am Korb vorbei.

Zustellung (29.12.2026, gebaut, nicht ausprobiert): Eigenschaften zustellung (PZU/EB) und
zugestellt_am am Eingang. PZU nur per Post, Datum beim Import. EB per Post, Fax, beA oder
persönlich; Datum offen, bis beim Import, beim Verfügen oder in der E-Akte ("Zustelldatum …")
eingetragen (Anwalt oder auf dessen Anweisung Sekretariat). Beim Verfügen Auftrag "EB abgeben";
neue Fristen werden mit dem Zustelltag vorbelegt. Offen: falsches Datum korrigieren.

Spaltenköpfe in E-Akte und E-Mail-Liste; der Posteingangsordner zeigt Verstecktes nicht mehr
(29.12.2026, nicht ausprobiert).

Seite "Aufträge" in der Akte (29.12.2026, gebaut, nicht ausprobiert): alle Aufträge der Akte mit
und ohne Dokument, offene zuerst, "auch erledigte"; Doppelklick wie unter "Büro"; "Neuer Auftrag"
ohne Dokument. Der Text über der E-Akte-Liste ist dafür weg. Offen: eine Vorlage lässt sich dort
nur ansehen, erledigt wird sie weiter über den Stapel.

Frist und Auftrag (29.12.2026, gebaut, nicht ausprobiert): im Auftragsfenster öffnet ein Klick auf
die Frist deren Fenster; "Erledigt" und "Löschen" nennen die offenen Aufträge, die daran hängen
(die bleiben offen, ohne Frist).

Zuletzt verwendete Akte (29.12.2026, nicht ausprobiert): Import, Verfügen, Akte im Stapel und
Auftragsfenster merken die Nummer; das Aktenmodul schlägt sie beim Anzeigen vor, wenn dort keine
Akte offen ist.

Gemeinsames Fenster "Akte bearbeiten" (29.12.2026, gebaut, nicht ausprobiert;
vorrat/sond_bearbeiten_fenster.c): Anlass je nach Einstieg, Fristen und Wiedervorlagen (sofort
gespeichert), Aufträge samt "Vorlage" und "wahrt". Einstiege: Verfügen, Stapel, "Auftrag …" in der
E-Akte, "Neuer Auftrag". Das Auftrags- und das Vorlegen-Fenster sind weg. Das
Fenster zum Ausführen eines Auftrags ist unverändert. Geht es um ein Dokument (Verfügen, "Auftrag …"),
stehen Herkunft, Dateien, Fristenvermerk und Zustellung oben, bei beiden gleich. Liegt die Akte vor, zeigt das Fenster bei
jedem Einstieg "Warum liegt sie auf dem Stapel?" mit "Vom Stapel nehmen" und "Auf dem Stapel lassen"
(Ermittlung wie auf der Stapel-Seite, außerhalb von ihr mit den vorgegebenen Häkchen).

Fenster zum Erledigen eines Auftrags (29.12.2026, gebaut, nicht ausprobiert): Aktenzeile und
Dokument wie in "Akte bearbeiten", Empfänger und Text änderbar ("Speichern"; "Schließen"
verwirft), Fristen, Arbeitsknöpfe; unten "Erledigt" (nennt die Fristen, die mit erledigt werden),
"Auftrag löschen", "Speichern", "Schließen". Offen: Vorlage ohne
"Erledigt" (über den Stapel).

In "Akte bearbeiten" steht bei einem Dokument "Aufträge zu diesem Dokument" (die offenen, Klick
öffnet das Erledigungsfenster); eine Frist mit auslösendem Dokument nennt es: "(zu ...)".

Schreibtisch und Bearbeiten-Fenster zeigen nur, was die Akte herbringt (30.12.2026,
gebaut, nicht ausprobiert): ferne und weggelegte Fristen nicht mehr.

Vereinfachung (gebaut 30.12.2026, am Bildschirm noch nicht geprüft; ersetzt, was oben zu den Auftragsarten,
zur Durchschrift als Auftrag und zur Vorlage steht):
- Nur eine Art Auftrag: Empfänger, Text, wahlweise Tondatei, Dokument, zu wahrende Fristen;
  "Erledigt".
- Vorlage ist eine Wiedervorlage mit Datum heute ("die Akte soll bei X liegen"), auch bei
  "Zur Durchsicht" (mit dem Entwurf als Anlass). Dafür: Wiedervorlage heute zulassen; auf dem
  Schreibtisch richtet sie sich nach "Vorlage an", nicht nach dem Sachbearbeiter der Akte.
- Durchschrift ist eine Handlung am Dokument (Knopf "Durchschrift …" in E-Akte und
  "Eingang/Dokument bearbeiten": an wen, E-Mail oder Post; beim Verfügen ein Haken "danach
  Durchschrift an Mandant"; im Versandfenster "danach Durchschrift"). E-Mail sofort, Post: Anschreiben ausgefertigt, Versand über Büro "Ausgang". Beim Postweg druckt das Sekretariat aus dem
  "Ausgang" ("Drucken …", dann "Versand vermerken …").
- Beim Versand ist der Auftrag angehakt, aus dem das Schreiben entstand; beim direkten Senden
  einer E-Mail wird danach gefragt. Unter "Stand" steht, wie weit das Schreiben ist.
- Die Wiedervorlage ist heute zulässig und dafür vorbelegt.

Verfügung (31.12.2026, gebaut, nicht ausprobiert; ersetzt, was unten zu Dokument und Auftrag
steht):
- Eingangskorb "Verfügen …" öffnet das Fenster "Verfügung": Dokument, Fristen (samt "zu diesem
  Dokument"), "Durchschrift an" (Beteiligter, E-Mail oder Post), "Akte mit Eingang vorlegen an",
  Aufträge. Nichts gewählt heißt abheften.
- Zwischen Auftrag und Dokument gibt es keine Verbindung mehr; der Name des Eingangs steht als
  änderbarer Text in Auftrag und Vorlagegrund. "Auftrag …" in der E-Akte ist weg.
- Die E-Akte zeigt Unverfügtes nicht, nur "N Eingänge noch im Eingangskorb". Nach dem Import aus
  der E-Akte öffnet sich die Verfügung (bei mehreren nach dem letzten, nacheinander).

Vereinfacht (31.12.2026, gebaut, nicht ausprobiert; ersetzt, was oben und unten dazu steht):
- Wiedervorlagen haben keine Verbindung zu Dokumenten; nur Fristen. Damit auf dem Stapel kein
  "Öffnen"/"In andere Akte …" mehr; "Zur Durchsicht" nennt den Entwurf im Grundtext.
- Die E-Akte hat keine Spalte "Offen" mehr und lädt keine Fristen ("EB offen" steht rot unter
  "Art"). Das Dokument einer Frist sieht man im Fristfenster unter "Ausgelöst durch" und in
  der Akte unter "Termine" ("· zu …", Knopf "Dokument öffnen").
- Das Aktenmodul zeigt "Akte liegt auf dem Stapel", mehr nicht.
- Kein Import mehr aus der Akte, nur über Büro; damit auch kein automatisches "Verfügung".

Postausgang und Aufträge (31.12.2026, gebaut, nicht ausprobiert; ersetzt, was dazu sonst steht):
- Büro "Postausgang" zeigt jedes Schreiben ab dem Entwurf (Stand, "Ausfertigen …", "Versand …"),
  darunter das Postausgangsbuch.
- Aufträge haben keine Verbindung zu Schreiben: kein "Neu", keine Entwurfsliste, kein "Zur
  Durchsicht"; beim Versenden und Senden wird nach keinem Auftrag gefragt. Erledigt ist ein
  Auftrag nur mit "Erledigt".

Versandvermerk (31.12.2026, gebaut, nicht ausprobiert): Die Vorlagen haben {{vermerk}} über
der Anschrift; "Ausfertigen" füllt ihn aus den angehakten Wegen (reine Post: leer). Ohne das Feld
(eigene oder früher angelegte Vorlagen) bleibt der Vermerk in der Anschrift, und das Fenster warnt,
wenn die Haken davon abweichen. Diese Vorlagen noch um {{vermerk}} ergänzen.

Übersendungsmail (31.12.2026, gebaut, nicht ausprobiert): Wird die E-Mail eines Schreibens
gesendet, bekommt sie einen eigenen Eintrag der E-Akte (Feld "begleitmail", nicht im
Postausgangsbuch); beim Schreiben bleiben PDF und Entwurf. .eml öffnet sich im eigenen Betrachter.

Ausfertigen und Versand (31.12.2026, gebaut, nicht ausprobiert): "Ausfertigen" erzeugt nur die
PDF und öffnet das Versandfenster. Dort "Drucken …" (Post, Fax, Übergabe) und "E-Mail schreiben …"
(Senden vermerkt). Statt "Weiterer Weg" heißt es in der E-Akte bei Versandtem "Erneut versenden …".

beA (31.12.2026, gebaut, nicht ausprobiert): Versandfenster "Dateien bereitstellen" (PDF und
Anlagen nach %TEMP%\\sond-beA\\<Name>) und "Eingangsbestätigung …" (je beA-Empfänger, Feld
"bestaetigung" an der Kante "An"). Fehlt sie, zeigt die E-Akte "Bestätigung fehlt"; dort auch
nachtragen. Der Postausgang führt je Empfänger eine Zeile "Bestätigung fehlt".

Anlagen (31.12.2026, gebaut, nicht ausprobiert): Auswahl im Fenster "Ausfertigen" aus den
Dokumenten der Akte mit PDF. Offen: Bezeichnung "K 1", "K 2" (Stempel auf der PDF, Dateiname).

Briefbogen und Direktdruck (31.12.2026, gebaut, nicht am Drucker ausprobiert): Liegt
Vorlagen/Briefbogen.pdf vor, erzeugt "Ausfertigen" "x.pdf" (mit Briefkopf auf Seite 1) und
"x (ohne Briefkopf).pdf". "Drucken" druckt ohne Dialog, einseitig; bei Post/Übergabe die Fassung
ohne Briefkopf mit Seite 1 aus dem Briefbogen-Behälter. Einstellungen je Arbeitsplatz:
%LOCALAPPDATA%\\sond\\drucken.conf.

Auftragsfenster unten "Speichern" (speichert und schließt) und "Abbrechen" (verwirft); auch
"E-Mail-Entwurf öffnen" speichert vorher (30.12.2026, gebaut, nicht ausprobiert).

Büro "Aufträge" in Spalten (30.12.2026, gebaut, nicht ausprobiert): vorn "Erteilt", danach
geordnet (ältester oben, Fälliges rot); "Erledigte anzeigen" nimmt die der letzten 30 Tage dazu.

"Zurück in den Stapel" ist weg (30.12.2026): Ein Auftrag wird nicht zurück- oder weitergegeben;
fehlt dem Empfänger etwas, muss er sich melden.

Frist -> Dokument ("Anlass") bleibt (30.12.2026, gebaut, nicht ausprobiert): Das Fenster heißt
"Eingang bearbeiten" bzw. "Dokument bearbeiten", ohne Dokument "Akte bearbeiten". Mit Dokument je
Frist/Wiedervorlage der Haken "zu diesem Dokument" (sofort gespeichert, höchstens ein Dokument).
Im Fristfenster "Ausgelöst durch" mit "Öffnen" und "Entfernen" (wirkt beim Speichern).

"Auftrag …" in der E-Akte zu einem noch nicht verfügten Eingang öffnet dasselbe Fenster wie der
Eingangskorb, mit "Verfügen" (30.12.2026, vorher blieb er "zu verfügen").

"Akte vorlegen" ist weg (29.12.2026): Vorlegen ist ein Auftrag, "Neuer Auftrag …" geht dafür auch
ohne Sperre der Akte.

Keine Sammelknöpfe mehr bei vorliegender Akte (30.12.2026, gebaut, nicht ausprobiert): unter "Warum
liegt sie auf dem Stapel?" je Zeile ein Haken, der beim Speichern wirkt. Unten nur "Speichern" bzw.
"Verfügen" und "Abbrechen". Eine Wiedervorlage hat keinen Erledigt-Vermerk, sie besteht oder nicht:
"löschen", angehakt bei denen, die beim Öffnen fällig sind (mit der Vorlage erfüllt), nicht bei im
Fenster neu angelegten. Vortragen heißt neues Datum. Nahe Frist: "weglegen", nie vorausgewählt,
ausgegraut ab zwei Arbeitstage vor Ablauf.

Register der Akte (29.12.2026, gebaut, nicht ausprobiert): über der Liste, was Neues anlegt,
darunter "Markiert:" mit dem, was die markierte Zeile betrifft (Beteiligte, Termine, E-Akte,
Aufträge; "Bearbeiten …" bei Termine und Aufträge neu).

E-Mail-Liste (29.12.2026, nicht ausprobiert): zeigt die Eingangszeit des Postfachs
(INTERNALDATE), neueste oben. "Ansehen" zeigt Mails im eigenen Renderer statt im Programm aus
Windows; unter den Kopfzeilen stehen die Namen der Anhänge (auch in zond;
öffnen kann man sie dort nicht).

Festlegungen (29.12.2026, mit Nutzer, noch nicht gebaut):
- Jeder Auftrag gehört zu einer Akte und hat höchstens ein Dokument; bei der Durchschrift ist es
  Pflicht.
- Umzug: Eingänge immer (nach versandter Durchschrift mit Warnung), eigene Entwürfe auch,
  Versandtes nicht; ausgefertigt erst nach "Zurücknehmen" (Annahme). Das Umzugsfenster zeigt
  Fristen, WVs und Aufträge mit Häkchen; nichts wird stillschweigend aufgehoben (heute: offene
  Aufgaben ja). Entwürfe: Text bleibt (Hinweis), ein in der neuen Akte nicht beteiligter
  Empfänger wird entfernt.
Auftragsarten: Schreiben (Tondatei, Stichwort, wahrt Fristen), Durchschrift (nur mit Eingang: welcher, an wen),
Sonstiges; dieselbe Maske beim Verfügen. Tondateien werden in die Library nach "Diktate" kopiert
und bleiben dort; der Ordner, aus dem gewählt wurde, wird je Arbeitsplatz gemerkt.

Noch offen:
- E-Mail der Fristenliste vom Server (nicht entschieden); wer den Client nicht öffnet, wird
  nicht gewarnt.
- Eine Wiedervorlage merkt sich keinen Eingang (vorgeschlagen, nicht entschieden).

Heute: Fristen und Wiedervorlagen sind Knoten "Termin" (typ, beginn, ende, grund, ausloeser, sb)
an der Akte, "Löschen" erledigt sie; Verfügungen hängen am Dokument.

Vereinheitlichtes Modell (27.12.2026, nicht ausprobiert; ersetzt die Knoten "Verfuegung"):
- Alles Zutuende ist eine Aufgabe, am Dokument steht nur, dass verfügt wurde. "ergebnis" ist
  entfallen (28.12.2026): "in den Schrank" ist keine Eigenschaft des Schriftstücks.
- Verbindungen: Aufgabe bzw. Termin "Anlass" -> Dokument; Aufgabe "wahrt" -> Frist, "Folge" ->
  Nachfolgerin, "Ergebnis" -> entstandenes Schreiben.
- Nichts wird gelöscht: Stand "weitergegeben", "zurückgegeben", "aufgehoben". Beim Verschieben
  werden offene Aufgaben aufgehoben, offene Fristen und Wiedervorlagen ziehen mit.
- Schreiben-Auftrag: "Neues Schreiben …" vermerkt das Ergebnis, "Zur Durchsicht" legt die Akte mit
  dem Entwurf auf den Stapel des Auftraggebers.
- Alte Verfügungen aus Versuchen werden nicht mehr angezeigt.
- Offen: beim Import mit mehreren Eingängen wird eine dort angelegte Frist mit keinem verknüpft;
  für die Antwort auf eine Durchsicht (freigeben, mit Anmerkung zurück) gibt es keine eigenen
  Knöpfe.

Verfügen-Fenster, Termine (28.12.2026, nicht ausprobiert): Liste der offenen Fristen und
Wiedervorlagen der Akte; beliebig viele neue, die erst mit "Verfügen" gespeichert werden.
"Ändern …" an gespeicherten wirkt sofort.

Posteingang (28.12.2026, nicht ausprobiert): obere Hälfte des Moduls "Eingang". Je Datei oder
Ordner des Posteingangsordners (je Arbeitsplatz) und je hinzugefügter Quelle eine Zeile = ein
Eingang mit eigener Akte; ZIP (beA) und .eml bleiben, wie sie sind. Aus dem Ordner Importiertes
wandert nach "importiert". Der Import aus der Akte bleibt (auch ohne Verbindung). Offen:
Vorschläge für Akte und Absender aus .eml und beA-ZIP (dafür Beispielexport nötig),
Empfangsbekenntnis, mehrere Dateien zu einem Eingang zusammenfassen.

Umbau (28.12.2026, nicht ausprobiert): Seiten Dateien, E-Mail, Eingangskorb. Die Listen zeigen
nur die Eingänge, Doppelklick öffnet das Eingangsfenster; "Importieren und weiter" schlägt die
gewählte Akte für den nächsten vor. Das Postfach liest der Client selbst (IMAP, TLS 993), Zugang samt Passwort in [imap] der
SondClient.conf jedes Arbeitsplatzes (host, user, password, port, trash).
Importiert -> Papierkorb, Ausblenden
je Arbeitsplatz. Aktenvorschlag beim Öffnen: Aktenzeichen im Betreff, sonst Absenderadresse.
Offen: beA als weitere Seite (ZIP-Beispiel nötig), Empfangsbekenntnis.

Modul "Büro" (28.12.2026, nicht ausprobiert): Register Import (Dateien oben, E-Mail unten),
Eingangskorb, Schreibtisch, Aufträge, Ausgang; das zuletzt benutzte Register wird je Arbeitsplatz gemerkt.

Von anderswo (28.12.2026, nicht ausprobiert): "Dateien/Ordner importieren …" öffnet gleich das
Eingangsfenster. "Importieren und weiter" gibt es dort wie in den Listen, solange noch Eingänge
übrig sind.
Den Posteingangsordner legt man in der Verwaltung, Register "Arbeitsplatz", fest.

### #305 Player für Diktate (DSS/DS2) (Client, zu #304)

Status: zurückgestellt (27.12.2026), nichts gebaut oder ausprobiert. Bisher öffnet "Diktat
abspielen" die Datei mit dem in Windows eingestellten Programm.

- Dekoder: FFmpeg hat DS2 am 21.12.2026 übernommen (Pull Request 25881; QP und verschlüsselte
  Dateien genannt, SP unklar), vermutlich noch in keiner fertigen Version. Alternative:
  github.com/hirparak/dss-codec (MIT, Rust, Kommandozeile, wandelt nach WAV, nicht geprüft).
- Player: eigenes Fenster mit Start/Pause per Taste, Rücksprung beim Weiterlaufen,
  Geschwindigkeit, ggf. Fußschalter.
- Zuerst: eine harmlose Testaufnahme vom eigenen Gerät dekodieren.

## Zurückgestellt

### #202 Dateisuche: Filter nach Endung, Größe, Datum

Status: zurückgestellt

```text
 #202 Dateisuche: Filter nach Dateiendung, Größe, Datum (zurückgestellt,
 bei Bedarf als weiteres Feld in SondTVFMSearchOpts).
```

### #220 Index löschen im UI-Thread

Status: bewußt so belassen

Reste aus dem Review (Erledigtes: HISTORY.md, Stichpunkte "Index-Review #206-#219") von sond_index.c, sond_process_file.c, sond_text_extract.c,
sond_ocr.c, zond_indexsuche.c, headerbar.c (Index), zond_treeview.c (Auswahl).


```text
 #220 Index löschen läuft im UI-Thread (headerbar.c, zond_index_loeschen_...):
 bewußt so belassen. Gemessen auf einer Kopie des größten Index (23 MB, 15.519
 Chunks, 30 Dateien): 30 Dateien 1,3 s (rund 43 ms je Datei), ganzer Index
 0,9 s; hochgerechnet etwa 40 s Stillstand bei 1000 Dateien mit ähnlich vielen
 Chunks. Ohne Abbrechen-Button. Wird das im Betrieb zu langsam: Löschen in
 einen Thread mit Info-Fenster und Abbrechen (wie beim Indizieren) legen; der
 Thread benutzt index_ctx->db, das Indizieren ist währenddessen gesperrt.
 Bis dahin zeigt die Oberfläche beim Löschen einen Wartecursor (wait_cursor_set(), misc.c).
```

### #234 sond_open() unter Nicht-Windows

Status: zurückgestellt (erst nötig, wenn zond unter Linux oder macOS laufen soll)

```text
 #234 sond_open() (sond_file_helper.c) unter Nicht-Windows (niedrig):
 Zweig ruft xdg-open per g_spawn_async auf. Lücken: open_with wird
 ignoriert (Windows: "openas"); kein macOS ("open" statt xdg-open); Fehler
 von xdg-open selbst (keine passende Anwendung) werden nicht gemeldet.
 Vorschlag: g_app_info_launch_default_for_uri() mit g_filename_to_uri(),
 "Öffnen mit" über einen GtkAppChooserDialog (GUI-Code, nicht in
 sond_file_helper.c). Die Endung der Temp-Dateien auf allen Systemen und
 das Aufräumen sind erledigt (HISTORY.md, Stichpunkt "Temp-Dateien (#242)").
```

### #236 Atomarität store/work: Index-Verbindung in mehreren Threads

Status: zurückgestellt (erst nötig, wenn ein UI-Schreibzugriff auf den Index während einer Indizierung möglich wird)

```text
 Phase 1, der Fehlerzweig beim fehlgeschlagenen Commit, die Einbindung der
 Index-DB in die Dual-Write-Transaktion und deren Fehlertests sind erledigt
 (HISTORY.md, Stichpunkt "Atomarität store/work/Index (#236)"). Zurückgestellt bleibt:

 Dieselbe Index-Verbindung in mehreren Threads (geringes Risiko).
    wctx (mit index_ctx, eine feste Connection) geht an den Indexier-Thread
    (headerbar.c, zond_index_lauf(): td->wctx = zond->wctx). Von den Feldern teilt er
    sich mit der UI nur index_ctx; cancel, log_func_data und ocr_mode setzt die UI
    nur vor dem Start bzw. über den Abbrechen-Button, locked liest sie erst nach dem
    Ende des Threads. UI-Schreibzugriffe mit offener Transaktion auf index_ctx->db
    (rohes BEGIN/COMMIT/ROLLBACK) gibt es nur noch in headerbar.c (Index löschen).
    Sie sind nutzergesteuert und während der Indizierung nicht erreichbar, weil das
    Info-Fenster modal ist (misc.c, info_window_open()). Übrig bleiben lesende Zugriffe
    ohne Nutzereingabe: Badge-Status beim Aktualisieren der Bäume (Root-Monitor-Timer,
    sond_treeviewfm.c) und die semantische Suche im Chat-Thread (zond_chat.c,
    benutzt index_ctx ebenfalls in einem eigenen Thread). Der SeaDrive-Watcher
    (sond_seadrive.c) greift nicht auf den Index zu. Lesezugriffe stören die
    offene Transaktion nicht (SQLite serialisiert pro Connection; nicht geprüft:
    sqlite3_threadsafe() der eingesetzten Bibliothek). Wäre nur dann zu lösen, wenn
    ein UI-Schreibzugriff während eines Laufs möglich wird (z.B. nicht modaler
    Indexlauf): Mutex um die Index-Transaktionen.
```

### #238 Fortschrittsanzeige beim Aufklappen in BAUM_FS

Status: zurückgestellt (Wartecursor erledigt)

Aus "Performance ZIP-Anbinden: verbleibende Silent-Freeze-Lücke" (HISTORY.md, Stichpunkt "ZIP anbinden mit mehreren tausend Einträgen", 15.-16.09.2026).


```text
 Wartecursor beim Aufklappen: umgesetzt und getestet (sond_treeviewfm_row_
 expanded(), wait_cursor_set_quick() ohne Ereignis-Pumpen, Zähler gegen
 verschachteltes Aufklappen). Handler, die ein Item aus dem Baum holen,
 prüfen jetzt auf NULL (Dummy-Zeile). Offen: echter Fortschrittsanzeiger
 (z.B. sich füllender Kreis, Abbrechen) über SondTVFMProgress (vorbereitet,
 an dieser Stelle nicht verdrahtet). Beim Pumpen noch zu klären: Zuklappen
 oder Schließen der gerade ladenden Zeile abfangen.
```

### #239 Löschen in BAUM_INHALT: verbleibende Kosten

Status: nicht behoben, vorerst akzeptiert

Aus "Performance Löschen (BAUM_INHALT)" (HISTORY.md, Stichpunkt "Transaktions-Batching beim Löschen", 16.09.2026).


```text
 - Tatsächliche verbleibende Kosten (Fund, NOCH NICHT behoben - Nutzer:
   "erstmal ja" heißt vorerst akzeptiert, nur dokumentiert):
   1. Pro gelöschtem Knoten laufen weiterhin mehrere einzelne DB-
      Lesequeries (s.o.: get_node/_get_baum_auswertung_copy/
      _is_file_part_copied/_get_baum_inhalt_file_from_file_part) - kein
      fsync mehr, aber die Statement-Ausführungen selbst kosten bei
      mehreren hundert Knoten × 5-6 Abfragen spürbar Zeit.
   2. Wahrscheinlich der größere Anteil: zond_tree_store_remove_node()
      (zond_tree_store.c) berechnet für JEDEN einzeln entfernten Knoten
      per zond_tree_store_get_path() dessen GtkTreePath (rekursiver
      Parent-Walk mit linearem Geschwister-Scan je Ebene) und feuert
      danach gtk_tree_model_row_deleted() - das an BAUM_INHALT hängende,
      sichtbare GtkTreeView verarbeitet dieses Signal SOFORT (Neu-
      berechnung sichtbarer Zeilen, Redraw) - einmal PRO Knoten statt
      gebündelt. Standard-GTK-Architektur (kein Bug), aber bei hunderten
      Einzel-Löschungen am sichtbaren Baum ein bekannter Performance-
      Fallstrick.

 - Möglicher weiterer Fix (vorgeschlagen, NICHT umgesetzt): Model
   während der Lösch-Schleife in zond_treeview_action_loeschen() kurz
   vom GtkTreeView abkoppeln (gtk_tree_view_set_model(view, NULL)) und
   danach wieder anhängen. row-deleted-Signale feuern weiterhin (Modell
   bleibt für andere Beobachter korrekt), aber ohne angehängten View
   verarbeitet GTK sie nicht einzeln - beim Wiederanhängen baut GTK die
   sichtbaren Zeilen einmalig neu auf statt hunderte Male inkrementell.
```

### #240 Viewer: Cache für gerenderte Seiten

Status: zurückgestellt (nicht besonders wichtig)

```text
 Bei großen PDFs bleibt vieles je Seite im Speicher, solange der Viewer
 offen ist: das gerenderte Pixbuf (pixbuf_page wird nur beim Zoomwechsel
 freigegeben, viewer_ui.c; A4 bei 100 % ca. 3-4 MB, bei 150 % gut 8 MB),
 das Thumbnail (pixbuf_thumb), die display_list (bei Scans mit dem Bild,
 mehrere MB), die geladene page und die stext_page (ca. 72 Byte je Zeichen,
 200-450 KB je Textseite). Idee: Cache, der nur die zuletzt gesehenen
 Seiten hält (letzte N oder Speichergrenze) und ältere freigibt; die
 stext_page aus der Textsuche (#235) wird dort mitbehandelt. Zu beachten:
 Render-Threads, thread-Bits in ViewerPageNew/PdfDocumentPage, erneutes
 Laden bei Bedarf, Annotationen/Highlights. Vorher an einer großen Akte
 messen.
```

### #241 Textsuche im Viewer: Silbentrennung über die Seitengrenze

Status: zurückgestellt

```text
 Ein getrenntes Wort am Seitenende ("Ver-" / "trag" auf der Folgeseite)
 wird nicht als ein Treffer gefunden (aus #235). Ursache: MuPDF setzt
 FZ_STEXT_LINE_FLAGS_JOINED nur bei einer Folgezeile auf derselben Seite
 (stext-device.c); beim Flachklopfen bleiben Strich und Zeilenumbruch
 am Seitenende stehen. Weicher Trennstrich (U+00AD) ginge ohnehin.

 Plan (ca. 3-4 Stunden):
 1. Endet die letzte Textzeile der Seite N auf einen Bindestrich und beginnt
    Seite N+1 mit einem Kleinbuchstaben, auf der Zeile JOINED setzen.
 2. Grenzsuche: iterative MuPDF-Suche (fz_new_search, fz_feed_search,
    fz_search_forwards) mit den Seiten N und N+1; nur Treffer mit Quads
    beider Seiten (fz_match_quad.seq) übernehmen. Vorprüfung auf den
    Bindestrich am Seitenende, damit Seite N+1 nur dann geladen wird.
 3. TextHit (viewer.h) um ein zweites Segment (first2/n2) für die Quads auf
    Seite N+1 erweitern; Grenztreffer gehört zur Seite N.
 4. viewer_anzeigen_text_occ(): Segment 2 mit page_act + 1 in
    pv->highlight.page[] eintragen; Crop der Seite N+1 beachten.
 5. Testdatei mit getrennten Wörtern am Seitenende (auch "E-" / "Mail",
    Gedankenstrich, weicher Trennstrich).

 Nicht abgedeckt: echte Bindestriche über die Seitengrenze ("E-Mail" mit
 Umbruch nach "E-"), da KEEP_HYPHENS am Blockende ein Zeilenende setzt.
 viewer_highlight_at_char_pos bleibt unverändert (Index-Texte sind je
 Seite getrennt).
```

### #245 Containerprüfung in der Konsistenzprüfung (Rest von #231)

Status: zurückgestellt (Idee, aufwendig)

```text
 Die Prüfung auf fehlende Dateien (#231, Regel E4) prüft nur den Pfad der obersten
 Datei. Einträge innerhalb von Containern (ZIP-Dateien, E-Mails, PDF-Anhänge)
 werden nicht geprüft: ob ein Eintrag "x.zip//a.pdf" im Container noch vorhanden ist,
 zeigt erst das Öffnen des Containers.
 Vorschlag (Nutzer): zusätzliches Häkchen "Container prüfen", sichtbar, wenn die
 Dateiprüfung gewählt ist, mit Unterwahl "gesperrte öffnen".
 Aufwand/Fragen: Container müssen geöffnet werden, bei SeaDrive vorher laden (Hydrierung,
 Fortschritt und Abbruch wie bei E4); gesperrte ZIP/PDF brauchen das Passwort-Konzept
 (bisher nur die Anzeige gebaut); zuerst klären, ob die Index-DB (container_entrycount,
 pdf_embedded) das Öffnen erspart. Befunde: fehlender Eintrag im vorhandenen Container;
 Aktionen wie bei E4 (Löschen, wenn nichts darauf verweist).
```

### #247 Einfügen von Teilen in eine E-Mail (BAUM_FS)

Status: zurückgestellt (nicht implementiert)

```text
 Einfügen (Kopieren oder Verschieben, auch Umsortieren innerhalb derselben
 E-Mail) in eine E-Mail scheitert in sond_file_part_insert() (sond_fileparts.c)
 mit "Einfügen in E-Mail noch nicht unterstützt". Es gibt keine Datenschäden:
 beim Kopieren bricht paste_clipboard_foreach vor der Baumänderung ab, beim
 Ausschneiden rollt zond_treeviewfm_after(FALSE) zurück.
 Bereits vorbereitet, aber heute nie erreicht: Platzhalter "alpha" und Renummerierung
 der Mimepart-Indizes (zond_treeviewfm_before_move(), gmessage_index_renumber(),
 dbase_zond_update_gmessage_index()), Nachführen der Geschwister-Pfade in
 sond_treeviewfm_paste_clipboard_foreach(). Alles ungetestet.
 Umgesetzt sind: Löschen eines Mimeparts (sond_file_part_gmessage_mod_part()),
 Umbenennen (nur Anzeigename). Nicht umgesetzt: Löschen eines ganzen
 Multipart-Verzeichnisses, Kopieren des Message-Eintrags.
 Zu tun: Einfügen in sond_file_part_insert() für GMESSAGE (MIME-Baum ändern,
 Mail zurückschreiben, Index-DB und DB-Pfade nachführen), danach die
 vorbereiteten Teile testen.
```

### #251 g_chdir(root) in sond_treeviewfm_set_root() entbehrlich machen

Status: zurückgestellt (Prüfauftrag)

```text
 sond_treeviewfm_set_root() setzt das Arbeitsverzeichnis des Prozesses auf die
 Projektwurzel (g_chdir). Damit "funktionierten" projektrelative Pfade, die ohne
 vorangestellte Wurzel an Betriebssystem-Funktionen gingen. Die GTK4-Fassung
 (src/gtk4/sond_treeviewfm.c) setzt es bewusst nicht (prozessweit, nicht
 threadsicher, mehrere Bäume/Projekte nebeneinander nicht möglich); die Item-Schicht
 (sond_tvfm_item.c: Verzeichnis anlegen, Verzeichnis umbenennen) und
 sond_file_part_rename() arbeiten dafür inzwischen mit absoluten Pfaden.

 Zu klären, bevor das g_chdir in der GTK3-Fassung entfallen kann:
 1. Alle Zond-Dateien auf OS-Aufrufe (g_stat, sond_fopen, g_rename, ...) mit
    projektrelativen Pfaden ohne Wurzel/path_root durchsehen (zond_treeviewfm.c,
    Export, Import, Verwendung; zond_convert.c hat ein eigenes g_chdir(project_dir)).
 2. Dateidialoge: misc.c nennt das Arbeitsverzeichnis als Ursache falscher
    Startverzeichnisse (start_path wird schon übergeben); prüfen, ob etwas darauf baut.
 3. Testfassung ohne g_chdir: Dateibaum, Anbinden, Export, Import, Viewer, Indizieren
    durchgehen. Nutzen: Long-Path-Schutz auch für bisher relative Pfade.
 Nicht eilig; Entfernen nur nach der Prüfung.
```

### #252 GTK4-Dateibaum: noch fehlende Funktionen

Status: zurückgestellt (alles gebaut; Punkt 4 noch ungetestet)

```text
 Der GTK4-Dateibaum (src/gtk4/sond_treeviewfm.c) kann Wurzel setzen, Anzeige mit
 Overlays (Offline, Ordnerstatus, Index), Neues Verzeichnis, Umbenennen, Löschen,
 Öffnen, Kopieren, Ausschneiden, Einfügen, Drag-and-drop, Pinnen, SeaDrive-Watcher
 und Root-Monitor. Es fehlt gegenüber der GTK3-Fassung:
 1. Dateisuche: Kern GTK-frei (tvfm/sond_tvfm_search.c, GTK3 getestet). GTK4:
    sond_treeviewfm_search.c (Dialog, Ergebnisfenster, Treffer im Baum zeigen) und
    sond_busy_dialog.c (Fortschritt mit Abbrechen); getestet. Aufklappen eines nicht
    geladenen Containers lädt jetzt über den eigenen Ladedialog (sond_treeviewfm_lazy.c).
 2. Container (ZIP, PDF, E-Mail) als Quelle und Ziel: Öffnen von Containereinträgen samt
    Entsperren vorab ist da (Stufe 1, getestet). Kopieren, Verschieben und Einfügen mit
    Containern (Quellen und Ziele ZIP/PDF, Passwort-Vorprüfung tvfm/sond_tvfm_preflight.c,
    Einfügen am Ort der Zielzeile, PDF ohne Anhänge wird Container, letzter Anhang entfernt
    macht die PDF wieder zum Blatt, Mimeparts rücken nach) ist da (Stufe 3, getestet).
    E-Mail als Ziel bleibt gesperrt, s. #247.
 3. "Dauerhaft entsperren" (Passwortschutz von ZIP/PDF entfernen): der Kern ist jetzt
    GTK-frei (tvfm/sond_tvfm_unlock.c) und im Client eingebunden (Menü im Dokumentenfenster,
    Passwortdialog sond_client/sond_password_dialog.c, Nachlauf nach dem Index-Job).
    Menüpunkt im GTK4-Baum selbst (gtk4/sond_treeviewfm_unlock.c, auch für Einträge in
    Containern; Schreibprüfung über sond_treeviewfm_set_write_check, Vfunc file_part_busy)
    getestet; das Dokumentenfenster nutzt ihn statt eines eigenen Menüpunkts.
 4. Gleichwertigkeit der Basis mit der GTK3-Fassung (gebaut, ungetestet): Vfunc get_eingang
    (Spalte "Eingang" nur, wenn eine Unterklasse es setzt; sortierbar, ohne Angabe gilt die
    Änderungszeit) und sond_treeviewfm_eingang_refresh(); sond_treeviewfm_filepart_visible()
    (mit/ohne Aufklappen); sond_treeviewfm_search() ohne Dialog; Wartecursor beim Lesen der
    Kinder von Containern (ohne Pumpen, ob die Sanduhr erscheint, hängt vom Fenstersystem ab);
    Hooks text_from_section, deter_background (Hervorhebung per CSS-Klasse "sond-hit") und
    text_edited (Umbenennen, Standard fm_default_text_edited). Nicht übernommen: klassenweite
    Zwischenablage über mehrere Bäume (GTK4: nur dieselbe Ansicht); öffentliche Hilfen
    item_fs_path/file_part_indexable (sond_tvfm_item_fs_path ist in tvfm/ öffentlich). Den Inhalt
    (Zettel, Cache, Menü Eingang, Abschnitte) liefert eine Unterklasse, s. #259.
 5. Öffnen einer nicht geladenen SeaDrive-Datei mit Fortschrittsdialog und Abbrechen und
    Vorab-Laden beim Kopieren: gebaut (gtk4/sond_seadrive_load_dialog.c auf dem GTK-freien
    Lade-Auftrag in seadrive/sond_seadrive_core.c, tvfm/sond_tvfm_load.c), getestet.
    Passwörter vorab abfragen: erledigt mit Punkt 2 (tvfm/sond_tvfm_preflight.c).
 Der Drop-Ziel-Teil (Anbinden im Inhaltsbaum von zond) gehört nicht ins Dateibaum-Widget,
 s. #259; die Quellseite (Nutzlast beim Ziehen: GPtrArray aus SondTVFMItem, Strg unter
 Windows nur über GetAsyncKeyState lesbar) ist fertig und getestet.
```

### #253 Absturz beim Schließen eines Projekts (nicht reproduziert)

Status: beobachten

```text
 Einmal SIGSEGV beim Projektschließen in zond_dbase_finalize (sqlite3_close, 
 zond_dbase.c) bei einem Projekt im SeaDrive-Laufwerk, kurz nach dem Umbau des
 Watchers (sond_seadrive_watcher). Danach nicht mehr aufgetreten; ein Stresstest des
 Watchers allein (300 Durchläufe, Stopp während des Scans) lief sauber. Ungeklärt, ob
 der Watcher beteiligt war. Tritt es wieder auf: vollständige Stack-Frames sichern und
 prüfen, ob es auch bei einem Projekt außerhalb von SeaDrive (ohne Watcher) passiert.

 Zweite Beobachtung (16.11.2026): SIGSEGV in sqlite3_close der Store-Datenbank
 (project_close -> project_clear_dbase_zond -> zond_dbase_finalize), Projekt auf einem
 SMB-Share (nicht SeaDrive, also kein Watcher). Es war das erste Projekt, das in dieser
 Sitzung geöffnet wurde, davor war ein anderes Projekt geschlossen worden. Nicht
 reproduzierbar. Gemeinsam mit dem ersten Fall: Store liegt auf einem Netzlaufwerk.
 Beim nächsten Auftreten festhalten: Netzlaufwerk ja/nein, wievieltes Schließen in der
 Sitzung, Modulname der obersten Frames (sqlite-DLL?), vorher ZIP-/Mail-Aktionen.

 Dritte und vierte Beobachtung (20.11.2026): zweimal derselbe Stack (libsqlite3-0.dll,
 zond_dbase_finalize -> dbase_zond_free -> project_close), Projekt Test.ZND auf der LOKALEN
 Platte (kein Netzlaufwerk, kein SeaDrive). Beide Male nach Dateioperationen im Baum (Verschieben
 mit Index) und Schließen per Fensterkreuz. Gleiches Szenario danach mehrfach sauber (auch mit
 Diagnose), im Test (Projektkopie, work und Index angehängt, Verschieben, Commit, Speichern,
 Schließen) nicht reproduzierbar. Also kein Netzlaufwerk-Problem und kein Watcher.
 Die Diagnose-Ausgaben beim Schließen ([DIAG]) sind entfernt, weil seit Wochen kein weiterer
 Absturz mehr auftrat.
```

### #259 GTK4-zond: Inhalt für den Dateibaum (Eingang, Anbinden)

Status: zurückgestellt (erst mit der Umstellung von zond auf GTK4)

```text
 Was nicht ins Dateibaum-Widget gehört, sondern in die zond-Unterklasse und den Inhaltsbaum
 eines GTK4-zond:
 1. Unterklasse zond_treeviewfm (GTK4): setzt get_eingang (Cache sond_eingang_cache,
    Zettel sond_eingang_zettel), fs_entry_deleted/_renamed/_moved (zond_eingang_*),
    Menü "Eingang" (Setzen, Entfernen, Neu einlesen), die Signale before-move, before-insert,
    before-delete, after (Transaktion mit work-/store-DB und Index, Prüfung beider DBs),
    Vfunc file_part_busy (PDF im Viewer geöffnet), has_sections/load_sections/delete_section,
    open_item mit dem Viewer, Index-Kontext.
 2. Drop-Ziel im Inhaltsbaum (BAUM_INHALT): nimmt die Nutzlast GPtrArray aus SondTVFMItem an
    und legt Anbindungen an. Gehört zu zond_treeview/zond_tree_store (noch GTK3).
 3. GTK-freies Modul src/znd/sond_projekt_pflege (Verweise in store/work, Index in der
    Transaktion, Mimepart-Renummerierung, Anhang-Adressen, Struktur, Verschieben, Kopieren,
    Löschen, Transaktionsrahmen tx_begin/tx_ende mit Revert und Fehlerdatei): aus zond_treeviewfm.c
    herausgelöst, die Abläufe before_delete/_move/_insert und after rufen sie nur noch auf (Anzeige,
    Projekt schließen und Programmende bleiben in der Anwendung). Die Nachführung der
    Eingangsangaben (Umbenennen, Verschieben, Kopieren, Löschen) liegt GTK-frei in
    src/sond_eingang_pflege; zond_eingang.c behält Auswahl, Dialog und Meldungen. Die Zugriffe
    auf Anbindungen und Abschnitte (Text, ID, Kinder, Löschen, Volltreffer) laufen über
    sond_projekt_pflege_section_*/_sections/_anbindung_volltreffer auf der Primärdatenbank
    (dbase_zond_primary(): work in zond, store im Client); zond_treeviewfm.c hält nur noch die
    Anzeige. Die Pflegelogik ist damit aus zond_treeviewfm.c herausgelöst. Der Client
    (sond_dokumente.c) hält die Projektdatei lesend (zond_dbase_new_readonly, Neuöffnen bei
    Änderung) und führt Löschen, Verschieben und Kopieren im Dateibaum über sond_projekt_pflege
    nach (Projektdatei kurz schreibend, Index in derselben Transaktion; angebundene Einträge
    sind nicht löschbar; hat zond das Projekt offen, wird verweigert; ohne Projektdatei bleibt es
    beim Index). Die GTK4-Klasse SondProjektTreeviewFM (src/gtk4, unter SondTreeviewFM) kapselt
    das für Client und später ein GTK4-zond: Anbindungen und Abschnitte im Baum (Anzeige,
    Umbenennen, Löschen, Auflösen), Schreibpfad über sond_projekt_pflege (Hooks permit,
    write_begin/_end, critical, tx_done), read_only, Überschreibschutz beim Verschieben, Eingang
    (Spalte, Menü Setzen/Entfernen/Neu einlesen, Dialog sond_eingang_dialog, Nachführen bei
    Umbenennen/Verschieben/Löschen; Nachlesen neuer Zettel im Takt des Dokumentenfensters und per Signal root-entries-added des
    Wurzel-Monitors). zond und Dokumentenfenster
    einer Akte laufen nie gleichzeitig: zond im Akten-Modus (--akte-projekt, eigene Instanz,
    Schließen beendet zond), der Client verfolgt die zond-PID (sond_zond_prozess, State-Datei)
    und sperrt gegenseitig. Die Takte für Projekt-DB und Index im Dokumentenfenster bleiben
    (Änderungen kommen per Synchronisierung). Offen: Index-Menü im Client, Öffnen von
    Abschnitten mit Seitensprung (zond-Viewer im Client), echter Schreibschutz in zond.
    Renderer: das Rendern (sond_render_doc.[ch], ohne Widgets) ist vom Viewer-Fenster
    (sond_renderer.c) getrennt; das Fenster läuft in GTK3 und GTK4 aus einer Quelle über die
    Wrapper in sond_gtk_compat.[ch]. sond_renderer_open_file_part() (vorher sond_file_part_open)
    öffnet Text, Bild, DOCX/ODT und E-Mail im eigenen Viewer (sond_renderer_can_render), sonst
    extern; sond_file_part_open_external liegt wieder in sond_fileparts.c. Der GTK4-Baum nutzt das:
    "Öffnen" intern, "Öffnen mit" extern. Inhaltsbäume, PDF-Viewer, Headerbar und Export für
    GTK4 sind noch ungeplant.
```

### #260 Inhalts- und Auswertungsbaum: GTK4-Baum und Notizen auf GTK-freier Logik

Status: Phase 1 erledigt; Phasen 2 bis 5 zurückgestellt (erst mit der Umstellung von zond auf GTK4)

```text
 Ziel: Inhalts-/Auswertungsbaum und Notizen später als GTK4-Widgets in einem GTK4-zond.
 Phase 1 (erledigt): Die Baum-Logik ist aus src/zond/zond_treeview.c GTK-frei nach
 src/zond/zond_knoten.[ch] gelöst (Arbeit auf node_id und Anzeige-ID statt GtkTreeIter);
 zond_treeview.c führt nur noch die Anzeige nach. Im Modul: Lesen (get_children ebenenweise,
 get_root), Anker prüfen, neuer Punkt, Verschieben, Löschprüfung, extern verlinkt, Auflösen
 (Anbindung entfernen), Kopieren in die Auswertung (vorbereiten, anlegen), neuer Link,
 Anbinden (Datei anlegen, untergeordnete Teile auflösen, Anker einfügen). Bei Verschieben und
 Löschen behoben: Strukturpunkt mit als Copy angebundenem Kind wurde samt Kind gelöscht, jetzt
 bleibt er stehen. Die Rekursion beim Anbinden (Container, Passwörter, SeaDrive, Info-Fenster,
 Abbrechen) und die Zulässigkeitsregeln des Einfügens (aktiver Baum, Clipboard) hängen am
 Zustand der Oberfläche und bleiben in zond_treeview.c. Die Notizen brauchen nichts: Lesen und
 Schreiben sind zond_dbase_get_text/_update_text (GTK-frei, in znd/).
 Offen (noch nicht angegangen): Phase 2 Knotenmodell GTK4 (ZondNode, create_children über
 zond_knoten, Links über eine Registry node_id), Phase 3 GTK4-Baum auf SondTreeview (Menü,
 Drag-and-Drop, Clipboard, Hooks), Phase 4 Notizen-Widget (GtkTextView mit Pin und Sprung),
 Phase 5 Testfenster. Engpass für ein GTK4-zond in einem Prozess bleibt der PDF-Viewer (GTK3,
 rund 7500 Zeilen mit modalen Dialogen).
 Ort: zond/, nicht znd/ (der Client zeigt diese Bäume nicht; wer so tief einsteigen will,
 öffnet zond).
```

### #289 Rekursives Setzen des Pin-Zustands in einen Thread verlagern

Status: zurückgestellt, erst messen, ob es den Hauptthread spürbar blockiert

```text
 sond_seadrive_set_pin_state(..., recurse=TRUE) ist ein synchroner CfSetPinState-Aufruf und läuft
 so lange, bis alle Dateien unter dem Ordner gesetzt sind. Aufrufer im Hauptthread:
 - GTK3: sond_treeviewfm_seadrive_pin_root ("Gesamtes Projekt"), apply_pin_state_to_item (Auswahl,
   Ordner rekursiv), zond_treeview_seadrive_apply_to_selection (zond_treeview.c, Schleife über
   alle gesammelten Pfade, je mit TRUE).
 - GTK4: sond_treeviewfm_pin_root, sond_treeviewfm_pin_selection.
 Plan:
 1. Im GTK-freien Kern (seadrive/sond_seadrive_core.c) sond_seadrive_set_pin_state_async: Liste
    aus (Pfad, rekursiv), Zielzustand und Rückruf; Worker-Thread wie sond_seadrive_hydrate_start;
    der Rückruf läuft per g_idle_add im Hauptthread und bekommt die Liste der gescheiterten Pfade.
 2. Im Hauptthread bleiben: ZIP-Handles schließen (sond_file_part_release_handles), Pfade
    sammeln, Neuzeichnen und Fehlermeldung nach dem Rückruf. sond_seadrive_pin_clear_parents
    sind wenige Aufrufe, kann im Hauptthread oder im Worker laufen.
 3. Nur ein Auftrag gleichzeitig (Pin-Menüpunkte währenddessen sperren oder weitere abweisen),
    sonst konkurrieren zwei rekursive Läufe auf denselben Dateien.
 4. Anzeige: CfSetPinState meldet keinen Fortschritt und ist nicht abbrechbar; ein Hinweis
    "Pin wird gesetzt" in der Statuszeile oder ein Dialog ohne Balken genügt.
 5. Projekt schließen während des Laufs: Schließen wartet auf den Auftrag.
 Offen: Thread nur bei recurse == TRUE (einzelne Dateien sind schnell)? Zuerst die Dauer von
 "Gesamtes Projekt" bei echten Akten messen (Zeitmessung ins Log); bei etwa einer Sekunde lohnt
 der Aufwand nicht.
```

### #283 Server-Log aufräumen

Status: offen, Entscheidung zwischen Stufen (1 bis 3) und eigener Job-Datei (4) steht aus.
Der Server loggt jede Datei, jede Seite und jede mupdf-Meldung (bis 20 je Seite) ins allgemeine Log:
ocr_log_add_message() (sond_server_repo_worker.c) spiegelt jede Meldung als LOG_INFO und legt sie in
.ocr_log.json ab. Vorschlag:
1. Allgemeines Log: Start, Abschlusszeile (gibt es schon), sonst nur Auffälliges (Download/Upload
   gescheitert, gesperrte Teile).
2. Meldungen mit Stufe: Fehler/Warnung ins Log und log_msg, je Datei nur log_msg, je Seite nur Debug.
   zond bekommt weiter alles (gleiche log_func).
3. mupdf-Warn-/Fehler-Rückruf am fz_context: je Datei zählen und deduplizieren, Volltext nur Debug.
4. Optional: eigene Log-Datei je Job, Aufräumen mit der täglichen Job-Bereinigung.

### #284 Index-Abgleich im Client anzeigen

Status: zurückgestellt. Nach einem Index-Job erscheint das Badge erst, wenn SeaDrive die vom Server
hochgeladene Index-DB abgeglichen hat (Minuten). Vorschlag: die Job-Zeile sagt "warte auf den
Abgleich des Index ..." bis index_pruefen (sond_dokumente.c) die neue DB geladen hat, nach 5 Minuten
"Index hat sich bisher nicht geändert".

### #285 Client-Gerät aufräumen (Verwaltung)

Status: offen, nicht dringend. Der Client legt pro Gerät in client_state.ini Einträge je Akte an
(Lease-Zustand, Aufträge, Stichtag `clean_<akte_id>` der Upload-Prüfung). Sie bleiben stehen, wenn eine
Akte archiviert oder auf einem anderen Gerät bearbeitet wird; sie sind klein und schaden nicht. Vorschlag:
im Modul "Verwaltung" ein Punkt "Client-Gerät aufräumen", der verwaiste Einträge entfernt (Akten ohne
lokales Projekt, archivierte Akten). Bewusst nicht beim Archivieren selbst (nur der archivierende
Client würde aufräumen).

### #286 SeaDrive-Watcher: wofuer er gebraucht wird, wofuer nicht

Status: Notiz, Entscheidung offen. Der Watcher (seadrive/sond_seadrive_watcher.c: Thread mit
ReadDirectoryChangesW, Tabellen file_badges, dir_counts, pending_down_paths, not_in_sync, pending_up,
Overflow-Resync, Rescan, Signale changed/status-changed/file-changed/hydrated/dehydrated) dient nur der
ANZEIGE:
- Statuszeile/Label (Pfeil runter/hoch, Haken): get_pending_down/get_pending_up, Zaehler.
- Datei-Badges im Baum (violett, orange, gruen): get_file_badge (GTK3: gtk3/sond_treeviewfm_seadrive.c).
- Verzeichnis-Badges (Zusammenfassung ueber den Teilbaum): get_dir_status (GTK3 und GTK4:
  gtk4/sond_treeviewfm_cells.c), dazu get_pin_summary (gtk4/sond_treeviewfm_watch.c).
- Neuzeichnen der Zeilen ueber hydrated/dehydrated/changed.
NICHT daran haengen (exakt, je Datei): Freigabe, Uebergabe und Index-Job-Start (Akte-Lease) und der
Hinweis beim Beenden von zond; sie nutzen sond_seadrive_count_unsynced mit CfGetPlaceholderInfo
(seadrive/sond_seadrive_core.c). Ein falscher Watcher-Zaehler kann also nur Anzeige verfaelschen.
Idee zur Vereinfachung: Datei-Badges billig aus den Attributen (GetFileAttributesW: PINNED,
RECALL_ON_DATA_ACCESS, UNPINNED) je sichtbarer Zeile, Aktualisierung ueber die Verzeichnisueberwachung
des Baums, Verzicht auf Statuszeile und Verzeichnis-Badges; dann koennte der Watcher entfallen.
Zu pruefen: meldet die Baum-Ueberwachung reine Attributaenderungen durch SeaDrive zuverlaessig; was
sonst von get_pin_summary und den Zaehlern abhaengt (Menue Offline verfuegbar, Pin-Dialog). Verzeichnis-
Badges rekursiv beim Anzeigen zu berechnen ist bei 50.000 bis 200.000 Dateien zu teuer. Der Nutzer
findet die jetzige Anzeige in der Praxis gut (besser als der Explorer), daher kein Eilbedarf.

### #276 Indexsuche im Client (mit der GTK4-Umstellung von zond)

Status: zurückgestellt. Der Client kann den Index anzeigen (Symbole), erstellen und löschen; das
Arbeiten mit dem Index (Suchen, Treffer öffnen) bleibt zond. Beim GTK4-Umbau von zond:
- GTK-freien Kern aus zond_indexsuche.c lösen (Suche, Treffer, Coverage-Abgleich),
- Ergebnisliste als GTK4-Widget,
- Treffer im Client: Datei öffnen; Seitensprung erst mit dem GTK4-Viewer (#262).
Schon vorhanden und dafür nutzbar: tvfm/sond_tvfm_fileparts (Auswahl -> Fileparts),
znd/sond_projekt_auswahl, znd/sond_projekt_index (Status, Löschen).

### #262 Viewer als einbettbares Widget

Status: Schritte 1 bis 5 umgesetzt und getestet (26.11.2026), Verzeichnis-Umzug umgesetzt (26.11.2026,
Bau durch den Nutzer steht aus); Rest aus #265 zurückgestellt

```text
 Umsetzung 26.11.2026 (GTK3, Verhalten unverändert): (1) viewer_parent(pv) liefert das Fenster, in dem
 der Viewer steckt (Elternfenster für Meldungen, Dialoge, Dateiauswahl, Druck, Info-Fenster), und
 viewer_fenster_praesentieren(pv); alle Stellen, die pv->vf als Elternfenster brauchten, laufen darüber.
 (2) Die Mauszeiger werden auf der Zeichenfläche (Layout) gesetzt, viewer_cursor_setzen(); pv->gdk_window und
 der Fenster-Handler motion-notify-event entfallen (außerhalb des Layouts gilt der Zeiger des Fensters).
 (3) Die Kürzel Strg+C und Strg+X hängen an pv->accel_group, die per Signal hierarchy-changed an das Fenster
 gebunden wird, in dem das Widget gerade steckt (Hülle oder Fenster eines Embedders). (4) viewer_einrichten_widget
 baut den Kern als Widget (pv->widget, schon angezeigt, Vorschau verborgen) samt Signalen; die Kopfzeile
 pv->headerbar gehört nicht zum Widget (eigene Referenz), das Fenster setzt sie als Titelleiste
 (viewer_einrichten_fenster, eigenes delete-event). viewer_init() erzeugt wie bisher Fenster und Widget,
 viewer_init_widget() nur das Widget. (5) pv->vf ist in pv->widget (Kern) und pv->fenster (Hülle, sonst NULL)
 geteilt; viewer_schliessen zerstört Fenster oder Widget, löst die Kürzel und gibt die Kopfzeile frei.
 Noch nicht ausprobiert: viewer_init_widget() in einem fremden Fenster (kein Embedder vorhanden).
 Verzeichnis (26.11.2026): der Viewer liegt jetzt in src/viewer/ (vorher zond/40viewer) zusammen mit
 viewer_pdf_document.[ch], viewer_pdf_part.c und anbindung_zaehlung.[ch] (vorher in zond/); viewer_host bleibt
 in zond/. Makefile: Ziel viewer und test nehmen src/viewer per find bzw. Liste, Ziel zond fügt src/viewer
 hinzu (ohne stand_alone.c); Includes in zond/, 10init, 20allgemein, 99conv und den Tests angepasst.
 Ältere Einträge in HISTORY.md nennen noch die alten Pfade.
 Weg zu GTK4 (Plan 26.11.2026): Kern GTK-frei, Ansicht je Toolkit (src/viewer/gtk3, src/viewer/gtk4).
 Schritt 0a umgesetzt (26.11.2026, Bau durch den Nutzer steht aus): alle Widget-, Mauszeiger- und
 Popover-Felder von PdfViewer stehen in der Struktur ViewerUi (pv->ui, viewer.h); rund 320 Zugriffe
 umgeschrieben, Verhalten unverändert. Noch offen: 0b (Zugriffe außerhalb von viewer_ui.c über
 Funktionen der Ansicht, etwa 30 Operationen: Zeichenfläche, Scrollen, Vorschau, Anzeige, Bedienelemente,
 Zeiger, Popover) und 0c (image_page aus ViewerPageNew in die Ansicht); danach Schritt 1 (GTK3-Ansicht
 nach src/viewer/gtk3) und Schritt 2 (GTK4-Ansicht, zuerst nur Ansehen).
 Rest aus #265: Annot-Helfer (annot_deep_copy, annot_free) von viewer_pdf_document.c in ein eigenes
 Modul, die Typedefs aus viewer.h, PdfViewer in Zustand und Widgets teilen.
 Ziel: Der Viewer soll wahlweise in ein Toplevel-Fenster oder anderswo eingebettet werden
 können (Kern als Widget, Fenster nur Hülle; umgesetzt, Embedder fehlt noch).
 GTK4: GtkLayout, show_all und Container-API fehlen dort; die Zeichenfläche müsste ersetzt
 werden (der GTK4-Viewer im Client macht das bereits eigenständig). Siehe auch die Idee
 viewer_host GTK-frei.
```

### #294 Graph-Viewer (sond_graph_viewer)

Status: erste Fassung gebaut, noch nicht erprobt. Eigenes GTK4-Programm (src/sond_graph_viewer,
`make sond_graph_viewer`), liest die Graph-DB direkt und nur lesend (Sitzung READ ONLY, Konto nur mit
SELECT). Knotenansicht: ID, Label, Properties als Baum, ausgehende und eingehende Kanten (eingehende
seitenweise zu 200); Doppelklick auf Kante öffnet die Kantenansicht (beide Knoten mit Properties, ohne
weitere Kanten), Doppelklick auf den Gegenknoten wechselt dorthin. Zurück/Vor, ID-Feld (123 Knoten,
e123 Kante), einfache Suche nach Label und Property. Neu in sond_graph_db: load_node_plain,
load_nodes_plain, load_edge, load_incoming_edges (der Server kann sie später als Endpunkte nutzen).
Das Datenmodell der Test-DB nutzt das Label Kontakt (Behörden und Einheiten über Teil von), siehe Notiz
ramicro-graph-modell. Offen: Viewer über den Server statt direkt auf der DB (dann als Modul im Client),
Bearbeiten.

### #295 Termine im Aktenmodul (Client)

Status: gebaut, noch nicht erprobt. Server: GET /node/edges/{id}?label=&direction=out|in liefert die
Kanten eines Knotens samt Gegenknoten; der Server kennt keine Bedeutung von Labels und Properties
(label filtert nur auf Gleichheit). Neu in sond_graph_db: load_edges. Client: sond_client_load_edges.
Aktenmodul: Liste "Termine" unter den Feldern (nur Anzeige, nach beginn sortiert, aufgehobene
gedämpft, Kante "Termin"). Offen: Terminliste je Sachbearbeiter, Anlegen und Ändern von Terminen,
Beteiligte der Akte anzeigen.

### #296 Kalendermodul (Client)

Status: gebaut, noch nicht erprobt. Modul "Kalender" im Hauptfenster mit Tages-, Wochen- und
Monatsansicht (eigene Zeichenflächen mit Cairo und Pango). Datum eingeben, im Kalender-Popover wählen
oder mit "<" und ">" verschieben ("Heute"); Doppelklick auf einen Tag im Monat und Klick auf eine
Tagesüberschrift in der Woche öffnen die Tagesansicht. Tag und Woche: Stundenraster (überlappende
Termine nebeneinander), ganz- und mehrtägige Einträge als Balken im festen Kopf. Monat: Zellen mit
Einträgen, "+ n weitere". Farbe je Sachbearbeiter, vorläufig gestrichelt und blass, aufgehoben
durchgestrichen; Tooltip mit allen Angaben und der Akte. Sachbearbeiter und Status (vorläufig,
aufgehoben) werden ohne neuen Serveraufruf aus dem Zwischenspeicher gefiltert.
Ein Eintrag berührt den Zeitraum, wenn beginn <= Ende 23:59 und ende >= Anfang 00:00. Dafür: Suchfilter
mit Operator (SondFilterOp: gleich, kleiner-gleich, größer-gleich, Textvergleich; JSON "op": "le"/"ge"),
GET /node/edges?ids=1,2,3 (höchstens 1000 Knoten), sond_client_load_edges_multi. Import: ganztaegig
entfällt, beginn und ende immer gesetzt (ganztägig 00:00 bis 23:59 des letzten Tages, Wiedervorlage
00:00 bis 23:59).
Leiste der ganz- und mehrtägigen Einträge: höchstens 6 Zeilen hoch, darüber scrollt sie; die
Tagesüberschriften stehen fest. Sperrzeiten (Kategorie "Sperrzeit") stehen immer in den obersten
Zeilen. Wiedervorlage mit Symbol "↻" und Frist (typ "Frist", noch nicht importiert) mit "⚑"; zeigt der
Titel nur den Typ, steht die Akte als Text, sonst Akte, Gedankenstrich, Titel.
Termine anlegen und ändern: Normale Termine im Kalender (sond_kalender_termin.c): "Neuer Termin" oder
Doppelklick auf eine leere Stelle im Raster (Beginn dort), Doppelklick auf einen Eintrag öffnet ihn (Sperre
auf dem Termin, frisch geladen). Felder: Titel, Beginn, Ende, ganztägig, Ort, Raum, Kategorie,
Sachbearbeiter, Akte (Aktenzeichen), Status (fest, vorläufig, aufgehoben, mit Bemerkung), Notiz; Löschen mit
Rückfrage. Ein Termin braucht eine Akte oder einen Sachbearbeiter. Statuswechsel: neuer Wert, Sub-Property
von (Datum) mit bemerkung, der frühere Zustand als vorher darunter. vorläufig nach fest: die übrigen
vorläufigen Termine der Akte werden zum Aufheben angeboten.
Wiedervorlagen und Fristen (sond_kalender_frist.c) haben ein eigenes Fenster, gehören zu genau einer Akte
(feste Anzeige, kein Wechsel), haben keinen Status und werden nur im Aktenmodul angelegt ("Neue
Wiedervorlage", "Neue Frist"); bearbeitet werden sie per Doppelklick im Aktenmodul oder im Kalender.
Wiedervorlage: Datum (Ende), optional grund ("Akte da?"); ein neues oder geändertes Datum muss in der
Zukunft liegen, eine fällige öffnet mit "morgen" (Speichern = vortragen), sonst löschen. Frist: Fristbeginn,
Fristablauf (Ende, Datum und Uhrzeit, Standard bis Tagesende), grund
("Revisionsbegründung", "Einspruch", "Klage"), ausloeser ("Urteilszustellung am 23.12.2026"). Neue Properties
am Termin-Knoten: grund, ausloeser; der Import schreibt den Text der Wiedervorlage nach grund (statt titel).
Kategorien stehen fest im Client: G Gerichtstermin (Akte Pflicht), D Sonstiger dienstlicher Termin, P Privat,
S Sperrzeit; Termin und Terminart tragen nur das Kürzel unter kat. Arten sind Knoten Terminart (name, kuerzel, kat, sort, bis).
Am Termin außerdem wichtig = ja (außer Haus
ergibt sich aus einem eingetragenen Ort, ohne Ort gilt Büro). Termindialog: Kategorie und Art als Auswahl, Akte nach
den Regeln der Kategorie, bei einem neuen Termin nur der angemeldete Sachbearbeiter vorgewählt; Kalender: ★ bei wichtig, Sperrzeiten über die Kategorie S; CalDAV:
CATEGORIES mit Kategorie und Art, PRIORITY:1 bei wichtig. Verwaltungsmodul: Reiter Archivierung und Sachbearbeiter
(sond_verwaltung_sb.c: anlegen mit von, bearbeiten, ausscheiden lassen, Konto zuordnen oder lösen; der Kalender liest die Liste bei jedem Laden neu).
Neuer Termin: erst Kategorie wählen (im Fenster dann fest, bei vorhandenen änderbar), Felder je Kategorie;
Gerichtstermin erst nach der Akte freigegeben, Sachbearbeiter der Akte vorgeschlagen; Statusverlauf im Dialog
(ungetestet).
Gerichtstermine: Eigenschaften gericht und aktenzeichen am Termin (nur Kategorie G), der Ort nur bei
Abweichung vom Gericht (ohne Ort gilt der Sitz des Gerichts, also außer Haus); der Termindialog schlägt die Gerichte unter den
Beteiligten der Akte vor und liest das Aktenzeichen aus den Betreffzeilen der Beteiligter-Kante; Kalender: Akte, Gericht (AG, LG, OLG),
Aktenzeichen, Art-Kürzel, abweichender Ort. Offen: CalDAV-Brücke (LOCATION aus gericht), Kurzname des Gerichts am Kontakt.
Arten: Haftbefehlsverkündung (HB-V) statt Haftvorführung und HB-Verkündung; JVA ist keine Art, sondern Ort einer Besprechung.
Ein eingetragener Ort steht in der Kalenderzeile. Im Termin steht unter art nur das Kürzel der Art (fest, eindeutig), der Name
ist änderbar. Verwaltungsmodul, Reiter Termine (sond_verwaltung_termine.c, ungetestet): Arten anlegen, umbenennen,
auslaufen lassen, wieder einsetzen, Reihenfolge.
Grundstock (13 Gerichtstermin-, 3 dienstliche Arten) fest im Client, Knopf "Grundstock anlegen" nur ohne jede Terminart.
Gerichtstermin: video = ja (Teilnahme per Video möglich) und zugang (Link u. a.), auch bei der Videokonferenz;
Kalenderzeile "Video möglich", CalDAV: Beschreibung und URL (ungetestet).
Offen: Farben
je Kategorie, Filter nach Kategorie im Kalender.
Aktenmodul: Umschalter Beteiligte/Termine; Beteiligtenliste nur lesend (sond_akte_beteiligte.c, getestet): Rolle, Name,
Anschrift, Telefon (geerbt über Teil von), Rest im Tooltip. Doppelklick: Kontaktfenster (modules/kontakt,
Ansehen getestet; Durchwahl über "Tätig bei" wird noch nicht angezeigt). Knopf "Bearbeiten" (getestet): Angaben,
Rufnummern, Anschriften mit Berichtigung oder Umzug, Notiz. Suche nach Namen mit Neuanlegen ("Kontakt suchen /
anlegen"), "Tätig bei" (Funktion, Durchwahl, Zimmer, ab/bis) und "gehört zu" (getestet). Art am Kontakt
(art P/O, nach dem Festlegen nicht änderbar): Felder und Kanten danach, "Tätig bei" entfernbar. Kontakt löschen nur,
wenn keine Kante auf ihn zeigt (ungetestet). Nächste Stufen:
Kontaktmodul mit Suche auch nach Ort und Nummer,
Beteiligte hinzufügen/entfernen, Adressblock und Briefanrede.
Hilfen in sond_kalender_hilfen.c. Datumsfelder: gemeinsames Widget src/gtk4/sond_datum_feld.c
(GtkEntry mit Kalender-Symbol und Popover, sond_datum_feld_parse); eingesetzt in Termin-, Wiedervorlage-/
Fristfenster und Kalender, noch nicht in den übrigen Dialogen. Dafür neu: Server POST /edge/save und DELETE /edge/delete/{id} (erlaubt
nur mit dem Lock auf Quelle oder Ziel der Kante, sond_graph_db_save_edge_locked/_delete_edge_locked),
Client sond_client_save_edge, _delete_edge, _load_node. Server muss neu gebaut werden.
Offen: Verlegen als eigener Knopf, Fristen ohne Importquelle (nur von Hand).
Sachbearbeiter: Knoten "Sachbearbeiter" im Graph (kuerzel, name, farbe, optional konto = Seafile-
Anmeldung, von, bis); Ehemalige (bis in der Vergangenheit) nur mit Schalter "Ehemalige"; gehört ein
Konto zum angemeldeten Nutzer, ist anfangs nur dessen Kürzel gewählt. Test-DB: 5 Knoten aus dem
Import, Namen und Farben vorläufig.
Offen: Anlegen und Ändern von Terminen (Status vorläufig/fest/aufgehoben), Fristen, Pflege der
Sachbearbeiter (Verwaltungsmodul), Klick auf einen Eintrag (Akte öffnen), Server neu bauen.

### #297 CalDAV-Brücke (nur lesend)

Status: gebaut (Syntaxprüfung), noch nicht erprobt. Eigenes Programm src/sond_caldav/sond_caldav.c,
Make-Ziel `make CONFIG=Debug sond_caldav` (oder Debug_Linux), Conf SondCaldav.dev.conf (url des
SondServers, port 8008, Zeitfenster, Cache). Spricht wie der Client mit dem SondServer (POST /auth/login,
POST /node/search, GET /node/edges?ids=); der Server bleibt unverändert und kennt keine Termine.
Anmeldung: HTTP Basic mit den Seafile-Zugangsdaten, Sitzung 10 Minuten gemerkt. Kalender: je
Sachbearbeiter-Knoten (ohne Ehemalige) und "alle"; aufgehobene Termine fehlen; vorläufig = TENTATIVE.
Ablauf der Geräte: /.well-known/caldav, PROPFIND (Prinzipal, calendar-home-set, Kalender mit getctag,
Ereignisse mit getetag), REPORT calendar-query und calendar-multiget, GET. ETag = MD5 des Eintrags,
CTag = MD5 über alle ETags. Schreibende Methoden: 403. Zeiten als Europe/Berlin, Ganztägiges (00:00 bis
23:59) als Datum. Ohne sync-collection, ohne VTODO (Wiedervorlagen und Fristen als Termine).
Erproben: Thunderbird (Neuer Kalender, Im Netzwerk, CalDAV, URL http://host:8008/), DAVx5 (Basis-URL
http://host:8008/). Für Telefone alle_schnittstellen=true und TLS davor (Reverse-Proxy), Basic im Klartext
nur im Test.
Offen: sync-collection, VTODO, TLS in der Brücke, Outlook. Schreiben über CalDAV wird nicht
gebraucht (31.12.2026).

## Ideen

### #167 Import fremder Projekte

Status: Idee

Aus "Offene Punkte (21.09.2026, Nutzer-Sammlung)".


```text
 #167 Import fremder Projekte in ein bestehendes Projekt: ein "Projekt"
 ist eine eigene zond_dbase (SQLite) mit eigenem knoten-Baum und
 Datei-Referenzen relativ zu einem Root-Verzeichnis. Import hieße:
 (Teil-)Baum einer Fremd-DB in die aktuelle DB übernehmen, inkl.
 abhängiger file_part-Zeilen. Zu klären: Auswahl-Granularität (ganzes
 Fremdprojekt? nur ein Teilbaum?), ID-Remapping (Fremd-IDs kollidieren
 mit eigenen), Umgang mit unterschiedlichen Root-Verzeichnissen (Dateien
 mitkopieren oder nur Pfade umschreiben?) und Konfliktbehandlung bei
 bereits vorhandenen gleichen Dateien/Pfaden. Technisch am ehesten
 verwandt mit der bestehenden zond_dbase_backup(), die aber komplette
 1:1-Kopien macht statt selektiver Teilmengen.
```

### #169 Projekt-Teilexport

Status: Idee

```text
 #169 Projekt-Teilexport: markierte Punkte eines Baums (z.B. BAUM_INHALT
 oder BAUM_AUSWERTUNG) samt zugehöriger Dateien als eigenständiges,
 kleineres Projekt exportieren. Spiegelbildlich zu #167 (Import) - beide
 bräuchten im Kern dieselbe Fähigkeit, einen Teilbaum samt abhängiger
 file_parts konsistent zu extrahieren (einmal Richtung "rein", einmal
 Richtung "raus" in eine neue zond_dbase mit eigenem Root-Verzeichnis,
 in das die betroffenen Dateien kopiert würden). Gemeinsame Infrastruktur
 für #167/#169 naheliegend.
```

### #205 odt/docx-Rendering verbessern

Status: Idee

```text
 #205 Rendering von odt/docx verbessern (Nutzer, 04.10.2026): Die Anzeige
 im Renderer (sond_renderer.c) und die Texteinheit im Export (Text aus
 sond_text_extract_odt/_docx) liefern flachen Text ohne Gestaltung.
 Prüfen, ob das besser geht (Überschriften, Listen, Tabellen, Fett/
 Kursiv, eingebettete Bilder). Was dabei entsteht, auch in den Export
 übernehmen (odt, docx und PDF-Ziel).
```

### #232 BAUM_INHALT: Anbindungen in PDF einfügen und löschen

Status: Idee

```text
 #232 BAUM_INHALT: Anbindungen in einer PDF einfügen und löschen
 (13.10.2026, Nutzer).
```

### #233 Viewer: Rummalen

Status: Idee

```text
 #233 Viewer: Rummalen (13.10.2026, Nutzer).
```

## #306 Anmeldung abbrechen, Programmende, liegengebliebene Sperren (31.12.2026)
Gebaut, in der App noch nicht ausprobiert; der Server muss in WSL neu gebaut werden.
- X im Anmeldefenster wirkt wie "Abbrechen" (vorher lief der Prozess unsichtbar weiter). Nach
  "Abbrechen" kein neues Fenster für die übrigen Anfragen derselben Aktion.
- Beim Beenden wird nicht nach der Anmeldung gefragt.
- Feste Kennung je Benutzer und Rechner (%LOCALAPPDATA%/sond/client_id); nach der ersten
  Anmeldung POST /node/unlock_mine. Nur ein Prozess bekommt die Kennung.
- Offen: Ohne Anmeldung beendet, bleiben die Sperren bis zum nächsten Start bestehen.

## #307 Anmeldung beim Start, Arbeiten ohne Verbindung (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- Anmeldefenster beim Programmstart. Es prüft zuerst, ob der Server antwortet (5 s), und bietet
  immer "Ohne Verbindung arbeiten" an (auch X), bei totem Server "Erneut versuchen".
- Ohne Verbindung ist nur "Projekt" wählbar; kein Fenster mehr von selbst. Anmelden über den
  Knopf in der Titelleiste.
- Sitzung: session_inactivity_minutes=600 in SondServer.conf und SondServer.dev.conf.
- Schreibberechtigung offline bleibt bei 48 Stunden.

## #308 Verbindungsanzeige und Meldungen (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- Alle Anfragen laufen in sond_client.c durch senden(): Zeitgrenze 30 s, einheitliche deutsche
  Meldung ohne Verbindung (beim Speichern "Nicht gespeichert" bzw. "unklar").
- Titelleiste "Keine Verbindung"; der Client fragt alle 15 s nach, Klick fragt sofort.
- Eingabefenster bleiben bei gescheitertem Speichern offen (stichprobenartig im Code gesehen);
  Kontakt: "nur ein Teil gespeichert" nur noch, wenn wirklich etwas geschrieben wurde.
- Offen, nur vorgeschlagen: Kurzbez/Gegenstand der Akte als "nicht gespeichert" kenntlich
  machen (akte_geaendert gibt es schon).

## #309 Akte: ungespeicherte Änderungen sichtbar (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- "Nicht gespeichert" neben den Knöpfen; "Speichern" nur dann aktiv und hervorgehoben
  (Kurzbez, Gegenstand, SB, Stundensatz, vorgemerktes Ablegen/Reaktivieren).
- #308 Nachtrag: Die Prüfung nach einem Ausfall schickt die Sitzung mit; ist sie ungültig,
  kommt sofort das Anmeldefenster.

## #310 Beteiligte: Kontakt wählen, neu erfassen, wechseln (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- Kontaktsuche: "Auswählen" (Doppelklick bleibt), "Abbrechen"; "Neuer Kontakt …" statt "Anlegen"
  öffnet das Kontaktfenster mit den Angaben der Suche, angelegt wird erst mit "Speichern".
- Beteiligtenfenster: "Kontakt bearbeiten …" und "Anderer Kontakt …". Ein Wechsel legt eine neue
  Kante an und löscht die alte.

## #311 Büro: Seite "Rechnungen" über alle Akten (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- Ausgefertigte Rechnungen und Stornos aller Akten aus den Knoten "Rechnung", Auswahl nach Jahr mit
  Summen (Netto, USt, Brutto), "Öffnen" (PDF aus der E-Akte).
- Bewusst kein "Zur Akte": die Akte bleibt beim Wechsel des Moduls offen, ein Sprung müsste
  den Aktenwechsel behandeln.
- Nicht enthalten: bezahlt/offen (Zahlungen werden noch nicht gebucht).

## #312 Rechnung: erst Gebühren, dann Auslagen, Anlage (31.12.2026)
Gebaut, in der App noch nicht ausprobiert.
- "Aus Kostenblatt": Fahrten und Abwesenheiten einzeln in einen Block "Auslagen (Anlage)",
  Zeiten und Kopien in die gewählte Angelegenheit (Staffel der Nr. 7000 je Angelegenheit).
- Dokument und Vorschau: Gebühren je Angelegenheit, "Gesamt Gebühren netto" (mit
  Zeitvergütung und freien Positionen), je VV-Nummer eine Auslagenzeile, "Gesamt Auslagen
  netto". Anlage: 7003-7006 je Posten, 7000-7002 und 7007 nur bei mehreren, dann mit
  Angelegenheit.
- Die Gebührensumme steht an der Rechnung (Eigenschaft "gebuehren", vor den Abzügen), für
  spätere Festsetzungsanträge (§ 58 RVG).
