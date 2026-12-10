#ifndef SOND_TREEVIEWFM_SEADRIVE_H_INCLUDED
#define SOND_TREEVIEWFM_SEADRIVE_H_INCLUDED

#include "../seadrive/sond_seadrive_core.h"
#include "sond_treeviewfm.h"
#include "../sond_icon_util.h" /* SondSeadriveBadge, SondSeadriveDirStatus */

G_BEGIN_DECLS

/* SeaDrive-Anbindung des GTK3-Dateibaums (SondTreeviewFM): Pin-Menüs, Badges, Watcher. Gibt es nur
 * unter Windows; sonst sind die Funktionen Stubs. Pin-Werte: s. sond_seadrive_core.h */

#if defined(_WIN32)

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

#endif /* SOND_TREEVIEWFM_SEADRIVE_H_INCLUDED */
