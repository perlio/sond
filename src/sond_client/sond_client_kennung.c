/*
 sond (sond_dokumente.c) - Akten, Beweisstücke, Unterlagen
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

#include "sond_client_kennung.h"

#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/* bleibt bis zum Ende des Prozesses belegt, auch nach einem Absturz gibt das System sie frei */
static gboolean belegen(const gchar *verzeichnis) {
#ifdef G_OS_WIN32
	g_autofree gchar *pruefsumme = g_compute_checksum_for_string(G_CHECKSUM_SHA1, verzeichnis, -1);
	g_autofree gchar *name = g_strdup_printf("sond_client_%s", pruefsumme);
	HANDLE griff = CreateMutexA(NULL, FALSE, name);

	if (griff && GetLastError() != ERROR_ALREADY_EXISTS)
		return TRUE;
	if (griff)
		CloseHandle(griff);

	return FALSE;
#else
	g_autofree gchar *datei = g_build_filename(verzeichnis, "client.sperre", NULL);
	int fd = g_open(datei, O_RDWR | O_CREAT, 0600);
	struct flock sperre = { .l_type = F_WRLCK, .l_whence = SEEK_SET };

	if (fd >= 0 && fcntl(fd, F_SETLK, &sperre) == 0)
		return TRUE;
	if (fd >= 0)
		close(fd);

	return FALSE;
#endif
}

gchar* sond_client_kennung(const gchar *verzeichnis) {
	g_autofree gchar *datei = g_build_filename(verzeichnis, "client_id", NULL);
	gchar *kennung = NULL;

	if (g_mkdir_with_parents(verzeichnis, 0700) || !belegen(verzeichnis))
		return NULL;
	if (g_file_get_contents(datei, &kennung, NULL, NULL)) {
		g_strstrip(kennung);
		if (g_uuid_string_is_valid(kennung))
			return kennung;
		g_free(kennung);
	}
	kennung = g_uuid_string_random();
	/* nicht gespeichert: nach dem nächsten Start wäre sie eine andere, nichts freizugeben */
	if (!g_file_set_contents(datei, kennung, -1, NULL))
		g_clear_pointer(&kennung, g_free);

	return kennung;
}
