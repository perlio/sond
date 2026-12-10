# zond
zond ist ein Programm zur Organisation auch großer Mengen digital gespeicherter Inhalte. Der Schwerpunkt liegt auf digitalen Dokumenten im PDF-Format.

Mit zond können solche Inhalte strukturiert und gegliedert werden; PDF-Dokumente können auch in beliebigem Umfang untergliedert werden. Aus Abschnitten verschiedener PDF-Dateien lassen sich "virtuelle PDFs" (Auszüge) zusammenstellen, die im Viewer wie eine einheitliche PDF-Datei angezeigt werden (s. "Öffnen" bei den Baumansichten). Ein Volltextindex macht den Inhalt aller Dokumente durchsuchbar, auch den von gescannten Seiten (OCR), E-Mails, ZIP-Dateien und PDF-Anhängen.

# "Design"
Digitale Inhalte werden projektbezogen organisiert. Es gibt ein Dateiverzeichnis, in welchem sich eine Projektdatei befindet. Sämtliche Dateien, die in dem Projekt erfaßt sind oder erfaßt werden können sollen, müssen sich ebenfalls in diesem Projektverzeichnis - oder seinen Unterverzeichnissen - befinden. Selbstverständlich können Dateien zu beliebigen Zeitpunkten hinzugefügt werden.

Die Organisation der digitalen Inhalte geschieht in drei Ebenen, in denen die Informationen jeweils in Baumdiagrammen dargestellt werden.

Die unterste Ebene ist das Projektverzeichnis selbst (**Dateiverzeichnis**). Hier werden alle Dateien und Unterverzeichnisse in einem Verzeichnisbaum angezeigt. Es handelt sich um eine erweiterte Ansicht: So werden etwa die zu PDF-Dateien gespeicherten Abschnitte angezeigt. Ebenso werden Dateien, die in Containern enthalten sind (E-Mails, ZIP-Dateien, PDFs mit eingebetteten Dateien), als Unterknoten der Container-Datei angezeigt; auf E-Mail-Anhänge, ZIP-Inhalte und PDF-Anhänge kann dadurch direkt zugegriffen werden, sie lassen sich wie normale Dateien öffnen, indizieren und anbinden. Passwortgeschützte Einträge sind mit einem Schloß gekennzeichnet und werden beim Öffnen per Passwortabfrage entsperrt (s. "Passwortgeschützte Dateien").

Eine "Mittelschicht" bildet das **Bestandsverzeichnis**. Dieses kann zunächst durch Einfügen von "Strukturpunkten" gegliedert werden. Strukturpunkte sind Knoten in der Baumdarstellung, denen keine Datei oder kein Dateiabschnitt zugeordnet ist. Strukturpunkte können beliebig benannt werden und in unbeschränkter Anzahl - auch als Unterpunkte von anderen Strukturpunkten - eingefügt werden. In das Bestandsverzeichnis kann weiterhin eine Auswahl der Dateien oder Dateibestandteile aus dem Dateiverzeichnis kopiert werden ("Anbinden"). Es muß nicht die ganze Datei in das Bestandsverzeichnis kopiert werden; sofern - z.B. - eine PDF-Datei in verschiedene Abschnitte unterteilt ist, können auch nur einzelne dieser Abschnitte aufgenommen werden. Z.B. enthält eine PDF-Datei ein - belangloses - Übersendungsschreiben und auf den folgenden Seiten das - belangreiche - übersendete Schreiben; hier kann - wenn die PDF-Datei einen Abschnitt hat, der das übersendete Schreiben umfaßt - nur dieser in das Bestandsverzeichnis kopiert werden. Der Aufbau des Bestandsverzeichnisses folgt strengen Regeln: Jede Datei bzw. jeder Dateiteil kann nur einmal im Bestandsverzeichnis abgebildet sein. Die erfaßte Datei bzw. der erfaßte Dateiabschnitt enthält immer auch sämtliche Unterabschnitte. Strukturpunkte können unterhalb angebundener Dateien oder deren Unterabschnitte nicht eingefügt werden.

Die freieste Ebene stellt das **Auswertungsverzeichnis** dar. Hier können Strukturpunkte und Kopien von im Bestandsverzeichnis enthaltenen angebundenen Dateien oder Dateiabschnitten in beliebiger Ordnung angeordnet werden. Die Beschränkungen des Bestandsverzeichnisses gibt es hier nicht. Zusätzlich können Links auf andere Punkte des Auswertungs- oder Bestandsverzeichnisses eingefügt werden; diese bilden eine synchron gehaltene Kopie des verlinkten Punktes mit seinen Unterpunkten ab.

# Installation
Die zip-Datei des letzten Releases herunterladen und in einem beliebigen Verzeichnis entpacken. Die ausführbare Programmdatei mit dem Namen "zond.exe" befindet sich im Unterverzeichnis "bin/".

Mit der Datei "install-assoc.bat" im Hauptverzeichnis der Installation lassen sich die Dateizuordnungen einrichten (".ZND"-Projekte werden mit zond geöffnet, auf Nachfrage auch PDF-Dateien mit dem Viewer). Sie muß erneut ausgeführt werden, wenn die Installation in einen anderen Ordner verschoben wird. Bei einem Update über das Programm (s. "Update") geschieht das automatisch.

# Hauptfenster

Das Hauptfenster gliedert sich in eine Titelleiste (Headerbar) mit Menü, drei nebeneinander angeordnete Baumansichten (Dateiverzeichnis, Bestandsverzeichnis, Auswertungsverzeichnis) sowie ein Notizfeld für Freitext zum jeweils markierten Punkt. Es öffnet sich beim Start eingerastet auf der linken Bildschirmhälfte (halbe Bildschirmbreite, volle Arbeitsflächenhöhe).

Im Normalmodus sind das Bestandsverzeichnis und das Auswertungsverzeichnis nebeneinander sichtbar, das Dateiverzeichnis ist ausgeblendet. Über den Umschalter "FS" in der Titelleiste wird stattdessen das Dateiverzeichnis neben dem Bestandsverzeichnis eingeblendet, während das Auswertungsverzeichnis zurücktritt; das Bestandsverzeichnis ist somit in beiden Modi sichtbar.

Unterhalb der drei Bäume befindet sich eine Statuszeile für Meldungen. Liegt das Projekt in einem SeaDrive-Verzeichnis, zeigt die Titelleiste außerdem den Synchronisationsstand an (s. "SeaDrive").

## Projekt

**Neu** legt ein neues Projekt an. War bereits ein Projekt geöffnet, wird zunächst nachgefragt, ob dieses geschlossen werden soll. Anschließend öffnet sich ein Dateiauswahl-Dialog, in dem Verzeichnis und Dateiname gemeinsam bestimmt werden; das Namensfeld ist mit ".ZND" vorbelegt, der eigentliche Projektname muss davor eingetippt werden. Während der Arbeit werden alle Änderungen - Baumstruktur, Icons, Zellentext, Notizen - sofort in einer Arbeitskopie (gleichnamige Datei mit der Endung ".tmp") festgehalten; in die eigentliche Projektdatei gelangen sie erst bei "Speichern" bzw. beim automatischen Speichern.

**Öffnen** fragt bei ungespeichertem, geöffnetem Projekt ebenfalls zunächst nach dem Schließen und öffnet dann einen Datei-öffnen-Dialog. Findet zond beim Öffnen eine Arbeitskopie vor (etwa nach einem Absturz), wird gefragt, ob sie übernommen werden soll. Die jeweils nicht übernommene Fassung wird nie überschrieben, sondern als Sicherung neben der Projektdatei abgelegt (Endung ".bak_" bzw. ".recovery_" mit Datum und Uhrzeit).

**Speichern** ist nur aktiv, solange ungespeicherte Änderungen vorliegen. Ist unter "Einstellungen" das automatische Speichern aktiviert (standardmäßig eingeschaltet), geschieht dies zusätzlich alle fünf Minuten.

**Schließen** fragt bei ungespeicherten Änderungen "Änderungen aktuelles Projekt speichern?" ab (Ja/Nein; Abbruch über Fenster schließen/Escape verwirft nichts und bricht den Schließvorgang ab). Beim Schließen werden auch alle offenen Viewer-Fenster behandelt (ungespeicherte Änderungen in einer PDF werden abgefragt). Dasselbe geschieht beim Schließen des Hauptfensters oder bei "Beenden".

**Export als Dokument...** schreibt Bäume als odt-, docx- oder PDF-Dokument; eine externe Textverarbeitung wird nicht benötigt. Im Dialog wird festgelegt:
- die Quelle (aktueller Baum insgesamt oder nur die markierten Punkte) und wie viele Ebenen unterhalb jedes markierten Punktes ausgegeben werden (nur der Punkt, eine bestimmte Zahl von Ebenen, alle);
- welche Angaben zu jedem Punkt erscheinen (Text, Notiz, Anbindung mit Seitenbereich, Pfad) und ob die Punkte numeriert werden;
- ob die angebundenen Dokumente selbst mit ausgegeben werden. PDF-Seiten werden dabei im PDF-Ziel unverändert übernommen (mit ihren Anmerkungen), in odt/docx als Bild; bei Teilseiten-Anbindungen wird der Ausschnitt ausgegeben. Texte, E-Mails (mit Bildanhängen) und Bilder werden dargestellt, nicht darstellbare Dateien durch einen Hinweis ersetzt. Dateien, die auf SeaDrive noch nicht geladen sind, werden vorab geladen.

Zur Volltextindizierung s. "Index" unten.

### Index

Die Funktionen zur Volltextindizierung sind im Hauptmenü unter "Projekt > Index" in einem eigenen Untermenü mit den Punkten "Erstellen", "Durchsuchen" und "Löschen" zusammengefasst; jeder dieser Punkte bietet wiederum "Gesamtes Projekt" (wirkt immer auf das komplette Projektverzeichnis) und "Auswahl" (wirkt auf die aktuell markierten Punkte). Aus den Kontextmenüs aller drei Bäume sind dieselben drei Funktionen zusätzlich direkt erreichbar, dort jedoch bewusst nur für die Auswahl. Der Indizierungsstand wird in allen drei Bäumen durch ein kleines Kreis-Symbol unten links am Datei- bzw. Ordner-Icon angezeigt: grün für vollständig indiziert, grau für teilweise indiziert, kein Symbol für nicht indiziert (bzw. noch nicht bekannt). Das gilt auch für Ordner, ZIP-Dateien, E-Mails und PDFs mit Anhängen sowie deren Bestandteile.

Die Inhalte von Containern werden einzeln indiziert:
- Bei einer **PDF** umfaßt die Indizierung des PDF-Knotens im Dateiverzeichnis die Seiten und alle Anhänge. Der Punkt "PageTree" bezeichnet nur die Seiten. Eine angebundene PDF im Bestands- oder Auswertungsverzeichnis umfaßt nur ihre Seiten; Anhänge sind eigene Dateien und werden gesondert angebunden und indiziert.
- Bei einer **E-Mail** bezeichnet der Knoten "Message" im Dateiverzeichnis nur den Kopf (Header) der Mail. Die angebundene Mail im Bestands- oder Auswertungsverzeichnis umfaßt den Kopf und die im Text eingebetteten Teile, nicht die Anhänge. Anhänge werden einzeln indiziert. Beim Öffnen wird dagegen jeweils die ganze Mail angezeigt, auch wenn nur der Kopf indiziert ist.
- **ZIP-Dateien** werden Eintrag für Eintrag indiziert; Ordner im ZIP zeigen ihren eigenen Stand.

**Index erstellen** fragt zunächst den OCR-Modus ab: kein OCR, vorhandenen versteckten Text prüfen und bei Bedarf ergänzen (Standardauswahl), oder vorhandenen versteckten Text löschen und die Seite neu erkennen. Die Indizierung läuft danach im Hintergrund; ein Info-Fenster zeigt den Fortschritt und erlaubt den Abbruch (bereits Fertiggestelltes bleibt erhalten). Ist unter den ausgewählten Punkten eine Anbindung, die nicht an einer Seitengrenze beginnt oder endet (z.B. nur die untere Hälfte einer Seite), erscheint statt dessen eine Fehlermeldung, da die Indizierung stets die ganze Seite erfasst. Bereits Indiziertes wird nicht noch einmal gelesen; Bilder, Programme und ähnliche nicht indizierbare Dateien werden übergangen. Ist eine der betroffenen PDFs gerade in einem Viewer geöffnet, wird dies vor dem Start mitgeteilt; die betroffenen Dateien können dann ausgelassen werden (OCR verändert die Datei). Passwortgeschützte Teile werden übersprungen und am Ende gemeldet (s. "Passwortgeschützte Dateien").

**Index durchsuchen** prüft bei einer Auswahl zunächst, ob alle betroffenen Seiten bereits vollständig indiziert sind; bei Lücken erscheint eine Liste der unvollständigen Dateien mit den Optionen "Jetzt nachindizieren", "Trotzdem suchen" oder "Abbrechen". Die eigentliche Suchmaske enthält ein Feld "Suchbegriff:" sowie ein optionales Feld "Im Kontext von:"; ist Letzteres gefüllt, müssen beide Begriffe im selben Textabschnitt vorkommen. Enthält der Suchbegriff ein Leerzeichen, wird er als zusammenhängende Wortfolge gesucht. Sonderzeichen wie Bindestrich, Punkt oder Anführungszeichen dürfen im Suchbegriff vorkommen. Gesucht wird nur im Inhalt der Dateien; nach Dateinamen sucht die "Dateisuche" (s.u.). Treffer erscheinen in einer Ergebnisliste (Datei/Seite/Fundstelle), bei sehr vielen Treffern nur die ersten 5000 (der Titel weist darauf hin; dann den Suchbegriff eingrenzen). Doppelklick springt an die Fundstelle im internen Viewer bzw. in der jeweiligen Dateivorschau. Aus dem Ergebnisfenster heraus lassen sich markierte Treffer als Kopie in das Auswertungsverzeichnis übernehmen, sofern dieses gerade aktiv ist. Die Suche öffnet oder lädt selbst keine Dateien.

**Index löschen** entfernt gezielt wieder Index-Daten, etwa um eine fehlerhafte Texterkennung rückgängig zu machen oder Platz zu sparen. Betroffen sind ausschließlich die Index-Daten selbst; weder die Dateien noch im Bestands- oder Auswertungsverzeichnis angelegte Anbindungen werden dabei verändert oder gelöscht - diese verlieren lediglich ihr Indizierungs-Symbol und liefern in der Indexsuche keine Treffer mehr, bis neu indiziert wird. Vor dem eigentlichen Löschen wird stets zurückgefragt, da bereits geleistete OCR- und Indizierungsarbeit dabei verloren geht. Wie bei "Index erstellen" ist die Auswahl einer nicht seitengenauen Anbindung nicht zulässig.

Der Index wird pro Projektverzeichnis in der Datei ".sond_index.db" gespeichert. Ist er beschädigt oder soll er neu aufgebaut werden, kann er mit "Index löschen > Gesamtes Projekt" (oder durch Löschen der Datei bei geschlossenem Projekt) zurückgesetzt werden.

### Passwortgeschützte Dateien

Passwortgeschützte ZIP-Einträge und PDFs sind im Dateiverzeichnis mit einem Schloß gekennzeichnet (grün, sobald entsperrt). Wird so eine Datei geöffnet, angebunden, kopiert oder exportiert, fragt zond das Passwort ab; mit "Überspringen" bzw. "Alle überspringen" wird die Datei bei dieser Aktion ausgelassen. Einmal eingegebene Passwörter merkt sich zond bis zum Schließen des Projekts (nur im Arbeitsspeicher). Im Kontextmenü des Dateiverzeichnisses entfernt "Dauerhaft entsperren" den Schutz aus der Datei selbst (bei ZIP-Einträgen im Archiv, bei PDFs in der Datei); wurde der Schutz entfernt, ist keine Passwortabfrage mehr nötig.

Beim Erstellen des Index werden passwortgeschützte Teile zunächst übersprungen. Anschließend bietet zond an, sie (nach Eingabe der Passwörter) dauerhaft zu entsperren und gezielt nachzuindizieren. Was gesperrt bleibt, wird am Ende gemeldet. Passwortgeschützte Dateien mit Anbindung in Bestands- und Auswertungsverzeichnis werden dort nicht gekennzeichnet; das Passwort wird beim Öffnen abgefragt.

### SeaDrive

Liegt das Projekt in einem SeaDrive-Laufwerk (Windows), unterscheidet zond Dateien, die lokal vorhanden sind, von solchen, die nur in der Cloud liegen. Nicht geladene Dateien sind im Dateiverzeichnis durch ein Symbol am Datei-Icon erkennbar, Ordner zeigen den Stand ihres Inhalts (vollständig geladen, teilweise, nur online, immer verfügbar). In der Titelleiste steht der Gesamtstand der Synchronisation. Das Untermenü "Projekt > SeaDrive" (und das Kontextmenü des Dateiverzeichnisses) bietet "Immer offline verfügbar", "Offline verfügbar aufheben" und "Cache leeren", jeweils für das gesamte Projekt oder die Auswahl.

Ein Doppelklick auf eine nicht geladene Datei lädt sie im Hintergrund; ein zweiter Doppelklick zeigt den Fortschritt. Aktionen, die eine Datei lesen müssen (Öffnen, Kopieren, Export, Indizieren, Sprung aus der Indexsuche), laden fehlende Dateien vorab in einem Fortschrittsfenster mit "Abbrechen". Scheitert der Download, meldet zond nur "<Dateiname> - Download gescheitert"; dann muß geklärt werden, ob SeaDrive läuft und der Server erreichbar ist. Nicht geladene Dateien lassen sich nicht anbinden: erst per Doppelklick laden, dann anbinden. Nicht geladene ZIP-Dateien und E-Mails zeigen einen Aufklapp-Pfeil; ein Klick darauf lädt die Datei und klappt sie danach auf. Die Dateisuche überspringt nicht geladene Container (die Zahl wird gemeldet).

Beim Öffnen des Projekts werden die Projektdatei und die Index-Datei auf dem Laufwerk "festgehalten", damit sie verfügbar bleiben.

## Baumansichten – Gemeinsamkeiten

Alle drei Bäume (Dateiverzeichnis, Bestandsverzeichnis, Auswertungsverzeichnis) teilen sich folgendes Verhalten:

- Mehrfachauswahl von Zeilen ist möglich; dabei können jedoch nicht gleichzeitig ein Knoten und einer seiner Vor- oder Nachfahren markiert sein.
- Rechtsklick auf einen Eintrag öffnet ein Kontextmenü mit den für die jeweilige Ebene zulässigen Operationen. Ein Klick auf eine noch nicht selektierte Zeile setzt zuvor den Cursor auf diese Zeile.
- Der Zeilentext ist per Inline-Bearbeitung änderbar: ein einfacher Klick auf den Text der bereits selektierten (fokussierten) Zeile startet die Bearbeitung. Nur ein Doppelklick auf das Icon löst "Öffnen" aus (s.u.), da nur dort keine Bearbeitung ansteht. Im Bestands- und Auswertungsverzeichnis wird die Textänderung sofort in der Arbeitskopie festgehalten.
- Ausgeschnittene, aber noch nicht eingefügte Zeilen werden ausgegraut dargestellt; die aktuelle Cursor-Zeile ist unterstrichen.
- **Es gibt keine Drag-&-Drop-Unterstützung.** Verschieben, Kopieren und Anbinden von Knoten erfolgt ausschließlich über die Menü- bzw. Tastaturbefehle Kopieren/Ausschneiden/Einfügen.
- Bei fokussierter Baumansicht öffnet das Tippen einer beliebigen druckbaren Taste (ohne Strg) automatisch ein Suchfeld (s. "Suchen" unten).
- Im Bestands- und Auswertungsverzeichnis werden Zeilen, denen bereits ein Notiztext hinterlegt ist, farblich hervorgehoben.
- Hat ein Baum viele Zeilen, kann das Aufklappen (besonders in SeaDrive-Verzeichnissen) einen Moment dauern; der Mauszeiger zeigt dann die Sanduhr. Wird "alles darunter aufklappen" verwendet (Taste *, Umschalt+Pfeil rechts, Menü Ansicht), werden Links, die auf einen übergeordneten Punkt zurückverweisen, nur eine Ebene tief geöffnet, damit das Aufklappen endet.

Folgende Bearbeiten-Funktionen gibt es prinzipiell in allen drei Bäumen, mit je nach Baum unterschiedlicher Wirkung (Einzelheiten in den jeweiligen Abschnitten unten):

- **Kopieren** und **Ausschneiden** merken sich zunächst nur die markierten Zeilen, ohne etwas zu verändern.
- **Einfügen** (gleiche Ebene / Unterebene) wird erst dadurch wirksam. Der Zielknoten darf dabei nie ein Abkömmling der zu verschiebenden/kopierenden Auswahl sein. Wird innerhalb desselben Baums ausgeschnitten und eingefügt, wird der Knoten in jedem Baum tatsächlich verschoben; was Einfügen einer Kopie bzw. das Einfügen aus einem anderen Baum bewirkt, unterscheidet sich dagegen von Baum zu Baum erheblich (s.u.).
- **Öffnen** (Doppelklick auf das Icon einer Zeile, Menüpunkt "Öffnen"/"Öffnen mit", Tastenkürzel Strg+O) zeigt PDF-Dateien stets im internen Viewer an; bestimmte weitere Formate (Text, Bilder, ODT, DOCX, E-Mail-Bestandteile) werden über "Öffnen" ebenfalls intern angezeigt, "Öffnen mit" umgeht diese interne Anzeige. Andere Dateien werden mit der Standardanwendung des Systems geöffnet; "Öffnen mit" öffnet dafür unter Windows den systemeigenen Auswahldialog für die Anwendung. Dateien aus Containern (ZIP, E-Mail, PDF) werden dafür zunächst in eine schreibgeschützte temporäre Kopie entpackt, die nach einiger Zeit automatisch gelöscht wird; Änderungen daran gehen also verloren (eine Datei aus einem Container muß ggf. zuvor ins Dateisystem kopiert werden). Was genau als PDF-Ausschnitt angezeigt wird, bestimmt der **Umfang** (s. "Öffnen von PDF-Dateien" unten). Ein Viewer-Fenster mit identischem Inhalt wird wiederverwendet und nach vorne geholt, statt ein zweites zu öffnen; ein zusätzliches Fenster erzwingt im Bestands- und Auswertungsverzeichnis der Kontextmenüpunkt "In neuem Fenster öffnen", im Dateiverzeichnis die Umschalttaste beim Doppelklick.

### Öffnen von PDF-Dateien: Umfang und Tasten

Im Bestands- und Auswertungsverzeichnis gibt es drei Umfänge, die beim Doppelklick (bzw. Strg+O) über die gehaltene Taste gewählt werden:

| Taste beim Doppelklick | Umfang |
|---|---|
| keine | **Ganze Anbindung**: die gesamte am Punkt angebundene Datei bzw. der gesamte angebundene Abschnitt. Ist der angeklickte Punkt ein Unterabschnitt einer größeren Anbindung, wird deren Umfang angezeigt und an den angeklickten Unterabschnitt gesprungen. Im Auswertungsverzeichnis wird die Anbindung über das Original bzw. Linkziel ermittelt. |
| Umschalt | **Auszug**: die Anbindungen unter dem übergeordneten Punkt werden zu einem zusammenhängenden "virtuellen PDF" zusammengefaßt; die angeklickte Stelle erscheint darin als ein Teil unter mehreren, und der Viewer springt dorthin. |
| Strg | **Nur Section/Anbindung**: ausschließlich der angeklickte Abschnitt selbst. Bei gleichzeitig gehaltener Umschalttaste gilt Strg. |

Zusätzlich kann mit Alt an das Ende statt an den Anfang des angezeigten Teils gesprungen werden; Alt läßt sich mit jedem Umfang kombinieren. Punkte ohne eigenen Inhalt (reine Strukturpunkte) öffnen unabhängig von den Tasten immer den Auszug ihrer Kinder.

Der Elternknoten des Auszugs ist im Bestandsverzeichnis der Elternknoten der Anbindung (bei einer Section unterhalb der Anbindung also nicht deren unmittelbarer Elternknoten, sondern der der Anbindung selbst). Im Auswertungsverzeichnis kommt es auf die Stelle des Klicks an (bei einem Link zunächst auf dessen Ziel). Gibt es keinen Elternknoten (oberste Ebene), wird statt des Auszugs die ganze Anbindung geöffnet.

Ein zusätzliches Viewer-Fenster wird im Bestands- und Auswertungsverzeichnis über das Kontextmenü angefordert: "In neuem Fenster öffnen" mit den Untereinträgen "Ganze Anbindung", "Auszug" und "Nur Section" (Umfang wie in der Tabelle). Im Dateiverzeichnis gibt es keine Auszüge; dort entspricht der Doppelklick ohne Taste der ganzen Datei, mit Strg dem angeklickten Abschnitt, und Umschalt öffnet ein neues Viewer-Fenster.

**Löschen** entfernt den markierten Knoten **ohne Sicherheitsabfrage** - in allen drei Bäumen, im Dateiverzeichnis u.a. auch für einzelne Dateien innerhalb eines ZIP-Archivs oder von E-Mail-Anhängen. Bei reinen Strukturpunkten im Bestandsverzeichnis werden zuvor alle Unterpunkte rekursiv mitgelöscht. Ist der Punkt oder die zugehörige Datei an anderer Stelle (Auswertungsverzeichnis-Kopie) noch in Verwendung, wird das Löschen für diesen Knoten übersprungen, um verwaiste Kopien zu vermeiden. Ein Link, der nicht der Kopf ist, wird beim Löschen ignoriert.

Im Bestands- und Auswertungsverzeichnis stehen zusätzlich folgende, dort identisch wirkende Funktionen zur Verfügung (im Dateiverzeichnis nicht vorhanden):

**Zu Ursprung springen** navigiert je nach Art des Punktes zum zugehörigen Ausgangspunkt: bei einem Link zum Linkziel, bei einer Kopie im Auswertungsverzeichnis zum Original im Bestandsverzeichnis, bei einer angebundenen Datei/einem Abschnitt zur entsprechenden Stelle im Dateiverzeichnis (das dafür bei Bedarf automatisch eingeblendet wird).

**Herkunft und Verwendung** (Strg+Umschalt+J, nur im Hauptmenü) zeigt zum markierten Punkt in einem eigenen Fenster, woher er stammt und wo er überall verwendet wird (Ursprung im Bestandsverzeichnis, Kopien und Links im Auswertungsverzeichnis). Ein Doppelklick springt zum jeweiligen Punkt.

**Suchen** öffnet ein Suchfeld (s.o.); ab drei eingegebenen Zeichen und Enter wird gesucht. Durchsucht werden gleichzeitig Dateipfad, Zeilentext **und der Notiztext** aller Punkte, nicht nur der sichtbare Baumtext. Treffer erscheinen in einem eigenen Ergebnisfenster, geordnet nach ihrem Ursprung; Doppelklick springt zur Fundstelle. Markierte Treffer lassen sich als Kopie in das Auswertungsverzeichnis übernehmen.

**Icon ändern** weist allen markierten Zeilen ohne weitere Rückfrage eines der folgenden Icons zu: Punkt, Ordner, Datei, PDF-Datei, PDF, Anbindung, Akte, Ausführbar, Text, Writer/Word, PowerPoint, Tabelle, Bild, Video, Audio, E-Mail, HTML, Durchsuchung, Ort, TKÜ, Wichtig, Observation, CD, Person, Personen sowie die Farbmarkierungen Orange, Blau, Rot, Grün, Türkis und Magenta.

### Tastenkürzel im Hauptfenster

| Tastenkombination | Wirkung |
|---|---|
| Strg+Q | Programm beenden |
| Strg+P | Punkt einfügen, gleiche Ebene |
| Strg+Umschalt+P | Punkt einfügen, Unterebene |
| Strg+C | Kopieren |
| Strg+X | Ausschneiden |
| Strg+V | Einfügen, gleiche Ebene |
| Strg+Umschalt+V | Einfügen, Unterebene |
| Strg+L | Als Link einfügen, gleiche Ebene |
| Strg+Umschalt+L | Als Link einfügen, Unterebene |
| Strg+Entf | Löschen |
| Strg+J | Zu Ursprung springen |
| Strg+Umschalt+J | Herkunft und Verwendung |
| Strg+O | Öffnen |
| Umschalt (beim Öffnen im Bestands-/Auswertungsverzeichnis) | Auszug (virtuelles PDF aus den Anbindungen unter dem Elternpunkt) |
| Strg (beim Öffnen im Bestands-/Auswertungsverzeichnis) | nur die angeklickte Section/Anbindung selbst anzeigen; gewinnt gegen Umschalt |
| Umschalt (beim Öffnen im Dateiverzeichnis) | stets neues Viewer-Fenster öffnen |
| Strg (beim Öffnen im Dateiverzeichnis) | nur den angeklickten Abschnitt statt der ganzen Datei anzeigen |
| Alt (beim Öffnen aus dem Baum) | an das Ende statt an den Anfang des angezeigten Abschnitts springen |

Einzelheiten zum Öffnen s. "Öffnen von PDF-Dateien: Umfang und Tasten" oben. Eine beliebige druckbare Taste öffnet das Suchfeld (s.o.).

## Dateiverzeichnis

Zeigt den Inhalt des Projektverzeichnisses als Dateibaum (s. "Design" oben); zu PDF-Dateien werden zusätzlich die dort bereits definierten Abschnitte angezeigt. Dateien, die von außerhalb von zond neu in das oberste Verzeichnis des Projekts gelegt werden, erscheinen von selbst; in tieferen Verzeichnissen genügt Zu- und Aufklappen. Das Löschen oder Umbenennen von Dateien außerhalb von zond wird im Baum nicht nachgeführt. Dateien und Ordner, deren Name mit einem Punkt beginnt (z.B. die Projekt- und Index-Datei), werden nicht angezeigt.

Im Kontextmenü stehen die üblichen Operationen auf Dateisystemebene zur Verfügung (kopieren, löschen, verschieben, umbenennen, Unterverzeichnisse anlegen), außerdem der Abschnitt zur SeaDrive-Synchronisation (s. "SeaDrive"), "Dauerhaft entsperren" für passwortgeschützte Dateien und "Eingang".

Von den oben beschriebenen gemeinsamen Bearbeiten-Funktionen wirken **Kopieren**, **Ausschneiden** und **Einfügen** im Dateiverzeichnis - anders als im Bestands- und Auswertungsverzeichnis - als gewöhnliche Dateisystem-Operationen (Datei bzw. Verzeichnis kopieren oder verschieben). Ein Verzeichnis kann dabei nicht in sich selbst kopiert werden. Beim Kopieren aus einem Container (ZIP, E-Mail, PDF-Anhang) in das Dateisystem werden Namen, die Windows nicht zuläßt, angepaßt (unzulässige Zeichen werden zu "_", Punkte und Leerzeichen am Ende entfallen, bei gleichen Namen wird " (2)" usw. angehängt). In ZIP-Dateien lassen sich Einträge und Ordner innerhalb desselben Archivs umbenennen und verschieben sowie neue Ordner anlegen; das Einfügen aus dem Dateisystem in eine ZIP-Datei oder in eine E-Mail sowie das Verschieben zwischen zwei Archiven ist nicht möglich. Das Kopieren und Verschieben von Dateien, die noch nicht von SeaDrive geladen sind, startet zunächst deren Download.

Unabhängig davon können aus dem Dateiverzeichnis kopierte oder ausgeschnittene Dateien/Verzeichnisse auch in das Bestands- oder Auswertungsverzeichnis eingefügt werden; dort werden sie dann "angebunden" (neuer Anbindungsknoten je Datei, bei Verzeichnissen rekursiv mit Strukturpunkten je Unterordner); bereits angebundene Dateien werden dabei übersprungen und im Info-Fenster gemeldet.

**Öffnen**: Bei einer PDF-Datei wird stets die gesamte Datei angezeigt; mit gedrückter Strg-Taste wird stattdessen nur der angeklickte Abschnitt selbst angezeigt (ist ein Abschnitt bereits selbst angeklickt, springt der Viewer ohne Strg an dessen Anfang bzw. mit gedrückter Alt-Taste an dessen Ende). Umschalt öffnet ein neues Viewer-Fenster. Auszüge gibt es in diesem Baum nicht.

**Dateisuche** (Hauptmenü "Projekt > Dateisuche ..." oder Kontextmenü des Dateiverzeichnisses) sucht nach Dateinamen (nicht nach Inhalten). Im Dialog werden festgelegt: der Suchtext, die Art des Vergleichs (Name enthält / ganzer Name / Muster mit * und ?), die Beachtung der Groß-/Kleinschreibung, ob Dateien und/oder Verzeichnisse gesucht werden, ob auch in Containern (ZIP, PDF-Anhänge, E-Mails) gesucht wird (Voreinstellung: nein) und ob das gesamte Verzeichnis oder nur die markierten Punkte durchsucht werden. Die Treffer erscheinen in einer Liste; Doppelklick springt zur Datei im Baum. Die Einstellungen bleiben bis zum Programmende erhalten.

**Eingang**: Zu Dateien und Ordnern kann ein Eingangsdatum samt Art des Eingangs festgehalten werden. Das Kontextmenü "Eingang" bietet "Setzen", "Entfernen" und "Neu einlesen". Der Baum zeigt das Eingangsdatum in einer Spalte und lässt sich über den Spaltenkopf danach sortieren. Ein Ordner mit Eingangsdatum gibt dieses an alle darin liegenden Dateien weiter, soweit diese keinen eigenen Eintrag haben; ohne Eintrag gilt das Änderungsdatum der Datei. Beim Löschen, Umbenennen, Verschieben und Kopieren innerhalb von zond bleibt der Eintrag erhalten. Für Dateien in Containern kann kein Eingang gesetzt werden. Der Eingang ist Teil der Akte (Bibliothek) und steht damit allen Nutzern zur Verfügung, die dieselbe Akte verwenden.

## Bestandsverzeichnis

**Punkt einfügen** (gleiche Ebene / Unterebene) legt sofort, ohne Namensabfrage, einen neuen Strukturpunkt mit dem Text "Neuer Punkt" an; der Name wird anschließend per Inline-Bearbeitung der Zelle vergeben. Punkte können nicht als Unterpunkt einer angebundenen Datei oder eines Links (außer dessen Kopf) eingefügt werden.

**Einfügen** bindet aus dem Dateiverzeichnis kopierte/ausgeschnittene Dateien bzw. Verzeichnisse an (s.o.). Wird dagegen eine im Bestandsverzeichnis selbst kopierte (nicht ausgeschnittene) Auswahl eingefügt, geschieht nichts - hier gilt die Regel, dass jede Datei/jeder Abschnitt nur einmal im Bestandsverzeichnis vorkommen darf. Ausschneiden und Einfügen innerhalb des Bestandsverzeichnisses verschiebt den Knoten wie gewohnt. Dateien, die auf SeaDrive noch nicht geladen sind, können nicht angebunden werden (erst per Doppelklick laden). Container-Dateien (ZIP, E-Mail, PDF mit Anhängen) werden mit ihren Bestandteilen angebunden, soweit diese für sich angebunden werden können.

**Als Link einfügen** ist im Bestandsverzeichnis wirkungslos (nur im Auswertungsverzeichnis nutzbar, s.u.).

**Anbindung entfernen** unterscheidet sich von "Löschen": Es wird nur der Anbindungspunkt selbst entfernt, seine Unterpunkte bleiben erhalten und rücken eine Ebene auf.

**Öffnen**: Ohne Taste wird die ganze Anbindung angezeigt, auch wenn der angeklickte Punkt ein Unterabschnitt einer größeren Anbindung ist (der Viewer springt dann an dessen Stelle). Umschalt öffnet den Auszug: die Anbindungen unter dem Elternknoten der Anbindung werden zu einem virtuellen PDF zusammengefaßt; ohne Elternknoten wird die ganze Anbindung geöffnet. Strg zeigt nur den angeklickten Abschnitt selbst. Ein Punkt ohne eigenen Inhalt (Strukturpunkt) öffnet immer den Auszug seiner Kinder. Mit Alt wird an das Ende statt an den Anfang gesprungen. Ein neues Fenster liefert "In neuem Fenster öffnen" im Kontextmenü (s. "Öffnen von PDF-Dateien: Umfang und Tasten").

## Auswertungsverzeichnis

**Punkt einfügen** legt wie im Bestandsverzeichnis einen neuen Strukturpunkt an (s.o.); die Beschränkungen des Bestandsverzeichnisses gelten hier nicht.

**Einfügen** einer im Auswertungsverzeichnis selbst kopierten Auswahl erzeugt hier - anders als im Bestandsverzeichnis - einen echten neuen Knoten (rekursiv inkl. Unterpunkte); es entsteht also eine unabhängige zweite Kopie. Ausschneiden und Einfügen verschiebt wie gewohnt den Knoten.

**Als Link einfügen** (gleiche Ebene / Unterebene) legt keine Kopie, sondern eine Referenz auf den Originalknoten an (im Auswertungs- oder Bestandsverzeichnis); Original und Link bleiben dadurch synchron – Änderungen am Original (Text, Unterpunkte) erscheinen auch am Link. Verweist die Quelle bereits selbst auf einen Link, wird direkt auf dessen Ziel verwiesen, damit keine Ketten entstehen. Ausschneiden und "Als Link einfügen" lassen sich nicht kombinieren. Verlinkte Punkte werden kursiv dargestellt, der "Kopf" eines Links (das Original des Links, an dem gelöscht/verschoben werden kann) zusätzlich violett.

**Öffnen**: Die Umfänge sind dieselben wie im Bestandsverzeichnis (s. "Öffnen von PDF-Dateien: Umfang und Tasten"); bei einem Link wird zunächst dessen Ziel betrachtet:

- Ohne Taste wird die ganze Anbindung des Ziels geöffnet. Sie wird über das Original im Bestandsverzeichnis ermittelt, nicht über den Elternknoten der angeklickten Stelle.
- Mit Umschalt wird der Auszug geöffnet. Maßgeblich ist der Elternknoten der angeklickten Stelle (nicht der des Linkziels): Ist dieser ein Strukturpunkt, werden dessen unmittelbare Kinder - soweit PDFs oder Abschnitte - zu einem virtuellen PDF zusammengefaßt, in dem die angeklickte Anbindung ein Teil unter mehreren ist. Ist der Elternknoten selbst eine Anbindung, oder gibt es keinen Elternknoten (oberste Ebene), wird stattdessen die ganze Anbindung geöffnet.
- Mit Strg wird nur der angeklickte Abschnitt selbst angezeigt (Strg gewinnt gegen Umschalt).
- Ist das Ziel ein Strukturpunkt ohne eigenen Inhalt, wird immer der Auszug seiner unmittelbaren Kinder geöffnet.
- Mit Alt wird an das Ende statt an den Anfang des angezeigten (Teil-)Abschnitts gesprungen.

## Notizfeld

Zu jedem markierten Punkt kann im Notizfeld neben den Baumansichten ein Freitext hinterlegt werden. Über den Pin-Knopf läßt sich der angezeigte Text an einem Punkt festhalten, während im Baum weiter navigiert wird; der danebenliegende Knopf springt zur angepinnten Zeile zurück (dieser Knopf ist erst aktiv, wenn gepinnt wurde).

## Ansicht, Extras, Einstellungen, Hilfe

Das Menü "Ansicht" klappt die Baumstruktur vollständig oder ausgehend vom aktuellen Zweig auf bzw. wieder zu und lädt die Ansicht neu.

**Extras > Datenbank prüfen...** untersucht die Projektdatei auf Unstimmigkeiten (z.B. Punkte ohne Zusammenhang, doppelt angebundene Dateien, angebundene Dateien, die nicht mehr vorhanden sind, absolute statt relative Dateipfade) und zeigt sie in einer Liste an. Zu jedem Befund kann eine Aktion gewählt werden (z.B. Löschen, an einer Sammelstelle "Wiedergefundene Knoten" ablegen, Pfad in einen relativen umwandeln); "Standard vorschlagen" belegt sie vor, zunächst steht überall "Nichts tun". Vor dem Ausführen wird eine Sicherungskopie der Projektdatei angelegt. Die Prüfung, ob angebundene Dateien noch vorhanden sind, läuft nur auf Wunsch (Häkchen im Fenster), da sie bei großen Projekten dauern kann. Beim Öffnen eines Projekts weist zond selbst auf Befunde hin, bei denen eine Aktion möglich ist. (Der Menüpunkt "Test" hat keine Bedeutung für den normalen Gebrauch.)

**Extras > XJustiz-Import (beA-Akteneinsicht)...** übernimmt die Dokumente einer XJustiz-Nachricht in das Bestandsverzeichnis, geordnet unter einem neuen Strukturpunkt "<Produktname> <Datum Uhrzeit>".

Unter "Einstellungen" lassen sich der Zoomfaktor des internen Viewers und das automatische Speichern an- bzw. abschalten. "Hilfe" enthält den Über-Dialog (Versionsnummer, bei Entwicklungsständen mit Build-Kennung) sowie die Update-Funktion (s.u.).

# Viewer

Der in zond integrierte PDF-Viewer zeigt den zu einem Punkt des Dateiverzeichnisses, Bestands- oder Auswertungsverzeichnisses gehörenden Abschnitt einer PDF-Datei an (s. "Öffnen" bei den jeweiligen Bäumen oben) und dient zugleich dazu, neue Abschnitte innerhalb einer PDF-Datei zu definieren.

### Anzeige und Bedienelemente

Die Seiten werden fortlaufend in einer scrollbaren Ansicht dargestellt. Über ein Eingabefeld in der Titelleiste kann direkt zu einer Seite gesprungen werden. Eine ein- und ausblendbare Miniaturansicht (Thumbnails) erlaubt die Mehrfachauswahl von Seiten für die unten beschriebenen Seitenoperationen. Der Zoomfaktor läßt sich über ein Eingabefeld zwischen 10 % und 400 % einstellen. Es gibt keine Tastatur-Navigation über Pfeiltasten oder Bild-hoch/-runter; die Navigation erfolgt über Scrollleiste/Mausrad, das Seitenzahlfeld oder Klick auf ein Thumbnail. Ein eigenes Rechtsklick-Kontextmenü besitzt der Viewer nicht – sämtliche Funktionen sind über die Werkzeugleiste bzw. deren Menü-Knopf erreichbar.

**Textsuche:** Das Suchfeld in der Titelleiste durchsucht das Dokument vorwärts (Enter) oder rückwärts (Umschalt+Enter) und hebt Treffer farblich hervor. Neben dem Feld steht, wo man sich befindet (z.B. "S. 12 · 2/5"); ein Pfeil-Symbol zeigt, daß die Suche am Ende des Dokuments wieder von vorn begonnen hat. Ein Wort, das am Zeilenende mit Silbentrennung umbrochen ist, wird als ein Treffer gefunden. Mit dem Häkchen "ä=a" werden Umlaute und Akzente nicht unterschieden (Voreinstellung: aus). Enthält der Suchbegriff einen Bindestrich ("E-Mail"), findet die Suche auch Schreibweisen mit und ohne Trennung. Bei langen Dokumenten läuft die Suche im Hintergrund und kann durch Escape, einen neuen Klick auf die Suche oder eine Änderung des Suchtextes abgebrochen werden. Findet nichts, erscheint "Kein Treffer".

In der Werkzeugleiste kann zwischen den Werkzeugen Zeiger, Textmarker, Unterstreichen und Kommentar (Notiz) gewählt werden. Mit gedrückter linker Maustaste wird – je nach Werkzeug – Text markiert und farblich hervorgehoben bzw. unterstrichen, eine Notiz an der angeklickten Stelle eingefügt, oder – bei aktivem Zeiger-Werkzeug außerhalb von Text – die Ansicht per Ziehen verschoben. Eine eigene Farbauswahl für Markierungen gibt es nicht. Markierter Text kann über das Menü ("Text kopieren") in die Zwischenablage kopiert werden.

Eine Notiz wird durch einfachen Klick mit aktivem Kommentar-Werkzeug erzeugt und öffnet sofort ein Bearbeitungsfenster mit einem einzelnen Mehrzeilen-Textfeld; beim Schließen wird die Änderung übernommen. Beim bloßen Überfahren einer bestehenden Notiz mit der Maus wird ihr Inhalt angezeigt. Notizen lassen sich per Ziehen verschieben; würde dies dazu führen, dass die Notiz in einem anderen, gerade geöffneten Abschnitt erscheint oder verschwindet, wird die Verschiebung verworfen und der Abschnitt muss zuvor geschlossen werden. Eine angeklickte Markierung, Unterstreichung oder Notiz kann mit der Entf-Taste gelöscht werden; physisch entfernt wird sie erst beim Speichern.

In der Werkzeugleiste befinden sich eigene Knöpfe zum Speichern (erst aktiv, sobald ungespeicherte Änderungen vorliegen) und Drucken. Über den Menü-Knopf sind zudem die folgenden Seitenoperationen erreichbar:

- **Seiten kopieren / ausschneiden** übernimmt die in der Thumbnail-Leiste markierten Seiten samt ihren Anmerkungen in ein projektweites Zwischenspeicher-Dokument; "Ausschneiden" löscht anschließend zusätzlich die Originalseiten (nicht möglich bei Seiten, die Teil einer Anbindung sind).
- **Seiten drehen** fragt zunächst den Winkel ab (90° im Uhrzeigersinn, 180°, 90° gegen den Uhrzeigersinn) und danach, auf welche Seiten dieser angewendet werden soll (alle, markierte, oder eine frei eingegebene Seitenauswahl, z.B. "1-3,5,7-9").
- **Seiten löschen** fragt ebenso die betroffenen Seiten ab (hier ohne die Option "alle"); Seiten, die Teil einer bestehenden Anbindung sind, können nicht gelöscht werden, ebensowenig die letzte verbleibende Seite eines Dokuments.
- **OCR** erkennt für die abgefragte Seitenauswahl (hier inkl. Option "alle") unsichtbaren Text mittels Tesseract fest auf Deutsch (keine Sprachauswahl) und schreibt ihn in die PDF-Seite ein, damit sie durchsuch- und kopierbar wird. Enthält eine Seite bereits eine Textebene, wird gefragt, ob sie verworfen und neu erkannt oder die Seite übersprungen werden soll; mit dem Häkchen "Für alle weiteren Seiten übernehmen" gilt die Wahl für den Rest. Ein Info-Fenster mit fortlaufendem Protokoll und Abbrechen-Knopf zeigt den Fortschritt; der Viewer bleibt dabei bedienbar. Bei Abbruch bleiben bereits verarbeitete Seiten erhalten. Eine zu Unrecht quer erkannte Seite wird dabei automatisch gedreht.
- Der Menüpunkt "Entnehmen" ist als Platzhalter für ein geplantes Feature angelegt, aber noch nicht umgesetzt.

Sämtliche Änderungen (Seiten eingefügt/gelöscht/gedreht, OCR, Notizen/Markierungen) werden zunächst nur vorgemerkt und wirken sich erst beim Speichern tatsächlich auf die Datei aus; ein Rückgängig-Machen einzelner Schritte (Undo) gibt es nicht – wird der Viewer ohne Speichern geschlossen, werden die vorgemerkten Änderungen verworfen und die Originaldatei bleibt unverändert. Speichern überschreibt die Originaldatei (bzw. bei eingebetteten PDFs deren Containerdatei) direkt; es wird keine neue Datei angelegt. Beim Schließen eines Viewers mit ungespeicherten Änderungen wird nachgefragt, ob gespeichert werden soll. Dasselbe PDF kann in mehreren Viewer-Fenstern (z.B. als ganze Datei und als Abschnitt) gleichzeitig geöffnet sein; Änderungen in einem Fenster erscheinen in den anderen sofort. Wird beim Löschen oder Einfügen von Seiten die Seitennumerierung verschoben, rechnet zond die Seitenangaben bestehender Anbindungen automatisch um.

### Abschnitte anlegen

Ein neuer Abschnitt (eine "Anbindung") wird direkt im Viewer durch zwei aufeinanderfolgende Doppelklicks definiert: Der erste Doppelklick markiert den Anfang, der zweite das Ende des Abschnitts. Im Anschluß wird automatisch ein neuer Punkt in der Baumansicht angelegt, dessen Bezeichnung sich aus der Seiten- bzw. Positionsangabe ergibt, und das Hauptfenster in den Vordergrund geholt.

Standardmäßig wird seitengenau markiert, d.h. der Abschnitt beginnt bzw. endet jeweils am Anfang oder Ende einer vollständigen Seite. Wird beim Doppelklick zusätzlich die Umschalttaste gehalten, erfolgt die Markierung stattdessen punktgenau an der angeklickten Stelle innerhalb der Seite. Eine bereits gesetzte, aber noch nicht abgeschlossene Startmarkierung kann über den Knopf "Anbindung Anfang löschen" in der Werkzeugleiste zurückgesetzt werden. Auf einer frisch eingefügten, noch nicht gespeicherten Seite kann keine Anbindung angelegt werden.

Seiten, die Teil einer bestehenden Anbindung sind, können nicht gelöscht werden, solange die Anbindung besteht.

### Tastenkürzel im Viewer

| Tastenkombination | Wirkung |
|---|---|
| Entf | angeklickte Markierung/Notiz löschen |
| Strg+C | Seiten kopieren |
| Strg+X | Seiten ausschneiden |
| Enter / Umschalt+Enter (im Suchfeld) | nächster / vorheriger Treffer |
| Escape (im Suchfeld) | laufende Suche abbrechen |
| Umschalt (beim Doppelklick) | Abschnitt punktgenau statt seitengenau markieren |
| Alt (beim Sprung zu einer Fundstelle der Volltextsuche) | Zielposition eine Bildschirmseite höher anzeigen |

Die Wirkung von Umschalt, Strg und Alt beim Öffnen aus einem der drei Bäume ist oben unter "Öffnen von PDF-Dateien: Umfang und Tasten" beschrieben.

### Seiten einfügen

Aufgerufen über den Menü-Knopf der Werkzeugleiste. Der Dialog "Seiten einfügen:" fragt zunächst die Zielposition über ein einzelnes Eingabefeld "nach Seite:" ab (0 = vor der ersten Seite) und bietet danach zwei Quellen an: **"Datei"** öffnet einen Dateiauswahl-Dialog für eine beliebige andere PDF-Datei, deren Seiten eingefügt werden (ist die gewählte Datei kein PDF, erscheint die Meldung "Keine PDF-Datei"); **"Clipboard"** fügt zuvor mit "Seiten kopieren"/"Ausschneiden" gemerkte Seiten ein und ist nur wählbar, wenn dieses Zwischenspeicher tatsächlich gefüllt ist.

Ist das aktuell im Viewer angezeigte Dokument ein "virtuelles PDF" (aus mehreren Abschnitten zusammengesetzt), ist Einfügen im derzeitigen Stand nicht möglich ("Virtuelles PDF - Einfügen noch nicht implementiert"). Außerdem gilt:

Werden Seiten vor der ersten oder nach der letzten (angezeigten) Seite eingefügt (Position = 0 oder Position = letzte Seitenzahl), so werden sie am Beginn oder am Ende des im PDF-Viewer angezeigten Dokuments bzw. Abschnitts eingefügt; d.h. der Abschnitt "wächst". Einfügen vor der ersten Seite ist dabei nur möglich, wenn der angezeigte Abschnitt exakt am Seitenanfang beginnt, Einfügen nach der letzten Seite nur, wenn er exakt am Seitenende endet – andernfalls erscheint eine entsprechende Fehlermeldung. Werden Seiten hingegen innerhalb des Dokuments oder Abschnitts eingefügt und befindet sich die Position, an der eingefügt werden soll, unmittelbar am Anfang oder Ende eines (Unter-)Abschnitts, so werden die Seiten nach oder vor diesem Abschnitt eingefügt.

`Beispiel 1: Geöffnet ist die gesamte PDF-Datei. Diese enthält einen Abschnitt, der von Seite 1 - Seite 10 reicht. Fünf Seiten werden zu Beginn des Dokuments (nach Seite 0) eingefügt. Wirkung: Die PDF-Datei wächst um fünf Seiten. Der Abschnitt wird lediglich verschoben und beginnt nun bei Seite 6.`

`Beispiel 2: Geöffnet ist ein Abschnitt, der die Seiten 1 - 10 einer PDF-Datei umfaßt. Fünf Seiten werden zu Beginn (nach Seite 0) eingefügt. Wirkung: Der Abschnitt umfaßt jetzt die Seiten 1 - 15 der PDF-Datei, die um die fünf am Anfang eingefügten Dateien wächst.`

`Beispiel 3: Geöffnet ist die gesamte PDF-Datei. Diese enthält zwei Abschnitte, die die Seiten 1 - 10 bzw. 11 - 20 umfassen. Es werden fünf Seiten nach Seite 10 eingefügt. Wirkung: Der erste Abschnitt bleibt unverändert, der Beginn des zweiten Abschnitts wird um fünf Seiten nach hinten geschoben. Zwischen den Abschnitten befinden sich jetzt die eingefügten Seiten.`

# Update

Im Menü "Hilfe" "Update" wählen. zond fragt dazu die neueste veröffentlichte Version des Projekts ab und vergleicht sie mit der eigenen. Ist keine neuere Version vorhanden, erscheint die Meldung "Aktuelle Version installiert".

Ist eine neuere Version vorhanden, wird zunächst nachgefragt, ob sie heruntergeladen und installiert werden soll. Der Download erfolgt mit Fortschrittsanzeige und Abbrechen-Möglichkeit. Ist noch ein Projekt geöffnet, wird dessen Pfad gemerkt und das Projekt geschlossen. Ein mitgeliefertes Installationsprogramm wartet danach auf die Beendigung von zond, ersetzt die Programmdateien, richtet die Dateizuordnungen neu ein und startet zond anschließend automatisch neu – mit dem zuvor geöffneten Projekt, sofern eines offen war.

Ändert sich bei einem Update die **Haupt-Versionsnummer** (dann hat sich die Struktur der Projektdatei verändert), wird dies beim nächsten Öffnen der betroffenen Projektdatei erkannt: zond fragt "Konvertieren" ab. Wird zugestimmt, wird die Projektdatei in das aktuelle Format überführt; die ursprüngliche Datei wird nicht überschrieben, sondern im selben Verzeichnis unter ihrem bisherigen Namen mit angehängter Versionskennung gesichert (z.B. wird aus "projekt.znd" die Sicherung "projekt.zndv0"), während die konvertierte Datei fortan unter dem gewohnten Namen zur Verfügung steht.

Ein Downgrade ist nicht automatisiert und kann durch Herunterladen eines vorangegangenen Releases und dessen manuelle Installation vorgenommen werden.
