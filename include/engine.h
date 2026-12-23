#ifndef KAZU_ENGINE_H
#define KAZU_ENGINE_H

/*
 * Wiedergabe-Engine: Warteschlange + Befehle um player.c herum.
 *
 * Laeuft entweder
 *   - im Hintergrund-Modul kazumusic_bgm.prx im Prozess SceShellUI
 *     (Musik laeuft im Startbildschirm/XMB und nach dem Schliessen der App weiter), oder
 *   - als Rueckfall direkt in der App, falls das Modul nicht geladen werden kann.
 *
 * Protokoll App <-> Modul (nur Dateien in KZ_DIR, siehe remote.c / bgm_main.c):
 *   queue.txt   Warteschlange: Zeile 1 "KZQ1 <anzahl> <hash>", danach ein Pfad pro Zeile
 *   cmd.txt     Befehle "<seq> <befehl>" pro Zeile, atomar per .tmp + rename geschrieben.
 *               Das Modul fuehrt jede seq > zuletzt erledigter genau einmal aus.
 *   status.txt  key=value-Zeilen, alle 200 ms vom Modul geschrieben (atomar)
 *
 * Befehle: play <i> | toggle | pause | resume | stop | next | prev | seek <sek> |
 *          volume <0-32768> | shuffle <0/1> | repeat <0/1> | queue | quit |
 *          clip <1|3> (Pfad steht in clip.txt) | clipstop |
 *          dj (Titelliste in dj.txt, schaltet selbst weiter) |
 *          hold <0/1> (WRLD Party: am Songende kurz auf die Wahl der App warten)
 */

#define ENGINE_VERSION    2
/* Datenordner. Die App sieht ihn als /data/kazumusic; im Prozess SceShellUI
 * heisst er evtl. anders (z. B. /user/data/kazumusic). Das Modul sucht ihn
 * deshalb ueber die Datei app_marker.txt, die die App dort ablegt. */
#define KZ_DIR_DEFAULT    "/data/kazumusic"
#define KZ_MARKER_NAME    "app_marker.txt"
extern char g_kz_dir[96];
extern char g_kz_queue_file[128];
extern char g_kz_cmd_file[128];
extern char g_kz_status_file[128];
extern char g_kz_handle_file[128];
extern char g_kz_bgm_log[128];
void kz_set_dir(const char *dir);
/* Datei/Ordner fuer alle Prozesse freigeben (App und SceShellUI laufen unter verschiedenen Benutzern) */
void kz_make_public(const char *path, int is_dir);

#define KZ_DIR            g_kz_dir
#define KZ_QUEUE_FILE     g_kz_queue_file
#define KZ_CMD_FILE       g_kz_cmd_file
#define KZ_STATUS_FILE    g_kz_status_file
#define KZ_HANDLE_FILE    g_kz_handle_file

typedef struct {
    int      version;
    unsigned seq_done;     /* zuletzt ausgefuehrte Befehlsnummer */
    long long alive;       /* time(NULL) beim Schreiben */
    int      state;        /* PlayerState */
    int      index;        /* Index in der Warteschlange, -1 = keiner */
    int      count;        /* Laenge der Warteschlange */
    unsigned qhash;        /* Hash der geladenen Warteschlange */
    double   pos, dur;
    int      volume;
    int      shuffle, repeat;
    int      buffering, lag_ms;
    int      radio, clip;  /* clip: CLIP_* */
    int      dj;           /* 0 = aus, sonst 1 + Zeile in dj.txt */
    int      hold, wait;   /* wait: 1 + naechster Titel, solange das Modul auf die App wartet */
    char     msg[128];
    char     phase[24];    /* Modul: "start", "netz", "audio", "bereit" */
    int      port;         /* Audio-Port, <0 = Fehlercode */
} EngineStatus;

void engine_init(int user_id);
int engine_radio_track(const char *path, const char *title);
int engine_radio_active(void);
int engine_path_line(const char *name, int line, char *out, int size);
void engine_shutdown(void);
enum { CLIP_IDLE, CLIP_PLAYING, CLIP_DONE, CLIP_FAILED };
#ifndef KZ_BGM_MODULE
#include "api.h"
int engine_album_queue(const ApiTrack *tracks, int n, unsigned *hash);
#endif
void engine_clip(const char *path, unsigned seconds);
int engine_clip_state(void);
void engine_clip_stop(void);
/* Fuehrt eine Befehlszeile ohne seq aus ("next", "play 12" ...). */
void engine_command(const char *cmd);
/* Regelmaessig aufrufen (Trackende -> naechster Track usw.). */
void engine_tick(void);
void engine_get_status(EngineStatus *st);

/* Hilfen fuer beide Seiten */
unsigned engine_hash(const void *data, unsigned len, unsigned h);
int  engine_write_status_file(const EngineStatus *st);
int  engine_read_status_file(EngineStatus *st);
int  engine_read_status_at(const char *dir, EngineStatus *st);
extern const char *const kz_shared_dirs[];

#endif
