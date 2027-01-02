# HISTORY

Erledigte Punkte von zond, chronologisch (Ältestes oben). Offenes steht in [TODO.md](TODO.md).
Die Einträge sind auf Anlass, Entscheidungen, verworfene Wege und bekannte Grenzen verdichtet; die Einzelheiten jedes Fixes stehen im Diff und in der Commit-Message (git log).
Neue Einträge: ein Stichpunkt je Thema mit Nummer und Datum.

```text
 SeaDrive-/Index-Historie 06.-18.09.2026

 - Performance großer SeaDrive-Projekte (06.09.): project_load_trees 140 s -> 2,6 s (68.817 Dateien)
   durch zusammengesetzten Index knoten(parent_ID, older_sibling_ID) in zond_dbase_ensure_indexes.
 - SeaDrive-Badges (06.-11.09.): Ordner-Icon zeigt rekursiv den Hydrierungsstatus (unten rechts),
   Index-Status unten links. Datei: PENDING/OFFLINE/PINNED, Ordner: NONE/FULL_OFFLINE/
   FULL_HYDRATED_PINNED/MIXED (sond_icon_util.h). Hashtable seadrive_file_badges (Pfad -> Badge)
   statt zweier bool-Sets, auch in ZondTreeview. Watcher-Bugs behoben (Filter FILE_NAME, Resync bei
   Buffer-Overflow). Index-Badge PARTIAL grau (kein Warnsignal), SeaDrive-PENDING bleibt orange.
 - Menüs (11.09.): SeaDrive und Index als Untermenüs; in Kontextmenüs nur "Auswahl", "Gesamtes
   Projekt" nur im Hauptmenü (die alte Option im BAUM_FS-Kontextmenü wirkte schon immer projektweit).
   SeaDrive-Menü ausgegraut, wenn kein SeaDrive-Projekt offen ist.
 - Index-Coverage beim Kopieren/Löschen (11.09.): Ordner blieb nach Hineinkopieren einer nicht
   indizierten Datei "komplett". Ursachen: Kopieren löste kein before-insert aus; Geschwister
   wurden mit relativem Pfad aufgelöst und mit "\" statt "/" verschlüsselt; nach dem Löschen wurde
   das Elternverzeichnis nie neu geprüft. Behoben. coverage_invalidate/try_collapse nutzen jetzt
   sond_dir_open (Long-Path-Präfix).
 - "Invalid argument" bei "Index erstellen" ist kein Bug, wenn der SeaDrive-Server nicht erreichbar
   ist (EINVAL der CRT).
 - Index löschen (11.09.): löscht nur Index-Daten (chunks/pages/coverage), nie Dateien oder
   Anbindungen; eine Anbindung speichert ihre Position selbst und verliert nur Badge und
   Durchsuchbarkeit. Unterseitige Anbindungen dürfen für Index erstellen/löschen (Auswahl) nicht
   gewählt werden (Fehlermeldung), weil Seiten-Indexeinträge geteilt werden. Der Vorschlag, vorher
   alle Anbindungen der Datei gegenzuprüfen, wurde verworfen (zu komplex); überlappende
   seitenweise Anbindungen ("Seite 1" und "Seite 1-3") bleiben als bewusstes Restrisiko.
 - file_pagecount(filename, total_pages): Gesamtseitenzahl unabhängig vom Zusammenfassen, ohne
   Dateizugriff. Gepflegt bei jeder vollständigen Indizierung und beim PDF-Speichern mit Journal.
   Zählt aus pdf_count_pages, nicht aus der Segmentzahl (Seiten ohne Text zählen mit). Damit zeigt
   die Abdeckungsprüfung wieder "X von Y Seiten fehlen".
 - container_entrycount(filename, total_entries) nur für ZIP, nur eine Ebene (Aussage "xyz.zip nicht
   erfasst" genügt); für PDF und E-Mail wieder zurückgebaut, weil check_coverage_one den Zweig nie
   betritt. ZIP ohne bekannte Zahl gilt als "nicht erfasst".
 - Grundsatz (Nutzerentscheidung): Index durchsuchen darf unter keinen Umständen eine Datei öffnen
   oder hydrieren, auch nicht in ZIP, PDF-Anhängen oder Mails. Der interaktive Aufklappmechanismus
   von BAUM_FS darf hydrieren ("wer in eine Datei einsteigt, muss laden").
 - Umsetzung für BAUM_FS (12.-15.09.): zond_treeviewfm_item_get_fileparts nutzt einen reinen
   readdir-Scanner (nur Metadaten, MIME nach Endung, Container werden als ein opaker Filepart
   eingetragen). Die Rekursion in Container findet erst in sond_process_file.c statt (ZIP-Einträge,
   PDF-Anhänge, MIME-Baum der Mail). Für BAUM_INHALT/BAUM_AUSWERTUNG (15.09.) neue Funktion
   sond_file_part_from_filepart_leaf (Endung statt 2-KB-Sniffing, gleiche Eltern-Kind-Kette); auch
   der Pin/Unpin-Weg ist dadurch hydrierungsfrei.
 - Performance Index durchsuchen (15.09.): scan_coverage_gaps_fs ersetzt für "Gesamtes Projekt" den
   Abgleich jeder Datei. Je Verzeichnisebene FULL -> Ast überspringen, NONE -> ein Gap mit Pfad
   (keine Dateizahl), PARTIAL -> eine Ebene tiefer. Die oberste Ebene wird nie pauschal geprüft
   (Coverage wird nie über sie hinaus zusammengefasst). Das Aufschlüsseln eines Verzeichnis-Gaps
   passiert erst, wenn der Nutzer "nachindizieren" wählt. Gleiche Kurzschlusslogik für "Index
   erstellen (Gesamtes Projekt)" (16.09.).
 - g_date_time_unref auf dem Rückgabewert von g_mime_message_get_date (transfer none) entfernt
   (15.09., GLib-CRITICAL).
 - ZIP anbinden mit mehreren tausend Einträgen hing (15.-16.09.): Erstens durchlief die Auflistung
   je Verzeichnisknoten alle ZIP-Einträge; jetzt baut sond_file_part_zip_list_dir den
   Verzeichnisindex einmal auf (Hashtable am SondFilePartZip, Invalidierung bei jeder
   Archivänderung). Zweitens (eigentliche Ursache): fehlende Indizes idx_knoten_type_link und
   idx_knoten_file_part machten das Anbinden je Datei zu Volltabellenscans (O(n²)); beide Indizes
   in zond_dbase_ensure_indexes (CREATE INDEX IF NOT EXISTS, keine Migration). Die Theorie einer
   Fehlerkennung als message/rfc822 war widerlegt; die Absicherung in mime_guess_content_type
   (bekannte andere Endung gewinnt, Warnung ohne Dateinamen) blieb als harmloses Netz.
   Diagnose-Logging wurde wieder entfernt (enthielt Dateinamen).
 - Projekt ließ sich nicht öffnen: "Invalid argument" (16./18.09.): _wfopen lehnt Namen ab, die
   Win32 mit Langpfad-Präfix annimmt (Leerzeichen oder Punkt am Ende einer Komponente, Namen wie
   ".sond_index.db-shm"). Die Meldung war nicht diagnostizierbar, weil sond_fopen/sond_stat den
   Dateinamen nicht nannten; jetzt "sond_fopen('%s'): ..." und "sond_stat('%s'): ...". Erster Versuch
   (CreateFileW mit FILE_SHARE_READ) brach bei jedem Projekt mit "von einem anderen Prozess
   verwendet" und wurde zurückgenommen. Ebenso verworfen: .sond_index.db* im Baum zu überspringen
   (kaschiert nur den Einzelfall). Endgültig (18.09., in zwei Schritten): sond_stat über
   GetFileAttributesExW (löst Links nicht auf, für Verzeichnisse unkritisch), sond_fopen über
   CreateFileW mit FILE_SHARE_READ|WRITE|DELETE (entspricht _SH_DENYNO; die Freigabe war die
   Ursache der Regression, nicht CreateFileW).
 - BAUM_FS: Nach fehlgeschlagenem Aufklappen blieb die Dummy-Zeile sichtbar (Warnungen "Keine Objekt
   im Baum"); sond_treeviewfm_row_expanded klappt die Zeile im Fehlerfall per g_idle_add wieder ein
   (Expander bleibt für neuen Versuch) und gibt das stvfm_item frei (Leak).

 - Folgefund (18.09.): Statt "Invalid argument" kam für .sond_index.db-shm "Zugriff auf die
   Clouddatei verweigert" (ERROR_CLOUD_FILE_ACCESS_DENIED): die Datei war ein nicht hydrierter
   SeaDrive-Platzhalter, die Theorie vom führenden Punkt war damit nicht belegt. sond_fopen
   hydriert bei diesem Fehler einmalig per CfHydratePlaceholder und wiederholt (ohne Prüfung, ob
   der Pfad auf SeaDrive liegt; das CF-API-Stück ist bewusst in sond_file_helper.c dupliziert, weil
   die GTK-freie Ebene nicht von sond_treeviewfm_seadrive abhängen darf; eine gemeinsame GTK-freie
   Basis wäre sauberer). sond_stat bleibt ohne Hydrierung (Metadaten genügen). Nutzer-Einwand "Ich
   will das nicht hydrieren": hydriert wird nur bei sonst scheiternden Zugriffen; Alternative wäre,
   die Index-DB samt -wal/-shm lokal abzulegen wie die work-DB (nicht umgesetzt). Vom Nutzer
   bestätigt.
 - Hydrierungs-Check beim Öffnen (18.09.): sond_seadrive_ensure_hydrated(parent, full_path) ist die
   gemeinsame Prüfung für BAUM_FS und BAUM_INHALT/AUSWERTUNG (TRUE = lokal, FALSE = Hydrierung
   angestoßen bzw. Fortschrittsdialog gezeigt). Gilt auch für "Öffnen mit". sond_file_part_open als
   gemeinsame Stelle wurde verworfen (der interne PDF-Viewer läuft nicht darüber). Für den Auszug
   (Strukturpunkt im Auswertungsverzeichnis) gibt es _multi mit einem gemeinsamen Dialog (eine
   Zeile je Datei, "Abbrechen" bricht alle ab, "Schließen" lässt die Downloads laufen, in einem
   ScrolledWindow mit begrenzter Höhe). Lehre: Der Check muss VOR jedem Filepart-Aufbau stehen,
   weil sond_file_part_from_filepart 2 KB liest und damit selbst hydriert und die UI blockiert
   (Regression beim Auszug und beim Einzel-Doppelklick). Pfade werden deshalb ohne Dateizugriff
   über zond_treeview_get_filepart_and_section und sond_file_part_from_filepart_leaf gebildet. Bekannte
   Einschränkung: PDF-Erkennung dabei nur nach Endung.
 - Datei "Message" ohne Endung (18.09.): eine Mail wurde als text/plain gerendert; Pango brauchte für
   den Rohtext mit Base64-Anhängen praktisch endlos (UI-Freeze). render_text_to_surface kappt den
   Text vor Pango bei 300.000 Zeichen (Anzeige "[Darstellung abgeschnitten]", searchable_text bleibt
   voll). Zusätzlich erkennt buffer_looks_like_rfc822 (sond_mime.c) Mails ohne Endung, wenn im
   Kopfbereich (bis zur ersten Leerzeile, max. 8 KB) "MIME-Version:" oder "Message-ID:" steht. Sehr
   konservativ gewählt (Nutzerentscheidung), weil die frühere deutsche Kopfzeilen-Heuristik zu
   Fehlerkennungen führte. Mails ganz ohne diese Header bleiben Klartext (hingenommen).
 - Index-DB nicht hydriert (18.09.): sqlite3_open nutzt die eigene VFS, nicht sond_fopen, und scheitert
   an einem Platzhalter. project_open hydriert .sond_index.db, -wal und -shm vorab blockierend
   (SQLite braucht die ganze Datei). Bewusst nicht in sond_index_ctx_new (GTK-frei, auch im Server).
   Keine Fortschrittsanzeige.
 - libmagic (16.09.): magic_open/magic_load pro Datei kostete beim Anbinden viel. Ein pro Thread
   gecachtes Handle (GPrivate) führte zum SIGSEGV in libmagic und wurde zurückgenommen. Danach der
   Nutzer-Vorschlag: einmalig im Hauptthread vor dem Start der Hintergrundthreads laden
   (mime_guess_content_type_init, aufgerufen in project_open, ohne Mutex; ohne Init Rückfall auf
   Öffnen je Aufruf). Wirkung: 1000 Dateien 60 s -> 10 s, kein Absturz. Es gibt nur einen
   Index-Hintergrundthread ("ocr-doc"), der nur läuft, solange das modale Info-Fenster sperrt.
 - Arbeitsregel (16.09., Nutzer): Bei heißen Pfaden zuerst Vorschlag mit Begründung, auf Bestätigung
   warten, dann ändern; nie umgekehrt.
 - Anbinden ohne UI-Rückmeldung (16.09.): zond_treeview_leaf_anbinden und der DIR-Zweig von
   anbinden_rekursiv liefen ohne gtk_main_iteration; Info-Fenster zeichnete nicht und "Abbrechen"
   wirkte nie. Jetzt wird nach jeder Datei bzw. jedem Verzeichnis gepumpt. Die Indizes
   (zond_dbase_ensure_performance_indexes) laufen zusätzlich auf "work" (Fehler dort fatal); auf
   "store" nur noch Warnung, beim nächsten Speichern zieht zond_dbase_backup sie nach.
 - Verzeichnis aus ZIP ins Dateisystem kopieren (16.09., umgesetzt): copy_container_dir_to_fs legt
   Zielordner an und kopiert rekursiv; Unterordner im selben Archiv rekursiv, alles andere
   (auch eingebettete ZIP/PDF) als ganze Datei, nicht aufgelöst (Nutzerentscheidung). Der Pseudo-
   Knoten "PageTree"/"Message" bricht mit Meldung ab (Kopieren eines PDF-/Mail-"Ordners" offen).
   Die Gegenrichtung (Dateisystem in Container) bleibt bewusst unimplementiert.
 - Anbinden: Transaktions-Batching (16.09.): Jeder zond_dbase_insert_node committete einzeln mit
   fsync (journal_mode DELETE/TRUNCATE/PERSIST und synchronous=FULL sind nötig für atomare
   ATTACH-Transaktionen). zond_treeview_clipboard_anbinden umschließt jetzt den ganzen Durchlauf mit
   einer Transaktion (nicht ZIP-spezifisch). Nutzerabbruch committet trotzdem; nur ein DB-Fehler
   macht Rollback.

 - SondTVFMProgress (16.09.): load_children und die vier load_*_dir nehmen einen optionalen Kontext
   (cancel, progress_func) entgegen; nur load_zip_dir wertet ihn aus (alle 200 Einträge Pumpen,
   Abbruch beendet die Schleife ohne Fehler). Abbruch dort unkritisch, weil rein lesend; der
   schreibende sond_process_file prüft cancel nur an sicheren Checkpoints. Gleiche Struktur,
   bewusst getrennte Abbruchlogik.
 - ZIP wurde pro Datei komplett neu geöffnet (16.09.): sond_file_part_zip_open_archive parste für
   jedes 2-KB-Sniffing das ganze Central Directory. Jetzt cached_archive (zip_t) im
   SondFilePartZipPrivate nach dem Muster von dir_index (Invalidierung bei Änderungen,
   sond_file_part_zip_release_archive als Gegenstück); nur der read-only-Fall ohne Eltern.
 - Transaktions-Batching beim Löschen (16.09.): zond_treeview_action_loeschen in eine Transaktion.
   Anders als beim Anbinden gibt es bei DB-Fehler ein echtes Rollback; bei Abbruch wegen eines
   noch bestehenden Links (rc 2) werden die bis dahin gelöschten Knoten committet (wie bisher).
   Die GNode-Freigabe in zond_tree_store ist nicht die Bremse (O(1) je Knoten).
 - BAUM_FS-Aufklappen mit ZIPs (16.09.): sond_tvfm_item_create baute für has_children den ganzen
   dir_index auf; danach zeigte sich, dass schon das Öffnen jedes Archivs (Central Directory) beim
   bloßen Auflisten teuer war und das Zuklappen die Objekte zerstörte. Jetzt gilt jede ZIP-Datei
   ohne Öffnen als "hat Kinder" (leere ZIPs mit Pfeil sind harmlos, Nutzerentscheidung);
   sond_file_part_zip_test_for_files entfernt. Geöffnet wird erst beim Aufklappen der ZIP oder
   beim Anbinden.
 - InfoWindow (16.09.): ein GtkLabel je Meldung machte das Pumpen O(n²). Umgestellt auf ein
   GtkTextView mit TextBuffer und Endmarke (Auto-Scroll); Signaturen unverändert.
 - Kopieren eines ZIP-Verzeichnisses ins Dateisystem (16.09.): Das neue Item wurde durch Klonen des
   sond_file_part der Quelle gebaut, wurde dadurch eine pfadlose SondFilePartZip-Attrappe, und das
   Aufklappen scheiterte mit "No such file or directory" (nach Neustart ging es). Jetzt wird bei
   Verzeichnis-Marker und Ziel ohne eigenes sond_file_part nicht geklont (das Item entsteht wie
   beim Neuladen aus dem Dateisystem). Zusätzlich zählte in sond_tvfm_item_create der Fehlercode -1
   als "hat Kinder"; nur 1 zählt. Vom Nutzer bestätigt.
 - SeaDrive-Statuszeile zeigte dauerhaft "✓" trotz ausstehender Uploads (16.09.):
   watcher_check_in_sync fiel bei jeder Unsicherheit auf "in sync" zurück (frisch per CreateFile
   angelegte Dateien kennt CfGetPlaceholderInfo noch nicht). Jetzt Rückfall auf "nicht synchron"
   (Warnindikator: falsch-negativ nur optisch, falsch-positiv verschleiert Datenverlustrisiko).
   Vom Nutzer bestätigt.
 - Verzeichnis-Kurzschluss auch bei "Index erstellen (Gesamtes Projekt)" (16.09.): Der OCR-Modus wird
   jetzt vor der Sammlung abgefragt (zond_index_erstellen_ht_mit_modus), weil bei "erzwingen" kein
   Ast übersprungen werden darf; skip_fully_covered (ocr_mode != FORCE) in der readdir-Sammlung,
   nie für die Projektwurzel.
 - Index-Badges bei Mail-Teilen (16.09.): sond_treeviewfm_get_index_status entschied über die
   Endung des Pfads; eingebettete Mimeparts haben oft keine, ihr per Sniffing ermittelter Typ
   steht aber am SondFilePartLeaf. Jetzt wird der gespeicherte Mime-Typ benutzt (Endung nur als
   Rückfall, GMessage und PDF umgehen die Prüfung). Außerdem wurde die vfunc
   get_section_page_range (zwei Ints, setzt "Section = Seitenbereich" voraus, eine
   zond-/PDF-Annahme) durch get_section_index_status (liefert SondIndexStatus) ersetzt; die
   Basisklasse delegiert nur noch.
 - Mail-Indizierung, Befund (16./17.09.): sond_index fasst Header und alle nicht als "attachment"
   markierten Text-/Bildteile (HTML als Klartext) zu EINEM Segment unter dem Pfad der ganzen
   Datei zusammen; Inline-Bilder werden nie per OCR erfasst, Attachments nie (außer der Nutzer wählt
   den einzelnen Mimepart). Fehler: Löschen des Index eines Mimeparts ließ alle Badges
   verschwinden, weil der Ahnen-Walk in coverage_invalidate (strrchr auf "/") bei "mail.eml//0"
   zufällig bei "mail.eml" landete und die Geschwister per Verzeichnislisting nicht neu eintrug;
   umgekehrt galt ein nie indizierter Anhang als indiziert, sobald die Mail einen Eintrag hatte.
 - Attachment-Badge (17.09.): is_attachment als Attribut der SondFilePart-Basisklasse (jeder
   Subtyp kann Anhang sein), aus Content-Disposition in load_gmessage_dir gesetzt; Icon-Ecken
   TOP_LEFT/TOP_RIGHT ergänzt; Symbol "mail-attachment-symbolic" oben rechts. Nutzerentscheidung:
   keine UI-Kennzeichnung, dass "Öffnen" des Message-Knotens die ganze Mail öffnet, "Indizieren"
   aber nur den Header; nur in der Doku erwähnen.
 - E-Mail-Coverage-Redesign (17.09., Schritt für Schritt auf Wunsch des Nutzers): "x.eml" = Header
   und alle Mimeparts vollständig (nur per Zusammenfassen erreichbar), "x.eml//header" = nur der
   Header. (1) sond_text_extract_gmessage_header (nur Header). (2) Der Message-Knoten wird in
   zond_treeviewfm_item_get_fileparts (LEAF, GMessage-sfp, ohne path_or_section) erkannt, trägt
   SondPageRange.gmessage_header_only und überspringt die OCR-Vorverarbeitung. Dabei wurden vier
   rekursive Aufrufe von sond_process_file_do_rec bei der Signaturänderung übersehen (Compilerfehler,
   vom Nutzer gemeldet). (3) sond_index schreibt bei header_only unter "<datei>//header" mit
   Header-Extraktion; die coverage_get-Aufrufe in sond_process_fileparts nutzen denselben Schlüssel;
   coverage_try_collapse wird dafür bewusst nicht aufgerufen (kam in Schritt 4).

   (Fortsetzung E-Mail-Coverage-Redesign)
 - Schritt 4 (17.09.): GMessage-bewusstes Collapse/Invalidate. container_entrycount wird für Mails
   wieder eingeführt (Anzahl Wurzel-Mimeparts + 1 Header-Slot, aus dem ohnehin geladenen Puffer).
   Nutzerentscheidung: Anhänge zählen beim Zusammenfassen mit. coverage_try_collapse prüft bei
   erkannter Mail-Grenze die erwarteten Kinder ("x.eml//header", "x.eml//0".."//N-1") statt eines
   Verzeichnislistings; coverage_invalidate rekonstruiert die Geschwister mit einem Tokenizer, der
   "/" und "//" unterscheidet (behebt den Badge-Verlust beim Löschen eines Mimeparts). Als Kind gelten
   nur "header" und reine Ziffern; verschachtelte Multiparts ("x.eml//0/1") und "//"-Grenzen anderer
   Container (ZIP) nehmen bewusst nicht teil.
 - Korrektur einer eigenen Fehlannahme (17.09.): Anhänge werden doch indiziert. Neben dem
   Header+Inline-Blob läuft process_gmessage_for_ocr/gmessage_process_part über jedes MIME-Blatt
   (unabhängig von Content-Disposition) und ruft sond_process_file_do_rec mit "x.eml//N" auf; ein
   Anhang-PDF wird also durchsucht. Schritt 5: Es fehlte nur der Header; sond_index ruft sich bei
   normaler Mailindizierung mit gmessage_header_only=TRUE rekursiv auf (erzeugt "datei//header").
   Bei flacher Multipart-Struktur kollabiert "x.eml" so nach einem normalen Lauf zu einem Eintrag
   inklusive Anhängen; bei verschachtelten Multiparts bleibt es bei Einzelbadges. Die
   Fileparts-Sammlung bleibt ein opaker Leaf je Datei.
 - Schritt 6 (Badge): Der Message-Knoten fragt zusätzlich "x.eml//header" ab und zeigt den besseren
   Status; DIR- und Mimepart-Badges brauchten keine Änderung (LIKE 'pfad/%' trifft "//" mit).
 - Regression (18.09.): "Index löschen" für den Message-Knoten übergab den nackten Dateinamen
   statt "x.eml//header" und löschte damit den Eintrag der ganzen Mail (alle Badges weg).
   zond_index_loeschen_ht bildet den Schlüssel jetzt wie sond_process_fileparts. Vom Nutzer bestätigt.
 - SeaDrive-Hydrierung nach Windows-Update (18.09., KB5124008 vom 08.09.2026): Der alte Trick
   (CreateFileW GENERIC_READ + 1 Byte lesen) scheiterte mit ERROR_CLOUD_FILE_ACCESS_DENIED (395) für
   alle Dateitypen. Ausgeschlossen waren Laufzeitzustand, stale .o, der SeaDrive-Client selbst
   (Explorer hydriert) und alle Codeänderungen der Sitzung. Fix: sond_seadrive_hydrate nutzt die
   offizielle CfHydratePlaceholder (dynamisch aus cldapi.dll, Handle nur mit FILE_READ_ATTRIBUTES).
   Notfallupdate KB5129195 half nicht.
 - Hydrierung blockierte den Hauptthread (18.09., 51-GB-Datei, mehrere Minuten): CfHydratePlaceholder
   lädt trotz angeforderter Länge die ganze Datei. Nutzerentscheidung statt Info-Fenster mit Thread:
   sofort zurückkehren. sond_seadrive_needs_hydration (nur Attribute), sond_seadrive_hydrate_async
   (Thread, Menge laufender Pfade unter Mutex; zweiter Doppelklick startet keinen zweiten Download).
   Zweiter Doppelklick auf eine laufende Hydrierung zeigt einen Fortschrittsdialog (alle 300 ms
   OnDiskDataSize über CfGetPlaceholderInfo) mit "Abbrechen" (CancelSynchronousIo auf das
   Thread-Handle; wirkt laut Test zuverlässig) und "Schließen" (Download läuft weiter). Fortschritt
   zeigte zuerst 0 %, weil FileIdentity als BYTE[1] HRESULT_MORE_DATA lieferte; Puffer 256 Byte.
 - SeaDrive-Badge/Pin bei Teilen von Containern (18.09.): Mimeparts, ZIP-Einträge und virtuelle
   Verzeichnisse haben den Pin-/Hydrierungsstatus der realen Datei. sond_treeviewfm_render_file_icon
   und stvfm_item_get_full_path laufen jetzt zum obersten sond_file_part-Vorfahren (Bedingungen
   !parent und !path_or_section entfernt).
 - Projekt schließen dauerte 20 s (18.09.): Vermutet wurde der Watcher-Join (deshalb stop_watcher_async
   mit Reaper-Thread; für finalize bleibt die blockierende Variante). Ursache laut gdb-Suspend war
   g_hash_table_remove_all(seadrive_file_badges) im Hauptthread bei Hunderttausenden Einträgen. Jetzt
   werden die vier Hashtables gestohlen und in einem Hintergrundthread zerstört
   (sond_seadrive_reset_ground_truth). Danach blieb die Wartezeit beim Öffnen: Der
   GtkFileChooserDialog startete im Arbeitsverzeichnis des alten SeaDrive-Projekts; filename_oeffnen
   hat jetzt start_path (project_load übergibt das Elternverzeichnis des alten Projekts).
 - Refactoring (18./19.09., reine Verschiebungen, Nutzerentscheidung "nur verschieben, kein
   Cleanup"): sond_treeviewfm_seadrive.c/.h -> sond_seadrive.c/.h; etwa 570 Zeilen SeaDrive-Logik aus
   sond_treeviewfm.c dorthin, über den Freund-Header sond_treeviewfm_private.h
   (G_DEFINE_TYPE_WITH_PRIVATE erzeugt nur einen statischen Accessor; Freund-Accessoren
   sond_treeviewfm_get_priv/sond_tvfm_item_get_priv). SondTVFMItem nach sond_tvfm_item.h/.c
   (sond_treeviewfm.c 3939 -> 2728 Zeilen); sechs bisher statische Funktionen (get_basename, rename,
   copy, move, delete, get_fileparts) als modulinterne Freund-API. Getter/Setter-Kapselung wurde
   verworfen (zu riskant in dateisystemverändernden Kaskaden ohne Test).
 - Tooltips/Linktexte ohne Escaping (19.09.): Dateinamen mit "&" machten den Tooltip leer (Pango-
   Parsefehler); g_markup_escape_text an vier Stellen in zond_treeview.c.

 - Hydrierungsprüfung beim Öffnen (19.09.): In sond_treeviewfm_open lief sie nur für SondFilePartLeaf
   ohne Parent; Sections von PDF/Mail (Container-Typ) umgingen sie. Jetzt läuft jede Nicht-DIR-Zeile
   zum obersten sond_file_part-Vorfahren (nur dessen path ist der echte Plattenpfad). In
   zond_treeview_open_node wird die Auszug-Entscheidung vorgezogen, damit je Klick genau eine
   Prüfung (einzeln oder multi) läuft statt eines Teilchecks nur für die angeklickte Datei.
   sond_seadrive_ensure_hydrated ist nur noch Wrapper um _multi (Einzeldialog-Code entfernt).
 - Link auf sich selbst (19.09., Test.ZND): zond_tree_store_load_node erzeugte im Dummy-Fall beim
   Nachladen eines Links einen Link auf den Link selbst statt auf dessen Ziel (endlose
   Verschachtelung "a.pdf" in "a.pdf"). node_parent_target wird jetzt vollständig über ->target
   aufgelöst.
 - Auszug und Link-Klettern (19.-20.09.): Beim Klick auf einen gespiegelten Unterabschnitt bestimmt
   die Klickposition, wo geöffnet wird, der oberste Link auf die Datei aber, WAS (iter_parent).
   Nach mehreren Fehlfassungen (Link auf Strukturpunkt führte zu leerem Auszug; Position nur gegen
   direkte Kinder verglichen, Seitenanzeige blieb leer bis zum Scrollen) gilt nach Nutzervorgabe
   zond_treeview_determine_iter_parent: Ziel Strukturpunkt -> iter_parent = angeklickter Knoten;
   Ziel COPY -> Elternknoten; sonst bei FILE_PART eine Ebene höher, solange das Ziel in BAUM_INHALT
   verankert, aber nicht unmittelbar als Anbindung (file_link) angebunden ist. iter_parent wird nur
   einmal je Klick ermittelt. Strg erzwingt die Einzelansicht nur, wenn das Ziel selbst Inhalt hat.
   Die Position nutzt GtkTreePath-Vergleich (Treffer auch im Teilbaum) und die exakte Unterposition
   über get_pdf_pos (jetzt öffentlich; document_get_pos_in_anbindung entfiel, weil das Dokument
   dort bereits offen ist). Rückfall auf Anfang/Ende des Kindes, wenn die Datei abweicht. Vom Nutzer
   bestätigt.
 - Beschriftung beim Anbinden (21.09.): "Message" und "PageTree" heißen im BAUM_FS weiter so (der
   Dateiname steht direkt darüber); beim Anbinden nach BAUM_INHALT wird der echte Dateiname
   verwendet (is_content_root_marker, sond_tvfm_item_get_anbinden_label).
 - Suche, Trefferdarstellung (#164, 21./22.09.): Die Popup-Suche (node_text, Kommentare, Dateinamen)
   bleibt getrennt vom Volltextindex. Ein Treffer wird auf seinen file_part-Knoten aufgelöst
   (FILE_PART direkt, BAUM_INHALT_FILE über link, COPY über zwei Hops); eine Zeile je Section mit
   Anbindung und allen Copies, immer vollständig, auch bei reinem Namenstreffer. Kopfzeile (inaktiv)
   plus eingerückte Teilzeilen (Anbindung, je Copy), jede mit eigenem baum/node-id; Klick springt
   zum Knoten und blendet BAUM_FS bzw. BAUM_AUSWERTUNG bei Bedarf ein. Zurückgestellt: reine
   Namenstreffer einer Datei mit vielen Sections zu einer Basiszeile zusammenfassen (Gruppierung
   nach file_part-Text vor dem Zeilenaufbau, nachrüstbar). Mitbehoben: Schlüsselkonflikt
   "root"/"baum" (Sprung landete immer in BAUM_FS), überschattete Variable, Leak von titel.
 - Kommentarstil (#165, 21./22.09.): Kommentare knapp (was, ggf. warum), keine Datumsgeschichte, kein
   Blockkommentar-Begrenzer im Kommentartext (ein im Kommentar genanntes Zeichenpaar beendete ihn
   vorzeitig, Compilerfehler). Datierte Kommentare in mehreren Dateien gekürzt; Balance-Prüfung
   meldet jede Kommentaröffnung innerhalb eines offenen Kommentars.

 - Indizieren mit sichtbarem Text (#173, 22.09.): pdf_page_has_text liefert has_text (sichtbar oder
   unsichtbar) und has_hidden_text (nur Tr 3). Im Modus "prüfen" überspringt has_text die Seite, im
   Modus "erzwingen" entscheidet has_hidden_text, ob etwas zu entfernen ist.
 - Index-DB korrupt (#174, 22.09.): .sond_index.db liegt im SeaDrive-Verzeichnis, WAL braucht
   verlässliches mmap/Locking auf -shm. Entscheidung: journal_mode=DELETE, synchronous=FULL (nicht
   die lokale Verlegung; ein Pfad je Projekt und Hin-und-her-Kopieren wären eine eigene
   Fehlerquelle, die Idee ist verworfen). Eine bereits kaputte Index-DB muss einmal gelöscht und neu
   aufgebaut werden (Ableitung, keine Akten betroffen).
 - Suchergebnis (#175-#183, 22.09.): Zwei Korrekturen am Ergebnisfenster (separate Zeilen, dann
   Buttonkette), schließlich Tabelle mit den Spalten Dateiname, Bestandsverzeichnis, Auswertung und
   GtkSizeGroups für die Ausrichtung. Befunde: Der Anker-Knoten (BAUM_INHALT_FILE) trägt nie
   node_text/text, angezeigt wird der verlinkte file_part-Knoten; im Baum steht die Anbindung unter
   der file_part-ID, nicht der Anker-ID (Sprungziel); eine Copy der Anbindung selbst verweist mit
   einem Hop direkt auf den file_part. Der Sprung aus dem separaten Ergebnisfenster braucht manuelle
   unselect_all (kein zuverlässiges focus-in beim fensterübergreifenden Fokus) für alle drei Bäume
   und ruft zond_treeview_cursor_changed direkt auf. BAUM_FS ist nie Sprungziel einer
   knoten-ID; Sprung dorthin über zond_treeviewfm_set_cursor_on_section (wie "Zu Ursprung
   springen"). Lookup über zond_tree_store_get_iter_by_node_id statt O(n)-Suche. Die Tabellenlösung
   wurde in #188 durch das Baumfenster ersetzt.
 - XJustiz-Import (#176, 22.09.): Die Dokumente hängen unter einem neuen Strukturpunkt, benannt
   "<Produktname> <Zeitpunkt>" (TT.MM.JJJJ hh:mm) aus dem Nachrichtenkopf.
 - Indexsuche öffnet BAUM_FS nicht mehr (#185, 23.09.): zond_indexsuche_row_activated baut das
   SondFilePart per sond_file_part_from_filepart direkt aus dem String.
 - Herkunft und Verwendung (#186, 29.09.-01.10.): Zu einem Knoten werden Ursprung (STRUKT oder
   Wurzel-FILE_PART) und alle Ableitungen als Baum gezeigt (aufgeklappt nur bis zum Ausgangsknoten,
   fett; Zählung "2 Sections · 3 Copies"; angebundene Container als "Enthalten in"). Anbindungen,
   Copies und Links zeigen auf den FILE_PART (Altbestand evtl. auf den Anker). Menüpunkt (Strg+
   Umschalt+J) nur im Hauptmenü neben "Zu Ursprung springen", wirkt auf den Cursor im aktiven Baum;
   BAUM_FS: Verzeichnisse "nicht verfügbar". Sprung zur Kopfzeile eines Links über head_nr. Indirekte
   Fundstellen (Knoten ist mit sichtbar, wo ein Link auf einen Vorfahren steht) als zugeklappte,
   kursive Gruppe; Stufe 2 als Breitensuche über Positionen, jeder Link einmal je Weg, Grenzen 8 Links
   je Weg und 200 Fundstellen, Beschriftung "über L2 auf B › L auf A". Gespiegelte Link-Zeilen tragen
   in Spalte 2 die Ziel-ID. Mit Test.ZND und Test_Zyklus.ZND getestet.
 - Gespiegelte Links (#187, 30.09.): Ein gespiegelter Link zeigt auf die Kopfzeile des Links, nicht
   auf den Ursprung; beim Aufklappen vor dem Laden des echten Links erschien das Ziel als eigenes
   Kind, neue Kinder wurden an noch ungeladene Spiegelzeilen weitergereicht. Fix:
   zond_tree_store_ensure_loaded lädt eine ungeladene Link-Zeile zuerst, insert_linked_nodes
   überspringt ungeladene Zeilen; der Dummy-Zweig in load_node ist unerreichbar.
 - Baumsuche neu (#188, 01.10.): Das Ergebnisfenster zeigt die Ursprünge als Wurzeln, je Ursprung der
   Baum wie in "Herkunft und Verwendung" (Treffer fett, nur der Pfad bis zu den Treffern
   aufgeklappt, reiner Dateinamentreffer = zugeklappte Wurzelzeile, indirekte Fundstellen
   zugeklappt). Mehrfachauswahl, "In Baum Auswertung kopieren" nur für Zeilen mit eigenem Knoten;
   Meldung "Keine Treffer". Ersetzt die Tabelle aus #164/#175 samt der zurückgestellten
   Section-Aggregation; result_listbox_new ist ohne Aufrufer.
 - Fokus der Bäume (#189, 01.10.): baum_active/baum_prev entfielen (KEIN_BAUM stand für Textfeld,
   Menü und anderes Fenster zugleich; Zugriff auf treeview[-1]). zond_baum_aktuell fragt im Moment
   der Aktion gtk_window_get_focus: Baum -> dieser Baum; Menü-Popover (nur GTK4) -> baum_zuletzt;
   sonst KEIN_BAUM. Einzige Buchführung ist baum_zuletzt (in cb_treeview_focus_in).
 - Copy auf oberster Ebene von BAUM_AUSWERTUNG öffnete nicht (#190, 01.10.): Es gab keinen
   Elternknoten, der Auszug war leer. Ist iter_parent der Klickknoten selbst und trägt das Ziel
   Inhalt, wird die Einzelansicht geöffnet (inkl. Hydrierungscheck). Ein direkt angeklickter
   Strukturpunkt läuft weiter über den Auszug.

 - PDF: Seiten und Anhänge getrennt indizieren (#191, 01.-03.10.): "Index erstellen (Auswahl)" für einen
   PDF-Filepart indizierte die ganze Datei samt Anhängen. Semantik (Nutzerentscheidung): BAUM_FS DIR
   (PDF mit Anhängen), Ordner, "Gesamtes Projekt": Seiten und alle Anhänge; BAUM_FS LEAF "PageTree":
   nur Seiten; BAUM_INHALT/BAUM_AUSWERTUNG: Anbindung "x.pdf" = nur Seiten, mit Section =
   Seitenbereich; Öffnen unverändert ganze Datei. Neues Flag SondPageRange.pdf_pagetree_only und
   sond_page_range_copy (behebt nebenbei, dass "Fehlende nachindizieren" gmessage_header_only
   verlor). Coverage-Schlüssel "x.pdf//" für "nur Seiten" (Chunks und pages bleiben unter "x.pdf");
   ohne Anhänge gilt "nur Seiten" als ganze Datei. Index löschen nutzt Seitenbereich 0 bis n-1.
 - Eingebettete Dateien mit gleichem Namen (#193, 02.10.): Anhänge werden über den Dateinamen
   adressiert, eindeutig ist nur der Schlüssel im Namensbaum (PDF-Norm). Schritt 1: zond erzeugt
   keine Duplikate mehr (Einfügen und Umbenennen in PDF und ZIP melden G_IO_ERROR_EXISTS, die
   Suffixlogik versucht "name (1)"). Schritt 2 (Nutzerentscheidung "Schlüssel folgt dem
   Dateinamen"): Adresse = Dateiname, wenn eindeutig (also keine Migration), sonst Schlüssel
   (UTF-8, "%" -> "%25", "/" -> "%2F"); pdf_emb_normalize_keys gleicht beim Schreiben Schlüssel an
   den Namen an. Ersatzsuche über den Dateinamen für gespeicherte Adressen (keine Migration der
   Projekt-DB). Geschwister: Löschen, Umbenennen oder Herausverschieben eines von zwei gleichnamigen
   Anhängen ändert die Adresse des anderen; pdf_emb_address_changes simuliert den Zustand,
   emb_sibling_apply schreibt Projekt- und Index-DB in den offenen Transaktionen um. Mitbehoben:
   dbase_zond_update_path hatte kein WHERE ("Akte" traf auch "Akte_alt"); rename_file nutzte LIKE
   (Platzhalter "%" und "_") und erfasste "/" nicht; jetzt Pfad gleich oder alt + "/" per SUBSTR.
 - Mimepart-Nummern in der Index-DB (#194, 03.10.): Beim Löschen/Verschieben zählte nur die Projekt-DB
   um. sond_index_ctx_update_gmessage_index zählt chunks, pages, file_pagecount,
   container_entrycount, gmessage_inline und coverage nach (zwei Durchgänge über negative
   Zwischenwerte, nur numerische Segmente, "header" bleibt); container_entrycount und
   gmessage_inline der Mail werden verworfen und bei der nächsten Indizierung neu ermittelt.
   dbase_zond_update_gmessage_index zählte per CAST auch den Platzhalter "alpha" als 0 (behoben).
 - Umbenennen eines Mimeparts (#195, 02.10.): text_edited sendete before_move mit index_to = 0 und
   verschob den Teil an Index 0; jetzt -1 (nur Anzeigename, keine Pfad-/Index-/Coverage-Änderung).
 - Ordner umbenennen (#196, 02.10.): Bereits geöffnete Dateien darin ließen sich bis zum Neustart nicht
   öffnen (interned SondFilePart blieben auf dem alten Pfad); adjust_sfps_in_dir trifft nur Pfade
   "alt/..." und bekommt alten und neuen vollen Pfad.
 - E-Mail in BAUM_INHALT/BAUM_AUSWERTUNG (#197, 03.10.): "x.eml" bedeutet dort Header + Inline-Teile
   (jeder Mimepart ohne Content-Disposition "attachment", auch verschachtelt; nicht indizierbare
   Bilder zählen nicht), in BAUM_FS "Message" nur den Header. Neue Index-Tabelle gmessage_inline
   (Mail -> Pfade der Inline-Teile) wird bei jeder Indizierung befüllt; SondPageRange.gmessage_message;
   sond_process_file bekommt den SondPageRange (NULL = ganze Datei). Lückenanzeige: "Teile" bzw.
   "Einträge" (ZIP) statt "Seiten". Einschränkungen: Bestandteile einer nie indizierten Mail sind
   unbekannt (Badge nur nach Header); angehängte Mails ("x.eml//2") werden mangels Endung nicht als
   Mail erkannt.
 - Umbenennen machte Inline-Teil zum Anhang (#198, 03.10.): g_mime_part_set_filename legt fehlende
   Content-Disposition als "attachment" an. Jetzt Name in "name" des Content-Type, "filename" nur bei
   vorhandener Disposition; bereits so umbenannte Teile bleiben "attachment".
 - Coverage einer PDF auflösen und zusammenfassen (#199, 03.10.): Neue Index-Tabelle pdf_embedded (PDF
   -> Anhangadressen, "\n"-getrennt), erfasst bei jeder Verarbeitung eines Teils (auch für Mails:
   container_entrycount/gmessage_inline). Nach Änderungen durch zond liest before/after bzw. das
   Signal "after-insert" die Struktur sofort neu ein. coverage_invalidate trägt beim Auflösen
   Seiten und übrige Anhänge wieder ein; coverage_try_collapse fasst Seiten ("x.pdf//") und alle
   Anhänge zu "x.pdf" zusammen.


 Oktober 2026 (03.-10.10.)

 - Dateinamen aus Containern (#200, 03.10.): Beim Kopieren aus ZIP, PDF-Anhängen und Mail ins
   Dateisystem bereinigt sond_sanitize_filename: < > : " / \ | ? * und Steuerzeichen -> "_", führender
   Punkt -> "_" (SeaDrive), Punkt und Leerzeichen am Ende entfernt, reservierte Namen (CON, PRN, AUX,
   NUL, COM1-9, LPT1-9) mit "_" am Stamm. Kollisionen (auch nur Groß-/Kleinschreibung) mit " (n)"
   (sond_filename_add_counter); die frühere Neustart-Schleife hinterließ halb kopierte Ordner.
   is_valid_filename beim Umbenennen nutzt dieselben Regeln. Vom Nutzer getestet.
 - Dateien von außen im Root (#166, 03.10.): Nicht rekursiver GFileMonitor auf dem Root, Timer 500 ms
   (CHANGED verschiebt ihn), sond_treeviewfm_root_add_new fügt nur unbekannte Basisnamen ein.
   Konvention: Änderungen von außen bestehen nur im Hinzufügen im Root; in anderen Verzeichnissen
   genügt Zu- und Aufklappen. Löschen/Umbenennen von außen wird bewusst nicht nachgeführt.
 - Dateisuche (#201, 03.10.): Dialog (Kontextmenü BAUM_FS und Hauptmenü "Dateisuche ...") mit Suchtext,
   Vergleich (enthält, ganzer Name, Muster * ?), Groß-/Kleinschreibung, Dateien und/oder
   Verzeichnisse, Container (ZIP, PDF-Anhänge, Mails; Standard aus), Umfang (Verzeichnis oder
   Markierung); sond_treeviewfm_search ist öffentlich. Container zählen als Datei, PageTree/Message
   werden übersprungen. Behoben: Hang bei Lesefehler, Abbruch bei unlesbarem Unterverzeichnis,
   doppelte Freigabe. Filter nach Endung, Größe, Datum zurückgestellt (#202).
 - Export als Dokument (#168/#170, 04.10.): Neuentwurf ohne LibreOffice, Hauptmenü Projekt "Export als
   Dokument..." mit Dialog. Quelle ist die Markierung im aktuellen Baum oder der ganze Baum, Ebenentiefe
   unter jedem markierten Punkt (0, n, alle), Knoten-Info (Knotentext, Notiz, Anbindung, Pfad),
   Gliederungsnummern abschaltbar, Link-Köpfe zählen wie ihr Ziel. Ziele odt und docx (ZIP mit XML über
   libzip, in einem Zug im Speicher geschrieben) und PDF (Infoseiten per MuPDF-Story). "Angebundene
   Dokumente ausgeben": PDF-Seiten (PDF-Ziel per Graft, odt/docx als Bild 150 dpi), unterseitige
   Anbindungen beschnitten (CropBox bzw. Bildausschnitt), Text/HTML/odt/docx als Text, Bilder und Mails
   eingebettet, sonst Hinweis. Im Viewer offene PDFs werden aus dem offenen Dokument gelesen (Live-
   Zählung, gelöschte Seiten ausgelassen, unter dem Dokument-Mutex). Annotationen:
   pdf_graft_page_mit_annots (ohne P, Parent, IRT, Popups, Links, Formularfelder, versteckte).
 - Export, renderbare Formate im PDF-Ziel (#204, 04.10.): Text, HTML, odt/docx, Bilder und Mails werden
   dargestellt (Dokumenttext 10 pt, Bilder in natürlicher Größe, nur bei Bedarf verkleinert); der Satz
   läuft fortlaufend über mehrere Knoten (ExportPdfSatz), fremde PDF-Seiten beginnen auf neuer Seite,
   Seitenlimit 10000 je Text. Besseres Rendering von odt/docx: #205.
 - Seitenkopie im Viewer mit Annotationen (#203, 06.10.): pdf_copy_page nimmt Annotationen mit (nicht
   Link, Popup, Widget); Kopieren, Ausschneiden, Einfügen lassen versteckte Anmerkungen weg, beim
   Speichern eingefügter Seiten werden sie mitkopiert, damit die Reihenfolge zu arr_annots passt.

 Index-Review #206-#219 (06./07.10.)

 - FTS-Suche (#206): Begriff und Kontext werden immer gequotet (fts_quote; vorher Syntaxfehler bei
   Bindestrich, Punkt, AND/OR/NOT). Pfad-Präfixe ohne LIKE als Bereich "col >= p/ AND col < p0".
   clear_file löscht auch Dateien in einem gelöschten Verzeichnis. delete_index rettet die übrigen
   Seiten auch bei Abdeckung über ein Vorfahren-Verzeichnis. Dateien und PDF-Seiten ohne Text gelten
   als verarbeitet (nicht: PDF, die sich nicht öffnen ließ). Index chunks(filename, page_nr,
   char_pos). Beim ersten Öffnen einer bestehenden Index-DB wird der neue Index einmalig angelegt.
 - Mehrere Anbindungen derselben Datei (#207): Vereinigung der Seitenbereiche statt Hülle (1-3 und
   50-60 waren 1-60); SondPageRange.more (weitere disjunkte Bereiche), sond_page_range_merge/add/
   count/get/contains.
 - Log-Aufrufe (#208): falsche Formatstrings (Absturz), nicht gesetzter Fehler in sond_ocr_task_new
   (NULL-Zugriff der Aufrufer), Lecks behoben.
 - sond_text_extract_pdf versucht jede Seite einzeln (#209); nicht lesbare Seiten setzen keine
   Voll-Coverage und keine Seitenzahl.
 - Nicht indizierbare Dateien (#210): "Index erstellen" liest sie nicht mehr (Name ".sond_index.db*",
   Endung .znd, nicht indizierbare MIME-Endung); unbekannte oder fehlende Endung und ZIP bleiben im
   Lauf. Der readdir-Scanner legt solche Dateien nicht mehr an (sond_file_name_not_indexable).
   Textartige application/*-Typen (json, xml, sql, x-sh, x-bat, x-yaml) sind indizierbar.
   Lesen abbrechbar (sond_file_get_contents_cancellable, Blöcke zu 4 MiB, g_try_malloc); die
   512-MB-Grenze entfiel, was nicht in den Speicher passt, wird mit Meldung übersprungen.
 - "Im Kontext von" (#211): Der Kontext ist eine Unterabfrage (gleicher Chunk), erzeugt keine Treffer.
 - Mails im Index (#212): Nur noch "x.eml//header" und "x.eml//N" (geschachtelt "//N//M"), kein
   Gesamttext mehr unter "x.eml" (Treffer erschienen doppelt). Treffer in "//header" öffnen die ganze
   Mail. Textteile mit anderem Zeichensatz werden nach UTF-8 gewandelt (nur für den Index). Alte
   Gesamttexte bleiben bis "Index löschen" (keine Bereinigung, Testphase).
 - Rückfall bei Fehlern (#213): Scheitert bei einer PDF oder Mail die OCR-/Anhang-/Zurückschreib-Stufe,
   wird der vorhandene Text der Originaldaten trotzdem indiziert (Modus "kein OCR", ein späterer Lauf
   versucht es erneut). ZIP ohne Rückfall.
 - Indexsuche (#214): max_hits 5000 (Titel nennt die Begrenzung), Filter und Dubletten-Prüfung vor dem
   Ausschnittsaufbau (Hash statt O(n²)), Auswahl-Filter einmal vorbereitet, Sanduhr. Die Dateinamen-
   Suche wurde aus der Indexsuche entfernt (Namen findet die Dateisuche, angebundene die Baumsuche;
   Treffer "(Dateiname)" auf PDF öffnete Rohtext). Die Suche bleibt synchron im UI-Thread: gemessen
   (23 MB, 15.519 Chunks) 7-245 ms, hängt an der Trefferzahl.
 - Transaktionen (#215): Savepoints (db_savepoint) statt Autocommit; delete_index, delete_all,
   coverage_mark/invalidate/try_collapse atomar; sond_index schreibt Chunks, pages, Coverage und
   Seitenzahl einer Datei in einer Transaktion; sond_index_ctx_batch_begin/_end bündeln eine PDF, ein
   ZIP, eine Mail (ein Commit je Container: 2 statt 56 bei ZIP mit 50 Dateien; ein Absturz verliert
   den Stand des ganzen Archivs). coverage_try_collapse einmal je Gruppe nach dem Lauf, auch nach
   Abbruch. Index löschen (Auswahl) in einer Transaktion.
 - Abbruch mitten in einer Seite (#216): Jede Seite ist ein Savepoint, bei Abbruch bleibt von ihr
   nichts, ein alter Stand bleibt.
 - Treffer auf Dateinamen (#217): öffneten PDF als Rohtext; Dateinamensuche ohne LIKE, nur letztes
   Pfadsegment, Casefold; Header und Teile einer Mail zählen zur Mail. Danach entfernt (siehe #214).
 - ZIP-Eintragsgrößen (#218): Größe aus dem Archiv kann gefälscht sein; SOND_ZIP_ENTRY_MAX_SIZE
   (1 GiB) beim Indizieren und Extrahieren, g_try_malloc; beim Öffnen eines Eintrags kein hartes Limit,
   aber Fehlermeldung statt Programmende.
 - Kleinigkeiten (#219): Chunking in Byte, an Wortgrenzen, nie mitten im UTF-8-Zeichen; Chunks ohne
   Buchstaben/Ziffern entfallen; UTF-16-Textdateien (BOM), HTML ohne script/style, leere DOCX/ODT ohne
   Platzhalter im Index; Fundstellen-Markierung bei Casefold-Längenänderung (ß, Ligaturen) und
   Akzentfaltung ("Munchen" markiert "München"); INSERT für Chunks einmal vorbereitet,
   busy_timeout 5 s; sond_stat mit absolutem Pfad; wctx->log_func_data nach dem Schließen des
   Info-Fensters auf NULL; eigener fz_context je Indizierlauf (create_wctx). Datums-/Verlaufs-
   kommentare in 36 Dateien unter src/ gekürzt (Vergleich der kommentarfreien Quelltexte identisch).
   Bestehende Indizes behalten alte Chunks bis zum erneuten Indizieren.
 - PDF-Text (07.10.): fz_buffer_extract liefert einen nicht terminierten Puffer; strlen las Müll am
   Seitenende (andere Chunks je Lauf, falsche char_pos). Jetzt fz_buffer_storage mit g_strndup; bereits
   indizierte PDFs: Index löschen und neu erstellen.
 - Wartecursor (08.10.): wait_cursor_set/_reset (misc.c) für synchrone Arbeit im UI-Thread (Index
   löschen, Sammeln der Fileparts, Abdeckungs-Check, Indexsuche); die Oberfläche reagiert dabei weiter
   nicht, kein Abbrechen-Button (TODO #220).
 - Verschlüsselte ZIP-Einträge, Ordner in ZIP, Mail-Anhang-Typen (10.10., Commit 1f14e64): Aliasse
   (x-zip-compressed, x-zip, x-pdf) werden auf zip/pdf abgebildet, bei application/octet-stream wird der
   Inhalt untersucht. Verschlüsselte Einträge (ZipCrypto, AES) verschwanden beim Aufklappen; jetzt liest
   sfp_zip_build_dir_index per zip_stat_index die Methode (nur Central Directory), die Einträge
   erscheinen als Leaf nach Endung mit SondFilePart.is_locked und Schloss-Badge oben links. Aktionen
   auf gesperrte Einträge waren zunächst unverändert (siehe Passwortschutz). ZIP-Verzeichnisse:
   Umbenennen und Verschieben im selben Archiv (sond_file_part_zip_rename_dir), Anlegen
   (sond_file_part_zip_mkdir, "Neues Verzeichnis", " (n)"); Verschieben in anderes Archiv oder
   Dateisystem nicht unterstützt. Fixes: set_basename setzte bei verschachtelten Ordnern einen falschen
   Pfad (a/b -> a/a/c); "Punkt einfügen - Gleiche Ebene" las das Element statt des Elternelements.
 - Indexlauf und Passwortschutz (#222, 11.10.): process_pdf_for_ocr prüft nach dem Öffnen
   pdf_needs_password und kehrt vor Anhängen, OCR und sond_index mit PROCESS_LOCKED zurück (keine
   Coverage, kein pdf_embedded); PDFs mit leerem Benutzerpasswort sind unberührt. Verschlüsselte
   ZIP-Einträge werden übersprungen (Fehlercode SOND_ERROR_LOCKED), das ZIP bleibt ohne Coverage.
   Sperrliste wctx->locked; Info-Fenster "passwortgeschützt - übersprungen" und Schlusszeile.

 - Passwortschutz (#221-#230, 11./12.10.; Testdateien geschuetzt.pdf, pdf_im_zip.zip, zipcrypto.zip,
   sub38.zip):
   Modul sond_password.c (nur GLib): sitzungsweiter RAM-Speicher, Mutex, Schlüssel Filepart-String
   plus Rolle (Eintrag: Passwort, mit dem das Element als ZIP-Eintrag entschlüsselt wird; Inhalt:
   PDF-Dokumentpasswort bzw. Standardpasswort der Einträge eines ZIP), Kandidatenliste, Präfix
   umbenennen/vergessen, Überschreiben und Leeren in project_close. SondFilePart hat zwei Schichten
   lock_entry und lock_content (SondLock NONE/LOCKED/UNLOCKED); Schloss-Badge in Theme-Farbe,
   entsperrt grün. sond_file_part_create erkennt verschlüsselte ZIP-Einträge per zip_stat und legt
   sie ohne Sniffen als Leaf nach Endung an; eine PDF mit Passwort bekommt Inhalt LOCKED, ihre
   Anhänge bleiben unbekannt.
   Entsperren (#224): sond_file_part_create entsperrt still (bis 64 MB) oder legt einen Platzhalter
   an; sond_file_part_unlock fragt per Dialog (Hauptthread, password_dialog.c; falsches Passwort:
   erneut mit Hinweis; Überspringen, Alle überspringen, Abbrechen), danach wird das SondFilePart mit
   echtem Typ neu angelegt und das Baumelement ersetzt. Der Viewer authentifiziert (keine leere
   Seite mehr). Anbinden (#225): gesperrte Kandidaten werden sofort abgefragt, bei Überspringen nicht
   angebunden (Aktionsmechanismus sond_password_action_begin/end, "Alle überspringen" gilt je
   Aktion). Kopieren/Verschieben in BAUM_FS (#226): Vorab-Phase entsperrt; Kopieren lässt
   Übersprungenes aus, Verschieben bricht ab. Export, XJustiz-Import und Renderer-Navigation (#227)
   fragen beim ersten Zugriff. "Dauerhaft entsperren" im Dateibaum (#221): ZIP-Einträge gesammelt in
   einem Neuschreiben je Archiv, PDFs ohne Verschlüsselung gespeichert, Pfad bleibt, Kinder werden
   neu ermittelt (PDF im ZIP wird zum Ordner). Indexlauf (#228): nach dem Lauf Dialog mit den
   übersprungenen Teilen, nach einmaliger Bestätigung dauerhaft entsperren und gezielter Nachlauf
   nur dieser Dateien (äußerster Container: PDF, ZIP oder Mail); Abschlussmeldung "N Datei(en) sind
   weiterhin passwortgeschützt". Beobachtet, nicht geklärt: einmaliger Absturz (Heap-Beschädigung,
   Thread ocr-doc, pdf_drop_document), danach nicht reproduzierbar.
   Abdeckung (#230): Eine PDF mit übersprungenen Anhängen wird nur als "x.pdf//" eingetragen,
   eine Mail mit übersprungenen Anhängen nur als Header (wctx->locked_events); ein ZIP wird als Ganzes
   eingetragen, wenn jeder Eintrag erledigt ist, sonst je Ordner (zip_mark_coverage, nicht für Ordner
   ohne Dateien); Ordner im ZIP zeigen im Dateibaum ihren eigenen Index-Status. Leerer Mimepart:
   kein Lesefehler, ein leerer text/*-Teil gilt als abgedeckt. Leere Datei im Viewer: "Datei ist leer".
   Bekannt: E-Mails als ZIP-Einträge gelten erst mit eigener Coverage als erledigt.
   Bewusst nicht gebaut (#229): Passwort-Badges in BAUM_INHALT/BAUM_AUSWERTUNG (kein Dateizugriff im
   Zeichnen; Passwörter werden beim Öffnen, Export und im Renderer abgefragt, der Überblick bleibt
   in BAUM_FS).
 - Anhänge in PDFs (12./13.10.): Umbenennen an Ort und Stelle löst die Abdeckung des Zielpfads nicht
   mehr auf. Der Sprung nach BAUM_FS zu einem Anhang stieg in den PageTree-Marker ab; jetzt wird er
   nicht betreten, die Suche geht bei den Geschwistern weiter. Beim Löschen entfernt
   dbase_zond_remove_filepart die FILE_PART-Zeile zum Pfad (nur die zum Pfad, nicht die der Anhänge;
   TODO #231) in der Dual-Write-Transaktion; zond_dbase_get_section nimmt bei mehreren Zeilen zum
   selben Pfad die mit Anbindung zuerst. Unangebundene FILE_PART-Zeilen mit Sections nach Entfernen
   der Anbindung sind gewollt. Wartecursor beim Aufklappen in BAUM_FS (wait_cursor_set_quick,
   Zähler expand_busy); NULL-Prüfungen bei Dummy-Zeilen.
 - Textsuche im Viewer (#235, 13./14.10.): Ein Treffer ist eine Einheit (TextOcc.arr_hit zeigt auf
   die Quads in arr_quad), auch silbengetrennt oder zeilenübergreifend. Seitentexte mit
   FZ_STEXT_DEHYPHENATE, auch im Indexer (damit char_pos_in_page passt; bestehende Indizes enthalten
   noch den alten Text). Suche über fz_match_stext_page_cb (kein Quad-Limit 99). page_act wird auch
   bei Seiten ohne Treffer gesetzt. Bedienung: Label neben dem Suchfeld "S. 12 · 2/5", "↻" bei
   Umbruch, Shift+Enter rückwärts, Checkbox "ä=a" ignoriert Umlaute und Akzente (Standard aus);
   Suchbegriff mit Bindestrich: zweiter Lauf mit FZ_SEARCH_KEEP_HYPHENS, Treffer mit gleichem Anfang
   nur einmal. Seitenübergreifende Suche in Zeitscheiben von 30 ms (g_idle), Abbruch per Escape,
   erneutem Klick, Textänderung, Umschalten von "ä=a", Schließen und Seitenänderungen
   (viewer_text_search_cancel; Idle-Daten sind der Suchlauf, nicht pv). viewer_highlight_at_char_pos
   trifft über den Mittelpunkt des Zielzeichens, Idle-Sprung hält einen Weak-Pointer auf das Fenster.
   Zurückgestellt: Cache für gerenderte Seiten (#240), Trennung über die Seitengrenze (#241). MuPDF:
   fz_match_stext_page_cb liest hinter dem Quad-Array; beim nächsten Update prüfen.
 - Atomarität store/work/Index (#236, 02./12.09., geprüft 14.10.): journal_mode/synchronous werden vor
   dem Öffnen und vor jeder Dual-Write-Transaktion geprüft (WAL, MEMORY, OFF bzw. synchronous OFF
   lehnt die Operation ab; sonst fehlt der Super-Journal-Mechanismus). work hängt per ATTACH als
   zweites Schema an der store-Connection und behält daneben seine eigene Connection;
   sqlite3_update_hook nur dort. dbase_zond_update_* schreiben schemaqualifiziert, ein
   BEGIN/COMMIT/ROLLBACK. Ein fehlgeschlagener Commit in zond_treeviewfm_after beendet das Programm
   nicht mehr sofort: Revert der physischen Aktion per sond_rename, sonst Fehlerbericht
   ZOND_FEHLER_<Zeitstempel>.txt im Projektverzeichnis, project_close in einer Schleife, exit.
   Index-DB als drittes Schema "idx" (dbase_zond_attach_index/_detach_index vor/nach der
   Transaktion, Namen disjunkt, busy_timeout 5 s, Kontextkopie sond_index_ctx_init_attached): Ein
   Commit gilt für store, work und idx; viewer_update_index_for_save läuft in der Transaktion, ein
   gescheitertes Speichern rollt den Index mit zurück. Fehlertests auf Datenbank-Ebene (Sperren,
   68 hart beendete Prozesse) und im Programm bestanden; nicht abgedeckt: SeaDrive-Laufwerk, die in
   zond eingebaute SQLite, Stromausfall. Entscheidungen: Index-DB nicht dauerhaft in store/work
   integrieren (Hintergrundthread, ableitbar); store und work nicht auf eine Connection
   umstellen (ca. 80 unqualifizierte SQL-Funktionen, Fehlrouting-Gefahr, update_hook, undokumentierte
   Online-Backup-API zwischen Schemata).
 - Temp-Dateien (#242, 14.10.): Anlass 37 Dateien NNNNN.ext (1,1 GB) im Temp-Ordner. Modul
   sond_tmpfiles.c: <Nutzerdaten>/zond/tmp/<pid>-<n>/<Name> (unter Windows AppData/Local/zond/tmp),
   je Datei ein Ordner mit bereinigtem Originalnamen (max. 80 Zeichen, Endung aus dem MIME-Typ),
   Aufräumen beendeter Prozesse (pid-Prüfung) beim ersten Gebrauch, Timer alle 30 s, atexit.
   Kopien aus Containern sind schreibgeschützt und werden frühestens 60 s nach dem Anlegen gelöscht,
   sobald keine Anwendung sie geöffnet hat. Dateien im Projektverzeichnis werden im Original
   geöffnet. Die work-DB liegt jetzt in <Nutzerdaten>/zond/ statt im INetCache (ohne Migration;
   bestehende Arbeitskopien wurden gelöscht). Reste vor #242 werden nicht entfernt.
 - SeaDrive-Fehlermeldungen (#237, 14.-16.10.): Scheitert die Hydrierung im Hintergrund, zeigt ein
   Dialog Pfad, Systemmeldung und die Frage nach SeaDrive bzw. Server. Leitgedanke (Nutzer): Die
   Ursache muss der Nutzer regeln, er braucht nur die Information, dass die Datei im Moment nicht
   geladen werden kann; ein Vorab-Test der Erreichbarkeit bringt nichts. SOND_FILE_ERROR_CLOUD
   (sond_error_is_cloud) bei nicht geladenen Platzhaltern (RECALL_ON_DATA_ACCESS, RECALL_ON_OPEN,
   OFFLINE) oder Cloud-Fehlercodes (362, 386-389, 393, 395, 404, 426); Meldung einheitlich
   "<Dateiname> - Download gescheitert" bei Doppelklick, Auszug, Index-Treffer, Seiten einfügen,
   Anbinden, Export, Indizierung, Kopieren (Sammeldialog mit den ersten fünf Namen; beim
   Ausschneiden bleibt die Quelle). Projekt öffnen: scheitert die Hydrierung der .sond_index.db oder
   der Projektdatei, wird das Projekt nicht geöffnet; Speichern und Autosave bleiben unverändert.
   Anbinden nicht geladener SeaDrive-Dateien ist gesperrt (alle Typen, auch rekursiv): erst per
   Doppelklick laden, dann anbinden (erst dann sieht man, was man anbindet; das Ergebnis hängt nicht
   vom Ladezustand ab). Alte Icon-Namen aus früheren Versionen (Registry-Angaben mit Komma/Pfad)
   werden beim Rendern auf Theme-Icons abgebildet (sond_icon_util_normalize_name; Daten unverändert).
 - Nicht geladene ZIP und EML (#237, 15.10.): immer Container (Typ DIR, Pfeil;
   sond_file_part_create_unread legt ZIP/GMessage nach der Endung an, ohne zu lesen). Klick auf den
   Pfeil wirkt wie Doppelklick (test-expand-row verhindert das Aufklappen und stößt den Download an,
   zweiter Klick: Fortschritt, danach klappt die Zeile auf). PDFs und alle anderen Typen bleiben
   Blätter nach der Endung (item_dehydrated macht nur PDFs wieder zum Blatt).
 - SeaDrive weiter (16.10.): Dateisuche überspringt nicht geladene Container und nennt die Zahl;
   "Cache leeren"/"Immer verfügbar" melden gescheiterte Einträge in einer Sammelmeldung. Kopieren
   mit nicht geladenen Dateien: Vorabdurchlauf, es wird nichts kopiert, die Downloads werden
   angestoßen. Thread-Pool mit 4 Arbeitern ab 8 Dateien, Sammelanzeige ab 20. Abbrechen zählt nicht
   als Fehlschlag (Warnung 0x800703E3 bleibt bewusst). Ordner-Badge sprang nach "Cache leeren" und
   Aufklappen auf grau: nicht geladene Dateien mit unbekannter Endung wurden gelesen und damit
   hydriert; jetzt nie, bei unbekannter Endung gilt application/octet-stream.
 - Laden vor der Aktion (16.10.): sond_seadrive_load_sync/_load_file_sync (modales Fenster mit
   Fortschritt, Titelzeile "1,2 GB von 8,4 GB (123 von 500 Dateien)", "Abbrechen", X und Esc wie
   Abbrechen, verschachtelte Hauptschleife; TRUE = alles lokal, FALSE = Abbruch oder Fehler, der
   Aufrufer bricht still ab). Laden VOR dem Holen von Iteratoren, weil der Beobachter den Baum
   ändern kann. Angeschlossen: Öffnen/Öffnen mit/Pfeilklick in BAUM_FS, Kopieren, Öffnen in
   BAUM_INHALT/AUSWERTUNG inkl. Auszug, Index-Treffer, Seiten einfügen, Stand-alone-Viewer,
   Entsperren, Export (nur mit "angebundene Dokumente ausgeben"), XJustiz-Import (Nachricht und
   referenzierte PDFs), Einfügen in ein nicht geladenes Ziel (ZIP, eml, PDF) und Indizieren
   (sond_process_fileparts_roots_to_read: nur die Dateien, die der Lauf wirklich liest; Bereits
   Indiziertes wird nicht geladen). HydrateBatch, der alte Multi-Dialog und ensure_hydrated(_multi)
   entfielen.
 - "PDF reparieren" (Menü "PDF-Dateien", 16.10.) wurde nicht gebraucht und entfernt (inkl.
   README-Absatz).
 - Link-Kreise (#243, 01.11.): Rekursives Aufklappen (Taste *, Umschalt+Pfeil rechts, Menü "alle/Zweig
   erweitern") lud bei einem Link auf einen Vorfahren endlos. test_expand_row lädt ungeladene Links
   vor dem Aufklappen und lehnt bei rekursivem Aufklappen einen Link ab, wenn unterhalb der
   Startzeile schon eine Zeile mit derselben Knoten-ID darüber steht: je Durchgang Startzeile plus
   eine Link-Ebene. Einzelnes Aufklappen bleibt unbegrenzt.
 - Konsistenzprüfung der Projektdatenbank (#231, 13.10.-03.11.): Extras > "Datenbank prüfen..." und
   beim Projektstart, wenn es Befunde mit wählbarer Aktion gibt. Regelwerk db_regeln.c, Ketten und
   Sammelpunkt db_check.c, Fenster db_check_fenster.c (sortierbare Liste, Unterzeilen je Befund,
   Mehrfachauswahl, "Nichts tun" voreingestellt, "Standard vorschlagen", Sicherungskopie vor dem
   Ausführen). Regeln: A1 Grundstruktur; B1 Elternkette, B2 Geschwisterkette; C1 Art, C2 Stelle,
   C3 Bereich, C4 Angaben; D1 Verweisziel, D2 Datei mehrfach angebunden; E1 Abschnitt in falscher
   Datei, E2 doppelte Datei/Abschnitt, E3 Abschnitte passen nicht, E4 Datei fehlt auf der Festplatte
   (nur auf Wunsch, Hintergrund-Thread; Abbruch bei nicht erreichbarem Projektordner oder ab 90 %
   fehlender Dateien; sond_exists wegen langer SeaDrive-Pfade), E5 absoluter Pfad; F1 Datenbankdatei
   (quick_check, nur Anzeige). Aktionen: Löschen (Knoten samt Unterbau, nichts, worauf von außerhalb
   verwiesen wird), Sammelpunkt "Wiedergefundene Knoten", Einordnen, Umwandeln in Strukturpunkt,
   Bereinigen, Anlegen, In relativen Pfad umwandeln. Vom Nutzer gestrichen: Prüfung der
   Index-DB, Unterschiede main/work, "einfacher Modus"; Rest als #245 (Containerprüfung).
 - SeaDrive-Anzeige nach Schließen (#244, 03.11.): Nach set_root(NULL) wird ein zweites Statussignal
   (0, 0) gesendet, damit "SeaDrive: ✓" verschwindet.
 - Öffnen-Umfang (#246, 05.11.): In BAUM_INHALT und BAUM_AUSWERTUNG über die Taste beim Doppelklick:
   keine = ganze Anbindung (im Auswertungsbaum jetzt Standard), Umschalt = Auszug, Strg = nur
   Section/Anbindung (Strg gewinnt gegen Umschalt), Alt (Ende) kombinierbar. Bestandsbaum, Auszug auf
   eine Section: Elternknoten der Anbindung ist iter_parent, ohne Elternknoten ganze Anbindung.
   Strukturpunkte öffnen immer den Auszug. "Weitere Instanz" als Modifier entfallen: Kontextmenü "In
   neuem Fenster öffnen" mit Ganze Anbindung / Auszug / Nur Section (stv.oeffnen-neu); Dateiverzeichnis
   und Indexsuche behalten Umschalt. Dabei zond_treeviewfm.c durchgesehen (after() nach gescheitertem
   Commit, jump_activate, Lecks, Umbenennen einer Anbindung setzte das changed-Flag zurück,
   Tiefenbegrenzung 64 im readdir-Scanner).
 - Durchsicht sond_treeviewfm (#248, 05.11.): Einfügen in den eigenen Unterordner wird abgebrochen;
   Use-after-free und Dangling Pointer (remove_item_from_tree, results_row_activated); create_dir legt
   unter PDF/E-Mail keinen Phantomeintrag mehr an; Einfügen in E-Mails ist nicht implementiert
   (#247 zurückgestellt); Abschnitte (LEAF_SECTION) lassen sich nicht kopieren oder verschieben;
   ungültiger Dateiname beim Umbenennen meldet sich; Tiefenbegrenzung 64 auch in preflight_scan_dir
   und der Dateisuche; Einfügen eines Anhangs in eine PDF setzt die kodierte Adresse; sond_copy_r
   kopiert ein Verzeichnis nicht mehr in sich selbst (Rekursion legte tausende ineinander
   verschachtelte Ordner an); toter Code entfernt, gemeinsame Helfer (sond_tvfm_item_from_model/
   _from_view, sond_treeviewfm_file_part_indexable, _first_loaded_child, anbindung_ges_nur_anbindung).
   render_eingang und die Spalte "Eingang" bleiben bewusst.
 - Eingang im Dateiverzeichnis (#249, 11.11.): Eingang (Datum und Art) je Datei oder Ordner, angezeigt
   und sortierbar im Dateiverzeichnis. Ablage: je Vorgang ein unveränderlicher JSON-Zettel in
   <Library>/.sond/eingang (GTK-frei); neuerer Zettel (nach Dateiname) gewinnt, Löschungen als
   "entfernen"-Einträge; lokaler Cache in SQLite neben der Projekt-DB, jederzeit neu aufbaubar.
   Regeln: eigener Stempel vor Vererbung vom nächsten Ordner darüber, sonst Änderungsdatum; Stempel
   darunter beeinflussen einen Ordner nicht. Import (sond_client): je Quelle Ordnername, Eingangsdatum
   und Art, ein Zettel je Import, ein Stempel je importiertem Ordner/je importierter Datei. zond:
   Kontextmenü "Eingang" (Setzen, Entfernen, Neu einlesen); Stempel werden beim Löschen, Umbenennen,
   Verschieben, Kopieren nachgeführt; Einträge in Containern sind nicht stempelbar. Pfade mit
   führendem Punkt (.sond, .sond_index.db, Projektdatei) sind im Dateiverzeichnis ausgeblendet.
   Grenzen: Änderungen außerhalb von zond lassen verwaiste Stempel zurück; Rechneruhren können die
   Zettelreihenfolge verschieben; Ersatzdatum nicht grau markiert.
 - Absturz-Wiederherstellung (#250, 13.11.): Anlass Datenverlust, weil die Arbeitskopie (.tmp) beim
   erneuten Öffnen überschrieben wurde. recover() (zond_init.c) löschte nach Abbruch trotzdem die
   Merker; jetzt Rücksprung. project_create_dbase_zond prüft vor dem Öffnen
   (project_arbeitskopie_pruefen), ob eine Arbeitskopie existiert: Ja -> sie wird Projektdatei, die
   alte als <name>.bak_JJJJMMTT_HHMMSS; Nein -> Sicherung als <name>.recovery_JJJJMMTT_HHMMSS neben
   der Projektdatei; [X] bricht das Öffnen ab; neues Projekt: alte Arbeitskopie still als
   .recovery_ gesichert. Zweite Instanz: Umbenennen der geöffneten Datei scheitert mit Meldung. Der
   Autosave ist jetzt standardmäßig an (Schema neu kompilieren), Intervall 5 statt 10 Minuten
   (AUTOSAVE_INTERVAL_SECONDS). install-assoc.bat setzt zusätzlich Applications\zond.exe und
   ZND_auto_file auf den aktuellen Ordner (bestehende UserChoice-Verknüpfungen zeigen sonst nach einem
   Versionswechsel auf den alten Ordner); die .pdf-Zuordnung für viewer.exe nur nach Rückfrage, die
   Programmklassen bleiben immer angelegt.
 - Nachtest v1.2.20 (#250a, 18.11.): install-assoc.bat und zond.bat mit CRLF und reinem ASCII (LF mit
   UTF-8 verschob den cmd-Parser, Registry-Einträge blieben leer; das Skript bricht bei
   Nicht-ASCII ab). project_get_local_tmp_path vereinheitlicht den Pfad vor dem SHA-256
   (g_canonicalize_filename, unter Windows casefold); alte .tmp-Dateien mit dem früheren Hash
   werden nicht mehr gefunden. zond_installer ruft install-assoc.bat mit --quiet auf.

 - Seitenzählung (#261, 22.11.): Anbindungen standen nach gelöschten und gespeicherten Seiten um deren
   Zahl zu hoch (auch nach Neustart). Der Viewer zählt live (gelöschte Seiten bleiben als
   Karteileichen, eingefügte zählen mit), Datenbank, Index und Dateibaum zählen wie die Datei auf der
   Platte; die Umrechnung fehlte. anbindung_aktualisieren (Platte -> live) rechnet jetzt über die
   Plattenseiten und vergleicht die Lage der Anbindung mit der Einfügestelle (eingefügte Randseiten
   gehören zur Anbindung, wenn sie einen Teil umfasst oder ihm gleicht); anbindung_korrigieren (live ->
   Platte nach dem Speichern) zieht gelöschte Seiten ab; anbindung_get_sichtbar zählt ohne gelöschte;
   zond_anbindung_erzeugen schreibt Abschnitt und Einfügestelle in Plattenzählung, den Text in der
   angezeigten Zählung; Index-Seitenzahlen (viewer_host.c) in Plattenzählung. Geprüft mit
   Testrahmen (rund 114.000 Zufallsprüfungen) und im laufenden zond. Falsch angelegte Anbindungen und
   ein bereits verschobener Index bleiben (Anbindung neu anlegen).
 - misc.h/misc.c aufgeteilt (#258, 22.11.): gtk3/sond_dialoge, sond_info_window, sond_wait_cursor;
   add_string und string_to_guint in misc_stdlib. Code unverändert verschoben, 32 Dateien binden nur
   noch benötigte Header ein.
 - OCR (22.11.): Drehung durch die Orientierungserkennung (OSD) blieb ohne Journal-Eintrag und ging
   beim Speichern verloren (Seite quer, Text hoch); cb_pv_seiten_ocr liest /Rotate vor und nach der
   OCR und führt die Differenz wie eine Drehung im Viewer nach (seiten_drehung_nachfuehren), auch
   wenn die OCR scheitert. Beim Kopieren fehlten Zeilen: MuPDF wählt nach der Zeichenreihenfolge im
   Stream, die OCR schrieb die Wörter in Tesseracts Layout-Reihenfolge (nicht immer oben nach unten;
   PSM_SINGLE_COLUMN ordnet richtig, erkennt aber weniger Zeilen). Jetzt werden die Textzeilen
   geordnet (ocr_zeilen_ordnen; bei erkannten Spalten bleibt Tesseracts Reihenfolge). Schon OCRte
   Seiten brauchen "Neu OCRen", indizierte danach neues Indizieren.
 - Viewer aufgeräumt (#257, 22.11.): lange Funktionen aufgeteilt; Signale statt arr_pv (ZPDFDPart ist
   ein GObject mit page-changed, annot-changed, dirty-changed; ZondPdfDocument verteilt an die Abschnitte,
   die Seite umfassen). arr_pv bleibt für "zuletzt geöffneter Viewer", "Fenster zum Dokument" und
   "alle schließen". sond_file_part_fs_path behebt "Ungültige UTF-8 Kodierung" beim Speichern im
   eigenständigen Viewer.
 - Viewer-Review (#263/#264, 24.11.): Render-Queue hing endlos, wenn wartende Tasks beim Schließen
   verworfen wurden (Flags blieben gesetzt); Einfügen hielt die Thread-Pools nicht an und stürzte bei
   Abschnitt-Viewern (NULL-Seiten); Fehler beim Öffnen einer defekten PDF ohne GError (Absturz);
   Referenzleck am Dokument in zpdfd_part_peek; "Alle Viewer schließen" ließ jeden zweiten offen
   (rückwärts iterieren); delete-event-Handler lieferte void; Ausschneiden ohne Anbindungsprüfung;
   Highlight im falschen Viewer (zond_treeview_oeffnen_internal_viewer hat pv_out). Mittlere Fehler:
   falsche fz_rect-Feldreihenfolge in document_entry_in_dd, Zustand nach "Datei schließen" im
   eigenständigen Viewer, GtkImage-Leck nach Zoom/Drehen, OCR-Zugriffe ohne Dokument-Mutex,
   Annotations-Popover mit altem Text, Freigabe vor dem Trennen der Handler. Zyklus Journal ->
   Abschnitt -> Dokument aufgelöst (PdfDocumentPage.inserted gboolean plus inserted_in ohne
   Referenz); schließt der letzte Viewer, wird das Dokument freigegeben (ungespeicherte Änderungen
   sind weg).
 - Viewer-Modulaufteilung (#265, 24.11.): zond_pdf_document.c in Dokument, Abschnitt (zond_pdf_part.c,
   Signale), Anbindungs-Zählung (anbindung_zaehlung.c) und Annot-Helfer; GTK-freie Annot-Datenlogik
   (pdf_annot_ops.c), viewer_parts (Signal-Handler), seiten_dialoge.c, viewer_print.c, viewer_draw.
   Offen: Annot-Helfer in zond_pdf_document.c, PdfViewer in Zustand und Widgets teilen (#262).
 - Kleine Fehler (24.11.): Kopieren eines Verzeichnisses im Dateisystem meldete Fehler, obwohl es
   kopiert war (sond_copy_r liefert TRUE bei Erfolg, #267); ein Punkt "{seite,index}" wurde falsch
   gelesen, die erste Ziffer ging verloren (#266; vorhandene Projekte enthalten keine Punkte);
   Anhang einer PDF löschen entfernte den gleichnamigen Zwilling mit, weil die Adressen vor dem
   Löschen nachgeführt wurden (Reihenfolge getauscht, #268); sond_tvfm_status.h band GTK ein
   (Aufzählungen jetzt in seadrive/sond_seadrive_core.h, #269); sond_password_action_skipped sortierte
   Zeigeradressen (g_ptr_array_sort_values, #270).
 - Client (25.-29.11., #271/#272/#273/#274/#275/#277/#278/#282/#285): Seite "Projekt" mit eigener
   Aktenauswahl, Dokumentenverzeichnis und "zond starten" mit Lease-Ablauf (Berechtigung holen,
   Übernahme, Index-Job, Freigeben); der Baum ist bei laufendem zond oder Index-Job schreibgeschützt.
   Aktensuche als Widget (Server zuerst, Rückfall SeaDrive, Merkliste, Kurzform "126" = 1/26).
   Lease-Tests gegen einen nachgebauten Server (fake_server). Der Hintergrundtakt holt die Berechtigung
   zurück, sobald ein Index-Job beendet ist (Job in der State-Datei, überlebt den Neustart). Server:
   Abbruch greift innerhalb der Datei (wctx.cancel), abgebrochene Dateien werden mit Teilergebnis
   hochgeladen, aber nicht im OCR-Log vermerkt; der Server indiziert Teile in Containern (Wurzel
   threadlokal per sond_file_part_set_thread_root, Wurzeldatei in ein temporäres Verzeichnis geladen,
   geänderte Wurzel hochgeladen; nicht unterstützt: Verzeichnisse im Container und Seitenbereiche).
   Index im Client: Symbole und "Index der Auswahl löschen ..." (Logik GTK-frei in
   znd/sond_projekt_index, tvfm/sond_tvfm_fileparts, auch von zond benutzt). Hinweis bei nicht lesbarer
   Projektdatei; zond im Akten-Modus zeigt "1/26 Bezeichnung" mit Untertitel (--akte-titel).
   Archivierte Akten: nur Meldung, abgelegte Akten: nur ansehen (Baum gesperrt, zond schreibgeschützt
   ohne Lease). Absturz beim Start (zweimal "Start"): Heartbeat öffnete bei abgelaufener Sitzung den
   Anmeldedialog aus einem Timer; jetzt zeigt ein vorhandenes Fenster nur noch nach vorn und
   Hintergrundtimer öffnen nie einen Dialog (sond_client_hintergrund_beginn/_ende).
 - OCR und Viewer (#279, 28.11., im Gebrauch geprüft #280, 10.12.): Auflösung ocr_scales {4.3, 6.4,
   8.6}; native Auflösung per pdf_processor (nur mit PDF_PROCESSOR_REQUIRES_DECODED_IMAGES liefert
   MuPDF ein Bild), weitere Durchgänge nur bis zum 1,25-fachen und bei mindestens 3 Prozentpunkten
   Zugewinn; eine Auswahl nach bester Konfidenz gibt es bewusst nicht. FORCE-Modus entfernt versteckten
   Text erst nach erfolgreicher OCR, bei Fehler wird der alte Stream wiederhergestellt. Der Viewer pumpt
   die Hauptschleife selbst zwischen den Durchläufen von sond_ocr_poll (ein Hook im Pool wurde wieder
   entfernt); sond_ocr_do_tasks ist nur die Hülle für Server und Stapelweg. Der Viewer sperrt den
   Dokument-Mutex der Render-Worker bei Vorbereiten, Einpflegen und Freigeben (ein fz_context darf nie
   von zwei Threads benutzt werden), Tesseract läuft ohne Sperre. pdf_get_sond_font nimmt den ersten
   Treffer; pdf_get_or_put_sond_font liefert immer eine eigene Referenz (Leck behoben). Gemeinsame
   Prüfung zond_treeviewfm_file_part_busy (Viewer hat die Datei, etwas darin oder einen Container
   darum geöffnet), weil der Viewer auf einer Arbeitskopie arbeitet und das Journal Drehungen als
   Differenz speichert (bei Kollision würde doppelt gedreht): Index-Lauf mit OCR und dauerhaftes
   Entsperren (Menü: "Bitte zuerst schließen", Index-Weg: übersprungen). Bekannte Lücke: Prüfung nur
   vor dem Start. Ungeprüft: Tesseract-Meldung "ObjectCache ... LEAK" beim Programmende, Server-Teil.
   Ein OCR-Thread statt der Warteschleife im Viewer erst im Zuge der GTK4-Umstellung prüfen (braucht
   geklonten fz_context).
 - Server (27.11., #281): Abstürze bei Teilen in Containern (g_type_class_peek vor dem ersten
   Dateiteil NULL, jetzt sond_file_part_class mit g_type_class_ref); eine laut OCR-Log erledigte Datei
   wird trotzdem verarbeitet, wenn der Index sie nicht kennt; Abschlusszeile im Server-Log; OCR-Speicher:
   Pixmap nach der OCR freigegeben, höchstens zwei Seiten je Worker gleichzeitig (OOM-Kill bei über
   1200 Seiten in WSL).
 - Index-Abdeckung pro Knoten (#287, 08.12.): Tabelle node_status (sond_index_nodes.c) ersetzt coverage,
   container_entrycount, gmessage_inline und pdf_embedded, die Zusammenfassen-Logik entfiel; pages und
   file_pagecount bleiben. Alte Index-DBs verlieren die vier Tabellen beim Öffnen, die Knoten entstehen
   beim nächsten Lauf neu. Zustand je Knoten (OFFEN, PARTIAL, FULL, IRRELEVANT) mit ocr_mode und
   Rolle (Inline, Anhang); keine Zeile = unbekannt, kein Badge; ein Knoten mit Zeile hat Zeilen für alle
   indizierbaren Geschwister; Elternknoten leiten sich aus den Kindern ab; "fertig" wirkt nach unten.
   Kinderliste über eine Quelle im Kontext (Dateisystem, geöffnete ZIPs, im Server Seafile); nicht
   auflistbar = keine Zeile. Anzeige: PageTree "x.pdf//", Message der Header, Seitenbereich die
   tatsächlich indizierten Seiten; Seiten einer PDF löschen ändert nur "x.pdf//". Löschen, Verschieben,
   Einfügen stehen einmal in sond_index_nodes (Pflege in der Transaktion, sond_tvfm_index_sync_*
   im Dateibaum ohne Projektdatei). Alle 288 Tests laufen.
 - SeaDrive (10.12.): Projektdatei (.ZND) und .sond_index.db werden beim Öffnen angeheftet (vorheriger
   Zustand in ZondProject, wiederhergestellt in zond_project_reset); ZondDBase ruft einen Rückruf
   ready_func auf (pinnt eine freigegebene Projektdatei neu, lädt sie bei Bedarf); der Index-Lauf prüft
   beide Dateien vor dem Start. Ein Takt für die Index-DB wurde verworfen (zu viel Code). seadrive_gtk3
   aufgelöst (#256): GTK-freier Kern seadrive/sond_seadrive_core (Lade-Auftrag, Hydrier-Threads,
   gemeinsame Pin-Funktion sond_seadrive_pin_apply, auch für GTK4), gtk3/sond_seadrive_load_dialog und
   gtk3/sond_treeviewfm_seadrive; hydrate_async und _notify entfernt; ein vom Nutzer abgebrochener
   Download wird nur noch als Debug geloggt. Offen: den vollen Pfad eines Baum-Eintrags in GTK3 und
   GTK4 vereinheitlichen, sinnvoll erst, wenn beide Item-Typen zusammenwachsen.
 - Release (#290, 10.12.): make release baut ohne Bump, Commit und Push in den festen Ordner
   zond_release (ohne Version im Namen), damit die Registry-Einträge von install-assoc.bat gültig
   bleiben und der Praxis-Testrechner per Seafile-Sync nur warten muss. Gebaut wird nach
   zond_release.tmp und dann getauscht (rm + mv), damit der Sync nie einen halben Stand sieht; rsync
   wurde verworfen (dateiweise Aktualisierung, also wieder Mischstände). make publish erhöht die
   Version (BUMP=patch|minor|major), baut den versionierten Ordner und committet, pusht, taggt und lädt
   erst nach erfolgreichem Build hoch. Build-Kennung (Datum_Hash, "_dirty" bei Änderungen) per
   -DZOND_BUILD_ID, im Info-Dialog neben der Version. seafile-ignore.txt im Wurzelverzeichnis schließt
   zond_release.tmp vom Sync aus (nicht versioniert).
 - Renderer überarbeitet (#291, 15.12.): Das Viewer-Fenster (sond_renderer.c) läuft aus einer Quelle unter
   GTK3 und GTK4 (sond_gtk_compat); "neutral" heißt hier diese Weiche, ein GTK-freies Fenster wie
   viewer_host ist nicht geplant. Mausrad unter GTK3: das Signal "scroll" des Controllers ist dort void und
   meldet jedes Ereignis als behandelt, der Wrapper nutzt deshalb "scroll-event" am Scrollbereich (Strg+Rad
   zoomt, sonst scrollt der Bereich). HTML ist ausgenommen (can_render, Indexsuche öffnet extern ohne
   Markierung, render_html entfernt; die Textextraktion für Index und Mails bleibt). Text bricht auf die
   Fensterbreite um statt auf 650 px: Neu-Rendern verzögert (120 ms) bei geänderter Breite oder Zoom, der
   Zoom ändert die Schriftgröße (scale in sond_render_doc), bis dahin wird das alte Bild skaliert; Stand
   im Dokument bzw. die Fundstelle bleibt erhalten, solange der Nutzer nicht selbst scrollt. Breite =
   Scrollbereich minus eine Balkenbreite, immer abgezogen, damit der Balken (nach Bedarf) keine
   Neu-Rendern-Schleife auslöst; das erste Rendern nutzt dieselbe Rechnung mit dem Standardfenster (700 px).
   Die Fundstelle wird im Render selbst markiert (vorher zweiter Durchgang ohne Formatierung und Anhänge).
   Bilder werden nur skaliert. Grenze: sehr lange Texte (bis 300000 Zeichen) brauchen je Neu-Rendern Zeit.
 - Index-Sammelpfad ohne SondFilePart-Objekte (#292, 16.12.): Beim Öffnen eines Auszugs im SeaDrive-Projekt
   meldete GLib je Datei "g_ptr_array_add: assertion 'rarray' failed". Ursache war
   sond_file_part_from_filepart_leaf: jedes "//"-Segment wurde ein Leaf (auch x.zip), ein Leaf hat kein
   arr_opened_files, das Kind trägt sich dort aber ein. Der Sammelweg diente nur dazu, vor dem Hydrieren
   ohne Dateizugriff Pfade zu sammeln, die Objekte brauchte dort niemand. Auszug: collect_paths schneidet
   die äußere Datei aus dem file_part-String, PDF-Prüfung über die Endung. Index: die Sammler (Dateibaum,
   Inhalts-/Auswertungsbaum) liefern eine Auswahl file_part-String -> SondPageRange
   (sond_auswahl_new/_merge, sond_process_file.c). Indexsuche, Pin, Löschen und die Viewer-Prüfung
   (zond_treeviewfm_filepart_busy) arbeiten mit den Strings, der Entsperren-Nachlauf bestimmt den äußersten
   Container nach der Endung. zond_index_lauf hydriert die äußeren Dateien (sond_auswahl_roots_to_read) und
   löst die Auswahl danach im Hauptthread mit sond_auswahl_aufloesen zu Objekten auf (Container mit
   echtem Typ); sond_process_fileparts und der Server bleiben objektbasiert. sond_file_part_from_filepart_leaf
   entfernt. Datenbankprüfung D1 meldet zusätzlich Links auf nicht angebundene Dateien.
 - Dokumentenmodul, erste Stufen (#298, 25./26.12., vom Nutzer ausprobiert; #298 bleibt offen): E-Akte
   im Aktenmodul (Ein-, Ausgang und Entwürfe, offene Punkte, Verlauf im Tooltip), "Neues Schreiben" aus
   Vorlage; jeder Import in eine Akte erzeugt einen Eintrag; Bereich "Eingang" mit "Zu verfügen" und
   "Auszuführen"; Rolle je Mitarbeiter, SB an der Akte; Ablage in der Aktenbibliothek unter Eingang/,
   Intern/, Entwürfe/, Ausgang/; Bibliotheken werden nur unter den Gruppen-Bibliotheken gesucht; neue
   Eingangsstempel erscheinen im offenen Dokumentenfenster von selbst.
 - Client, #306 bis #312 (31.12.2026, vom Nutzer als ausprobiert bestätigt 02.01.2027): Anmeldung
   beim Start und Arbeiten ohne Verbindung, abbrechbare Anmeldung, eigene Sperren werden beim
   Anmelden gelöst; Verbindungsanzeige und einheitliche Meldungen; ungespeicherte Änderungen an
   der Akte sichtbar; Kontakt beim Beteiligten wählen, neu erfassen, wechseln; Seite
   "Rechnungen" über alle Akten; Rechnung mit Gebühren, dann Auslagen und Anlage.
```
