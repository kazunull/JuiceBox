#ifndef KAZU_REMOTE_H
#define KAZU_REMOTE_H
#include <stddef.h>

#include "engine.h"
#include "api.h"

/*
 * App-Seite der Wiedergabe. Erkennt das Plugin am Status. Fehlt sein Startsignal,
 * kann die App ihr eigenes registriertes Modul im eigenen Prozess starten.
 */

enum { REMOTE_NONE, REMOTE_SHELL, REMOTE_LOCAL, REMOTE_PENDING };

#define BGM_PRX_NAME       "kazumusic_bgm.prx"
#ifndef BGM_PRX_SRC
#define BGM_PRX_SRC        "/app0/" BGM_PRX_NAME
#endif
#ifndef GH_CONFIG_DIR
#define GH_CONFIG_DIR      "/data/GoldHEN"
#endif
#define GH_PLUGINS_DIR     GH_CONFIG_DIR "/plugins"
#define GH_PLUGINS_INI     GH_CONFIG_DIR "/plugins.ini"
#define BGM_PRX_INSTALLED  GH_PLUGINS_DIR "/" BGM_PRX_NAME
/* Prozess, in den GoldHEN das Plugin laedt. Fuer Hintergrund-Wiedergabe MUSS das
 * ein dauerhaft laufender System-Prozess sein (SceShellCore). Eine Titel-ID-Sektion
 * wie [KZMU00001] laedt das Plugin nur in die App selbst -> kein Hintergrund.
 * SceShellCore wird beim Systemstart gelesen, darum nach dem Installieren PS4 neu
 * starten. Friert es ein, die plugins.ini-Zeile per FTP entfernen und neu starten. */
#ifndef BGM_INI_SECTION
#define BGM_INI_SECTION    "SceShellCore"
#endif

int  remote_init(void);
int  remote_mode(void);
/* CustomMusicCore-Companion (eboot2.bin) nutzen: Wiedergabe ueber den BGM-Port,
   statt lokal im Vordergrund. Vor remote_init() aufrufen. */
void remote_enable_customcore(void);
const char *remote_info(void);

/* Befehl senden (printf-Format), z. B. remote_send("play %d", i) */
void remote_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Einmal pro Schleifendurchlauf: Status lesen, Befehle zustellen. */
void remote_tick(void);

const EngineStatus *remote_status(void);

/* Warteschlange = Katalog. Schreibt queue.txt nur bei Aenderung. */
void remote_set_queue(const ApiTrack *tracks, int count);

/* 1 oder 3 Sekunden eines Songs ausserhalb der Warteschlange, lokal oder im Companion. */
void remote_clip(const char *path, unsigned seconds);
int  remote_clip_state(void);         /* CLIP_* */
void remote_clip_stop(void);

/* Auto-DJ: paths[0] sofort, der Rest nur, falls der Companion ohne die App weiterspielt. */
int  remote_radio_play(const char *const *paths, int count, const char *title);
int  remote_radio_active(void);       /* 0 = aus, sonst 1 + Position in der Liste */
int  remote_radio_path(int pos, char *out, int size);

/* Plugin-Verwaltung (reine Dateioperationen). */
int  remote_plugin_installed(void);   /* 1 = in plugins.ini eingetragen und Datei da */
int  remote_plugin_state(void);       /* zuletzt bekannter Stand ohne Dateizugriff */
int  remote_plugin_needs_update(void);
int  remote_install_plugin(void);     /* 0 = ok, <0 = Fehler */
int  remote_uninstall_plugin(void);

/* Diagnosezeilen fuer die Settings */
int  remote_diag(char lines[][100], int max);
int  remote_export_report(char *path, size_t size);

#endif
