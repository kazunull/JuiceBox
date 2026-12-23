#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/Pad.h>
#include <orbis/libkernel.h>
#include "cup.h"
#include "cards.h"
#include "chat.h"
#include "chat_net.h"
#include "cloud.h"
#include "i18n.h"
#include "json_scan.h"
#include "level.h"
#include "log.h"
#include "music_api.h"
#include "quiz.h"
#include "remote.h"
#include "sha256.h"
#include "theme.h"
#include "ui.h"

#ifdef KZ_PREVIEW
#define CUP_FILE "build/preview/cup.txt"
#define CUP_CATALOG "assets/images/music-index.json"
#else
#define CUP_FILE "/data/juicebox/cup.txt"
#define CUP_CATALOG "/app0/assets/images/music-index.json"
#endif

enum { CUP_IDLE, CUP_PAGE, CUP_START, CUP_ANSWER };
enum { VIEW_PAGE, VIEW_CONFIRM, VIEW_RULES, VIEW_WINNERS };
enum { FOCUS_TODAY, FOCUS_DAYS, FOCUS_TABLE, FOCUS_PRIZES, FOCUS_WINNERS };   /* Karten der Seite */
/* Fehler neben den HTTP-Codes */
enum { CUP_OFFLINE = -1, CUP_NO_ACCOUNT = -2, CUP_NO_SERVER = -3 };

typedef struct {
    char name[17], day[11];
    int left, round, score, week, rank;
    struct { int points, xp; } medal[3];
    struct { char monday[11]; int points, medals; } weeks[2];
    struct { char day[11]; int score, final; } days[14];
    struct { char name[17]; int rank, points, level; } table[10];
    struct { char week[9], names[128]; int points; } champion[10];
    int day_count, table_count, champion_count, wins, review;
    int favorite;
    char favorite_song[120];
} CupPage;

static struct {
    int active, view, focus, playing, pending, error, loaded, seq, gained, save_error, previous_level;
    char origin[272], token[65], day[11], body[160];
    uint64_t loaded_at;
    CupPage page;
} cup;

/* Nur der Netzthread schreibt zwischen Start und Join. */
static struct {
    int op, running, done, discard, status, song_count;
    ApiTrack *songs;        /* Katalog aus dem Paket, solange das Turnier offen ist */
    char origin[272], token[65], body[160], response[40000];
    pthread_t thread;
} cup_job;

/* ---- Antworten lesen -------------------------------------------------- */

static int read_day(const char *p, const char *end, char out[11])
{
    char text[16];
    if (!js_text(p, end, text, sizeof(text)) || strlen(text) != 10) return 0;
    for (int i = 0; i < 10; i++)
        if (i == 4 || i == 7 ? text[i] != '-' : text[i] < '0' || text[i] > '9') return 0;
    strcpy(out, text);
    return 1;
}

static int read_page(const char *p, const char *end, CupPage *out)
{
    memset(out, 0, sizeof(*out));
    if (!js_text(js_field(p, end, "name"), end, out->name, sizeof(out->name)) ||
        !read_day(js_field(p, end, "day"), end, out->day) ||
        !js_int(js_field(p, end, "left"), 0, 8*86400, &out->left) ||
        !js_int(js_field(p, end, "round"), -1, QUIZ_ROUNDS, &out->round) ||
        !js_int(js_field(p, end, "score"), 0, 1000, &out->score) ||
        !js_int(js_field(p, end, "week"), 0, 7000, &out->week) ||
        !js_int(js_field(p, end, "rank"), 0, 1000000, &out->rank)) return 0;
    int n = 0;
    const char *it, *v;
    for (it = js_list_first(js_field(p, end, "medals"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 3 || !js_int(v = js_list_first(it, end), 1, 7000, &out->medal[n].points) ||
            !js_int(js_list_next(v, end), 0, 10000, &out->medal[n].xp)) return 0;
        n++;
    }
    if (!it || n != 3) return 0;
    n = 0;
    for (it = js_list_first(js_field(p, end, "weeks"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 2 || !read_day(v = js_list_first(it, end), end, out->weeks[n].monday) ||
            !js_int(v = js_list_next(v, end), 0, 7000, &out->weeks[n].points) ||
            !js_int(js_list_next(v, end), 0, 3, &out->weeks[n].medals)) return 0;
        n++;
    }
    if (!it || n != 2) return 0;
    n = 0;
    for (it = js_list_first(js_field(p, end, "days"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 14 || !read_day(v = js_list_first(it, end), end, out->days[n].day) ||
            !js_int(v = js_list_next(v, end), 0, 1000, &out->days[n].score) ||
            !js_int(js_list_next(v, end), 0, 1, &out->days[n].final)) return 0;
        n++;
    }
    if (!it) return 0;
    out->day_count = n;
    n = 0;
    for (it = js_list_first(js_field(p, end, "table"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 10 || !js_int(v = js_list_first(it, end), 1, 1000000, &out->table[n].rank) ||
            !js_text(v = js_list_next(v, end), end, out->table[n].name, sizeof(out->table[n].name)) ||
            !js_int(v = js_list_next(v, end), 0, 7000, &out->table[n].points)) return 0;
        v = js_list_next(v, end);                              /* aeltere Server schicken kein Level */
        if (!v || (*v != ']' && !js_int(v, 0, 50, &out->table[n].level))) return 0;
        n++;
    }
    if (!it) return 0;
    out->table_count = n;
    n = 0;
    for (it = js_list_first(js_field(p, end, "champions"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 10 || !js_text(v = js_list_first(it, end), end, out->champion[n].week, sizeof(out->champion[n].week)) ||
            !js_int(v = js_list_next(v, end), 0, 7000, &out->champion[n].points)) return 0;
        const char *who = js_list_first(js_list_next(v, end), end);
        char *names = out->champion[n].names;
        for (; who && *who != ']'; who = js_list_next(who, end)) {
            char name[17];
            if (!js_text(who, end, name, sizeof(name))) return 0;
            out->wins += !strcmp(name, out->name);
            size_t used = strlen(names);
            snprintf(names+used, sizeof(out->champion[n].names)-used, "%s%s", used ? ", " : "", name);
        }
        if (!who) return 0;
        n++;
    }
    out->champion_count = n;
    v = js_field(p, end, "review");
    if (!it || (v && !js_int(v, 0, 2, &out->review))) return 0;
    v = js_list_first(js_field(p, end, "favorite"), end);         /* Lieblingskarte, darf fehlen */
    if (!v || *v == ']') return 1;
    return js_int(v, 1, 9999, &out->favorite) &&
           js_text(js_list_next(v, end), end, out->favorite_song, sizeof(out->favorite_song));
}

typedef struct { char day[11]; int seq, round, is_long, missed, score, left; char code[33]; QuizQuestion q; } CupRound;

static int read_round(const char *p, const char *end, CupRound *out)
{
    memset(out, 0, sizeof(*out));
    if (!read_day(js_field(p, end, "day"), end, out->day) ||
        !js_int(js_field(p, end, "seq"), 0, 1000, &out->seq) ||
        !js_int(js_field(p, end, "round"), 0, QUIZ_ROUNDS, &out->round) ||
        !js_int(js_field(p, end, "long"), 0, 1, &out->is_long) ||
        !js_int(js_field(p, end, "missed"), -1, 3, &out->missed) ||
        !js_int(js_field(p, end, "score"), 0, 1000, &out->score) ||
        !js_int(js_field(p, end, "left"), 0, 600, &out->left)) return 0;
    const char *v = js_list_first(js_field(p, end, "question"), end);
    if (out->round == QUIZ_ROUNDS) return v && *v == ']';
    if (!js_text(v, end, out->code, sizeof(out->code)) || strlen(out->code) != 32) return 0;
    v = js_list_first(js_list_next(v, end), end);
    for (int i = 0; i < 4; i++, v = js_list_next(v, end))
        if (!js_text(v, end, out->q.answer[i], sizeof(out->q.answer[i]))) return 0;
    out->q.correct = -1;
    return v && *v == ']';
}

/* Der Server nennt keinen Song, sondern nur einen Code: HMAC aus Tag, Name, Frage und Pfad. */
static int find_song(CupRound *r, const char *name)
{
    char key[80], text[700];
    uint8_t mac[32];
    for (int keyed = cloud_app_key(key, sizeof(key)); keyed >= 0; keyed--) {
        if (!keyed) *key = 0;                                /* Server ohne app_key.txt */
        for (int i = 0; i < cup_job.song_count; i++) {
            char code[33];
            int n = snprintf(text, sizeof(text), "%s\n%s\n%d\n%s", r->day, name, r->round, cup_job.songs[i].path);
            if (n < 0 || n >= (int)sizeof(text) || !hmac_sha256(key, text, mac)) continue;
            for (int k = 0; k < 16; k++) snprintf(code+2*k, 3, "%02x", mac[k]);
            if (!strcmp(code, r->code)) { strcpy(r->q.path, cup_job.songs[i].path); return 1; }
        }
    }
    kz_log("[cup] question %d: song not in catalog (%d songs)", r->round, cup_job.song_count);
    return 0;
}

/* ---- XP genau einmal --------------------------------------------------- */

typedef struct { char day[11], monday[2][11]; int medals[2]; } CupLedger;

static void ledger_read(CupLedger *l)
{
    memset(l, 0, sizeof(*l));
    char line[80] = "";
    FILE *f = fopen(CUP_FILE, "rb");
    if (!f) return;
    if (!fgets(line, sizeof(line), f)) *line = 0;
    fclose(f);
    if (sscanf(line, "%10s %10s %d %10s %d", l->day, l->monday[0], &l->medals[0], l->monday[1], &l->medals[1]) != 5 ||
        strlen(l->day) != 10 || strlen(l->monday[0]) != 10 || strlen(l->monday[1]) != 10 ||
        l->medals[0] < 0 || l->medals[0] > 3 || l->medals[1] < 0 || l->medals[1] > 3)
        memset(l, 0, sizeof(*l));
}

static int ledger_write(const CupLedger *l)
{
    FILE *f = fopen(CUP_FILE ".tmp", "wb");
    int ok = f && fprintf(f, "%s %s %d %s %d\n", *l->day ? l->day : "0000-00-00",
                          l->monday[0], l->medals[0], l->monday[1], l->medals[1]) > 0;
    if (f && fclose(f)) ok = 0;
#ifdef KZ_PREVIEW
    if (ok) ok = MoveFileExA(CUP_FILE ".tmp", CUP_FILE, MOVEFILE_REPLACE_EXISTING);
#else
    if (ok) ok = rename(CUP_FILE ".tmp", CUP_FILE) == 0;
#endif
    if (!ok) { remove(CUP_FILE ".tmp"); kz_log("[cup] ledger write failed"); }
    return ok;
}

static void credit(const CupPage *page)
{
    CupLedger old, now;
    ledger_read(&old);
    now = old;
    int points = 0;
    /* Eine noch offene Runde haelt spaetere Tage zurueck, damit sie nicht uebersprungen wird. */
    for (int i = 0; i < page->day_count && page->days[i].final; i++) {
        if (strcmp(page->days[i].day, now.day) <= 0) continue;
        points += page->days[i].score;
        strcpy(now.day, page->days[i].day);
    }
    for (int w = 0; w < 2; w++) {
        int have = 0;
        for (int k = 0; k < 2; k++)
            if (!strcmp(old.monday[k], page->weeks[w].monday)) have = old.medals[k];
        for (; have < page->weeks[w].medals; have++) points += page->medal[have].xp;
        strcpy(now.monday[w], page->weeks[w].monday);
        now.medals[w] = have;
    }
    if (!points) return;
    /* Erst merken, dann gutschreiben: ein Absturz dazwischen darf nichts verdoppeln. */
    if (!ledger_write(&now)) { cup.save_error = 1; return; }
    int previous = level_current();
    if (!level_award(points)) {
        cup.save_error = 1;
        if (*old.monday[0]) ledger_write(&old); else remove(CUP_FILE);
        return;
    }
    if (!cup.gained) cup.previous_level = previous;
    cup.gained += points;
}

/* ---- Netz --------------------------------------------------------------- */

static void *cup_worker(void *unused)
{
    (void)unused;
    if (cup_job.op == CUP_START && !cup_job.songs) {
        int n = music_load_bundled(CUP_CATALOG, &cup_job.songs);
        cup_job.song_count = n > 0 ? n : 0;
    }
    static const char *const paths[] = {"", "/cup", "/cup/start", "/cup/answer"};
    cup_job.status = net_chat(cup_job.origin, paths[cup_job.op], cup_job.token,
                              cup_job.op == CUP_PAGE ? NULL : cup_job.body,
                              cup_job.response, sizeof(cup_job.response));
    __atomic_store_n(&cup_job.done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void request_page(void)
{
    cup.pending = CUP_PAGE;
    cup.error = 0;
    if (chat_credentials(cup.origin, cup.token)) return;
    cup.pending = CUP_IDLE;
    cup.error = *cup.origin ? CUP_NO_ACCOUNT : CUP_NO_SERVER;
}

static void receive(void)
{
    static CupRound round;
    static CupPage page;
    const char *p = cup_job.response, *end = p+strlen(p);
    int status = cup_job.status;
    if (status == 200 && js_skip_value(p, end) != end) status = 0;
    if (cup_job.op == CUP_PAGE) {
        if (status == 200 && read_page(p, end, &page)) {
            cup.page = page;
            cup.loaded = 1;
            cup.loaded_at = sceKernelGetProcessTime();
            credit(&page);
        } else cup.error = status == 200 || !status ? CUP_OFFLINE : status;
        return;
    }
    if (cup_job.op == CUP_START) {
        int next = quiz_active();       /* weitere Frage der laufenden Runde */
        if (cup.playing && !next) return;                    /* inzwischen verlassen */
        if (status == 200 && !read_round(p, end, &round)) status = 0;
        if (next && (!status || status == 429 || status >= 500)) { quiz_cup_failed(); return; }
        if (status == 200 && round.round == QUIZ_ROUNDS) { quiz_leave(); request_page(); return; }
        if (status == 200 && !find_song(&round, cup.page.name)) status = 480;
        if (status != 200) {
            quiz_leave();
            cup.error = status ? status : CUP_OFFLINE;
            return;
        }
        strcpy(cup.day, round.day);
        cup.seq = round.seq;
        cup.playing = 1;
        quiz_enter_cup(&round.q, round.round, round.score, round.is_long ? 3 : 1, round.missed, round.left);
        return;
    }
    if (!quiz_active()) return;         /* Runde inzwischen verlassen: "start" liefert den gueltigen Stand */
    char result[8];
    static const char *const names[] = {"long", "retry", "right", "wrong", "late"};
    int kind = 0, correct, score, seq, next;
    if (status == 200) {
        while (js_text(js_field(p, end, "result"), end, result, sizeof(result)) &&
               kind < 5 && strcmp(result, names[kind])) kind++;
        int over = kind >= QUIZ_RIGHT;
        if (*p != '{' || kind == 5 || !js_field(p, end, "result") ||
            !js_int(js_field(p, end, "correct"), over ? 0 : -1, over ? 3 : -1, &correct) ||
            !js_int(js_field(p, end, "score"), 0, 1000, &score) ||
            !js_int(js_field(p, end, "round"), 0, QUIZ_ROUNDS, &next) ||
            !js_int(js_field(p, end, "seq"), cup.seq+1, cup.seq+1, &seq)) status = 0;
    }
    if (status == 200) {
        cup.seq = seq;
        quiz_cup_result(kind, correct, score);
    } else if (!status || status == 429 || status >= 500) quiz_cup_failed();
    else {                               /* Tag vorbei, gesperrt, Update noetig ... */
        quiz_leave();
        request_page();
        if (status != 400 && status != 409) { cup.pending = CUP_IDLE; cup.error = status; }
    }
}

void cup_poll(void)
{
    if (cup_job.running && __atomic_load_n(&cup_job.done, __ATOMIC_ACQUIRE)) {
        pthread_join(cup_job.thread, NULL);
        cup_job.running = 0;
        if (cup.active && !cup_job.discard) receive();
    }
    if (cup_job.running) return;
    if (!cup.active) {
        free(cup_job.songs);
        cup_job.songs = NULL;
        return;
    }
    int pick;
    if (quiz_active() && quiz_cup_action(&pick)) {
        cup.pending = pick == QUIZ_NEXT ? CUP_START : CUP_ANSWER;
        snprintf(cup.body, sizeof(cup.body), "{\"day\":\"%s\",\"seq\":%d,\"round\":%d,\"pick\":%d}",
                 cup.day, cup.seq+1, quiz_round(), pick);
    }
    if (!cup.pending) return;
    cup_job.op = cup.pending;
    cup.pending = CUP_IDLE;
    strcpy(cup_job.origin, cup.origin);
    strcpy(cup_job.token, cup.token);
    if (cup_job.op == CUP_START) snprintf(cup_job.body, sizeof(cup_job.body), "{\"level\":%d}", level_current());
    else strcpy(cup_job.body, cup.body);
    cup_job.response[0] = 0;
    cup_job.done = cup_job.discard = 0;
    net_chat_prepare(NET_CUP);
    cup_job.running = 1;
    if (kz_thread_start(&cup_job.thread, cup_worker, NULL, KZ_THREAD_STACK, 0)) {
        cup_job.running = 0;
        if (quiz_active()) quiz_cup_failed();
        else cup.error = CUP_OFFLINE;
    }
}

int cup_active(void) { return cup.active; }

void cup_enter(void)
{
    memset(&cup, 0, sizeof(cup));
    cup.active = 1;
    request_page();
}

void cup_leave(void)
{
    if (!cup.active) return;
    quiz_leave();
    cup.active = 0;
    cards_refresh();                        /* eine Medaille kann ein Pack gebracht haben */
    if (cup_job.running) { cup_job.discard = 1; net_chat_cancel(NET_CUP); }
}

void cup_shutdown(void)
{
    cup_leave();
    if (cup_job.running) pthread_join(cup_job.thread, NULL);
    cup_job.running = 0;
    free(cup_job.songs);
    cup_job.songs = NULL;
}

/* ---- Bedienung ---------------------------------------------------------- */

static int busy(void) { return cup.pending || (cup_job.running && !cup_job.discard); }

/* Links und rechts liegen zwei Karten uebereinander, dazwischen die Rangliste. */
static void move_focus(uint32_t repeat)
{
    int f = cup.focus;
    if (repeat & ORBIS_PAD_BUTTON_LEFT) f = f >= FOCUS_PRIZES ? FOCUS_TABLE : f == FOCUS_TABLE ? FOCUS_TODAY : f;
    else if (repeat & ORBIS_PAD_BUTTON_RIGHT) f = f < FOCUS_TABLE ? FOCUS_TABLE : f == FOCUS_TABLE ? FOCUS_PRIZES : f;
    else if (repeat & ORBIS_PAD_BUTTON_UP) f -= f == FOCUS_DAYS || f == FOCUS_WINNERS;
    else if (repeat & ORBIS_PAD_BUTTON_DOWN) f += f == FOCUS_TODAY || f == FOCUS_PRIZES;
    cup.focus = f;
}

int cup_input(uint32_t pressed, uint32_t repeat)
{
    int cross = pressed & ORBIS_PAD_BUTTON_CROSS;
    if (quiz_active()) {
        quiz_input(pressed, repeat);
        if (!quiz_active()) request_page();
        return 0;
    }
    if (pressed & ORBIS_PAD_BUTTON_CIRCLE) {
        if (cup.view != VIEW_PAGE) cup.view = VIEW_PAGE;
        else cup_leave();
        return 0;
    }
    if (cup.view >= VIEW_RULES) { if (cross) cup.view = VIEW_PAGE; return 0; }
    if (cup.loaded && cup.view == VIEW_PAGE) move_focus(repeat);
    if (busy()) return 0;
    if (pressed & ORBIS_PAD_BUTTON_TRIANGLE && cup.view == VIEW_PAGE) { cup.view = VIEW_RULES; return 0; }
    if (!cross) return 0;
    if (cup.error == CUP_NO_ACCOUNT || cup.error == 401) return 1;
    if (cup.error == CUP_NO_SERVER || cup.error == 423 || cup.error == 480) return 0;
    if (cup.error || !cup.loaded) { request_page(); return 0; }
    if (cup.focus != FOCUS_TODAY) { cup.view = cup.focus == FOCUS_WINNERS ? VIEW_WINNERS : VIEW_RULES; return 0; }
    if (cup.page.round == QUIZ_ROUNDS) return 0;
    if (cup.page.round < 0 && cup.view != VIEW_CONFIRM) { cup.view = VIEW_CONFIRM; return 0; }
    cup.view = VIEW_PAGE;
    cup.gained = cup.save_error = cup.playing = 0;
    cup.pending = CUP_START;
    return 0;
}

/* ---- Zeichnen ----------------------------------------------------------- */

static const char *error_text(void)
{
    switch (cup.error) {
    case CUP_NO_ACCOUNT: case 401:
        return KZ_TR("Du brauchst einen Namen. X öffnet die Anmeldung im Live-Chat.", "You need a name. Press X to sign up in the live chat.");
    case CUP_NO_SERVER: return KZ_TR("In dieser Version ist kein Server eingerichtet.", "No server is set up in this build.");
    case CUP_OFFLINE: return KZ_TR("Keine Verbindung zum Turnier. X versucht es erneut.", "Can't reach the cup. Press X to retry.");
    case 409: return KZ_TR("Auf dieser PS4 spielt diese Woche schon ein anderes Konto.", "Another account on this PS4 is already playing this week.");
    case 423: return KZ_TR("Dieses Konto ist gesperrt.", "This account is banned.");
    case 480: return KZ_TR("Update nötig, um am Turnier teilzunehmen.", "Update required to join the cup.");
    case 429: return KZ_TR("Zu viele Anfragen. Warte kurz und drücke X.", "Too many requests. Wait a moment and press X.");
    default: return KZ_TR("Das Turnier ist gerade nicht verfügbar. X versucht es erneut.", "The cup is unavailable right now. Press X to retry.");
    }
}

static void number_text(int value, char *out, size_t size)
{
    if (value < 1000) snprintf(out, size, "%d", value);
    else snprintf(out, size, KZ_TR("%d.%03d", "%d,%03d"), value/1000, value%1000);
}

static void card(float x, float y, float w, float h, const char *title)
{
    ui_round_rect(x, y, w, h, 16, THEME_CARD);
    ui_text(title, x+20, y+16, 18, THEME_BRAND, w-40);
}

/* Tage seit Beginn der Zeitrechnung, fuer Abstaende zwischen zwei Daten. */
static int day_number(const char *date)
{
    int y = atoi(date), m = atoi(date+5), d = atoi(date+8);
    if (m < 3) { y--; m += 12; }
    return 365*y + y/4 - y/100 + y/400 + (153*m-457)/5 + d;
}

/* Punkte je Wochentag, -1 = nicht gespielt. */
static int week_scores(const CupPage *p, int score[7])
{
    int played = 0, start = day_number(p->weeks[1].monday);
    for (int i = 0; i < 7; i++) score[i] = -1;
    for (int i = 0; i < p->day_count; i++) {
        int d = day_number(p->days[i].day)-start;
        if (d < 0 || d > 6) continue;
        score[d] = p->days[i].score;
        played++;
    }
    return played;
}

static void draw_player(const CupPage *p, const UiTexture *avatar, UiTexture *favorite)
{
    int level = level_current(), score[7], best = 0, emojis = 0, all = 0;
    for (int i = 0; i < p->day_count; i++) if (p->days[i].score > best) best = p->days[i].score;
    while (emoji_code(all, 50)) emojis += emoji_code(all++, level) != NULL;
    ui_round_rect(70, 100, 1140, 136, 16, THEME_CARD);
    ui_glow(140, 168, 110, (emblem_current_hue() << 8) | 40);
    badge_large(level, 140, 168);
    float x = 222;
    if (avatar) { ui_texture(avatar, x, 114, 38, 38, 1); x += 50; }
    float right = p->favorite ? 574 : 652;
    ui_text(p->name, x, 116, 30, THEME_TEXT, right-x);
    level_bar(222, 170, right-222, 1);
    if (p->favorite) cards_draw_favorite(p->favorite, p->favorite_song, favorite, 594, 110);

    const char *const labels[] = {KZ_TR("Platz", "Rank"), KZ_TR("Punkte", "Points"), KZ_TR("Bester Tag", "Best day"),
                                  KZ_TR("Tage gespielt", "Days played"), KZ_TR("Siege", "Wins"), "Emojis"};
    char value[6][16];
    if (p->rank) snprintf(value[0], sizeof(value[0]), "%d", p->rank); else strcpy(value[0], "-");
    number_text(p->week, value[1], sizeof(value[1]));
    number_text(best, value[2], sizeof(value[2]));
    snprintf(value[3], sizeof(value[3]), "%d / 7", week_scores(p, score));
    snprintf(value[4], sizeof(value[4]), "%d", p->wins);
    snprintf(value[5], sizeof(value[5]), "%d / %d", emojis, all);
    for (int i = 0; i < 6; i++) {
        float left = 688 + i%3*170, top = 112 + i/3*58;
        ui_round_rect(left, top, 160, 52, 10, THEME_CARD_SEL_DIM);
        ui_text(labels[i], left+12, top+18, 13, THEME_TEXT_DIM, 86);
        ui_text_right(value[i], left+148, top+14, 20, i ? THEME_TEXT : THEME_ACCENT);
    }
}

static void draw_today(float x, float y, float w)
{
    const CupPage *p = &cup.page;
    char number[16], line[96];
    card(x, y, w, 128, KZ_TR("Heute", "Today"));
    if (p->round < 0) snprintf(line, sizeof(line), "%s", KZ_TR("Noch nicht gespielt", "Not played yet"));
    else {
        number_text(p->score, number, sizeof(number));
        snprintf(line, sizeof(line), KZ_TR("%s Punkte", "%s points"), number);
    }
    if (p->round == QUIZ_ROUNDS) {
        ui_text(line, x+20, y+48, 30, THEME_TEXT, w-40);
        ui_text(KZ_TR("Morgen gibt es neue Fragen.", "New questions tomorrow."), x+20, y+94, 15, THEME_TEXT_DIM, w-40);
        return;
    }
    ui_text(line, x+20, y+42, 22, THEME_TEXT, w-40);
    if (p->round < 0) snprintf(line, sizeof(line), "%s", KZ_TR("X  Tagesrunde starten", "X  Start today's round"));
    else snprintf(line, sizeof(line), KZ_TR("X  Weiter bei Frage %d", "X  Continue at question %d"), p->round+1);
    ui_round_rect(x+20, y+76, w-40, 38, 12, THEME_CARD_SEL);
    if (cup.focus == FOCUS_TODAY) ui_round_outline(x+20, y+76, w-40, 38, 12, 2, THEME_FOCUS);
    ui_text_centered(line, x+w/2, y+85, 18, THEME_TEXT);
}

/* Ein Balken je Tag; nur die besten fuenf zaehlen und leuchten. */
static void draw_days(float x, float y, float w)
{
    static const char *const de[] = {"Mo", "Di", "Mi", "Do", "Fr", "Sa", "So"};
    static const char *const en[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    const CupPage *p = &cup.page;
    int score[7], today = day_number(p->day)-day_number(p->weeks[1].monday);
    char number[16];
    week_scores(p, score);
    card(x, y, w, 236, KZ_TR("Diese Woche", "This week"));
    ui_text_right(KZ_TR("Beste 5 zählen", "Best 5 count"), x+w-20, y+19, 13, THEME_TEXT_FAINT);
    for (int i = 0; i < 7; i++) {
        float cx = x+42+i*(w-84)/6, base = y+200;
        int better = 0;
        for (int k = 0; k < 7; k++) better += score[k] > score[i] || (score[k] == score[i] && k < i);
        float h = score[i] > 0 ? 8+score[i]*.112f : 4;
        ui_round_rect(cx-13, base-h, 26, h, h < 8 ? 2 : 4, score[i] > 0 && better < 5 ? THEME_ACCENT : THEME_TRACK_BG);
        if (score[i] >= 0) {
            number_text(score[i], number, sizeof(number));
            ui_text_centered(number, cx, base-h-18, 12, THEME_TEXT);
        }
        ui_text_centered(KZ_TR(de[i], en[i]), cx, base+8, 13, i == today ? THEME_ACCENT : THEME_TEXT_DIM);
    }
}

static void draw_medals(float x, float y, float w)
{
    static const uint32_t colors[] = {0xCD8A4BFFu, 0xC4CED6FFu, 0xFFD24AFFu};
    const char *const names[] = {"Bronze", KZ_TR("Silber", "Silver"), "Gold"};
    const CupPage *p = &cup.page;
    char number[16], line[96];
    card(x, y, w, 226, KZ_TR("Das kannst du gewinnen", "What you can win"));
    for (int i = 0; i < 3; i++) {
        float top = y+46+i*59;
        int done = p->week >= p->medal[i].points;
        float full = w-88, fill = done ? full : full*p->week/p->medal[i].points;
        ui_circle(x+38, top+18, 17, done ? colors[i] : (colors[i] & ~255u) | 90);
        ui_circle(x+38, top+18, 12, 0x00000038u);
        ui_text(names[i], x+68, top, 16, done ? THEME_TEXT : THEME_TEXT_DIM, 80);
        snprintf(line, sizeof(line), KZ_TR("+%d XP  +1 Kartenpack", "+%d XP  +1 card pack"), p->medal[i].xp);
        ui_text_right(line, x+w-20, top+2, 14, 0xFFD98AFFu);
        if (done) snprintf(line, sizeof(line), "%s", KZ_TR("Geschafft! Pack: 999 Sammlung", "Done! Pack: 999 Collection"));
        else {
            number_text(p->medal[i].points-p->week, number, sizeof(number));
            snprintf(line, sizeof(line), KZ_TR("noch %s Punkte diese Woche", "%s more points this week"), number);
        }
        ui_text(line, x+68, top+35, 12, done ? THEME_ACCENT : THEME_TEXT_DIM, full);
        ui_round_rect(x+68, top+25, full, 6, 3, THEME_TRACK_BG);
        if (fill >= 1) ui_round_rect(x+68, top+25, fill, 6, fill < 6 ? fill/2 : 3, colors[i]);
    }
}

static void table_row(float x, float y, float w, int rank, const char *name, int points, int level)
{
    char text[16];
    int own = !strcmp(name, cup.page.name);
    if (own) ui_round_rect(x+10, y-5, w-20, 28, 8, THEME_CARD_SEL);
    snprintf(text, sizeof(text), "%d", rank);
    ui_text_right(text, x+50, y, 16, rank == 1 ? THEME_ACCENT : THEME_TEXT_DIM);
    if (rank == 1) emoji_crown(x+60, y-2, 22);
    float width = ui_text(name, x+92, y, 16, THEME_TEXT, w-220);
    if (own) level = level_current();
    if (level) {
        badge_sized(level, x+100+width, y-4, 26);
        snprintf(text, sizeof(text), "Lv. %d", level);
        ui_text(text, x+130+width, y+2, 13, THEME_TEXT_DIM, 60);
    }
    number_text(points, text, sizeof(text));
    ui_text_right(text, x+w-24, y, 16, own ? THEME_ACCENT : THEME_TEXT);
}

static void draw_page(const UiTexture *avatar, UiTexture *favorite)
{
    const CupPage *p = &cup.page;
    char line[96];
    int left = p->left-(int)((sceKernelGetProcessTime()-cup.loaded_at)/1000000);
    if (left < 0) left = 0;
    if (left >= 2*86400) snprintf(line, sizeof(line), KZ_TR("noch %d Tage", "%d days left"), left/86400);
    else snprintf(line, sizeof(line), KZ_TR("noch %d Std. %d Min.", "%dh %dm left"), left/3600, left%3600/60);
    ui_text_right(line, 1210, 55, 22, THEME_BRAND);
    draw_player(p, avatar, favorite);
    draw_today(70, 250, 350);
    draw_days(70, 390, 350);

    card(440, 250, 450, 376, KZ_TR("Rangliste", "Leaderboard"));
    int listed = !p->rank;
    for (int i = 0; i < p->table_count; i++) {
        table_row(440, 294+i*30, 450, p->table[i].rank, p->table[i].name, p->table[i].points, p->table[i].level);
        listed |= !strcmp(p->table[i].name, p->name);
    }
    for (int i = p->table_count; i < 10; i++) {
        snprintf(line, sizeof(line), "%d", i+1);
        ui_text_right(line, 490, 294+i*30, 16, THEME_TEXT_FAINT);
        ui_text(KZ_TR("noch frei", "open spot"), 532, 294+i*30, 16, THEME_TEXT_FAINT, 200);
    }
    if (!listed) {
        ui_rect(460, 592, 410, 1, THEME_DIVIDER);
        table_row(440, 600, 450, p->rank, p->name, p->week, 0);
    }

    draw_medals(910, 250, 300);
    card(910, 488, 300, 138, KZ_TR("Letzte Sieger", "Past winners"));
    ui_text_right(KZ_TR("Platz 1 holt die Krone", "1st place wins the crown"), 1190, 507, 12, 0xFFD98AFFu);
    if (!p->champion_count) {
        emoji_crown(1042, 522, 36);
        ui_text_centered(KZ_TR("Noch kein Sieger", "No winner yet"), 1060, 566, 16, THEME_TEXT);
        ui_text_centered(KZ_TR("Dafür brauchst du mindestens Bronze.", "You need at least bronze."), 1060, 592, 13, THEME_TEXT_DIM);
    }
    for (int i = 0; i < p->champion_count && i < 4; i++) {
        const char *week = strchr(p->champion[i].week, 'W');
        snprintf(line, sizeof(line), KZ_TR("KW %s", "W%s"), week ? week+1 : "");
        if (!i) emoji_crown(926, 525, 22);
        ui_text(line, 956, 529+i*23, 14, THEME_TEXT_DIM, 60);
        ui_text(p->champion[i].names, 1014, 528+i*23, 16, THEME_TEXT, 180);
    }

    static const float frame[][4] = {{70, 250, 350, 128}, {70, 390, 350, 236}, {440, 250, 450, 376}, {910, 250, 300, 226}, {910, 488, 300, 138}};
    const float *f = frame[cup.focus];
    if (cup.focus != FOCUS_TODAY || p->round == QUIZ_ROUNDS) ui_round_outline(f[0], f[1], f[2], f[3], 16, 2, THEME_FOCUS);

    if (cup.gained) {
        snprintf(line, sizeof(line), "+%d XP%s%s", cup.gained,
                 level_current() > cup.previous_level ? "   " : "", level_current() > cup.previous_level ? T(S_LEVEL_UP) : "");
        ui_text(line, 70, 642, 24, THEME_ACCENT, 360);
    } else if (cup.save_error) ui_text(T(S_QUIZ_SAVE_ERROR), 70, 646, 16, THEME_TEXT_DIM, 360);
    if (cup.error) ui_text(error_text(), 440, 646, 18, THEME_TEXT, 770);
    else if (p->review) ui_text(p->review == 1 ? KZ_TR("Eine deiner Runden wird geprüft. Sie zählt erst danach.", "One of your rounds is being reviewed. It counts after that.")
                                              : KZ_TR("Eine deiner Runden wurde nicht gewertet.", "One of your rounds was not counted."), 440, 646, 18, THEME_TEXT, 770);
    else if (busy()) ui_text(T(S_CHARTS_LOADING), 440, 646, 18, THEME_TEXT_DIM, 770);
}

const char *cup_favorite(void)
{
    return cup.active && cup.loaded && !quiz_active() ? cup.page.favorite_song : "";
}

void cup_draw(const UiTexture *avatar, UiTexture *favorite)
{
    if (quiz_active()) { quiz_draw(); return; }
    ui_glow(640, 220, 350, THEME_GLOW | 38);
    ui_text(KZ_TR("Wochen-Turnier", "Weekly Cup"), 70, 46, 36, THEME_TEXT, 560);
    if (cup.loaded) draw_page(avatar, favorite);
    else ui_text_centered(cup.error ? error_text() : T(S_CHARTS_LOADING), 640, 322, 24, THEME_TEXT);
    if (cup.view == VIEW_CONFIRM) {
        const char *const lines[] = {
            KZ_TR("Du hast heute nur einen Versuch.", "You only get one try today."),
            KZ_TR("Du hast 60 Sekunden je Frage, auch wenn du die App schließt.", "You have 60 seconds per question, even if you close the app."),
            KZ_TR("Zwischen zwei Fragen kannst du bis Mitternacht Pause machen.", "Between questions you can take a break until midnight.") };
        ui_info_panel(KZ_TR("Bereit für die Tagesrunde?", "Ready for today's round?"), lines, 3);
        ui_draw_footer(KZ_TR("X  Los geht's     O  Abbrechen", "X  Let's go     O  Cancel"), "");
    } else if (cup.view == VIEW_RULES) {
        const char *const lines[] = {
            KZ_TR("Jeden Tag 10 Songs, für alle dieselben. Neu um 0 Uhr deutscher Zeit.", "10 songs every day, the same for everyone. New at midnight, German time."),
            KZ_TR("Zwei Versuche je Frage: 100 Punkte nach 1 Sekunde, 50 nach 3 Sekunden.", "Two tries per question: 100 points after 1 second, 50 after 3 seconds."),
            KZ_TR("60 Sekunden Zeit je Frage. Nur ein Konto je PS4 und Woche.", "60 seconds per question. One account per PS4 each week."),
            KZ_TR("Die besten 5 Tage der Woche zählen. Montag geht es neu los.", "Your best 5 days of the week count. It restarts every Monday."),
            KZ_TR("Tagespunkte sind XP. Jede Medaille bringt Extra-XP und ein Kartenpack.", "Daily points are XP. Every medal gives bonus XP and a card pack."),
            KZ_TR("Platz 1 mit mindestens Bronze trägt eine Woche die Krone im Live-Chat.", "First place with at least bronze wears the live chat crown for a week.") };
        ui_info_panel(KZ_TR("So funktioniert das Turnier", "How the cup works"), lines, 6);
        ui_draw_footer(T(S_QUIZ_EXIT), "");
    } else if (cup.view == VIEW_WINNERS) {
        static char text[10][176];
        const char *lines[10] = {KZ_TR("Noch kein Sieger. Platz 1 mit mindestens Bronze holt die Krone.", "No winner yet. First place with at least bronze wins the crown.")};
        for (int i = 0; i < cup.page.champion_count; i++) {
            const char *week = strchr(cup.page.champion[i].week, 'W');
            char points[16];
            number_text(cup.page.champion[i].points, points, sizeof(points));
            snprintf(text[i], sizeof(text[i]), KZ_TR("KW %s: %s mit %s Punkten", "W%s: %s with %s points"), week ? week+1 : "", cup.page.champion[i].names, points);
            lines[i] = text[i];
        }
        ui_info_panel(KZ_TR("Letzte Sieger", "Past winners"), lines, cup.page.champion_count ? cup.page.champion_count : 1);
        ui_draw_footer(T(S_QUIZ_EXIT), "");
    } else if (!cup.loaded || cup.error) ui_draw_footer(KZ_TR("X  Weiter     Dreieck  Regeln     O  Zurück", "X  Continue     Triangle  Rules     O  Back"), "");
    else {
        const char *action = cup.focus == FOCUS_WINNERS ? KZ_TR("X  Alle Sieger     ", "X  All winners     ")
                           : cup.focus != FOCUS_TODAY ? KZ_TR("X  So funktioniert's     ", "X  How it works     ")
                           : cup.page.round == QUIZ_ROUNDS ? "" : KZ_TR("X  Tagesrunde     ", "X  Today's round     ");
        char hints[160];
        snprintf(hints, sizeof(hints), "%s%s%s", KZ_TR("Steuerkreuz  Bewegen     ", "D-pad  Move     "), action,
                 KZ_TR("Dreieck  Regeln     O  Zurück", "Triangle  Rules     O  Back"));
        ui_draw_footer(hints, "");
    }
}
