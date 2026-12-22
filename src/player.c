/*
 * player.c - Audio-Thread: HTTP-Streaming -> dr_mp3 / WAV -> Resampler -> sceAudioOut
 *
 * Aufbau:
 *   Hauptthread                     Audio-Thread
 *   player_play()/seek()/stop() --> s_cmd + cond_broadcast + sceHttpAbortRequest
 *   player_pause()/resume()   -->  state; der Audio-Thread wartet in ctl_check()
 *                                   auf der Condition Variable "resume"
 *
 * Dekodierung:
 *   - MP3 ueber die Low-Level-API von dr_mp3 (drmp3dec_decode_frame). So kann
 *     frameweise aus einem eigenen Netz-Puffer gelesen werden, und die Signatur
 *     von drmp3_init() (die sich in v0.7 geaendert hat) spielt keine Rolle.
 *     drmp3_config mit Ausgaberate gibt es seit v0.6 nicht mehr, darum
 *     resampelt ein eigener linearer Resampler auf 48 kHz.
 *   - WAV: RIFF-Chunks parsen, PCM 8/16/24/32-Bit oder Float32 -> S16.
 *
 * Seeking:
 *   Verbindung schliessen und mit "Range: bytes=<off>-" neu oeffnen.
 *   MP3: Offset aus Xing/Info-TOC (falls vorhanden), sonst linear ueber
 *   (Dateigroesse - ID3-Tag) x Anteil. WAV: exakt ueber block_align.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <pthread.h>

#include <orbis/AudioOut.h>
#include <orbis/libkernel.h>
#include <orbis/UserService.h>

#define DR_MP3_IMPLEMENTATION
/* Kein assert(): im Shell-Modul (SceLibcInternal) gibt es __assert_fail nicht */
#define DRMP3_ASSERT(x) ((void)0)
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"

#include "player.h"
#include "clip.h"
#include "log.h"
#include "download.h"
#include "net.h"
#include "music_api.h"
#include "radio.h"
#include "jb_trace.inc"

#ifdef KZ_CUSTOM_CORE
int sceCustomMusicCoreBgmOutput(const void *);
#endif

#if defined(DRMP3_VERSION_MINOR) && (DRMP3_VERSION_MAJOR > 0 || DRMP3_VERSION_MINOR >= 7)
#  define FRAME_RATE(info) ((info).sample_rate)
#else
#  define FRAME_RATE(info) ((info).hz)
#endif

#define OUT_RATE        48000
#define OUT_FRAMES      256                 /* Granularitaet von sceAudioOutOutput */
#define FIFO_FRAMES     16384
#define IN_BUF_SIZE     (64 * 1024)
#define MP3_MIN_FILL    (16 * 1024)
#define FEED_CHUNK      512                 /* Eingabe-Frames pro Resampler-Durchlauf */

enum { CMD_NONE, CMD_PLAY, CMD_SEEK, CMD_STOP };
enum { R_END, R_INTERRUPT, R_ERROR, R_AUDIO_ERROR, R_CLIP_END };
enum { FMT_UNKNOWN, FMT_MP3, FMT_WAV };

/* ------------------------------------------------------------------ */
/* Gemeinsamer Zustand (geschuetzt durch g_player.lock)                */
/* ------------------------------------------------------------------ */

static Player    g_player;
static pthread_t s_thread;
static int       s_thread_started = 0;
static int       s_port = -1;
static int       s_alt_user = -1;   /* zweiter Versuch mit diesem Benutzer */
static int       s_user;
static int       s_reopened;
static int       s_focus_check;
static int       s_in_xmb;

static int    s_cmd = CMD_NONE;
/* Keep the queue path intact for engine reloads during and after a quiz. */
static char s_clip_path[sizeof(((Player *)0)->current_path)];
static unsigned s_cmd_limit; /* protected by g_player.lock */
static unsigned s_limit;     /* audio thread only */
static double s_cmd_seek = 0.0;
static int    s_quit = 0;
static int    s_finished = 0;
static int    s_failed = 0;
static int    s_buffering = 0;
static int s_lag_ms;
int player_lag_ms(void)
{
    pthread_mutex_lock(&g_player.lock);
    int ms = s_lag_ms;
    pthread_mutex_unlock(&g_player.lock);
    return ms;
}
static int    s_active_req;
static uint64_t ad_mute_until;
void player_radio_mute(int mute)
{
    pthread_mutex_lock(&g_player.lock);
    ad_mute_until = mute ? sceKernelGetProcessTime() + 7000000 : 0;
    pthread_mutex_unlock(&g_player.lock);
}
static char   s_status[128] = "";

/* ------------------------------------------------------------------ */
/* Nur Audio-Thread                                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    char    path[sizeof(g_player.current_path)];
    int     valid;
    int     format;
    int64_t total_len;      /* komplette Dateigroesse, -1 unbekannt */
    int64_t audio_start;    /* MP3: Ende des ID3v2-Tags, WAV: Beginn des data-Chunks */
    int64_t audio_len;      /* Bytes Audiodaten */
    double  duration;
    /* MP3 */
    int     has_toc, kbps;
    uint8_t toc[100];
    /* WAV */
    int     wav_fmt;        /* 1 = PCM, 3 = Float */
    int     channels;
    int     rate;
    int     bits;
    int     block_align;
} TrackInfo;

typedef struct {
    int64_t   total_length;
    FILE     *file;
    NetStream stream;
    int       live, retries;
    int       online;
    char      url[2048];
    int64_t   pos;          /* absoluter Datei-Offset des naechsten Bytes */
    int       open;
} Src;

typedef struct {
    double  step;           /* Eingaberate / Ausgaberate */
    double  frac;
    int16_t last[2];
    int     have_last;
    int     rate;
} Resampler;

static TrackInfo s_ti;
static uint8_t   s_in[IN_BUF_SIZE];
static int       s_in_n = 0;
static drmp3dec  s_dec;
static int16_t   s_pcm[DRMP3_MAX_SAMPLES_PER_FRAME];
static int16_t   s_conv[FEED_CHUNK * 2];
static int16_t   s_fifo[FIFO_FRAMES * 2];
static int       s_fifo_n = 0;
static int16_t   s_block[OUT_FRAMES * 2];
static Resampler s_rs;
static uint64_t  s_frames_out = 0;
static double    s_start_sec = 0.0;

/* ------------------------------------------------------------------ */
/* Steuerung                                                           */
/* ------------------------------------------------------------------ */

static void set_status_locked(const char *msg)
{
    snprintf(s_status, sizeof(s_status), "%s", msg ? msg : "");
}

static void set_status(const char *msg)
{
    pthread_mutex_lock(&g_player.lock);
    set_status_locked(msg);
    pthread_mutex_unlock(&g_player.lock);
}

static void set_buffering(int on)
{
    pthread_mutex_lock(&g_player.lock);
    s_buffering = on;
    pthread_mutex_unlock(&g_player.lock);
}

static int cmd_pending(void)
{
    pthread_mutex_lock(&g_player.lock);
    int r = (s_cmd != CMD_NONE) || s_quit;
    pthread_mutex_unlock(&g_player.lock);
    return r;
}

/* Blockiert, solange pausiert. 1 = abbrechen (neuer Befehl / Beenden). */
static int ctl_check(void)
{
    pthread_mutex_lock(&g_player.lock);
    while (g_player.state == PLAYER_PAUSED && s_cmd == CMD_NONE && !s_quit)
        pthread_cond_wait(&g_player.resume, &g_player.lock);
    int r = (s_cmd != CMD_NONE) || s_quit;
    pthread_mutex_unlock(&g_player.lock);
    return r;
}

/* Muss mit gehaltenem Lock aufgerufen werden. */
static void interrupt_locked(void)
{
    if (s_active_req > 0) net_abort(s_active_req);
    pthread_cond_broadcast(&g_player.resume);
}

/* ------------------------------------------------------------------ */
/* Lokale Audioquelle                         */
/* ------------------------------------------------------------------ */

static void src_close(Src *s)
{
    if (s->stream.req > 0) {
        pthread_mutex_lock(&g_player.lock);
        s_active_req = 0;
        pthread_mutex_unlock(&g_player.lock);
        net_close(&s->stream);
    }
    if (s->file) fclose(s->file);
    s->file = NULL;
    s->open = 0;
}

static int src_open(Src *s, int64_t offset)
{
    if (s->live || s->online) {
        char url[2048];
        if (s->online) music_file_url(s->url, url, sizeof(url), 0);
        if (s->live && offset != 0) return -1;
        int rc = net_open(&s->stream, s->live ? RADIO_STREAM_URL : url, offset);
        if (!s->live && (rc == -13 || rc == -502 || rc == -503 || rc == -504) && !cmd_pending())
            rc = net_open(&s->stream, s->live ? RADIO_STREAM_URL : url, offset);
        JB_ADD(JB_OPEN_COUNT,1);
        JB_SET(JB_OPEN_RC,rc);
        JB_SET(JB_HTTP,rc>=0?s->stream.status:0);
        if (rc < 0) {
            kz_log("[%s] stream open rc=%d", s->live ? "radio" : "music", rc);
            return -1;
        }
        pthread_mutex_lock(&g_player.lock);
        int pending = s_cmd != CMD_NONE || s_quit;
        if (!pending) s_active_req = s->stream.req;
        pthread_mutex_unlock(&g_player.lock);
        if (pending || s->stream.range_start != offset) {
            src_close(s);
            return -1;
        }
        s->total_length = s->live ? -1 : s->stream.total_length;
        s->pos = offset;
        s->open = 1;
        return 0;
    }
    s->file = fopen(s->url, "rb");
    if (!s->file) return -1;
    if (fseek(s->file, 0, SEEK_END) || (s->total_length = ftell(s->file)) < 0 ||
        fseek(s->file, (long)offset, SEEK_SET)) {
        src_close(s);
        return -1;
    }
    s->pos = offset;
    s->open = 1;
    return 0;
}

static int read_direct(Src *s, void *buf, uint32_t n)
{
    if (s->live || s->online) {
        int read = net_read(&s->stream, buf, s->live && n > 4096 ? 4096 : n);
        /* Keep the same producer and PCM clock across failed station requests.
         * During retries the decoder can continue using all buffered bytes. */
        for (int attempt=0; s->live && read<=0 && attempt<5 && !cmd_pending(); attempt++) {
            JB_ADD(JB_RETRIES,1);
            kz_log("[radio] reconnect attempt=%d rc=0x%08X reserve=%dms",
                   attempt+1, (unsigned)read, player_lag_ms());
            src_close(s);
            for (int i=0; attempt && i<(2<<attempt) && !cmd_pending(); ++i)
                sceKernelUsleep(50000);
            if (cmd_pending()) return -1;
            read = src_open(s,0);
            if (read < 0) continue;
            read = net_read(&s->stream, buf, n > 4096 ? 4096 : n);
            if (read > 0) kz_log("[radio] stream resumed attempt=%d",attempt+1);
        }
        if (s->online && read <= 0 && (read < 0 || s->pos < s->total_length)) {
            int64_t resume = s->pos;
            while (read <= 0 && s->retries < 2 && !cmd_pending()) {
                JB_ADD(JB_RETRIES,1);
                kz_log("[music] retry %d at byte %lld rc=%d", ++s->retries, (long long)resume, read);
                src_close(s);
                if (cmd_pending() || src_open(s, resume) < 0) { read = -1; continue; }
                read = net_read(&s->stream, buf, n);
            }
            if (read <= 0) { JB_SET(JB_LAST_READ,read); JB_ADD(JB_READ_ERR,1); return -1; }
        }
        JB_SET(JB_LAST_READ,read);
        if (read>0) JB_ADD(JB_BYTES_IN,read);
        if (read<0) JB_ADD(JB_READ_ERR,1);
        if (read > 0) s->pos += read;
        else if (read < 0 && !cmd_pending()) kz_log("[%s] stream read rc=%d", s->live ? "radio" : "music", read);
        return read;
    }
    size_t read = fread(buf, 1, n, s->file);
    s->pos += read;
    return !read && ferror(s->file) ? -1 : (int)read;
}

/* One producer owns the MP3 connection. The decoder drains up to 640 KiB
 * of read-ahead while the producer waits on HTTP or reconnects. */
static struct {
    unsigned char data[640 * 1024];
    unsigned head, used;
    int running, done, stop, error, primed;
    pthread_t tid;
} livebuf;

static void *live_reader(void *arg)
{
    Src *s = arg;
    unsigned char block[4096];
    pthread_mutex_lock(&g_player.lock);
    for (;;) {
        while (!livebuf.stop && !s_quit && !s_cmd &&
               livebuf.used > sizeof(livebuf.data)-sizeof(block))
            pthread_cond_wait(&g_player.resume, &g_player.lock);
        if (livebuf.stop || s_quit || s_cmd) break;
        pthread_mutex_unlock(&g_player.lock);
        uint64_t before = sceKernelGetProcessTime();
        int n = read_direct(s, block, sizeof(block));
        uint64_t gap = sceKernelGetProcessTime()-before;
        if (gap>=1000000) JB_SET(JB_LAST_GAP,gap/1000);
        if (s->live && gap >= 1000000 && !cmd_pending())
            kz_log("[radio] HTTP gap=%llums reserve=%dms", (unsigned long long)(gap/1000), player_lag_ms());
        pthread_mutex_lock(&g_player.lock);
        if (n <= 0 || livebuf.stop || s_cmd || s_quit) {
            livebuf.error = n < 0 || s->live;
            break;
        }
        unsigned tail = (livebuf.head + livebuf.used) % sizeof(livebuf.data);
        unsigned first = sizeof(livebuf.data) - tail;
        if (first > (unsigned)n) first = n;
        memcpy(livebuf.data + tail, block, first);
        memcpy(livebuf.data, block + first, n - first);
        livebuf.used += n;
        JB_SET(JB_BUFFER,livebuf.used);
        pthread_cond_broadcast(&g_player.resume);
    }
    livebuf.done = 1;
    pthread_cond_broadcast(&g_player.resume);
    pthread_mutex_unlock(&g_player.lock);
    return NULL;
}

static int src_read(Src *s, void *buf, uint32_t n)
{
    if (!livebuf.running) return read_direct(s, buf, n);
    pthread_mutex_lock(&g_player.lock);
    unsigned target = 1;
    if (!livebuf.primed || !livebuf.used) {
        unsigned kbps = s_ti.kbps > 0 ? s_ti.kbps : 192;
        target = s->live ? kbps * 125u * (livebuf.primed ? 15u : 10u) : 16384;
        if (target > sizeof(livebuf.data)-4096) target = sizeof(livebuf.data)-4096;
        if (livebuf.used < target && !livebuf.done) s_buffering = 1;
    }
    uint64_t start = sceKernelGetProcessTime();
    while (livebuf.used < target && !livebuf.done && !s_cmd && !s_quit)
        pthread_cond_wait(&g_player.resume, &g_player.lock);
    if (!livebuf.used || s_cmd || s_quit) {
        int rc = livebuf.error || s_cmd || s_quit ? -1 : 0;
        pthread_mutex_unlock(&g_player.lock);
        return rc;
    }
    int refill = livebuf.primed;
    livebuf.primed = 1;
    s_buffering = 0;
    if (n > livebuf.used) n = livebuf.used;
    if (n > sizeof(livebuf.data)-livebuf.head) n = sizeof(livebuf.data)-livebuf.head;
    memcpy(buf, livebuf.data + livebuf.head, n);
    livebuf.head = (livebuf.head + n) % sizeof(livebuf.data);
    livebuf.used -= n;
    JB_SET(JB_BUFFER,livebuf.used);
    unsigned reserve = livebuf.used+n;
    pthread_cond_broadcast(&g_player.resume);
    pthread_mutex_unlock(&g_player.lock);
    if (target > 1) { JB_ADD(JB_REFILL,1); JB_SET(JB_LAST_WAIT,(sceKernelGetProcessTime()-start)/1000); }
    if (s->live && target > 1)
        kz_log("[radio] %s bytes=%u kbps=%d wait=%llums",refill?"refilled":"primed",
               reserve,s_ti.kbps,(unsigned long long)((sceKernelGetProcessTime()-start)/1000));
    return n;
}

static void stop_live_reader(void)
{
    if (!livebuf.running) return;
    pthread_mutex_lock(&g_player.lock);
    livebuf.stop = 1;
    if (!livebuf.done) interrupt_locked();
    pthread_mutex_unlock(&g_player.lock);
    pthread_join(livebuf.tid, NULL);
    livebuf.running = 0;
}

static int src_read_full(Src *s, void *buf, int n)
{
    int got = 0;
    while (got < n) {
        int r = src_read(s, (uint8_t *)buf + got, (uint32_t)(n - got));
        if (r <= 0) return (r < 0) ? -1 : got;
        got += r;
    }
    return got;
}

static int src_discard(Src *s, int64_t n)
{
    uint8_t tmp[4096];
    while (n > 0) {
        int want = (n > (int64_t)sizeof(tmp)) ? (int)sizeof(tmp) : (int)n;
        int r = src_read(s, tmp, (uint32_t)want);
        if (r <= 0) return -1;
        n -= r;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Ausgabe: Resampler -> FIFO -> sceAudioOutOutput                      */
/* ------------------------------------------------------------------ */

static void rs_reset(Resampler *rs, int rate)
{
    memset(rs, 0, sizeof(*rs));
    rs->rate = rate;
    rs->step = (double)rate / (double)OUT_RATE;
}

static inline void fifo_put(int16_t l, int16_t r)
{
    if (s_fifo_n < FIFO_FRAMES) {
        s_fifo[s_fifo_n * 2]     = l;
        s_fifo[s_fifo_n * 2 + 1] = r;
        s_fifo_n++;
    }
}

/* Linearer Resampler. in: interleaved S16 mit ch Kanaelen (1 oder mehr; nur L/R werden genutzt). */
static void rs_push(Resampler *rs, const int16_t *in, int frames, int ch)
{
    if (rs->rate == OUT_RATE) {
        for (int i = 0; i < frames; i++) {
            int16_t l = in[i * ch];
            fifo_put(l, ch > 1 ? in[i * ch + 1] : l);
        }
        return;
    }
    for (int i = 0; i < frames; i++) {
        int16_t cl = in[i * ch];
        int16_t cr = ch > 1 ? in[i * ch + 1] : cl;
        if (!rs->have_last) {
            rs->last[0] = cl; rs->last[1] = cr;
            rs->have_last = 1;
            continue;
        }
        while (rs->frac < 1.0) {
            double t = rs->frac;
            fifo_put((int16_t)(rs->last[0] + (cl - rs->last[0]) * t),
                     (int16_t)(rs->last[1] + (cr - rs->last[1]) * t));
            rs->frac += rs->step;
        }
        rs->frac -= 1.0;
        rs->last[0] = cl; rs->last[1] = cr;
    }
}

/* Gueltige PS4-User-IDs sind kleine Zahlen; 0xFF ist der System-Kontext.
 * sceUserServiceGetInitialUser() lieferte im Shell-Prozess einen Zeigerwert
 * (z. B. 0x1B2E1F18) - das ist KEIN Benutzer und gibt INVALID_USER (0x809B0001). */
static int valid_user(int id)
{
    return id == 0xFF || (id > 0 && id < 0x10000);
}

/*
 * Audio-Port oeffnen. Erkenntnis aus den echten XMB-Logs:
 *   - BGM-Port (type=1) laesst sich zwar oeffnen, bleibt aber stumm
 *     (sceAudioOutGetPortState -> output=0), weil die System-Shell den echten
 *     BGM-Mix besitzt.
 *   - Main-Port (type=0) ist tatsaechlich hoerbar (output != 0, im Log 0x83).
 * Darum zuerst Main mit System-User (0xFF), dann der angemeldete Benutzer,
 * BGM nur als letzter Ausweg. Jeder Versuch wird mit Fehlercode protokolliert.
 * PortIndex ist immer 0 (fuer Main 0..7 moeglich, 0 ist frei; fuer BGM Pflicht).
 */
static int open_music_port(void)
{
#ifdef KZ_CUSTOM_CORE
    /* BGM-Port kommt von sceCustomMusicCoreBgmOpen (bgm_main.c), nicht sceAudioOut. */
    return 0;
#else
    struct { int user; int type; const char *name; } cand[] = {
        { s_user,     ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, "MAIN/System" },
        { s_alt_user, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, "MAIN/User"   },
        { s_user,     1,                              "BGM/System"  },
    };
    for (int i = 0; i < (int)(sizeof(cand) / sizeof(cand[0])); i++) {
        if (!valid_user(cand[i].user)) continue;
        if (i == 1 && cand[1].user == cand[0].user) continue; /* nicht doppelt */
        int port = sceAudioOutOpen(cand[i].user, (enum OrbisAudioOutPort)cand[i].type, 0,
                                   OUT_FRAMES, OUT_RATE, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
        if (port < 0) {
            kz_log("[audio] %s (user=0x%X type=%d index=0) fehlgeschlagen rc=0x%08X",
                   cand[i].name, cand[i].user, cand[i].type, (unsigned)port);
            continue;
        }
        OrbisAudioOutPostState ps = {0};
        int sr = sceAudioOutGetPortState(port, &ps);
        kz_log("[audio] %s offen: port=%d state_rc=0x%08X output=0x%X (0 = stumm)",
               cand[i].name, port, (unsigned)sr, ps.output);
        return port;
    }
    kz_log("[audio] kein Audio-Port verfuegbar");
    return -1;
#endif
}

#ifndef KZ_BGM_MODULE
/* One atomic snapshot. Only the audio thread owns the filter history. */
static uint64_t levels;
static void measure_block(void)
{
    static int low[2];
    uint64_t bass = 0, total = 0;
    for (int i = 0; i < OUT_FRAMES * 2; i++) {
        int sample = s_block[i], *lp = &low[i & 1];
        /* 1 - exp(-2*pi*150/48000) ~= 20/1024. */
        *lp += (sample - *lp) * 20 / 1024;
        bass += *lp * *lp;
        total += sample * sample;
    }
    const unsigned n = OUT_FRAMES * 2;
    __atomic_store_n(&levels, ((bass/n) << 32) | (total/n), __ATOMIC_RELAXED);
}

void player_levels(uint32_t *bass, uint32_t *total)
{
    uint64_t block = __atomic_exchange_n(&levels, 0, __ATOMIC_RELAXED);
    *bass = block >> 32;
    *total = (uint32_t)block;
}
#endif

static int output_block(const int16_t *src)
{
    pthread_mutex_lock(&g_player.lock);
    int vol = ad_mute_until && sceKernelGetProcessTime() < ad_mute_until ? 0 : g_player.volume;
    int focus = s_focus_check;
    int in_xmb = s_in_xmb;
    s_focus_check = 0;
    pthread_mutex_unlock(&g_player.lock);

    if (vol >= 32768) {
        memcpy(s_block, src, sizeof(s_block));
    } else {
        for (int i = 0; i < OUT_FRAMES * 2; i++)
            s_block[i] = (int16_t)(((int32_t)src[i] * vol) >> 15);
    }
    unsigned valid = clip_trim(s_block, OUT_FRAMES, s_frames_out, s_limit);
#ifndef KZ_BGM_MODULE
    measure_block();
#endif
#ifdef KZ_CUSTOM_CORE
    int rc = sceCustomMusicCoreBgmOutput(s_block);
    if (rc < 0) {
        JB_ADD(JB_AUDIO_FAIL,1); JB_SET(JB_OUTPUT_RC,rc);
        kz_log("[audio] BgmOutput failed rc=0x%08X accepted_frames=%llu",
               (unsigned)rc, (unsigned long long)s_frames_out);
        return R_AUDIO_ERROR;
    }
#else
    int rc = s_port >= 0 ? sceAudioOutOutput(s_port, s_block) : -1;
    if (rc < 0) {
        JB_ADD(JB_AUDIO_FAIL,1); JB_SET(JB_OUTPUT_RC,rc);
        kz_log("[audio] output failed port=%d rc=0x%08X accepted_frames=%llu",
               s_port, (unsigned)rc, (unsigned long long)s_frames_out);
        if (s_reopened || cmd_pending()) return R_AUDIO_ERROR;
        s_reopened = 1;
        if (s_port >= 0) sceAudioOutClose(s_port);
        int port = open_music_port();
        pthread_mutex_lock(&g_player.lock);
        s_port = port;
        pthread_mutex_unlock(&g_player.lock);
        if (port < 0) return R_AUDIO_ERROR;
        JB_ADD(JB_REOPEN,1);
        rc = sceAudioOutOutput(port, s_block);
        if(rc<0){ JB_ADD(JB_AUDIO_FAIL,1); JB_SET(JB_OUTPUT_RC,rc); }
        kz_log("[audio] retry same block port=%d rc=0x%08X", port, (unsigned)rc);
        if (rc < 0) return R_AUDIO_ERROR;
    }
#endif

    /* Nur Diagnose: Routing-Status am ersten Block und alle 10 s protokollieren.
     * KEIN Schliessen/Neu-Oeffnen mehr - genau das erzeugte PORT_FULL (0x80260005)
     * und Aussetzer. Ist output=0 (stumm), hilft ein Portwechsel ohnehin nicht;
     * dann besitzt die System-Shell den Mix und es ist ein Routing-Thema, kein Slot. */
#ifndef KZ_CUSTOM_CORE
    if (focus || !s_frames_out || s_frames_out / (OUT_RATE * 10) !=
                         (s_frames_out + OUT_FRAMES) / (OUT_RATE * 10)) {
        OrbisAudioOutPostState route = {0};
        int sr = sceAudioOutGetPortState(s_port, &route);
        JB_ADD(JB_ROUTE_COUNT,1); JB_SET(JB_PORT_RC,sr); JB_SET(JB_ROUTE,route.output);
        kz_log("[audio] port=%d sec=%.1f state_rc=0x%08X output=0x%X vol=%d",
               s_port, s_start_sec + (double)s_frames_out / OUT_RATE, (unsigned)sr,
               route.output, route.volume);
    }
#endif
    (void)in_xmb;

    JB_ADD(JB_FRAMES,valid);
    s_frames_out += valid;
    pthread_mutex_lock(&g_player.lock);
    if (s_cmd == CMD_NONE)
        g_player.position_sec = s_start_sec + (double)s_frames_out / (double)OUT_RATE;
    pthread_mutex_unlock(&g_player.lock);
    return s_limit && s_frames_out >= s_limit ? R_CLIP_END : R_END;
}

/* Spielt alle vollen 256er-Bloecke. 1 = unterbrochen. */
static int drain(void)
{
    int head = 0;
    while (s_fifo_n - head >= OUT_FRAMES) {
        if (ctl_check()) {
            s_fifo_n = 0;
            return 1;
        }
        int rc = output_block(&s_fifo[head * 2]);
        if (rc) { s_fifo_n = 0; return rc; }
        head += OUT_FRAMES;
    }
    if (head > 0) {
        s_fifo_n -= head;
        memmove(s_fifo, &s_fifo[head * 2], (size_t)s_fifo_n * 2 * sizeof(int16_t));
    }
    return 0;
}

/* Rest mit Stille auffuellen und abspielen. */
static int flush_tail(void)
{
    if (s_fifo_n > 0 && !cmd_pending()) {
        while (s_fifo_n < OUT_FRAMES) fifo_put(0, 0);
        int rc = drain();
        if (rc && rc != R_CLIP_END) return rc;
    }
    s_fifo_n = 0;
    int rc;
#ifdef KZ_CUSTOM_CORE
    rc = sceCustomMusicCoreBgmOutput(NULL);
#else
    rc = sceAudioOutOutput(s_port, NULL);
#endif
    if (rc < 0) kz_log("[audio] drain failed port=%d rc=0x%08X", s_port, (unsigned)rc);
    return rc < 0 ? R_AUDIO_ERROR : R_END;
}

static int feed(const int16_t *pcm, int frames, int ch)
{
    while (frames > 0) {
        int n = frames > FEED_CHUNK ? FEED_CHUNK : frames;
        rs_push(&s_rs, pcm, n, ch);
        int rc = drain();
        if (rc) return rc;
        pcm += n * ch;
        frames -= n;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* MP3-Header / Xing                                                    */
/* ------------------------------------------------------------------ */

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint32_t le32(const uint8_t *p) { return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Sucht den ersten Layer-3-Frame und liest Xing/Info bzw. VBRI. */
static void mp3_parse_vbr_header(const uint8_t *b, int n)
{
    static const int sr_tab[3] = { 44100, 48000, 32000 };

    for (int i = 0; i + 4 <= n; i++) {
        if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) continue;
        int ver   = (b[i + 1] >> 3) & 3;   /* 3 = MPEG1, 2 = MPEG2, 0 = MPEG2.5 */
        int layer = (b[i + 1] >> 1) & 3;   /* 1 = Layer III */
        int br    = b[i + 2] >> 4;
        int sri   = (b[i + 2] >> 2) & 3;
        int mode  = b[i + 3] >> 6;
        if (ver == 1 || layer != 1 || br == 0 || br == 15 || sri == 3) continue;

        static const int mpeg1[] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
        static const int mpeg2[] = {0,8,16,24,32,40,48,56,64,80,96,112,128,144,160};
        s_ti.kbps = ver == 3 ? mpeg1[br] : mpeg2[br];
        int sr = sr_tab[sri] >> (ver == 3 ? 0 : (ver == 2 ? 1 : 2));
        int spf = (ver == 3) ? 1152 : 576;
        int side = (ver == 3) ? (mode == 3 ? 17 : 32) : (mode == 3 ? 9 : 17);
        const uint8_t *x = b + i + 4 + side;

        if (x + 120 <= b + n && (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4))) {
            uint32_t flags = be32(x + 4);
            const uint8_t *q = x + 8;
            uint32_t frames = 0, bytes = 0;
            if (flags & 1) { frames = be32(q); q += 4; }
            if (flags & 2) { bytes = be32(q); q += 4; }
            if (flags & 4) { memcpy(s_ti.toc, q, 100); s_ti.has_toc = 1; }
            if (frames) s_ti.duration = (double)frames * spf / sr;
            if (bytes)  s_ti.audio_len = bytes;
        } else {
            const uint8_t *v = b + i + 4 + 32;
            if (v + 26 <= b + n && !memcmp(v, "VBRI", 4)) {
                uint32_t bytes = be32(v + 10), frames = be32(v + 14);
                if (frames) s_ti.duration = (double)frames * spf / sr;
                if (bytes)  s_ti.audio_len = bytes;
            }
        }
        return;
    }
}

static int64_t mp3_seek_offset(double sec)
{
    if (s_ti.duration <= 0.0 || s_ti.audio_len <= 0) return -1;
    double frac = sec / s_ti.duration;
    if (frac < 0) frac = 0;
    if (frac > 0.999) frac = 0.999;
    double pos;
    if (s_ti.has_toc) {
        double p = frac * 100.0;
        int a = (int)p;
        double fa = s_ti.toc[a];
        double fb = (a < 99) ? s_ti.toc[a + 1] : 256.0;
        pos = (fa + (fb - fa) * (p - a)) / 256.0;
    } else {
        pos = frac;
    }
    return s_ti.audio_start + (int64_t)(pos * (double)s_ti.audio_len);
}

/* ------------------------------------------------------------------ */
/* Header-Probe (Stream steht bei Offset 0)                             */
/* ------------------------------------------------------------------ */

static int probe_wav(Src *src)
{
    uint8_t ch[8];
    uint8_t fmt[40];
    int have_fmt = 0;

    s_ti.format = FMT_WAV;
    for (;;) {
        if (src_read_full(src, ch, 8) != 8) return -1;
        uint32_t size = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            int take = size < sizeof(fmt) ? (int)size : (int)sizeof(fmt);
            memset(fmt, 0, sizeof(fmt));
            if (src_read_full(src, fmt, take) != take) return -1;
            if (src_discard(src, (int64_t)size - take + (size & 1)) < 0) return -1;
            s_ti.wav_fmt     = le16(fmt);
            s_ti.channels    = le16(fmt + 2);
            s_ti.rate        = (int)le32(fmt + 4);
            s_ti.block_align = le16(fmt + 12);
            s_ti.bits        = le16(fmt + 14);
            if (s_ti.wav_fmt == 0xFFFE && take >= 26) s_ti.wav_fmt = le16(fmt + 24); /* WAVE_FORMAT_EXTENSIBLE */
            have_fmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            if (!have_fmt) return -1;
            s_ti.audio_start = src->pos;
            s_ti.audio_len = (size == 0 || size == 0xFFFFFFFFu) ? -1 : (int64_t)size;
            if (s_ti.audio_len < 0 && s_ti.total_len > 0) s_ti.audio_len = s_ti.total_len - s_ti.audio_start;
            break;
        } else {
            if (src_discard(src, (int64_t)size + (size & 1)) < 0) return -1;
        }
    }

    int bytes_per_sample = s_ti.bits / 8;
    if (s_ti.channels < 1 || s_ti.rate < 8000 || s_ti.rate > 192000 ||
        s_ti.block_align != s_ti.channels * bytes_per_sample ||
        !((s_ti.wav_fmt == 1 && (s_ti.bits == 8 || s_ti.bits == 16 || s_ti.bits == 24 || s_ti.bits == 32)) ||
          (s_ti.wav_fmt == 3 && s_ti.bits == 32))) {
        set_status("@wav");
        return -2;
    }
    if (s_ti.audio_len > 0)
        s_ti.duration = (double)s_ti.audio_len / ((double)s_ti.rate * s_ti.block_align);
    s_in_n = 0;
    return 0;
}

static int probe(Src *src, const char *path)
{
    uint8_t h[12];

    memset(&s_ti, 0, sizeof(s_ti));
    snprintf(s_ti.path, sizeof(s_ti.path), "%s", path);
    s_ti.total_len = src->total_length;
    s_in_n = 0;

    if (src_read_full(src, h, 12) != 12) return -1;

    if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) {
        if (probe_wav(src) < 0) return -1;
        s_ti.valid = 1;
        return 0;
    }

    /* MP3: ID3v2 ueberspringen (kann wegen eingebettetem Cover mehrere MB gross sein) */
    s_ti.format = FMT_MP3;
    if (!memcmp(h, "ID3", 3)) {
        int64_t tag = (((int64_t)(h[6] & 0x7F)) << 21) | ((h[7] & 0x7F) << 14) | ((h[8] & 0x7F) << 7) | (h[9] & 0x7F);
        tag += 10 + ((h[5] & 0x10) ? 10 : 0);
        s_ti.audio_start = tag;
        if (tag < 12) {
            memcpy(s_in, h + tag, (size_t)(12 - tag));
            s_in_n = (int)(12 - tag);
        } else if (src->online && tag > 256 * 1024 && tag < src->total_length) {
            /* Skip large embedded pictures without transferring them. */
            src_close(src);
            if (cmd_pending()) return -1;
            if (src_open(src, tag) < 0 &&
                (cmd_pending() || src_open(src, 0) < 0 || src_discard(src, tag) < 0)) return -1;
        } else if (src_discard(src, tag - 12) < 0) {
            return -1;
        }
    } else {
        memcpy(s_in, h, 12);
        s_in_n = 12;
    }

    while (s_in_n < (src->live || src->online ? 4096 : MP3_MIN_FILL)) {
        int r = src_read(src, s_in + s_in_n, (uint32_t)(IN_BUF_SIZE - s_in_n));
        if (r < 0) return -1;
        if (r == 0) break;
        s_in_n += r;
    }

    if (s_ti.total_len > 0)
        s_ti.audio_len = s_ti.total_len - s_ti.audio_start;
    mp3_parse_vbr_header(s_in, s_in_n);
    s_ti.valid = 1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Dekodierschleifen                                                    */
/* ------------------------------------------------------------------ */

static int decode_mp3(Src *src)
{
    int eof = 0;
    int min_fill = livebuf.running ? 24576 : 4096;
    int rs_ready = 0;
    drmp3dec_frame_info info;

    drmp3dec_init(&s_dec);

    for (;;) {
        while (!eof && s_in_n < min_fill) {
            int r = src_read(src, s_in + s_in_n, (uint32_t)(IN_BUF_SIZE - s_in_n));
            if (r < 0) return cmd_pending() ? R_INTERRUPT : R_ERROR;
            if (r == 0) eof = 1;
            s_in_n += r;
        }
        if (s_in_n == 0)
            return R_END;

        memset(&info, 0, sizeof(info));
        int samples = drmp3dec_decode_frame(&s_dec, s_in, s_in_n, s_pcm, &info);

        if (info.frame_bytes == 0) {
            if (eof) return R_END;                 /* unvollstaendiger letzter Frame */
            if (s_in_n >= IN_BUF_SIZE) s_in_n = 0; /* 64 KB ohne Sync -> verwerfen */
            min_fill = IN_BUF_SIZE;                /* mehr Daten holen */
            continue;
        }
        min_fill = livebuf.running || src->live ? 4096 : MP3_MIN_FILL;
        if (src->live && info.bitrate_kbps > 0) {
            pthread_mutex_lock(&g_player.lock);
            int lag = (int)(livebuf.used + s_in_n - info.frame_bytes) * 8 / info.bitrate_kbps;
            s_lag_ms = s_lag_ms ? (s_lag_ms * 31 + lag) / 32 : lag;
            pthread_mutex_unlock(&g_player.lock);
        }

        s_in_n -= info.frame_bytes;
        memmove(s_in, s_in + info.frame_bytes, (size_t)s_in_n);

        if (samples <= 0)
            continue; /* ID3-Rest/ungueltige Daten uebersprungen */

        if (!rs_ready || s_rs.rate != FRAME_RATE(info)) {
            rs_reset(&s_rs, FRAME_RATE(info));
            rs_ready = 1;
            if (s_ti.duration <= 0.0 && info.bitrate_kbps > 0 && s_ti.audio_len > 0) {
                /* CBR-Schaetzung, wenn kein Xing/VBRI-Header existiert */
                s_ti.duration = (double)s_ti.audio_len * 8.0 / (info.bitrate_kbps * 1000.0);
                pthread_mutex_lock(&g_player.lock);
                g_player.duration_sec = s_ti.duration;
                pthread_mutex_unlock(&g_player.lock);
            }
            set_buffering(0);
        }

        int out = feed(s_pcm, samples, info.channels);
        if (out) return out;
    }
}

static int16_t wav_sample(const uint8_t *p)
{
    switch (s_ti.bits) {
    case 8:  return (int16_t)((p[0] - 128) << 8);
    case 16: return (int16_t)le16(p);
    case 24: return (int16_t)(p[1] | (p[2] << 8));
    case 32:
        if (s_ti.wav_fmt == 3) {
            float f;
            memcpy(&f, p, 4);
            if (f > 1.0f) f = 1.0f;
            if (f < -1.0f) f = -1.0f;
            return (int16_t)(f * 32767.0f);
        }
        return (int16_t)(p[2] | (p[3] << 8));
    }
    return 0;
}

static int decode_wav(Src *src)
{
    const int ba = s_ti.block_align;
    const int bps = s_ti.bits / 8;
    const int out_ch = s_ti.channels > 1 ? 2 : 1;
    int64_t remaining = (s_ti.audio_len > 0) ? (s_ti.audio_start + s_ti.audio_len - src->pos) : INT64_MAX;

    rs_reset(&s_rs, s_ti.rate);
    set_buffering(0);

    for (;;) {
        int want = IN_BUF_SIZE - s_in_n;
        want -= want % ba;
        if (remaining < want) want = (int)remaining;
        int r = (want > 0) ? src_read(src, s_in + s_in_n, (uint32_t)want) : 0;
        if (r < 0) return cmd_pending() ? R_INTERRUPT : R_ERROR;
        if (r == 0) return R_END;
        remaining -= r;
        s_in_n += r;

        int frames = s_in_n / ba;
        int done = 0;
        while (done < frames) {
            int n = frames - done > FEED_CHUNK ? FEED_CHUNK : frames - done;
            for (int i = 0; i < n; i++) {
                const uint8_t *f = s_in + (size_t)(done + i) * ba;
                s_conv[i * out_ch] = wav_sample(f);
                if (out_ch == 2) s_conv[i * 2 + 1] = wav_sample(f + bps);
            }
            int out = feed(s_conv, n, out_ch);
            if (out) return out;
            done += n;
        }
        int used = frames * ba;
        s_in_n -= used;
        memmove(s_in, s_in + used, (size_t)s_in_n);
    }
}

/* ------------------------------------------------------------------ */
/* Einen Track ab start_sec streamen                                    */
/* ------------------------------------------------------------------ */

static int stream_track(const char *path, double start_sec)
{
    Src src;
    int result;

    memset(&src, 0, sizeof(src));
    src.live = !strcmp(path, RADIO_STREAM_URL);
    src.online = music_track_path(path);
    if (!src.live && !src.online && strncmp(path, KZ_MUSIC_DIR "/", sizeof(KZ_MUSIC_DIR))) return R_ERROR;
    if (src.live) start_sec = 0.0;
    snprintf(src.url, sizeof(src.url), "%s", path);
    s_fifo_n = 0;
    s_frames_out = 0;
    s_reopened = 0;
    s_start_sec = 0.0;
    set_buffering(1);
    set_status("@connecting");

    int known = s_ti.valid && strcmp(s_ti.path, path) == 0;

    if (start_sec > 0.0 && !known) {
        /* Header noch unbekannt: einmal von vorn lesen, um Dauer/Offsets zu bestimmen */
        if (src_open(&src, 0) < 0) goto fail;
        if (probe(&src, path) < 0) { src_close(&src); goto fail; }
        src_close(&src);
        known = 1;
    }

    if (start_sec > 0.0 && known) {
        int64_t off = -1;
        if (s_ti.format == FMT_MP3) {
            off = mp3_seek_offset(start_sec);
        } else if (s_ti.format == FMT_WAV) {
            off = s_ti.audio_start + (int64_t)(start_sec * s_ti.rate) * s_ti.block_align;
            if (s_ti.audio_len > 0 && off >= s_ti.audio_start + s_ti.audio_len)
                off = s_ti.audio_start + s_ti.audio_len - s_ti.block_align;
        }
        if (off < 0) {
            start_sec = 0.0; /* Seek nicht moeglich (Groesse unbekannt) -> von vorn */
        } else {
            if (src_open(&src, off) < 0) goto fail;
            s_in_n = 0;
            s_start_sec = start_sec;
        }
    }

    if (!src.open) {
        if (src_open(&src, 0) < 0) goto fail;
        if (probe(&src, path) < 0) { src_close(&src); goto fail; }
    }

    pthread_mutex_lock(&g_player.lock);
    if (s_cmd != CMD_NONE || s_quit) {
        pthread_mutex_unlock(&g_player.lock);
        src_close(&src);
        return R_INTERRUPT;
    }
    g_player.duration_sec = src.live ? 0.0 : s_ti.duration;
    g_player.position_sec = s_start_sec;
    set_status_locked("");
    pthread_mutex_unlock(&g_player.lock);

    if (src.live || (src.online && s_ti.format == FMT_MP3)) {
        memset(&livebuf, 0, sizeof(livebuf));
        JB_SET(JB_BUFFER,0);
        livebuf.running = kz_thread_start(&livebuf.tid, live_reader, &src, KZ_THREAD_STACK, 0) == 0;
    }
    result = (s_ti.format == FMT_WAV) ? decode_wav(&src) : decode_mp3(&src);
    stop_live_reader();
    if (result == R_END && src.online && !s_frames_out && !s_fifo_n) result = R_ERROR;
    src_close(&src);

    if (result == R_END || result == R_CLIP_END)
        result = flush_tail();
    else
        s_fifo_n = 0;
    set_buffering(0);
    return result;

fail:
    set_buffering(0);
    if (cmd_pending()) return R_INTERRUPT;
    return R_ERROR;
}

static void *audio_thread(void *arg)
{
    (void)arg;
    char path[sizeof(g_player.current_path)];

    for (;;) {
        pthread_mutex_lock(&g_player.lock);
        while (s_cmd == CMD_NONE && !s_quit)
            pthread_cond_wait(&g_player.resume, &g_player.lock);
        if (s_quit) {
            pthread_mutex_unlock(&g_player.lock);
            break;
        }
        int cmd = s_cmd;
        s_limit = cmd == CMD_PLAY ? s_cmd_limit : 0;
        double start = (cmd == CMD_SEEK) ? s_cmd_seek : 0.0;
        s_cmd = CMD_NONE;
        const char *source = s_limit ? s_clip_path : g_player.current_path;
        if (cmd == CMD_STOP || !source[0]) {
            g_player.state = PLAYER_STOPPED;
            g_player.position_sec = 0.0;
            /* An interrupted stream can publish @connecting after player_stop. */
            s_buffering = 0;
            set_status_locked("");
            pthread_mutex_unlock(&g_player.lock);
            continue;
        }
        snprintf(path, sizeof(path), "%s", source);
        pthread_mutex_unlock(&g_player.lock);

        int r = stream_track(path, start);

        pthread_mutex_lock(&g_player.lock);
        if (s_cmd == CMD_NONE && !s_quit) {
            if (r == R_END) {
                g_player.state = PLAYER_STOPPED;
                g_player.position_sec = s_limit ? (double)s_frames_out / OUT_RATE : g_player.duration_sec;
                s_finished = 1;
            } else if (r == R_AUDIO_ERROR) {
                g_player.state = PLAYER_STOPPED;
                set_status_locked("@noaudio");
            } else if (r == R_ERROR) {
                g_player.state = PLAYER_STOPPED;
                s_failed = 1;
                if (!s_status[0] || !strcmp(s_status, "@connecting"))
                    set_status_locked("@failed");
            }
        }
        pthread_mutex_unlock(&g_player.lock);
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Oeffentliche API                                                    */
/* ------------------------------------------------------------------ */

void player_init(int user_id)
{
    s_quit = s_finished = s_failed = s_buffering = 0;
    s_cmd = CMD_NONE;
    s_status[0] = '\0';
    memset(&g_player, 0, sizeof(g_player));
    pthread_mutex_init(&g_player.lock, NULL);
    pthread_cond_init(&g_player.resume, NULL);
    g_player.state = PLAYER_STOPPED;
    g_player.volume = 32768;
    g_player.current_index = -1;

#ifndef KZ_CUSTOM_CORE
    int init_rc = sceAudioOutInit();
    kz_log("[audio] init rc=0x%08X", (unsigned)init_rc);
#endif

    s_user = user_id;
    s_port = open_music_port();
    if (s_port < 0) {
        set_status("@noaudio");
        return;
    }

    if (kz_thread_start(&s_thread, audio_thread, NULL, KZ_THREAD_STACK, 0) == 0)
        s_thread_started = 1;
    else {
#ifndef KZ_CUSTOM_CORE
        sceAudioOutClose(s_port);
#endif
        s_port = -1;
        set_status("@noaudio");
    }
    kz_log("[player] Audio-Port %d, Thread %s", s_port, s_thread_started ? "laeuft" : "FEHLT");
}

void player_play(const char *path)
{
    player_play_clip(path, 0);
}

void player_play_clip(const char *path, unsigned seconds)
{
    if (!path || !path[0]) return;
    pthread_mutex_lock(&g_player.lock);
    if (!s_thread_started) {
        set_status_locked("@noaudio");
        pthread_mutex_unlock(&g_player.lock);
        return;
    }
    snprintf(seconds ? s_clip_path : g_player.current_path, sizeof(g_player.current_path), "%s", path);
    g_player.position_sec = 0.0;
    g_player.duration_sec = 0.0;
    g_player.state = PLAYER_PLAYING;
    ad_mute_until = 0;
    s_cmd_limit = seconds * OUT_RATE;
    s_cmd = CMD_PLAY;
    s_finished = 0;
    s_failed = 0;
    s_lag_ms = 0;
    s_buffering = 1;
    set_status_locked("");
    interrupt_locked();
    pthread_mutex_unlock(&g_player.lock);
}

void player_pause(void)
{
    pthread_mutex_lock(&g_player.lock);
    if (g_player.state == PLAYER_PLAYING)
        g_player.state = PLAYER_PAUSED;
    pthread_mutex_unlock(&g_player.lock);
}

void player_resume(void)
{
    pthread_mutex_lock(&g_player.lock);
    if (g_player.state == PLAYER_PAUSED) {
        g_player.state = PLAYER_PLAYING;
        pthread_cond_broadcast(&g_player.resume);
    }
    pthread_mutex_unlock(&g_player.lock);
}

void player_stop(void)
{
    pthread_mutex_lock(&g_player.lock);
    g_player.state = PLAYER_STOPPED;
    g_player.position_sec = 0.0;
    if (s_cmd_limit) {
        g_player.duration_sec = 0.0;
        s_buffering = 0;
        set_status_locked("");
        s_cmd_limit = 0;
    }
    s_cmd = CMD_STOP;
    s_finished = 0;
    s_failed = 0;
    interrupt_locked();
    pthread_mutex_unlock(&g_player.lock);
}

void player_seek(double seconds)
{
    pthread_mutex_lock(&g_player.lock);
    if (g_player.state != PLAYER_STOPPED && g_player.current_path[0]) {
        double dur = g_player.duration_sec;
        if (seconds < 0.0) seconds = 0.0;
        if (dur > 1.0 && seconds > dur - 1.0) seconds = dur - 1.0;
        s_cmd = CMD_SEEK;
        s_cmd_seek = seconds;
        g_player.position_sec = seconds; /* sofortiges UI-Feedback */
        interrupt_locked();
    }
    pthread_mutex_unlock(&g_player.lock);
}

void player_set_volume(int vol)
{
    if (vol < 0) vol = 0;
    if (vol > 32768) vol = 32768;
    pthread_mutex_lock(&g_player.lock);
    g_player.volume = vol;
    pthread_mutex_unlock(&g_player.lock);
}

int player_get_volume(void)
{
    pthread_mutex_lock(&g_player.lock);
    int v = g_player.volume;
    pthread_mutex_unlock(&g_player.lock);
    return v;
}

void player_shutdown(void)
{
    pthread_mutex_lock(&g_player.lock);
    s_quit = 1;
    interrupt_locked();
    pthread_mutex_unlock(&g_player.lock);

    if (s_thread_started) {
        pthread_join(s_thread, NULL);
        s_thread_started = 0;
    }
#ifndef KZ_CUSTOM_CORE
    if (s_port >= 0) {
        sceAudioOutClose(s_port);
        s_port = -1;
    }
#endif
    pthread_cond_destroy(&g_player.resume);
    pthread_mutex_destroy(&g_player.lock);
}

PlayerState player_get_state(void)
{
    pthread_mutex_lock(&g_player.lock);
    PlayerState s = g_player.state;
    pthread_mutex_unlock(&g_player.lock);
    return s;
}

void player_get_progress(double *pos, double *dur)
{
    pthread_mutex_lock(&g_player.lock);
    if (pos) *pos = g_player.position_sec;
    if (dur) *dur = g_player.duration_sec;
    pthread_mutex_unlock(&g_player.lock);
}

void player_set_meta(const char *title, int index)
{
    pthread_mutex_lock(&g_player.lock);
    snprintf(g_player.current_title, sizeof(g_player.current_title), "%s", title ? title : "");
    g_player.current_index = index;
    pthread_mutex_unlock(&g_player.lock);
}

int player_get_index(void)
{
    pthread_mutex_lock(&g_player.lock);
    int i = g_player.current_index;
    pthread_mutex_unlock(&g_player.lock);
    return i;
}

void player_set_alt_user(int user_id) { s_alt_user = user_id; }
int player_get_port(void)
{
    pthread_mutex_lock(&g_player.lock);
    int port = s_port;
    pthread_mutex_unlock(&g_player.lock);
    return port;
}

void player_check_route(int background)
{
    pthread_mutex_lock(&g_player.lock);
    s_focus_check = background ? 2 : 1;
    s_in_xmb = background;
    pthread_mutex_unlock(&g_player.lock);
}

int player_take_failed(void)
{
    pthread_mutex_lock(&g_player.lock);
    int f = s_failed;
    s_failed = 0;
    pthread_mutex_unlock(&g_player.lock);
    return f;
}

void player_get_path(char *out, int out_size)
{
    pthread_mutex_lock(&g_player.lock);
    snprintf(out, (size_t)out_size, "%s", g_player.current_path);
    pthread_mutex_unlock(&g_player.lock);
}

int player_take_finished(void)
{
    pthread_mutex_lock(&g_player.lock);
    int f = s_finished;
    s_finished = 0;
    pthread_mutex_unlock(&g_player.lock);
    return f;
}

void player_get_status(char *out, int out_size)
{
    pthread_mutex_lock(&g_player.lock);
    snprintf(out, (size_t)out_size, "%s", s_status);
    pthread_mutex_unlock(&g_player.lock);
}

int player_is_buffering(void)
{
    pthread_mutex_lock(&g_player.lock);
    int b = s_buffering;
    pthread_mutex_unlock(&g_player.lock);
    return b;
}

