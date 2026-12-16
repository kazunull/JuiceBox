#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
#include "quiz.h"
#include "remote.h"
#include "music_api.h"
#include "ui.h"
#include "theme.h"
#include "level.h"
#include "i18n.h"
#include "log.h"

#ifdef KZ_PREVIEW
#define SCORE_FILE "build/preview/quiz.txt"
#else
#define SCORE_FILE "/data/juicebox/quiz.txt"
#endif

enum { OFF, EMPTY, ASK, REVEAL, RESULT, ROUNDS = 10 };
typedef struct {
    char path[600], answer[4][256];
    int correct;
} Question;
static struct {
    Question questions[ROUNDS];
    uint64_t level_up_at;
    int phase, round, pick, missed, seconds, score, streak, best, save_error, previous_level;
    unsigned seed;
} game;

static unsigned draw_index(unsigned n)
{
    game.seed = game.seed * 1664525u + 1013904223u;
    return (unsigned)(((uint64_t)game.seed * n) >> 32);
}

/* Ignore case and whitespace when rejecting ambiguous catalogue names. */
static int compare_names(const void *a, const void *b)
{
    const unsigned char *x = (const unsigned char *)(*(const ApiTrack *const *)a)->title;
    const unsigned char *y = (const unsigned char *)(*(const ApiTrack *const *)b)->title;
    for (;;) {
        while (isspace(*x)) x++;
        while (isspace(*y)) y++;
        int d = tolower(*x) - tolower(*y);
        if (d || !*x) return d;
        x++; y++;
    }
}

static int prepare(const ApiTrack *tracks, int count)
{
    static const ApiTrack *pool[API_MAX_TRACKS];
    if (!tracks || count < 4 || count > API_MAX_TRACKS) return 0;
    for (int i = 0; i < count; i++) pool[i] = tracks + i;
    qsort(pool, count, sizeof(*pool), compare_names);
    int n = 0;
    for (int i = 0; i < count;) {
        int j = i + 1;
        while (j < count && !compare_names(pool+i, pool+j)) j++;
        const ApiTrack *t = pool[i];
        if (j == i+1 && t->title[strspn(t->title, " \t\r\n")] &&
            music_track_path(t->path) && ui_text_width(t->title, 21) <= 440)
            pool[n++] = t;
        i = j;
    }
    if (n < 4) return 0;
    /* Snapshot the questions before the next asynchronous catalogue refresh. */
    for (int r = 0; r < ROUNDS; r++) {
        int pos = r % n;
        if (!pos) {
            for (int k = n-1; k > 0; k--) {
                int j = draw_index(k+1);
                const ApiTrack *tmp = pool[k]; pool[k] = pool[j]; pool[j] = tmp;
            }
        }
        Question *q = game.questions+r;
        q->correct = draw_index(4);
        strcpy(q->path, pool[pos]->path);
        /* Draw without replacement, then undo swaps to preserve the round order. */
        int swaps[4] = {pos};
        for (int i = 0; i < 4; i++) {
            int j = swaps[i] = i ? i + draw_index(n-i) : pos;
            const ApiTrack *tmp = pool[i]; pool[i] = pool[j]; pool[j] = tmp;
            strcpy(q->answer[(q->correct+i)%4], pool[i]->title);
        }
        for (int i = 3; i >= 0; i--) {
            const ApiTrack *tmp = pool[i]; pool[i] = pool[swaps[i]]; pool[swaps[i]] = tmp;
        }
    }
    return 1;
}

static void finish(void)
{
    game.phase = RESULT;
    game.previous_level = level_current();
    game.save_error = !level_award(game.score);
    game.level_up_at = level_current() > game.previous_level ? sceKernelGetProcessTime() : 0;
    if (game.score <= game.best) return;
    game.best = game.score;
    FILE *f = fopen(SCORE_FILE ".tmp", "wb");
    int ok = f && fprintf(f, "%d\n", game.best) > 0;
    if (f && fclose(f)) ok = 0;
    if (!ok || rename(SCORE_FILE ".tmp", SCORE_FILE)) {
        game.save_error = 1;
        kz_log("[quiz] score write failed");
        remove(SCORE_FILE ".tmp");
    }
}

static void play(int seconds)
{
    game.seconds = seconds;
    engine_clip(game.questions[game.round].path, seconds);
}

static void begin_round(void)
{
    game.phase = ASK;
    game.pick = 0;
    game.missed = -1;
    play(1);
}

int quiz_active(void) { return game.phase != OFF; }

void quiz_enter(const ApiTrack *tracks, int count)
{
    memset(&game, 0, sizeof(game));
#ifdef KZ_PREVIEW
    game.seed = 999;
#else
    game.seed = (unsigned)sceKernelGetProcessTime();
#endif
    if (remote_mode() != REMOTE_LOCAL || !prepare(tracks, count)) {
        game.phase = EMPTY;
        return;
    }
    FILE *f = fopen(SCORE_FILE, "rb");
    if (f) {
        char buf[32], *end;
        if (fgets(buf, sizeof(buf), f)) {
            long v = strtol(buf, &end, 10);
            if ((*end == '\n' || !*end) && v >= 0 && v <= 100*ROUNDS) game.best = (int)v;
        }
        fclose(f);
    }
    begin_round();
}

void quiz_leave(void)
{
    if (game.phase == ASK || game.phase == REVEAL) engine_clip_stop();
    game.phase = OFF;
}

void quiz_input(uint32_t pressed, uint32_t repeat)
{
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) { quiz_leave(); return; }
    int cross = pressed & ORBIS_PAD_BUTTON_CROSS;
    if (game.phase == REVEAL && cross) {
        if (++game.round == ROUNDS) finish();
        else begin_round();
        return;
    }
    if (game.phase != ASK) return;
    if (repeat & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) game.pick ^= 1;
    if (repeat & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) game.pick ^= 2;
    if (pressed & ORBIS_PAD_BUTTON_SQUARE) { play(3); return; }
    if (!cross) return;
    if (engine_clip_state() == CLIP_FAILED) { play(game.seconds); return; }
    if (engine_clip_state() != CLIP_DONE || game.pick == game.missed) return;
    if (game.pick == game.questions[game.round].correct) {
        game.score += game.seconds == 1 ? 100 : 50;
        game.streak++;
    } else {
        game.streak = 0;
        if (game.seconds == 1) {
            game.missed = game.pick;
            game.pick ^= 1;
            play(3);
            return;
        }
    }
    engine_clip_stop();
    game.phase = REVEAL;
}

static void waveform(int playing)
{
    float time = playing ? (sceKernelGetProcessTime() % 2000000) * 0.000003141593f : 0;
    for (int i = -29; i <= 29; i++) {
        float h = 6 + (1 - fabsf(i/30.f)) * (14 + 35*fabsf(sinf(i*.73f+time*3)*cosf(i*.23f-time)));
        ui_round_rect(636+i*15, 221-h, 8, 2*h, 4, abs(i)<18 ? THEME_ACCENT : THEME_TEXT_DIM);
    }
}

void quiz_draw(void)
{
    char line[160];
    ui_glow(640, 220, 350, THEME_GLOW | 38);
    ui_text(T(S_QUIZ), 70, 46, 36, THEME_TEXT, 560);
    if (game.phase == RESULT || game.phase == EMPTY) {
        if (game.phase == RESULT) {
            level_badge(level_current(), 370, 146, game.level_up_at);
            snprintf(line, sizeof(line), "+%d XP", game.score);
            ui_text_centered(line, 640, 105, 72, THEME_ACCENT);
            snprintf(line, sizeof(line), T(S_QUIZ_RESULT), game.score, game.best);
            ui_text_centered(line, 640, 200, 30, THEME_TEXT);
            level_bar(340, 275, 600, 1);
            if (level_current() > game.previous_level) {
                ui_text_centered(T(S_LEVEL_UP), 640, 352, 36, THEME_ACCENT);
                emoji_unlocks(game.previous_level);
            }
            ui_text_centered(T(S_QUIZ_SHARE), 640, 564, 22, THEME_BRAND);
            if (game.save_error) ui_text_centered(T(S_QUIZ_SAVE_ERROR), 640, 608, 18, THEME_TEXT_DIM);
        } else ui_text_centered(T(S_QUIZ_EMPTY), 640, 322, 26, THEME_TEXT);
        ui_draw_footer(T(S_QUIZ_EXIT), "");
        return;
    }
    const Question *q = game.questions + game.round;
    int reveal = game.phase == REVEAL, state = engine_clip_state();
    snprintf(line, sizeof(line), T(S_QUIZ_STATS), game.round+1, game.score, game.streak);
    ui_text_right(line, 1210, 55, 22, THEME_BRAND);
    for (int i = 0; i < ROUNDS; i++)
        ui_round_rect(70+115*i, 110, 105, 5, 2, i <= game.round ? THEME_ACCENT : THEME_TRACK_BG);
    waveform(state == CLIP_PLAYING);
    StrId hint = reveal ? (game.pick == q->correct ? S_QUIZ_YES : S_QUIZ_NO) :
        state == CLIP_FAILED ? S_QUIZ_ERROR : game.missed >= 0 ? S_QUIZ_RETRY :
        game.seconds == 1 ? S_QUIZ_SHORT : S_QUIZ_LONG;
    ui_text_centered(T(hint), 640, 304, 24, THEME_BRAND);
    for (int i = 0; i < 4; i++) {
        int sel = i == (reveal ? q->correct : game.pick);
        float x = 70 + 580*(i%2), y = 383 + 130*(i/2);
        if (sel) ui_glow(x+70, y+55, 123, THEME_GLOW | 70);
        ui_round_rect(x, y, 560, 110, 18, sel ? THEME_CARD_SEL : THEME_CARD);
        if (sel) ui_round_outline(x, y, 560, 110, 18, 2, THEME_FOCUS);
        char letter[] = { 'A'+i, 0 };
        ui_circle(x+54, y+55, 25, sel ? THEME_ACCENT : THEME_TRACK_BG);
        ui_text_centered(letter, x+54, y+42, 23, sel ? THEME_BG : THEME_TEXT);
        ui_text(q->answer[i], x+98, y+42, 21, i == game.missed ? THEME_TEXT_FAINT : THEME_TEXT, 440);
    }
    ui_draw_footer(T(reveal ? S_QUIZ_NEXT : S_QUIZ_KEYS), "");
}
