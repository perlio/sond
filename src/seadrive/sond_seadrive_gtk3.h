#ifndef SOND_SEADRIVE_H_INCLUDED
#define SOND_SEADRIVE_H_INCLUDED

#include "sond_seadrive_core.h"
#include "../gtk3/sond_treeviewfm.h"
#include "../sond_icon_util.h" /* SondSeadriveBadge, SondSeadriveDirStatus */

G_BEGIN_DECLS

/*
 * SeaDrive integration is Windows-only.
 * On Linux, SeaDrive uses a FUSE driver - the pin/offline concept
 * does not map to Windows file attributes and CF-API does not exist.
 * All functions below are no-ops on non-Windows platforms.
 */

/* Pin state values: s. sond_seadrive_core.h */

#if defined(_WIN32)

/* sond_seadrive_is_seadrive_path(), get/set_pin_state(), pin_note_failure(), hydrate() und
 * needs_hydration(): s. sond_seadrive_core.h */

/*
 * Sammelmeldung für gescheiterte Pin-Aufrufe ("Cache leeren", "Immer verfügbar" auf mehrere
 * Einträge): zeigt am Ende einen einzigen Dialog (Namen und Ursache, die ersten fünf).
 * Gesammelt wird mit sond_seadrive_pin_note_failure() (s. sond_seadrive_core.h).
 */
void sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed);

/*
 * Wie sond_seadrive_hydrate(), aber nicht-blockierend: stößt die
 * Hydrierung in einem Hintergrund-Thread an und kehrt sofort zurück
 * (Fire-and-forget). Ein erneuter Aufruf für denselben full_path,
 * während bereits ein Thread dafür läuft, ist ein No-Op. Fehler landen
 * nur im Log. Hintergrund: der synchrone Aufruf von sond_seadrive_hydrate()
 * blockierte bei sehr großen Dateien den GTK-Hauptthread ohne
 * Rückmeldung/Abbrechen-Möglichkeit (s. ausführlichen Doc-Kommentar an der
 * Implementierung, sond_treeviewfm_seadrive.c).
 */
void sond_seadrive_hydrate_async(const gchar *full_path);

/*
 * Wie sond_seadrive_hydrate_async(), meldet aber einen Fehlschlag (z.B. SeaDrive
 * oder Server nicht erreichbar) in einem Dialog über parent. Keine Meldung bei
 * vom Nutzer abgebrochener Hydrierung oder wenn parent inzwischen zerstört ist.
 * parent darf NULL sein (dann nur Log).
 */
void sond_seadrive_hydrate_async_notify(const gchar *full_path,
        GtkWindow *parent);

/* sond_seadrive_is_hydrating() und sond_seadrive_hydrate_cancel(): s. sond_seadrive_core.h */

/*
 * Lädt alle full_paths, die als nicht geladene SeaDrive-Platzhalter vorliegen: Downloads
 * anstoßen, ein modales Fenster zeigt Fortschritt (Dateien und Volumen) mit
 * "Abbrechen" und wartet in einer verschachtelten Hauptschleife, bis alle Dateien
 * geladen sind. TRUE: alles
 * lokal, der Aufrufer macht weiter. FALSE: Abbruch durch den Nutzer oder
 * gescheiterte Downloads (schon gemeldet), der Aufrufer bricht still ab.
 * Die _file-Variante prüft einen einzelnen absoluten Pfad (beliebige Datei,
 * auch außerhalb des Projekts).
 */
gboolean sond_seadrive_load_sync(GtkWindow *parent, GPtrArray *full_paths);
gboolean sond_seadrive_load_file_sync(GtkWindow *parent, const gchar *full_path);

/*
 * Attach SeaDrive menu items to the context menu of stvfm.
 * Call this after sond_treeviewfm_init_contextmenu().
 */
void sond_treeviewfm_seadrive_init_contextmenu(SondTreeviewFM *stvfm);

/*
 * Setzt den Pin-State rekursiv auf dem gesamten Projektverzeichnis (Root
 * von stvfm) und zeigt bei Fehlern selbst einen Dialog. Nur über das
 * Hauptmenü ("Extras > SeaDrive", win.sd-*-all in headerbar.c) erreichbar,
 * nicht im Kontextmenü von BAUM_FS: die Aktion betrifft immer die
 * Projekt-Wurzel, unabhängig von Rechtsklick-Ziel oder Selektion, und
 * gehört damit nicht in ein Kontextmenü (das "dieser Punkt"/"diese
 * Auswahl" suggeriert).
 */
void sond_treeviewfm_seadrive_pin_root(SondTreeviewFM *stvfm, guint pin_state);

/*
 * Setzt den Pin-State auf der aktuellen Selektion in stvfm (rekursiv bei
 * ausgewählten Ordnern). Vom Kontextmenü von BAUM_FS selbst genutzt UND
 * vom Hauptmenü ("Projekt > SeaDrive > .../Auswahl", win.sd-*-sel in
 * headerbar.c), wenn BAUM_FS gerade der Baum mit einer
 * Selektion ist.
 */
void sond_treeviewfm_seadrive_pin_selection(SondTreeviewFM *stvfm, guint pin_state);

/*
 * Graut die "Auswahl"-SeaDrive-Menüpunkte im Kontextmenü von stvfm ein/aus.
 * Aufgerufen, wenn ein Projekt geöffnet/geschlossen wird (project.c,
 * project_set_widgets_sensitive()) - sensitive sollte dabei bereits
 * "aktives Projekt UND sond_treeviewfm_is_seadrive_path(stvfm)" sein.
 */
void sond_treeviewfm_seadrive_set_contextmenu_sensitive(SondTreeviewFM *stvfm,
        gboolean sensitive);

void sond_treeviewfm_seadrive_item_dehydrated(SondTreeviewFM *stvfm, const gchar *full_path);

#else /* !_WIN32 */

/* Stub inlines for Linux - compile to nothing */
static inline void
sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed)
{
    (void)parent; (void)failed;
}

static inline void
sond_seadrive_hydrate_async(const gchar *full_path)
{
    (void)full_path;
}

static inline void
sond_seadrive_hydrate_async_notify(const gchar *full_path, GtkWindow *parent)
{
    (void)full_path; (void)parent;
}

static inline gboolean
sond_seadrive_load_sync(GtkWindow *parent, GPtrArray *full_paths)
{
    (void)parent; (void)full_paths;
    return TRUE;
}

static inline gboolean
sond_seadrive_load_file_sync(GtkWindow *parent, const gchar *full_path)
{
    (void)parent; (void)full_path;
    return TRUE;
}

static inline void
sond_treeviewfm_seadrive_init_contextmenu(SondTreeviewFM *stvfm)
{
    (void)stvfm;
}

static inline void
sond_treeviewfm_seadrive_pin_root(SondTreeviewFM *stvfm, guint pin_state)
{
    (void)stvfm; (void)pin_state;
}

static inline void
sond_treeviewfm_seadrive_pin_selection(SondTreeviewFM *stvfm, guint pin_state)
{
    (void)stvfm; (void)pin_state;
}

static inline void
sond_treeviewfm_seadrive_set_contextmenu_sensitive(SondTreeviewFM *stvfm,
        gboolean sensitive)
{
    (void)stvfm; (void)sensitive;
}

#endif /* _WIN32 */

#if defined(_WIN32)
/* Liefert den aktuellen, vom Scan/Watcher gepflegten Datei-Badge für
 * file_full_path (voller Pfad), oder NONE, wenn kein Eintrag existiert.
 * Ersetzt einen früheren LIVEN GetFileAttributesW-Aufruf pro Renderzeile
 * durch einen reinen O(1)-Hashtable-Lookup - der Watcher hält die Map
 * ohnehin schon aktuell (der Ordner-Status nutzt das Muster schon,
 * dieser Datei-Badge soll konsistent dazu sein). Auch von anderen Bäumen nutzbar (z.B. ZondTreeview),
 * die auf dieselben Datei-Pfade verweisen - dafür stvfm auf die FS-Baum-
 * Instanz des Projekts (BAUM_FS) beziehen. */
SondSeadriveBadge sond_treeviewfm_seadrive_get_file_badge(SondTreeviewFM*,
             const gchar *file_full_path);
/* Liefert den aggregierten Hydrierungsstatus für dir_path (voller Pfad,
 * wie von watcher_count_pending_down() als Key verwendet), oder NONE,
 * wenn kein Eintrag existiert (z.B. Ordner erst nach dem letzten
 * Rescan angelegt), der Teilbaum leer ist, oder alle Dateien hydriert,
 * aber nicht alle gepinnt sind (dieselbe "kein Icon nötig"-Bedeutung wie
 * beim Datei-Badge, s. SondSeadriveDirStatus). */
SondSeadriveDirStatus sond_treeviewfm_seadrive_get_dir_status(SondTreeviewFM*,
             const gchar *dir_path);
void     sond_treeviewfm_seadrive_item_hydrated(SondTreeviewFM*, const gchar *full_path);
void     sond_treeviewfm_seadrive_start_watcher(SondTreeviewFM*);
void     sond_treeviewfm_seadrive_stop_watcher(SondTreeviewFM*);
/* Nicht-blockierende Variante für sond_treeviewfm_set_root() (Projekt
 * schließen/wechseln) - s. ausführlichen Kommentar in sond_treeviewfm.c.
 * NICHT verwenden, wenn stvfm selbst im Anschluss zerstört wird
 * (finalize() nutzt weiterhin die blockierende Variante). */
void     sond_treeviewfm_seadrive_stop_watcher_async(SondTreeviewFM*);

/* Setzt die Anzeige des Statussignals auf (0, 0) - aufgerufen von
 * sond_treeviewfm_set_root() bei Projekt-Wechsel oder -Schließen. Der Zustand
 * selbst liegt im Watcher und verschwindet mit ihm. */
void     sond_seadrive_reset_ground_truth(SondTreeviewFM*);
#endif

G_END_DECLS

#endif /* SOND_SEADRIVE_H_INCLUDED */
