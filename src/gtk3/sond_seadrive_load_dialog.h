#ifndef SOND_GTK3_SEADRIVE_LOAD_DIALOG_H_INCLUDED
#define SOND_GTK3_SEADRIVE_LOAD_DIALOG_H_INCLUDED

#include <gtk/gtk.h>

#include "../seadrive/sond_seadrive_core.h"

G_BEGIN_DECLS

/* SeaDrive gibt es nur unter Windows; sonst sind die Funktionen Stubs. Der Zustand der Downloads
 * liegt im Kern (sond_seadrive_core.h), hier steht nur das GTK3-Fenster. */

#if defined(_WIN32)

/*
 * Sammelmeldung für gescheiterte Pin-Aufrufe ("Cache leeren", "Immer verfügbar" auf mehrere
 * Einträge): zeigt am Ende einen einzigen Dialog (Namen und Ursache, die ersten fünf).
 * Gesammelt wird mit sond_seadrive_pin_note_failure() (s. sond_seadrive_core.h).
 */
void sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed);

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

#else /* !_WIN32 */

static inline void
sond_seadrive_pin_report_failures(GtkWidget *parent, GPtrArray *failed)
{
    (void)parent; (void)failed;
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

#endif /* _WIN32 */

G_END_DECLS

#endif /* SOND_GTK3_SEADRIVE_LOAD_DIALOG_H_INCLUDED */
