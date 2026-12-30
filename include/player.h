#ifndef KAZU_PLAYER_H
#define KAZU_PLAYER_H

#include <pthread.h>
#include <stdint.h>

typedef enum { PLAYER_STOPPED, PLAYER_PLAYING, PLAYER_PAUSED } PlayerState;

typedef struct {
    char        current_path[2048];
    char        current_title[256];
    int         current_index;          /* Index in der Track-Liste (wird von main gepflegt) */
    PlayerState state;
    double      position_sec;           /* aktuelle Wiedergabeposition */
    double      duration_sec;           /* Gesamtdauer (Xing/Info-Header, Bitrate oder WAV-Header) */
    int         volume;                 /* 0-32768 */
    pthread_mutex_t lock;
    pthread_cond_t  resume;
} Player;

void player_init(int user_id);
void player_radio_mute(int mute);
void player_play_clip(const char *path, unsigned seconds);
void player_play(const char *path);
void player_pause(void);
void player_resume(void);
void player_stop(void);
void player_seek(double seconds);
void player_set_volume(int vol);
/* Weicher Uebergang in Sekunden, 0 = aus. player_take_finished meldet das Ende dann entsprechend frueher. */
void player_set_fade(int seconds);
void player_keep_tail(void);            /* das naechste player_play blendet ueber */
void player_shutdown(void);
PlayerState player_get_state(void);
void player_get_progress(double *pos, double *dur);

/* Zusaetze fuer die UI */
int  player_get_volume(void);
void player_set_meta(const char *title, int index);
int  player_get_index(void);
/* Liefert 1 genau einmal, nachdem ein Track regulaer zu Ende gespielt wurde. */
int  player_take_finished(void);
/* 1 genau einmal, nachdem ein Track mit Fehler abgebrochen ist. */
int  player_take_failed(void);
void player_get_path(char *out, int out_size);
/* Vor player_init: zweiter Benutzer fuer sceAudioOutOpen, falls der erste scheitert. */
void player_set_alt_user(int user_id);
int  player_get_port(void);
/* Letzte Fehlermeldung oder Statuszeile ("Puffern...", "HTTP 404", ...). */
void player_get_status(char *out, int out_size);
int player_lag_ms(void);
int  player_is_buffering(void);

#endif
