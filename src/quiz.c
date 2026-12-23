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
#define SCORE_FILE "build/preview/quiz_run.txt"
#else
#define SCORE_FILE "/data/juicebox/quiz_run.txt"
#endif

enum { OFF, EMPTY, ASK, CHECKING, REVEAL, RESULT };
/* shortcut: nach 300 Songs endet der Lauf; mehr erst, wenn das jemand schafft. */
enum { RUN_SONGS = 300, LIVES = 3, XP_SHORT = 20, XP_LONG = 10 };
typedef QuizQuestion Question;
static struct {
    Question questions[RUN_SONGS];
    uint64_t level_up_at;
    int phase, round, pick, missed, seconds, score, streak, best, save_error, previous_level;
    unsigned seed;
    int cup, action, asked, unsent, failures;
    int lives, right, late;
    uint64_t deadline;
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
    for (int r = 0; r < RUN_SONGS; r++) {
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

/* XP und Bestwert gibt es nur fuer einen beendeten Lauf. */
static void finish(void)
{
    remote_clip_stop();
    game.phase = RESULT;
    game.previous_level = level_current();
    game.save_error = !level_award(game.score);
    game.level_up_at = level_current() > game.previous_level ? sceKernelGetProcessTime() : 0;
    if (game.right <= game.best) return;
    game.best = game.right;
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
    remote_clip(game.questions[game.round].path, seconds);
}

static void begin_round(void)
{
    game.phase = ASK;
    game.pick = 0;
    game.missed = -1;
    game.failures = 0;
    play(1);
}

void quiz_enter_cup(const QuizQuestion *question, int round, int score, int seconds, int missed, int left)
{
    int streak = game.cup && game.phase == CHECKING ? game.streak : 0;
    memset(&game, 0, sizeof(game));
    game.questions[round] = *question;
    game.streak = streak;
    game.deadline = sceKernelGetProcessTime() + left*1000000ull;
    game.cup = 1;
    game.round = round;
    game.score = score;
    game.phase = ASK;
    game.missed = missed;
    game.pick = missed >= 0 ? missed ^ 1 : 0;
    play(seconds);
}

static void ask(int pick)
{
    remote_clip_stop();
    game.asked = pick;
    game.action = 1;
    game.unsent = 0;
    game.phase = CHECKING;
}

int quiz_cup_action(int *pick)
{
    if (game.cup && game.phase == ASK && sceKernelGetProcessTime() >= game.deadline) ask(QUIZ_TIMEOUT);
    int due = game.phase == CHECKING && game.action;
    game.action = 0;
    *pick = game.asked;
    return due;
}

int quiz_round(void) { return game.round; }

void quiz_cup_failed(void) { game.unsent = 1; }

void quiz_cup_result(int result, int correct, int score)
{
    if (game.phase != CHECKING) return;
    game.score = score;
    if (result == QUIZ_LONG || result == QUIZ_RETRY) {
        if (result == QUIZ_RETRY) {
            game.streak = 0;
            game.missed = game.asked;
            game.pick = game.asked ^ 1;
        }
        game.phase = ASK;
        play(3);
        return;
    }
    game.streak = result == QUIZ_RIGHT ? game.streak + 1 : 0;
    game.late = result == QUIZ_LATE;
    game.questions[game.round].correct = correct;
    game.phase = REVEAL;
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
    if (!prepare(tracks, count)) {
        game.phase = EMPTY;
        return;
    }
    FILE *f = fopen(SCORE_FILE, "rb");
    if (f) {
        char buf[32], *end;
        if (fgets(buf, sizeof(buf), f)) {
            long v = strtol(buf, &end, 10);
            if ((*end == '\n' || !*end) && v >= 0 && v <= RUN_SONGS) game.best = (int)v;
        }
        fclose(f);
    }
    game.lives = LIVES;
    begin_round();
}

void quiz_leave(void)
{
    if (game.phase == ASK || game.phase == REVEAL) remote_clip_stop();
    game.phase = OFF;
}

void quiz_input(uint32_t pressed, uint32_t repeat)
{
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (!game.cup && game.phase == REVEAL && !game.lives) finish();   /* letztes Leben weg: Lauf ist beendet */
        else quiz_leave();
        return;
    }
    int cross = pressed & ORBIS_PAD_BUTTON_CROSS;
    if (game.phase == REVEAL && cross) {
        if (game.cup) {
            if (++game.round == QUIZ_ROUNDS) quiz_leave(); else ask(QUIZ_NEXT);
        } else if (!game.lives || ++game.round == RUN_SONGS) finish();
        else begin_round();
        return;
    }
    if (game.phase == CHECKING && cross && game.unsent) { ask(game.asked); return; }
    if (game.phase != ASK) return;
    if (repeat & (ORBIS_PAD_BUTTON_LEFT | ORBIS_PAD_BUTTON_RIGHT)) game.pick ^= 1;
    if (repeat & (ORBIS_PAD_BUTTON_UP | ORBIS_PAD_BUTTON_DOWN)) game.pick ^= 2;
    if (pressed & ORBIS_PAD_BUTTON_SQUARE) {
        if (game.cup && game.seconds == 1) ask(QUIZ_LISTEN);
        else play(3);
        return;
    }
    if (!cross) return;
    int state = remote_clip_state();
    /* Ein defekter Song blockiert nichts: beim zweiten Mal antwortet das Turnier, der Lauf ueberspringt ihn. */
    if (state == CLIP_FAILED && !game.failures++) { play(game.seconds); return; }
    if (state == CLIP_FAILED && !game.cup) {
        if (++game.round == RUN_SONGS) finish(); else begin_round();
        return;
    }
    if ((state != CLIP_DONE && state != CLIP_FAILED) || game.pick == game.missed) return;
    if (game.cup) { ask(game.pick); return; }
    if (game.pick == game.questions[game.round].correct) {
        game.score += game.seconds == 1 ? XP_SHORT : XP_LONG;
        game.right++;
    } else game.lives--;
    remote_clip_stop();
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
    ui_text(game.cup ? KZ_TR("Wochen-Turnier", "Weekly Cup") : T(S_QUIZ), 70, 46, 36, THEME_TEXT, 560);
    if (game.phase == RESULT || game.phase == EMPTY) {
        if (game.phase == RESULT) {
            level_badge(level_current(), 370, 146, game.level_up_at);
            snprintf(line, sizeof(line), "+%d XP", game.score);
            ui_text_centered(line, 640, 105, 72, THEME_ACCENT);
            snprintf(line, sizeof(line), T(S_QUIZ_RESULT), game.right, game.best);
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
    int reveal = game.phase == REVEAL, state = remote_clip_state();
    if (game.cup) {
        snprintf(line, sizeof(line), T(S_QUIZ_STATS), game.round+1, game.score, game.streak);
        for (int i = 0; i < QUIZ_ROUNDS; i++)
            ui_round_rect(70+115*i, 110, 105, 5, 2, i <= game.round ? THEME_ACCENT : THEME_TRACK_BG);
        if (game.phase == ASK) {
            uint64_t now = sceKernelGetProcessTime();
            int left = now < game.deadline ? (int)((game.deadline-now+999999)/1000000) : 0;
            char clock[32];
            snprintf(clock, sizeof(clock), KZ_TR("noch %d s", "%d s left"), left);
            ui_text_right(clock, 1210, 128, 20, left <= 10 ? THEME_ACCENT : THEME_TEXT_DIM);
        }
    } else {
        snprintf(line, sizeof(line), KZ_TR("Richtig %d      Bestwert %d      +%d XP", "Correct %d      Best %d      +%d XP"),
                 game.right, game.best, game.score);
        for (int i = 0; i < LIVES; i++) ui_heart(84+38*i, 116, 13, i < game.lives ? THEME_ACCENT : THEME_TRACK_BG);
    }
    ui_text_right(line, 1210, 55, 22, THEME_BRAND);
    waveform(state == CLIP_PLAYING);
    StrId hint = reveal ? (game.pick == q->correct ? S_QUIZ_YES : S_QUIZ_NO) :
        state == CLIP_FAILED ? S_QUIZ_ERROR : game.missed >= 0 ? S_QUIZ_RETRY :
        game.seconds == 1 ? S_QUIZ_SHORT : S_QUIZ_LONG;
    const char *text = T(hint);
    if (!game.cup) {
        if (hint == S_QUIZ_SHORT) text = KZ_TR("1 Sekunde   /   20 XP", "1 second   /   20 XP");
        else if (hint == S_QUIZ_LONG) text = KZ_TR("3 Sekunden   /   10 XP", "3 seconds   /   10 XP");
        else if (hint == S_QUIZ_NO) text = game.lives ? KZ_TR("Leider falsch. Ein Leben weniger.", "Incorrect. You lost a life.")
                                                      : KZ_TR("Leider falsch. Das war dein letztes Leben.", "Incorrect. That was your last life.");
    }
    if (game.phase == CHECKING)
        text = game.unsent ? KZ_TR("Keine Verbindung. Mit X erneut senden.", "No connection. Press X to send again.")
             : game.asked == QUIZ_NEXT ? KZ_TR("Nächste Frage wird geladen …", "Loading the next question …")
                           : KZ_TR("Antwort wird geprüft …", "Checking your answer …");
    else if (reveal && game.late)
        text = KZ_TR("Zeit abgelaufen. Die richtige Antwort ist markiert.", "Time's up. The correct answer is highlighted.");
    else if (hint == S_QUIZ_ERROR && game.failures)
        text = !game.cup ? KZ_TR("Audio nicht verfügbar. X überspringt den Song.", "Audio unavailable. Press X to skip this song.")
             : KZ_TR("Audio nicht verfügbar. Du kannst trotzdem antworten.", "Audio unavailable. You can still answer.");
    ui_text_centered(text, 640, 304, 24, THEME_BRAND);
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
    const char *keys = T(reveal ? S_QUIZ_NEXT : S_QUIZ_KEYS);
    if (!game.cup && game.lives)
        keys = reveal ? KZ_TR("X  Weiter     O  Abbrechen (keine XP)", "X  Continue     O  Quit (no XP)")
                      : KZ_TR("Steuerkreuz  Auswählen     X  Antworten     Viereck  3 Sekunden hören     O  Abbrechen (keine XP)",
                              "D-pad  Select     X  Answer     Square  Listen for 3 seconds     O  Quit (no XP)");
    ui_draw_footer(keys, "");
}
