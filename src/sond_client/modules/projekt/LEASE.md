# Schreibberechtigung (Lease) einer Akte

Stand: Beschreibung des Codes in `sond_akte_lease.[ch]`, `sond_zond_lease.[ch]`,
`sond_dokumente.c`, `sond_module_projekt.c`, `src/sond_zond_ctl.[ch]` und
`src/zond/20allgemein/project.c`.

## 1. Grundidee

Genau ein Gerät darf die Projektdaten einer Akte (Projektdatei `.ZND`, Index-DB) schreiben. Die
Berechtigung ist ein Knoten mit dem Label `ProjektLease` in der Graph-DB des Servers, je Akte
einer. Der Server kennt seine Bedeutung nicht; er sieht nur normale Knoten und Locks. Die ganze
Logik liegt im Client.

Eigenschaften des Knotens:

| Eigenschaft | Bedeutung |
|---|---|
| `akte` | Node-ID der Akte |
| `device` | Geräte-ID des Halters; leer = frei; `job:<token>` = Index-Job auf dem Server |
| `device_name`, `user` | Rechnername und Nutzer des Halters |
| `epoch` | steigt bei jedem Wechsel des Halters (bei erneutem `acquire` durch dasselbe Gerät nicht) |
| `seen` | Serverzeit des letzten Lebenszeichens |
| `zond_open`, `pending_up` | vom Halter gemeldet (`pending_up` meldet der Herzschlag derzeit immer als -1) |
| `takeover_by` | Geräte-ID, die die Übergabe angefordert hat |
| `job_token` | Kennung des Index-Jobs, der die Berechtigung hält |

Alle Zeitvergleiche beruhen auf der Serverzeit. Der Client erhält sie als `locked_at` in der Antwort
auf jeden Node-Lock.

Eine Lease ist abgelaufen (frei vergebbar), wenn `seen` nicht gesetzt oder älter als 48 Stunden
ist (`SOND_AKTE_LEASE_SECONDS`).

### Lokaler Zustand

`client_state.ini` im Benutzerverzeichnis (Umgebungsvariable `SOND_CLIENT_STATE` überschreibt den
Pfad):

- Geräte-ID
- je gehaltene Akte: `epoch`, `node`, `last_ok` (lokale Zeit des letzten erfolgreichen Abgleichs),
  `since` (Beginn der Berechtigung), `name` (Library-Name), `project` (Pfad der Projektdatei)
- je an einen Index-Job übergebene Akte: `token`, `name`, `at`
- je Akte nach einer Prüfung ohne Befund (`clean_<id>`): `since`, der Beginn dieser Prüfung. Alles
  war dort hochgeladen; was heute fehlt, wurde danach angelegt oder geändert. Eine erzwungene Freigabe
  ("Trotzdem freigeben") verschiebt den Wert nicht, die offenen Dateien bleiben so im Blick.

Der Zustand überlebt den Neustart des Clients.

Die Prüfung "alles hochgeladen" (`sond_akte_lease_unsynced`, bei Freigabe, Übergabe und Index-Job)
betrachtet lokal vorhandene Dateien, deren Schreib- oder Erstellungsdatum nach dem Stichtag (minus
einer Minute) liegt, und fragt für sie den Platzhalter-Status ab. Stichtag ist `clean_<id>`, ohne
einen solchen Wert 15 Tage vor jetzt. Ergibt der Lauf 0, wird sein Beginn der neue Stichtag. Nicht
feststellbar (-1) gilt unter Windows nicht als erledigt: Freigabe und Index-Job warnen, die automatische
Übergabe wartet. Nicht erfasst: Dateien, die von Hand im selben Laufwerk ins Projekt verschoben
werden und beide Daten behalten; der Import im Client legt die Datei neu an und ist erfasst.

## 2. Eine Operation: immer dieselbe Transaktion (`lease_run`)

1. Lease-Knoten der Akte suchen (fehlt er: bei `acquire` und `takeover` anlegen; entstehen durch
   gleichzeitiges Anlegen mehrere, gewinnt der mit der kleinsten ID).
2. Node-Lock setzen (Mutex, liefert die Serverzeit). Ein fremder Lock wird bis zu 8 s in 250-ms-
   Schritten abgewartet, danach als hängengeblieben gebrochen.
3. Knoten frisch laden; erst jetzt ist der Stand verbindlich.
4. Entscheidung im Client (`txn_*`).
5. Bei Änderung `seen` auf die Serverzeit setzen und speichern.
6. Lock freigeben.

Das sind etwa fünf Anfragen je Operation (suchen, sperren, frisch laden, speichern, entsperren).
Auch das reine Lesen (`get_info`) sperrt und entsperrt, dann sind es etwa vier.

Operationen:

| Funktion | Wirkung |
|---|---|
| `acquire` | frei, abgelaufen oder schon beim eigenen Gerät: vergeben (OK); sonst DENIED mit Angaben zum Halter |
| `takeover` (`force`) | derselbe Nutzer: sofort an dieses Gerät, neue `epoch` (OK) |
| `takeover` (anfordern) | derselbe Nutzer: `takeover_by` setzen (REQUESTED); anderer Nutzer oder Job als Halter: NOT_ALLOWED |
| `heartbeat` | nur wenn `device` und `epoch` noch stimmen: `zond_open`, `pending_up`, `seen` setzen und `takeover_by` zurückmelden; sonst LOST |
| `release` | Halter leeren (nur wenn noch unsere) |
| `handover_to_job` | `device = job:<token>`, `epoch + 1`, Nutzer bleibt eingetragen |
| `reclaim_from_job` | Job beendet: Lease an den Nutzer zurück (`to_me`) oder frei |
| `get_info` | nur lesen |

## 3. Takte und Zeitgeber

```mermaid
flowchart LR
    subgraph Client["sond_client (Hauptschleife)"]
        HB["Herzschlag 30 s"]
        WT["Freigabe-Warten 5 s"]
        JS["Job-Status 3 s"]
        BD["Beim Bedienen"]
        UT["Übergabe-Takt 5 s"]
        DP["Dateiprüfung 5 s"]
        PT["Prozess-Takt 1,5 s"]
    end
    S[("Server: Lease-Knoten")]
    Z["zond (Takt 2 s)"]
    HB --> S
    WT --> S
    JS --> S
    BD --> S
    UT <--> Z
    DP <--> Z
```

| Takt | Funktion | Server | Zweck |
|---|---|---|---|
| Herzschlag, 30 s | `heartbeat_tick` | ja | je gehaltene Akte `heartbeat`; danach Index-Jobs prüfen |
| Freigabe-Warten, 5 s | `lease_wait_tick` | ja | nach Übernahme-Anfrage `acquire`, höchstens 180 s |
| Job-Status, 3 s | `job_pruefen` (Dokumentenfenster) | ja | `/ocr/status`, bis der Job fertig ist |
| Nachlauf, 3 s | `nachlauf_tick` | beim Start | entsperrte Dateien nachindizieren (Übergabe an den Job) |
| Übergabe-Takt, 5 s | `handover_tick` | nur beim Abschluss | zond und SeaDrive prüfen, dann `release` |
| Dateiprüfung, 5 s | `dateien_pruefen` | nein | Index-DB, Projektdatei, Sperre des Baums |
| Modul-Timer, 5 s | `on_timer` | nein | Schaltflächen, Zustand |
| Prozess-Takt, 1,5 s | `sond_zond_prozess.c` | nein | läuft zond noch? |
| zond, 2 s | `project_ctl_tick` | nein | Steuerdateien lesen und schreiben |

Ereignisgesteuert (kein Takt) befragt der Client den Server bei diesen Aktionen:

- Akte wählen: `get_info` für die Anzeige der Lease (Zeitgrenze 5 s)
- zond starten: `acquire`
- Freigeben: `release`
- erste Änderung im Baum, wenn die Berechtigung lokal nicht gilt: `acquire` (`schreibberechtigung_holen`)
- Index-Job senden: `handover_to_job`

Alle Zeitgeber, die ohne Zutun des Nutzers den Server befragen, sind in
`sond_client_hintergrund_beginn/ende` eingepackt: sie öffnen nie einen Anmeldedialog, sondern
melden "Anmeldung erforderlich". Der Herzschlag läuft nur, wenn der Client angemeldet ist und
lokale Leases oder Jobs hat. Der erste Herzschlag kommt 30 s nach dem Start.

## 4. Zustände

```mermaid
stateDiagram-v2
    [*] --> Frei
    Frei --> Gehalten: acquire
    Gehalten --> Frei: release
    Gehalten --> Job: handover_to_job
    Job --> Gehalten: reclaim_from_job
    Gehalten --> Angefordert: Gerät B fordert an
    Angefordert --> Frei: release (nach Upload)
    Frei --> Frei: 48 h ohne Herzschlag
```

- Frei: `device` leer oder `seen` älter als 48 h.
- Gehalten: ein Gerät schreibt; Herzschlag alle 30 s.
- Job: der Server schreibt; der Nutzer bleibt eingetragen, nur er darf zurückholen.
- Angefordert: `takeover_by` ist gesetzt, der Halter gibt bei seinem nächsten Herzschlag frei.

## 5. Herzschlag (`heartbeat_tick_intern`)

Alle 30 s, nur bei angemeldetem Client, Zeitgrenze 4 s je Lauf:

- Verbindungsfehler: Schleife abbrechen; danach pausiert der Takt mit wachsender Pause (1, 2, 4,
  8, höchstens 10 Takte, also bis etwa 5 Minuten). Der Index-Job-Teil läuft dann nicht.
- OK: `zond_open` und `seen` werden gesetzt; ist `takeover_by` neu gesetzt, beginnt die Übergabe
  (Abschnitt 6); ist es nicht mehr gesetzt, werden die Übergabe-Merker zurückgesetzt.
- LOST (`epoch` oder Gerät stimmt nicht mehr): lokalen Eintrag löschen, Steuerdatei von zond auf
  `lost` setzen, Ereignis `LOST` (Dialog "Schreibberechtigung verloren").
- Nach der Schleife (nur ohne Fehler): `jobs_pruefen` (Abschnitt 7).

## 6. Übernahme zwischen zwei Rechnern desselben Nutzers

```mermaid
sequenceDiagram
    participant B as Gerät B
    participant S as Server
    participant A as Gerät A (Halter)
    participant Z as zond auf A
    B->>S: acquire
    S-->>B: DENIED (Halter A)
    B->>S: takeover (anfordern): takeover_by = B
    S-->>B: REQUESTED
    loop alle 5 s
        B->>S: acquire
        S-->>B: DENIED
    end
    A->>S: Herzschlag (höchstens 30 s später)
    S-->>A: takeover_by gesetzt
    A->>Z: Modus ro (zond speichert)
    loop alle 5 s (Übergabe-Takt)
        A->>Z: Zustand lesen: gespeichert?
        A->>A: SeaDrive: alles hochgeladen?
    end
    A->>S: release (nach zwei sauberen Prüfungen)
    B->>S: acquire
    S-->>B: OK (epoch + 1)
    B->>B: zond startet im Modus rw
```

- Nach 150 s oder wenn der Upload-Stand unbekannt ist, ohne dass die Übergabe abgeschlossen ist,
  bekommt A einen Dialog ("Jetzt freigeben" / "Später").
- Die Anfrage von B wartet höchstens 180 s; danach fragt ein Dialog erneut.
- Typische Dauer: etwa 45 bis 60 s.
- "Erzwingen": die Lease geht sofort an B (neue `epoch`). A merkt es erst beim nächsten
  Herzschlag (LOST); was dort noch nicht hochgeladen ist, geht verloren oder erscheint als
  Konfliktkopie.
- Anderer Nutzer: nur "Schreibgeschützt öffnen"; `takeover` liefert NOT_ALLOWED.

## 7. Index-Job

Voraussetzungen im Client (`job_starten`): Schreibberechtigung (`may_write`), zond
schreibgeschützt und gespeichert (`zond_settle`, bis 8 s), SeaDrive hat alles hochgeladen
(`unsynced == 0`). Dann `handover_to_job`: auf dem Server steht `job:<token>`, die `epoch` steigt,
der lokale Eintrag wird gelöscht und der Job in `client_state.ini` gemerkt. Danach wird der Job
gestartet; scheitert der Start, holt der Client die Lease sofort zurück.

Der Server weiß von der Lease nichts und pflegt `seen` nicht.

Zurück zum Gerät kommt sie auf drei Wegen:

- Dokumentenfenster offen: alle 3 s `/ocr/status`; ist der Job beendet, `reclaim_from_job`
  (`to_me`).
- Herzschlag: alle 30 s `jobs_pruefen`, auch bei geschlossenem Fenster und nach einem Neustart,
  aber erst 120 s nach der Übergabe (`JOB_GRACE_SECONDS`).
- Beim nächsten Öffnen oder zond-Start: `lease_job_denied` fragt den Status ab.

Beendet heißt: der Server kennt keinen Job für die Bibliothek (404), der Job läuft nicht, oder die
Kennung ist eine andere. Ist der Server nicht erreichbar, gilt der Job als laufend, und es wird
nichts angefasst.

### Verbindungsverlust des Clients bei einem Job

Der Server-Job braucht den Client nicht; er läuft weiter und lädt seine Ergebnisse über Seafile
hoch. Was der Client tut, hängt vom Zeitpunkt ab:

- Offline schon vor dem Senden: `handover_to_job` scheitert, "Übergabe nicht möglich"; die Lease
  bleibt beim Rechner, der Job startet nicht.
- Offline nach erfolgreicher Übergabe: `job:<token>` steht auf dem Server, der Job steht in
  `client_state.ini`, `may_write` ist lokal falsch.
  - Offenes Dokumentenfenster: `job_pruefen` versucht alle 3 s den Status ("Status nicht
    abrufbar, neuer Versuch ..."); der Baum bleibt gesperrt, ein Wechsel der Akte ist nicht
    möglich (`job_token` bleibt gesetzt).
  - Herzschlag: läuft weiter, solange ein Job gemerkt ist; der Statusabruf scheitert und gilt als
    "unbekannt", ohne Backoff (der greift nur bei Fehlern von `heartbeat`).
  - zond starten: die Lease ist lokal weg, `find_by_name` findet die Akte nicht, der Server ist
    nicht erreichbar, also öffnet zond schreibgeschützt.
- Wieder online: bei offenem Fenster holt `job_beendet` die Lease zurück, sonst der Herzschlag
  (frühestens 120 s nach der Übergabe, auch nach einem Neustart). Ein anderer Rechner desselben
  Nutzers holt sie beim zond-Start über `lease_job_denied`, sobald der Job beendet ist.
- Sonderfall Übergabe erfolgreich, Start des Jobs gescheitert: das sofortige `reclaim_from_job`
  scheitert dann ebenfalls, auf dem Server steht `job:<token>` ohne Job. Nach 120 s sieht der
  Herzschlag, dass der Server zum Token keinen Job kennt, und holt die Lease zurück.

Grenzen: Zurückgeholt wird nur, solange ein Client läuft. Der Job pflegt `seen` nicht; ohne
Zurückholen kann die Lease nach 48 h als abgelaufen gelten und von einem anderen Gerät genommen
werden. Der Client des ursprünglichen Nutzers bekommt dann beim Zurückholen DENIED und vergisst
den Job ohne Meldung. Die Ergebnisse des Jobs kommen auf dem Rechner nur über SeaDrive an.

## 8. Verständigung mit zond

zond redet nie mit dem Server. Je Projekt gibt es zwei kleine Dateien (`<kennung>.mode` und
`<kennung>.state`) im lokalen Verzeichnis `<g_get_user_data_dir()>/sond/zond_ctl` (unter Windows
`%LOCALAPPDATA%\sond\zond_ctl`; die Umgebungsvariable `SOND_ZOND_CTL_DIR` überschreibt es). Das
Verzeichnis liegt nicht im SeaDrive-Ordner. Die Kennung sind die ersten 24 Zeichen der SHA-256-
Summe des Pfads der Projektdatei (Schrägstriche, kleingeschrieben). Client und zond müssen den
Pfad also gleich schreiben, sonst finden sie die Dateien des anderen nicht.

- Modus (vom Client): `ro` oder `lost`. `rw` ist keine Datei: Der Client entfernt `.mode`, um `rw`
  zu setzen; fehlt die Datei, gilt `rw`. Ein zond ohne Client ist so nie schreibgeschützt, solange
  nicht ein früheres `ro` oder `lost` liegen geblieben ist.
- Zustand (von zond): Modus, ungespeicherte Änderungen, Zeitstempel.

zond liest den Modus alle 2 s (`project_ctl_tick`):

- `ro`: speichert, falls nötig, dann schreibgeschützt mit Hinweis.
- `lost`: schreibgeschützt ohne Speichern.
- Datei fehlt wieder (`rw`) bei einem schreibgeschützten Projekt: lädt es neu, aber nur ohne
  ungespeicherte Änderungen; sonst Hinweis,
  zond zu schließen und neu zu öffnen.

Der Client hält zond nur für laufend, wenn der Zustand höchstens 10 s alt ist
(`STATE_MAX_AGE`). Zusätzlich verfolgt er die selbst gestarteten Prozesse
(`sond_zond_prozess.c`) und die `zond_open`-Meldung der Lease.

## 9. zond starten, Baum ändern, freigeben

- zond starten (`starter_start`, `lease_ensure`): `acquire` mit 5 s Zeitgrenze. OK: Modus `rw`,
  Pfad der Projektdatei merken, Prozess merken. DENIED: Dialog (Abschnitt 6, bei einem Job
  Abschnitt 7). Server nicht erreichbar: `rw`, wenn die Berechtigung lokal noch gilt, sonst `ro`.
- Änderungen im Baum (Löschen, Verschieben, Umbenennen, Entsperren): vorher
  `schreibberechtigung_holen`; gilt die Berechtigung lokal, kein Serverkontakt, sonst `acquire`.
  Während eines Index-Jobs ist der Baum gesperrt.
- Freigeben (`release_akte`): zond auf `ro` setzen und das Speichern abwarten (bis 8 s), prüfen, ob
  SeaDrive alles hochgeladen hat (sonst Rückfrage), dann `release`.

## 10. Offline

`may_write` gilt rein lokal: Lease im lokalen Zustand und `last_ok` nicht älter als 48 h (mit 5
Minuten Toleranz für eine rückwärts gestellte Uhr). Jeder erfolgreiche Herzschlag setzt `last_ok`
neu. Ein anderes Gerät kann frühestens übernehmen, wenn `seen` auf dem Server 48 h alt ist.

## 11. Beobachtungen

- Das Beenden des Clients oder von zond gibt die Lease nicht frei; sie bleibt, bis sie
  freigegeben wird oder 48 h ohne Herzschlag vergehen.
- Ohne laufenden Client gibt es keinen Herzschlag, auch keine Reaktion auf eine Übernahme-Anfrage;
  der Halter bemerkt sie erst nach dem nächsten Start.
- `pending_up` wird vom Herzschlag nicht befüllt (immer -1).
- `.mode` mit `ro` oder `lost` wird nie gelöscht, auch nicht, wenn zond schließt oder die Lease
  freigegeben wird. Das schützt ein später allein gestartetes zond vor Schreiben in ein Projekt,
  dessen Lease inzwischen ein anderes Gerät hält. Es bleibt aber auch liegen, wenn die Lease später
  wieder bei diesem Gerät liegt und zond ohne Client gestartet wird (öffnet dann schreibgeschützt).
  Pro Projektpfad, der je `ro` oder `lost` hatte, bleibt eine winzige Datei im Verzeichnis zurück.
  `.state` bleibt nach einem Absturz von zond liegen.
