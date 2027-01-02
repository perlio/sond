PROJECT_SCHEMA_DIR = schemas
COMPILED_SCHEMA_DIR = schemas
SYSTEM_SCHEMA_DIR = /ucrt64/share/glib-2.0/schemas
GSCHEMAS_COMPILED = $(COMPILED_SCHEMA_DIR)/gschemas.compiled
SCHEMA_SOURCES = $(wildcard $(PROJECT_SCHEMA_DIR)/*.gschema.xml)
SYSTEM_SCHEMAS = $(SYSTEM_SCHEMA_DIR)/org.gtk.Settings.FileChooser.gschema.xml \
                 $(SYSTEM_SCHEMA_DIR)/org.gtk.Settings.ColorChooser.gschema.xml
      
# Build Directories
BUILD_DIR := $(CONFIG)
BIN_DIR := $(BUILD_DIR)/bin
OBJ_DIR := $(BUILD_DIR)/obj/$(MAKECMDGOALS)

# Source files
SRC_DIRS := src

# Compiler and linker flags
CFLAGS := -Wall
LDFLAGS :=

# Find source files
ifneq (,$(filter zond,$(MAKECMDGOALS)))
# Embeddings/Chat (semantische Suche, lokales LLM) sind für das anstehende
# Release bewußt wieder abgeklemmt (nicht ausgereift genug) - dazu:
# sond_chat.c (Backend) und zond_chat.c (UI-Fenster/Menüeintrag) aus dem
# Build ausgeschlossen, -DSOND_WITH_EMBEDDINGS entfernt (schaltet auch die
# entsprechenden Codepfade in sond_index.c per #ifdef ab) und die
# llama-Abhängigkeit entfernt, damit das Release keine llama.cpp/ggml-DLLs
# braucht. Alles über git wiederherstellbar/reversibel, sobald die
# Funktionalität reif genug ist. Die reine Volltextsuche (FTS5,
# sond_index_search()/zond_indexsuche.c) ist davon nicht betroffen und
# bleibt voll funktionsfähig.
SRCS += $(filter-out $(SRC_DIRS)/viewer/stand_alone.c $(SRC_DIRS)/zond/zond_chat.c \
	$(SRC_DIRS)/zond/zond_installer.c, \
	$(shell find $(SRC_DIRS)/zond -name '*.c') \
	$(shell find $(SRC_DIRS)/viewer -name '*.c') \
	$(shell find $(SRC_DIRS)/znd -name '*.c')) \
	$(SRC_DIRS)/icons.c $(SRC_DIRS)/misc_stdlib.c $(SRC_DIRS)/gtk3/sond_dialoge.c $(SRC_DIRS)/gtk3/sond_info_window.c $(SRC_DIRS)/gtk3/sond_wait_cursor.c \
	$(SRC_DIRS)/sond_fileparts.c $(SRC_DIRS)/gtk3/sond_treeview.c $(SRC_DIRS)/gtk3/sond_treeviewfm.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_item.c $(SRC_DIRS)/tvfm/sond_tvfm_owner.c $(SRC_DIRS)/tvfm/sond_tvfm_search.c $(SRC_DIRS)/tvfm/sond_tvfm_load.c $(SRC_DIRS)/tvfm/sond_tvfm_preflight.c $(SRC_DIRS)/tvfm/sond_tvfm_fileparts.c $(SRC_DIRS)/tvfm/sond_tvfm_status.c $(SRC_DIRS)/tvfm/sond_tvfm_unlock.c \
	$(SRC_DIRS)/sond_renderer.c $(SRC_DIRS)/sond_render_doc.c $(SRC_DIRS)/sond_gtk_compat.c $(SRC_DIRS)/sond_ocr.c $(SRC_DIRS)/sond_log_and_error.c \
	$(SRC_DIRS)/sond_pdf_helper.c $(SRC_DIRS)/sond_gmessage_helper.c $(SRC_DIRS)/sond_mime.c \
	$(SRC_DIRS)/sond_file_helper.c $(SRC_DIRS)/sond_process_file.c $(SRC_DIRS)/sond_index.c $(SRC_DIRS)/sond_index_nodes.c \
	$(SRC_DIRS)/sond_text_extract.c \
	$(SRC_DIRS)/sond_result_view.c $(SRC_DIRS)/gtk3/sond_seadrive_load_dialog.c $(SRC_DIRS)/gtk3/sond_treeviewfm_seadrive.c $(SRC_DIRS)/seadrive/sond_seadrive_core.c $(SRC_DIRS)/seadrive/sond_seadrive_watcher.c \
	$(SRC_DIRS)/sond_icon_util.c \
	$(SRC_DIRS)/sond_password.c $(SRC_DIRS)/sond_tmpfiles.c $(SRC_DIRS)/sond_zond_schema.c \
	$(SRC_DIRS)/sond_eingang_zettel.c $(SRC_DIRS)/sond_eingang_cache.c \
	$(SRC_DIRS)/sond_eingang_pflege.c \
	$(SRC_DIRS)/sond_zond_ctl.c
CFLAGS += $(shell pkg-config --cflags libsoup-3.0 libmagic libxml-2.0 gtk+-3.0 gobject-2.0 json-glib-1.0 gmime-3.0) \
	-DCONFIG_$(CONFIG)
LDFLAGS += $(shell pkg-config --libs libmagic libxml-2.0 gtk+-3.0 sqlite3 libcurl tesseract \
	libzip json-glib-1.0 gmime-3.0 mupdf)
ifneq ($(CONFIG), Debug_Linux)
LDFLAGS += -lshlwapi -llexbor
endif
endif

ifneq (,$(findstring $(MAKECMDGOALS), viewer))
SRCS += $(shell find $(SRC_DIRS)/viewer -name '*.c') \
	$(SRC_DIRS)/sond_file_helper.c $(SRC_DIRS)/sond_pdf_helper.c $(SRC_DIRS)/sond_gmessage_helper.c \
	$(SRC_DIRS)/sond_log_and_error.c $(SRC_DIRS)/sond_fileparts.c $(SRC_DIRS)/sond_renderer.c $(SRC_DIRS)/sond_render_doc.c $(SRC_DIRS)/sond_gtk_compat.c\
	$(SRC_DIRS)/znd/anbindung.c $(SRC_DIRS)/znd/zond_error.c $(SRC_DIRS)/sond_ocr.c \
	$(SRC_DIRS)/gtk3/sond_dialoge.c $(SRC_DIRS)/gtk3/sond_info_window.c $(SRC_DIRS)/gtk3/sond_wait_cursor.c $(SRC_DIRS)/misc_stdlib.c $(SRC_DIRS)/sond_mime.c $(SRC_DIRS)/sond_text_extract.c \
	$(SRC_DIRS)/sond_password.c $(SRC_DIRS)/sond_tmpfiles.c
CFLAGS += $(shell pkg-config --cflags libmagic gtk+-3.0 gobject-2.0 json-glib-1.0 gmime-3.0 \
	libxml-2.0)
LDFLAGS += $(shell pkg-config --libs libmagic gtk+-3.0 gobject-2.0 sqlite3 libcurl tesseract libzip \
	json-glib-1.0 mupdf gmime-3.0 libxml-2.0) \
	-lshlwapi -llexbor
endif

ifneq (,$(findstring $(MAKECMDGOALS), sond_server))
SRCS += $(shell find $(SRC_DIRS)/sond_server -name '*.c') $(SRC_DIRS)/sond_log_and_error.c \
	$(shell find $(SRC_DIRS)/sond_graph -name '*.c') $(SRC_DIRS)/sond_ocr.c \
	$(SRC_DIRS)/sond_pdf_helper.c $(SRC_DIRS)/sond_gmessage_helper.c $(SRC_DIRS)/sond_file_helper.c \
	$(SRC_DIRS)/sond_process_file.c $(SRC_DIRS)/sond_index.c $(SRC_DIRS)/sond_index_nodes.c $(SRC_DIRS)/sond_text_extract.c \
	$(SRC_DIRS)/sond_fileparts.c $(SRC_DIRS)/sond_mime.c \
	$(SRC_DIRS)/sond_password.c $(SRC_DIRS)/sond_tmpfiles.c $(SRC_DIRS)/sond_zond_schema.c \
	$(SRC_DIRS)/sond_akte_name.c $(SRC_DIRS)/sond_mail.c
CFLAGS += $(shell pkg-config --cflags gobject-2.0 glib-2.0 gio-2.0 gmime-3.0 libmariadb \
	libsoup-3.0 json-glib-1.0 libxml-2.0 pango sqlite3) -I/usr/local/include/mupdf
LDFLAGS += $(shell pkg-config --libs gmime-3.0 gio-2.0 libmagic libmariadb libsoup-3.0 json-glib-1.0 \
	sqlite3 tesseract libzip libxml-2.0 pango libcurl) /usr/local/lib/libmupdf.a /usr/local/lib/libmupdf-third.a -lm -llexbor
endif

ifneq (,$(findstring $(MAKECMDGOALS), sond_client))
SRCS += $(shell find $(SRC_DIRS)/sond_client -name '*.c') \
	$(shell find $(SRC_DIRS)/sond_graph -name '*.c') $(SRC_DIRS)/sond_file_helper.c \
	$(SRC_DIRS)/sond_log_and_error.c $(SRC_DIRS)/misc_stdlib.c \
	$(SRC_DIRS)/sond_eingang_zettel.c $(SRC_DIRS)/sond_akte_name.c \
	$(SRC_DIRS)/sond_zond_ctl.c \
	$(SRC_DIRS)/seadrive/sond_seadrive_core.c $(SRC_DIRS)/seadrive/sond_seadrive_watcher.c \
	$(SRC_DIRS)/gtk4/sond_treeview.c $(SRC_DIRS)/gtk4/sond_treeviewfm.c $(SRC_DIRS)/gtk4/sond_treeviewfm_lazy.c $(SRC_DIRS)/gtk4/sond_treeviewfm_cells.c $(SRC_DIRS)/gtk4/sond_treeviewfm_watch.c $(SRC_DIRS)/gtk4/sond_treeviewfm_edit.c $(SRC_DIRS)/gtk4/sond_treeviewfm_search.c $(SRC_DIRS)/gtk4/sond_treeviewfm_unlock.c $(SRC_DIRS)/gtk4/sond_busy_dialog.c $(SRC_DIRS)/gtk4/sond_seadrive_load_dialog.c $(SRC_DIRS)/gtk4/sond_treeviewfm_transfer.c $(SRC_DIRS)/gtk4/sond_projekt_treeviewfm.c \
	$(SRC_DIRS)/sond_icon_util.c $(SRC_DIRS)/icons.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_item.c $(SRC_DIRS)/tvfm/sond_tvfm_owner.c $(SRC_DIRS)/tvfm/sond_tvfm_search.c $(SRC_DIRS)/tvfm/sond_tvfm_load.c $(SRC_DIRS)/tvfm/sond_tvfm_preflight.c $(SRC_DIRS)/tvfm/sond_tvfm_fileparts.c $(SRC_DIRS)/tvfm/sond_tvfm_status.c $(SRC_DIRS)/tvfm/sond_tvfm_unlock.c $(SRC_DIRS)/tvfm/sond_tvfm_index_sync.c \
	$(SRC_DIRS)/sond_fileparts.c \
	$(SRC_DIRS)/sond_index.c $(SRC_DIRS)/sond_index_nodes.c $(SRC_DIRS)/sond_text_extract.c $(SRC_DIRS)/sond_ocr.c \
	$(SRC_DIRS)/sond_mime.c $(SRC_DIRS)/sond_password.c $(SRC_DIRS)/sond_pdf_helper.c \
	$(SRC_DIRS)/sond_gmessage_helper.c $(SRC_DIRS)/sond_tmpfiles.c \
	$(SRC_DIRS)/znd/zond_dbase.c $(SRC_DIRS)/znd/dbase_zond.c $(SRC_DIRS)/znd/anbindung.c $(SRC_DIRS)/znd/sond_projekt_index.c $(SRC_DIRS)/znd/sond_projekt_auswahl.c \
	$(SRC_DIRS)/sond_zond_schema.c $(SRC_DIRS)/znd/sond_projekt_pflege.c $(SRC_DIRS)/sond_process_file.c \
	$(SRC_DIRS)/znd/dbase_zond_index.c $(SRC_DIRS)/znd/zond_error.c \
	$(SRC_DIRS)/sond_eingang_cache.c $(SRC_DIRS)/sond_eingang_pflege.c \
	$(SRC_DIRS)/gtk4/sond_eingang_dialog.c $(SRC_DIRS)/gtk4/sond_datum_feld.c \
	$(SRC_DIRS)/sond_renderer.c $(SRC_DIRS)/sond_render_doc.c $(SRC_DIRS)/sond_gtk_compat.c \
	$(SRC_DIRS)/sond_mail.c $(SRC_DIRS)/sond_imap.c
CFLAGS += $(shell pkg-config --cflags gtk4 libsoup-3.0 json-glib-1.0 libmariadb gmime-3.0 libmagic libxml-2.0 libzip) \
	-DCONFIG_$(CONFIG)
LDFLAGS += $(shell pkg-config --libs gtk4 libsoup-3.0 json-glib-1.0 libmariadb libmagic libxml-2.0 sqlite3 libcurl tesseract libzip gmime-3.0 mupdf zlib)
ifneq ($(CONFIG), Debug_Linux)
LDFLAGS += -lshlwapi -llexbor -lwinspool -lgdi32
endif
endif

ifneq (,$(filter sond_graph_viewer,$(MAKECMDGOALS)))
SRCS += $(shell find $(SRC_DIRS)/sond_graph_viewer -name '*.c') \
	$(shell find $(SRC_DIRS)/sond_graph -name '*.c') \
	$(SRC_DIRS)/sond_log_and_error.c $(SRC_DIRS)/sond_file_helper.c \
	$(SRC_DIRS)/misc_stdlib.c $(SRC_DIRS)/sond_mime.c
CFLAGS += $(shell pkg-config --cflags gtk4 json-glib-1.0 libmariadb libmagic) \
	-DCONFIG_$(CONFIG)
LDFLAGS += $(shell pkg-config --libs gtk4 json-glib-1.0 libmariadb libmagic zlib)
endif

ifneq (,$(filter sond_caldav,$(MAKECMDGOALS)))
SRCS += $(SRC_DIRS)/sond_caldav/sond_caldav.c \
	$(shell find $(SRC_DIRS)/sond_graph -name '*.c') \
	$(SRC_DIRS)/sond_log_and_error.c $(SRC_DIRS)/sond_file_helper.c \
	$(SRC_DIRS)/misc_stdlib.c $(SRC_DIRS)/sond_mime.c
CFLAGS += $(shell pkg-config --cflags libsoup-3.0 json-glib-1.0 libxml-2.0 libmariadb libmagic) \
	-DCONFIG_$(CONFIG)
LDFLAGS += $(shell pkg-config --libs libsoup-3.0 json-glib-1.0 libxml-2.0 libmariadb libmagic zlib)
endif

ifneq (,$(filter zond_installer,$(MAKECMDGOALS)))
SRCS += $(SRC_DIRS)/zond/zond_installer.c \
	$(SRC_DIRS)/sond_file_helper.c $(SRC_DIRS)/sond_log_and_error.c \
	$(SRC_DIRS)/misc_stdlib.c
CFLAGS += $(shell pkg-config --cflags glib-2.0 gio-2.0)
LDFLAGS += $(shell pkg-config --libs glib-2.0 gio-2.0)
ifneq ($(CONFIG), Debug_Linux)
LDFLAGS += -lshlwapi
endif
endif

ifneq (,$(findstring $(MAKECMDGOALS), test))
SRCS += $(SRC_DIRS)/tests/test_main.c \
	$(SRC_DIRS)/tests/test_sond_graph_property.c \
	$(SRC_DIRS)/tests/test_sond_graph_node.c \
	$(SRC_DIRS)/tests/test_sond_graph_db_filter.c \
	$(SRC_DIRS)/tests/test_sond_mime.c \
	$(SRC_DIRS)/tests/test_sond_text_extract.c \
	$(SRC_DIRS)/tests/test_dbase_zond.c \
	$(SRC_DIRS)/tests/test_anbindung.c \
	$(SRC_DIRS)/tests/test_anbindung_zaehlung.c \
	$(SRC_DIRS)/tests/test_tvfm_item.c \
	$(SRC_DIRS)/tests/test_tvfm_search.c \
	$(SRC_DIRS)/tests/test_tvfm_container.c \
	$(SRC_DIRS)/tests/tvfm_test_support.c \
	$(SRC_DIRS)/tests/test_viewer_pdf_document.c \
	$(SRC_DIRS)/tests/test_projekt_pflege.c \
	$(SRC_DIRS)/tests/test_tvfm_index_sync.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_index_sync.c \
	$(SRC_DIRS)/tests/test_sond_password.c \
	$(SRC_DIRS)/tests/test_tvfm_passwort.c \
	$(SRC_DIRS)/tests/test_tvfm_status.c \
	$(SRC_DIRS)/tests/test_fileparts_root.c \
	$(SRC_DIRS)/tests/test_projekt_index.c \
	$(SRC_DIRS)/tests/test_index_nodes.c \
	$(SRC_DIRS)/znd/sond_projekt_index.c \
	$(SRC_DIRS)/znd/sond_projekt_auswahl.c \
	$(SRC_DIRS)/tests/test_tvfm_fileparts.c \
	$(SRC_DIRS)/tests/test_process_teile.c \
	$(SRC_DIRS)/tests/test_sond_akten.c \
	$(SRC_DIRS)/tests/test_sond_rvg.c \
	$(SRC_DIRS)/tests/test_sond_vormerkung.c \
	$(SRC_DIRS)/tests/test_sond_konto.c \
	$(SRC_DIRS)/sond_client/modules/buch/sond_konto.c \
	$(SRC_DIRS)/tests/test_sond_buchung.c \
	$(SRC_DIRS)/sond_client/modules/buch/sond_buchung.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_vormerkung.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_rvg_posten.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_rvg_konto.c \
	$(SRC_DIRS)/tests/test_sond_kontakt_adresse.c \
	$(SRC_DIRS)/sond_client/modules/kontakt/sond_kontakt_adresse.c \
	$(SRC_DIRS)/tests/test_sond_dokument.c \
	$(SRC_DIRS)/sond_client/modules/schriftverkehr/sond_dokument.c \
	$(SRC_DIRS)/sond_client/modules/schriftverkehr/sond_ausfertigen.c \
	$(SRC_DIRS)/sond_client/modules/schriftverkehr/sond_umzug.c \
	$(SRC_DIRS)/tests/test_sond_imap.c \
	$(SRC_DIRS)/sond_imap.c \
	$(SRC_DIRS)/tests/test_sond_posteingang.c \
	$(SRC_DIRS)/sond_client/modules/sond_posteingang.c \
	$(SRC_DIRS)/tests/test_sond_aufgabe.c \
	$(SRC_DIRS)/sond_client/modules/vorrat/sond_aufgabe.c \
	$(SRC_DIRS)/sond_client/modules/vorrat/sond_stapel.c \
	$(SRC_DIRS)/tests/test_sond_nachricht.c \
	$(SRC_DIRS)/sond_client/modules/nachricht/sond_nachricht.c \
	$(SRC_DIRS)/tests/test_sond_mail.c \
	$(SRC_DIRS)/sond_mail.c \
	$(SRC_DIRS)/sond_client/modules/sond_odt.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_rvg.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_rvg_odt.c \
	$(SRC_DIRS)/sond_client/modules/rvg/sond_rvg_datei.c \
	$(SRC_DIRS)/sond_client/modules/sond_akten.c \
	$(SRC_DIRS)/sond_client/modules/sond_akten_db.c \
	$(SRC_DIRS)/sond_akte_name.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_fileparts.c \
	$(SRC_DIRS)/tests/test_akte_lease.c \
	$(SRC_DIRS)/tests/fake_server.c \
	$(SRC_DIRS)/sond_client/modules/projekt/sond_akte_lease.c \
	$(SRC_DIRS)/sond_zond_ctl.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_status.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_preflight.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_unlock.c \
	$(SRC_DIRS)/znd/dbase_zond_index.c \
	$(SRC_DIRS)/sond_index.c $(SRC_DIRS)/sond_index_nodes.c \
	$(SRC_DIRS)/sond_process_file.c \
	$(SRC_DIRS)/sond_ocr.c \
	$(SRC_DIRS)/viewer/viewer_pdf_document.c \
	$(SRC_DIRS)/viewer/viewer_pdf_part.c \
	$(SRC_DIRS)/znd/zond_error.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_search.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_load.c \
	$(SRC_DIRS)/viewer/anbindung_zaehlung.c \
	$(SRC_DIRS)/sond_fileparts.c \
	$(SRC_DIRS)/sond_password.c \
	$(SRC_DIRS)/sond_tmpfiles.c \
	$(SRC_DIRS)/sond_pdf_helper.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_item.c \
	$(SRC_DIRS)/tvfm/sond_tvfm_owner.c \
	$(SRC_DIRS)/znd/zond_dbase.c \
	$(SRC_DIRS)/znd/dbase_zond.c \
	$(SRC_DIRS)/znd/anbindung.c \
	$(SRC_DIRS)/sond_zond_schema.c \
	$(SRC_DIRS)/sond_graph/sond_graph_property.c \
	$(SRC_DIRS)/sond_graph/sond_graph_node.c \
	$(SRC_DIRS)/sond_graph/sond_graph_edge.c \
	$(SRC_DIRS)/sond_graph/sond_graph_db.c \
	$(SRC_DIRS)/sond_mime.c \
	$(SRC_DIRS)/sond_text_extract.c \
	$(SRC_DIRS)/sond_log_and_error.c \
	$(SRC_DIRS)/sond_file_helper.c \
	$(SRC_DIRS)/sond_gmessage_helper.c
CFLAGS += $(shell pkg-config --cflags gobject-2.0 glib-2.0 gio-2.0 gmime-3.0 libmariadb libsoup-3.0 \
	json-glib-1.0 libxml-2.0 pango sqlite3 mupdf)
LDFLAGS += $(shell pkg-config --libs gmime-3.0 gio-2.0 libmagic libmariadb libsoup-3.0 json-glib-1.0 \
	libzip libxml-2.0 pango sqlite3 tesseract mupdf zlib libcurl) -lm -llexbor
endif

# Object files
OBJS := $(SRCS:%=$(OBJ_DIR)/%.o)

# Dependencies
DEPS := $(OBJS:.o=.d)

# Default build target
.PHONY: all
all: zond

# Include dependency files
-include $(DEPS)
.PHONY: zond viewer sond_server sond_client sond_graph_viewer sond_caldav zond_installer seafile_test
zond: $(GSCHEMAS_COMPILED) $(BIN_DIR)/zond.exe

viewer: $(GSCHEMAS_COMPILED) $(BIN_DIR)/viewer.exe

sond_server: $(BIN_DIR)/sond_server.exe

sond_client: $(BIN_DIR)/sond_client.exe

sond_graph_viewer: $(BIN_DIR)/sond_graph_viewer.exe

sond_caldav: $(BIN_DIR)/sond_caldav.exe

zond_installer: $(BIN_DIR)/zond_installer.exe

seafile_test: $(BIN_DIR)/seafile_test.exe

test: $(BIN_DIR)/test.exe

# Linking
$(BIN_DIR)/$(MAKECMDGOALS).exe: $(SRCS:%=$(OBJ_DIR)/%.o)
	echo $(SRCS) $(BIN_DIR)/$(MAKECMDGOALS).exe
	@mkdir -p $(BIN_DIR)
	$(CC) $(SRCS:%=$(OBJ_DIR)/%.o) $(LDFLAGS) $(LDFLAGS_CONFIG) -o $@

# Verzeichnisse anlegen
$(OBJ_DIR) $(BIN_DIR):
	mkdir -p $@

# Compiling
$(OBJ_DIR)/%.c.o: %.c Makefile | $(OBJ_DIR)
	@mkdir -p $(@D)
	$(CC) -c $< $(CFLAGS_CONFIG) $(CFLAGS) -MMD -MP -o $@

$(GSCHEMAS_COMPILED): $(SCHEMA_SOURCES)
	@echo "Copying system schemas..."
	@mkdir -p $(COMPILED_SCHEMA_DIR)
	@cp $(SYSTEM_SCHEMAS) $(COMPILED_SCHEMA_DIR)/
	@echo "Compiling GSettings schemas..."
	glib-compile-schemas $(COMPILED_SCHEMA_DIR)
	@echo "Removing temporary system schemas..."
	@cd $(COMPILED_SCHEMA_DIR) && rm -f org.gtk.Settings.FileChooser.gschema.xml org.gtk.Settings.ColorChooser.gschema.xml
	@echo "Verlinke gschemas.compiled nach Debug/Release (statt Kopie, damit es bei jeder Neukompilierung automatisch aktuell bleibt)..."
	@mkdir -p Debug/share/glib-2.0/schemas Release/share/glib-2.0/schemas
	@ln -sf $(CURDIR)/$(GSCHEMAS_COMPILED) Debug/share/glib-2.0/schemas/gschemas.compiled
	@ln -sf $(CURDIR)/$(GSCHEMAS_COMPILED) Release/share/glib-2.0/schemas/gschemas.compiled

# Clean
.PHONY: clean
clean:
	rm -rf $(BUILD_DIR)/obj
	rm -rf $(BUILD_DIR)/bin

# Release packaging
ZOND_INIT_H     := src/zond_version.h
ZOND_VER_MAJOR  := $(shell grep -oP '(?<=define ZOND_VERSION_MAJOR )[0-9]+' $(ZOND_INIT_H))
ZOND_VER_MINOR  := $(shell grep -oP '(?<=define ZOND_VERSION_MINOR )[0-9]+' $(ZOND_INIT_H))
ZOND_VER_PATCH  := $(shell grep -oP '(?<=define ZOND_VERSION_PATCH )[0-9]+' $(ZOND_INIT_H))
RELEASE_VERSION ?= $(ZOND_VER_MAJOR).$(ZOND_VER_MINOR).$(ZOND_VER_PATCH)
RELEASE_EXE     := Release/bin/zond.exe
VIEWER_EXE      := Release/bin/viewer.exe
INSTALLER_EXE   := Release/bin/zond_installer.exe
RELEASE_DIR      = zond-$(RELEASE_VERSION)-win64
RELEASE_ZIP      = $(RELEASE_DIR).zip
GITHUB_TAG       = v$(RELEASE_VERSION)
GITHUB_ASSET_ZIP = zond-x86_64-$(GITHUB_TAG).zip

# Lokales Release (Praxistest): fester Ordner ohne Version im Namen, damit die
# Dateizuordnungen (install-assoc.bat) gueltig bleiben. Keine Versionserhoehung,
# kein Commit; die Version erhoeht nur "make publish". Gebaut wird in einen
# Hilfsordner und danach getauscht, damit ein Sync nie einen halben Stand sieht.
LOCAL_RELEASE_DIR := zond_release
# Build-Kennung (Datum_Hash, "_dirty" bei Aenderungen); ein Token ohne Anfuehrungs-
# zeichen, der Code macht daraus per G_STRINGIFY einen String.
BUILD_ID := $(shell echo $$(date +%Y%m%d)_$$(git rev-parse --short HEAD)$$(git diff --quiet HEAD || echo _dirty))

.PHONY: release
release:
	rm -rf $(LOCAL_RELEASE_DIR).tmp
	$(MAKE) release-dir OUT_DIR=$(LOCAL_RELEASE_DIR).tmp
	rm -rf $(LOCAL_RELEASE_DIR)
	mv $(LOCAL_RELEASE_DIR).tmp $(LOCAL_RELEASE_DIR)
	@echo ""
	@echo "=== Lokales Release fertig (Build $(BUILD_ID)) ==="
	@echo "Verzeichnis: $(LOCAL_RELEASE_DIR)"
	@echo ""
	@echo "Zum Veroeffentlichen: make publish [BUMP=patch|minor|major]"

# Immer voller Neubau (clean vor dem Bauen): gcc -MMD erfasst keine Systemheader,
# geaenderte Bibliotheken (pacman -Syu) wuerden sonst nicht zum Neukompilieren/
# Neulinken fuehren.
# OUT_DIR: Zielordner, Vorgabe ist der versionierte Ordner (fuer publish).
OUT_DIR ?= $(RELEASE_DIR)
.PHONY: release-dir
release-dir:
	$(MAKE) CONFIG=Release clean
	$(MAKE) CONFIG=Release CFLAGS_CONFIG="-O3 -DZOND_BUILD_ID=$(BUILD_ID)" LDFLAGS_CONFIG=-mwindows zond
	$(MAKE) CONFIG=Release CFLAGS_CONFIG="-O3 -DZOND_BUILD_ID=$(BUILD_ID)" LDFLAGS_CONFIG=-mwindows viewer
	$(MAKE) CONFIG=Release CFLAGS_CONFIG="-O3 -DZOND_BUILD_ID=$(BUILD_ID)" LDFLAGS_CONFIG=-mwindows zond_installer
	bash create-gtk-release.sh $(RELEASE_EXE) $(RELEASE_VERSION) $(OUT_DIR)
	cp $(VIEWER_EXE) $(OUT_DIR)/bin/
	@echo ""
	@echo "=== Release-Verzeichnis fertig ==="
	@echo "Verzeichnis: $(OUT_DIR)"

.PHONY: release-zip
release-zip: release-dir
	zip -q -r $(RELEASE_ZIP) $(RELEASE_DIR)
	@echo "ZIP: $(RELEASE_ZIP)"

.PHONY: bump-patch
NEW_PATCH := $(shell expr $(ZOND_VER_PATCH) + 1)
bump-patch:
	sed -i "s/define ZOND_VERSION_PATCH [0-9]\+/define ZOND_VERSION_PATCH $(NEW_PATCH)/" $(ZOND_INIT_H)
	@echo "Patch-Version erhoeht: $(ZOND_VER_MAJOR).$(ZOND_VER_MINOR).$(NEW_PATCH)"

.PHONY: bump-minor
NEW_MINOR := $(shell expr $(ZOND_VER_MINOR) + 1)
bump-minor:
	sed -i "s/define ZOND_VERSION_MINOR [0-9]\+/define ZOND_VERSION_MINOR $(NEW_MINOR)/" $(ZOND_INIT_H)
	sed -i "s/define ZOND_VERSION_PATCH [0-9]\+/define ZOND_VERSION_PATCH 0/" $(ZOND_INIT_H)
	@echo "Minor-Version erhoeht: $(ZOND_VER_MAJOR).$(NEW_MINOR).0"

.PHONY: bump-major
NEW_MAJOR := $(shell expr $(ZOND_VER_MAJOR) + 1)
bump-major:
	sed -i "s/define ZOND_VERSION_MAJOR [0-9]\+/define ZOND_VERSION_MAJOR $(NEW_MAJOR)/" $(ZOND_INIT_H)
	sed -i "s/define ZOND_VERSION_MINOR [0-9]\+/define ZOND_VERSION_MINOR 0/" $(ZOND_INIT_H)
	sed -i "s/define ZOND_VERSION_PATCH [0-9]\+/define ZOND_VERSION_PATCH 0/" $(ZOND_INIT_H)
	@echo "Major-Version erhoeht: $(NEW_MAJOR).0.0"

.PHONY: tag
tag:
	@if [ -z "$(MSG)" ]; then \
		echo "Fehler: Bitte Beschreibung angeben, z.B. make tag MSG=\"GtkTextView-Rendering\""; \
		exit 1; \
	fi
	@if ! git diff --quiet || ! git diff --cached --quiet; then \
		echo "Fehler: Working tree ist nicht clean. Erst committen, dann taggen."; \
		git status --short; \
		exit 1; \
	fi
	@if git rev-parse "$(GITHUB_TAG)" >/dev/null 2>&1; then \
		echo "Fehler: Tag $(GITHUB_TAG) existiert bereits."; \
		exit 1; \
	fi
	git tag -a $(GITHUB_TAG) -m "zond: $(MSG)"
	@echo "Tag $(GITHUB_TAG) erstellt. Push mit:"
	@echo "  git push origin $(GITHUB_TAG)"

# Oeffentliches Release: Version erhoehen, versionierten Ordner bauen, committen,
# taggen, ZIP auf GitHub hochladen, aufraeumen. Der Build kommt vor dem Commit:
# scheitert er, steht kein Bump-Commit im Repo (src/zond_version.h dann mit
# "git checkout src/zond_version.h" zuruecksetzen).
BUMP ?= patch
.PHONY: publish
publish:
	@if ! git diff --quiet || ! git diff --cached --quiet; then \
		echo "Fehler: Working tree ist nicht clean. Erst committen."; \
		git status --short; \
		exit 1; \
	fi
	$(MAKE) bump-$(BUMP)
	@$(MAKE) do-publish || { \
		echo "Fehler beim Veroeffentlichen. Vor dem Commit: git checkout $(ZOND_INIT_H)"; \
		exit 1; }

# Zweiter Schritt als eigener Make-Lauf, damit die erhoehte Version neu gelesen wird
.PHONY: do-publish
do-publish:
	@if git rev-parse "$(GITHUB_TAG)" >/dev/null 2>&1; then \
		echo "Fehler: Tag $(GITHUB_TAG) existiert bereits."; \
		exit 1; \
	fi
	$(MAKE) release-dir
	git commit -am "Bump to $(RELEASE_VERSION)"
	git push origin
	git tag -a $(GITHUB_TAG) -m "Release $(RELEASE_VERSION)"
	git push origin $(GITHUB_TAG)
	$(MAKE) zip-only
	cp $(RELEASE_ZIP) $(GITHUB_ASSET_ZIP)
	gh release create $(GITHUB_TAG) $(GITHUB_ASSET_ZIP) \
		--title "zond $(RELEASE_VERSION)" \
		--notes "$(if $(MSG),$(MSG),Release $(RELEASE_VERSION))"
	rm -f $(RELEASE_ZIP) $(GITHUB_ASSET_ZIP)
	@echo ""
	@echo "=== Veroeffentlicht: $(GITHUB_TAG) ==="

.PHONY: zip-only
zip-only:
	cd $(RELEASE_DIR) && zip -q -r ../$(RELEASE_ZIP) .
	@echo "ZIP: $(RELEASE_ZIP)"