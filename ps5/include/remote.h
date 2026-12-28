#ifndef KAZU_REMOTE_H
#define KAZU_REMOTE_H
#include <stddef.h>

#include "engine.h"
#include "api.h"

/* App-Seite der Wiedergabe (PS5-Fassung: die Engine laeuft immer in der App). */

enum { REMOTE_NONE, REMOTE_SHELL, REMOTE_LOCAL, REMOTE_PENDING };

int  remote_init(void);
int  remote_mode(void);
const char *remote_info(void);

/* Befehl senden (printf-Format), z. B. remote_send("play %d", i) */
void remote_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Einmal pro Schleifendurchlauf. */
void remote_tick(void);

const EngineStatus *remote_status(void);

/* Warteschlange = Katalog. Schreibt queue.txt nur bei Aenderung. */
void remote_set_queue(const ApiTrack *tracks, int count);

/* 1 oder 3 Sekunden eines Songs ausserhalb der Warteschlange. */
void remote_clip(const char *path, unsigned seconds);
int  remote_clip_state(void);         /* CLIP_* */
void remote_clip_stop(void);

int  remote_radio_play(const char *const *paths, int count, const char *title);
int  remote_radio_active(void);       /* 0 = aus, sonst 1 + Position in der Liste */
int  remote_radio_path(int pos, char *out, int size);

int  remote_export_report(const EngineStatus *st, char *path, size_t size);     /* laeuft nebenher, daher eine Kopie des Status */

#endif
