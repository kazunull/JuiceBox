#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ps5.h>
#include "cards.h"
#include "chat.h"
#include "chat_net.h"
#include "i18n.h"
#include "json_scan.h"
#include "level.h"
#include "log.h"
#include "theme.h"
#include "vault.h"

#ifdef KZ_PREVIEW
#define CARD_ART "assets/images/card_"
#else
#define CARD_ART JB_APP_DIR "/assets/images/card_"
#endif

enum { CARD_COUNT = 300, CARD_TIERS = 4, CARD_COLS = 7, CARD_ROWS = 3, CARD_CELLS = CARD_COLS*CARD_ROWS, CARD_PACKS = 40 };
enum { CARDS_IDLE, CARDS_ART, CARDS_PAGE, CARDS_OPEN, CARDS_CRAFT, CARDS_FAVORITE };
enum { CARDS_ALBUM, CARDS_DETAIL, CARDS_PACK, CARDS_HELP };
/* Fehler neben den HTTP-Codes */
enum { CARDS_OFFLINE = -1, CARDS_NO_ACCOUNT = -2, CARDS_NO_SERVER = -3 };
enum { CARDS_SHAKE = 700000, CARDS_TEAR = 1250000, CARDS_FLIP = 420000, CARDS_REFRESH = 600000000 };

static const int card_costs[CARD_TIERS] = {5, 15, 50, 300};
static const uint32_t card_hues[CARD_TIERS] = {0xA9B4B8, 0x4FB4FF, 0xC06BFF, 0xFFC94A};

typedef struct { char id[120], title[96], era[32], year[5], length[12]; } CardSong;
typedef struct { int number, fresh, serial, shards; } CardDraw;
typedef struct {
    int tiers[CARD_TIERS], serial[CARD_COUNT], owned, shards, favorite, pack_count;   /* serial -1: fehlt */
    char packs[CARD_PACKS][24];
} CardPage;

static struct {
    int active, view, pending, error, loaded, selected, top, button, confirm;
    int packs_only, opened, revealed, sent_card, asked_level;
    uint64_t asked_at, opened_at, flipped[3];
    char origin[272], token[65], body[80], source[24];
    CardPage page;
    CardSong song[CARD_COUNT];
    CardDraw drawn[3];
} cards;

/* Nur der Netzthread schreibt zwischen Start und Join. */
static struct {
    int op, running, done, status;
    char origin[272], token[65], body[80], response[40000];
    pthread_t thread;
} cards_job;

/* ---- Bilder -------------------------------------------------------------- */

enum { SIZE_MENU, SIZE_MINI, SIZE_CELL, SIZE_DETAIL, SIZE_PACK, SIZE_COUNT };
static const float card_width[SIZE_COUNT] = {34, 77, 117, 216, 240};
static struct { int ready; UiTexture frame[CARD_TIERS][SIZE_COUNT], back[3][SIZE_COUNT], pack, pack_menu, side[2]; } card_art;

static float card_height(float w) { return w*587/391; }

/* Einmal auf die genaue Zielgroesse rechnen, danach kopiert ui_texture nur noch Pixel. */
static int card_fit(const UiTexture *source, float w, float h, UiTexture *out)
{
    return ui_texture_shrink(source, (int)lrintf(w*1.5f), (int)lrintf(h*1.5f), out) == 0;
}

static void card_art_load(void)
{
    static const char *const frames[] = {"common", "rare", "epic", "legendary"};
    static const char *const backs[] = {"back", "back_epic", "back_legendary"};
    char file[96];
    UiTexture source;
    int ok = 1;
    for (int i = 0; i < 7; i++) {
        snprintf(file, sizeof(file), CARD_ART "%s.png", i < 4 ? frames[i] : backs[i-4]);
        if (ui_texture_from_file(file, &source) < 0) { ok = 0; continue; }
        for (int s = 0; s < SIZE_COUNT; s++)
            if (i < 4 ? s != SIZE_MENU : s == SIZE_MENU || s == SIZE_PACK)
                ok &= card_fit(&source, card_width[s], card_height(card_width[s]), i < 4 ? &card_art.frame[i][s] : &card_art.back[i-4][s]);
        ui_texture_free(&source);
    }
    UiTexture *packs[] = {&card_art.pack, &card_art.side[0], &card_art.side[1]};
    for (int i = 0; i < 3; i++) {
        snprintf(file, sizeof(file), CARD_ART "pack%s.png", i ? i == 1 ? "_l" : "_r" : "");
        if (ui_texture_from_file(file, &source) < 0) { ok = 0; continue; }
        ok &= i ? card_fit(&source, 267, 338, packs[i]) : card_fit(&source, 256, 364, packs[i]) && card_fit(&source, 36, 51, &card_art.pack_menu);
        ui_texture_free(&source);
    }
    if (!ok) kz_log("[cards] artwork incomplete");
}

/* ---- Karten -------------------------------------------------------------- */

static int card_tier(int number)
{
    int tier = 0;
    for (int last = cards.page.tiers[0]; tier < CARD_TIERS-1 && number > last; last += cards.page.tiers[tier]) tier++;
    return tier;
}

static int tier_start(int tier)
{
    int first = 1;
    while (tier-- > 0) first += cards.page.tiers[tier];
    return first;
}

static const char *tier_name(int tier)
{
    const char *const names[] = {KZ_TR("Standard", "Common"), KZ_TR("Selten", "Rare"), KZ_TR("Episch", "Epic"), KZ_TR("Legendär", "Legendary")};
    return names[tier];
}

static const char *tier_label(int tier)
{
    const char *const names[] = {KZ_TR("STANDARD", "COMMON"), KZ_TR("SELTEN", "RARE"), KZ_TR("EPISCH", "EPIC"), KZ_TR("LEGENDÄR", "LEGENDARY")};
    return names[tier];
}

/* Angaben aus dem eigenen Tracker. Unbekannte Songs bleiben leer, dann steht nur die Nummer auf der Karte. */
static void card_song(const char *id, CardSong *out)
{
    static const char *const eras[][2] = {
        {"JUTE", "Juiced Up The EP"}, {"AFF", "affliction"}, {"HIH", "Heartbroken In Hollywood"}, {"JW999", "JuiceWRLD 9 9 9"},
        {"BDM", "BINGEDRINKINGMUSIC"}, {"ND", "Nothing's Different"}, {"GBGR", "Goodbye & Good Riddance"}, {"WOD", "WRLD On Drugs"},
        {"DRFL", "Death Race For Love"}, {"OUT", "Outsiders"}, {"POST", "Posthumous"}};
    memset(out, 0, sizeof(*out));
    snprintf(out->id, sizeof(out->id), "%s", id);
    const VaultSong *song = vault_song_by_id(id);
    if (!song) return;
    snprintf(out->title, sizeof(out->title), "%s", song->title);
    char *cut = strpbrk(out->title+(*out->title != 0), "([*");           /* Mitwirkende und Fassung passen nicht auf die Karte */
    while (cut && cut > out->title && (*cut = 0, cut[-1] == ' ')) cut--;
    snprintf(out->era, sizeof(out->era), "%s", song->era);
    for (unsigned i = 0; i < sizeof(eras)/sizeof(eras[0]); i++)
        if (!strcmp(song->era, eras[i][0])) snprintf(out->era, sizeof(out->era), "%s", eras[i][1]);
    snprintf(out->year, sizeof(out->year), "%.4s", *song->released ? song->released : song->recorded);
    snprintf(out->length, sizeof(out->length), "%.11s", song->duration);
}

/* ---- Antworten lesen ------------------------------------------------------ */

static int cards_read_page(const char *p, const char *end, CardPage *out, char (*ids)[120])
{
    memset(out, 0, sizeof(*out));
    int n = 0, sum = 0;
    const char *it, *v;
    for (it = js_list_first(js_field(p, end, "cards"), end); it && *it != ']'; it = js_list_next(it, end))
        if (n == CARD_COUNT || !js_text(it, end, ids[n++], 120)) return 0;
    if (!it || n != CARD_COUNT) return 0;
    n = 0;
    for (it = js_list_first(js_field(p, end, "tiers"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == CARD_TIERS || !js_int(it, 1, CARD_COUNT, &out->tiers[n])) return 0;
        sum += out->tiers[n++];
    }
    if (!it || n != CARD_TIERS || sum != CARD_COUNT) return 0;
    for (int i = 0; i < CARD_COUNT; i++) out->serial[i] = -1;
    for (it = js_list_first(js_field(p, end, "owned"), end); it && *it != ']'; it = js_list_next(it, end)) {
        int number, serial;
        if (!js_int(v = js_list_first(it, end), 1, CARD_COUNT, &number) || !js_int(js_list_next(v, end), 0, 9999999, &serial)) return 0;
        out->owned += out->serial[number-1] < 0;
        out->serial[number-1] = serial;
    }
    if (!it) return 0;
    n = 0;
    for (it = js_list_first(js_field(p, end, "packs"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == CARD_PACKS || !js_text(it, end, out->packs[n], sizeof(out->packs[n])) ||
            strspn(out->packs[n], "abcdefghijklmnopqrstuvwxyz0123456789:-") != strlen(out->packs[n])) return 0;
        n++;
    }
    out->pack_count = n;
    return it && js_int(js_field(p, end, "shards"), 0, 9999999, &out->shards) &&
           js_int(js_field(p, end, "favorite"), 0, CARD_COUNT, &out->favorite);
}

static int cards_read_pack(const char *p, const char *end, CardDraw out[3], int *shards)
{
    int n = 0;
    const char *it, *v;
    for (it = js_list_first(js_field(p, end, "cards"), end); it && *it != ']'; it = js_list_next(it, end)) {
        if (n == 3 || !js_int(v = js_list_first(it, end), 1, CARD_COUNT, &out[n].number) ||
            !js_int(v = js_list_next(v, end), 0, 1, &out[n].fresh) ||
            !js_int(v = js_list_next(v, end), 0, 9999999, &out[n].serial) ||
            !js_int(js_list_next(v, end), 0, 1000, &out[n].shards)) return 0;
        n++;
    }
    return it && n == 3 && js_int(js_field(p, end, "shards"), 0, 9999999, shards);
}

/* ---- Netz ---------------------------------------------------------------- */

static void *cards_worker(void *unused)
{
    (void)unused;
    if (!card_art.ready) card_art_load();
    static const char *const paths[] = {"", "", "/cards", "/cards/open", "/cards/craft", "/cards/favorite"};
    if (cards_job.op != CARDS_ART)
        cards_job.status = net_chat(cards_job.origin, paths[cards_job.op], cards_job.token, cards_job.body,
                                    cards_job.response, sizeof(cards_job.response));
    __atomic_store_n(&cards_job.done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void cards_request_page(void)
{
    cards.asked_at = sceKernelGetProcessTime();
    cards.asked_level = level_current();
    cards.error = 0;
    cards.pending = CARDS_PAGE;
    snprintf(cards.body, sizeof(cards.body), "{\"level\":%d}", level_current());
    if (chat_credentials(cards.origin, cards.token)) return;
    cards.pending = CARDS_ART;
    cards.loaded = 0;
    cards.error = *cards.origin ? CARDS_NO_ACCOUNT : CARDS_NO_SERVER;
}

static void cards_own(int number, int serial)
{
    if (cards.page.serial[number-1] < 0) cards.page.owned++;
    cards.page.serial[number-1] = serial;
}

static void cards_receive(void)
{
    static CardPage page;
    static char ids[CARD_COUNT][120];
    const char *p = cards_job.response, *end = p+strlen(p);
    int status = cards_job.status, value;
    CardDraw drawn[3];
    if (cards_job.op == CARDS_ART) return;
    if (status == 200 && js_skip_value(p, end) != end) status = 0;
    if (status == 200 && cards_job.op == CARDS_PAGE) {
        if (cards_read_page(p, end, &page, ids)) {
            for (int i = 0; i < CARD_COUNT; i++)
                if (!*cards.song[i].title || strcmp(cards.song[i].id, ids[i])) card_song(ids[i], &cards.song[i]);
            cards.page = page;
            cards.loaded = 1;
            return;
        }
        status = 0;
    } else if (status == 200 && cards_job.op == CARDS_OPEN) {
        if (cards_read_pack(p, end, drawn, &value)) {
            CardPage *q = &cards.page;
            memcpy(cards.drawn, drawn, sizeof(drawn));
            for (int i = 0; i < 3; i++) cards_own(drawn[i].number, drawn[i].serial);
            q->shards = value;
            for (int i = 0; i < q->pack_count; i++)
                if (!strcmp(q->packs[i], cards.source)) {
                    q->pack_count--;
                    memmove(q->packs[i], q->packs[i+1], (size_t)(q->pack_count-i)*sizeof(q->packs[0]));
                    break;
                }
            cards.opened = 1;
            cards.opened_at = sceKernelGetProcessTime();
            cards.revealed = emblem_reduced_motion() ? 3 : 0;
            memset(cards.flipped, 0, sizeof(cards.flipped));
            return;
        }
        status = 0;
    } else if (status == 200 && cards_job.op == CARDS_CRAFT) {
        if (js_int(js_field(p, end, "shards"), 0, 9999999, &value)) {
            cards.page.shards = value;
            if (cards.page.serial[cards.sent_card-1] < 0) cards_own(cards.sent_card, 0);
            return;
        }
        status = 0;
    } else if (status == 200) {
        if (js_int(js_field(p, end, "favorite"), 1, CARD_COUNT, &value)) { cards.page.favorite = value; return; }
        status = 0;
    }
    if (status == 409 && cards_job.op != CARDS_PAGE) {      /* z. B. Tagespack nach Mitternacht: neuen Stand holen */
        cards_request_page();
        return;
    }
    cards.error = status ? status : CARDS_OFFLINE;
}

void cards_poll(int menu)
{
    if (cards_job.running && __atomic_load_n(&cards_job.done, __ATOMIC_ACQUIRE)) {
        pthread_join(cards_job.thread, NULL);
        cards_job.running = 0;
        card_art.ready = 1;
        cards_receive();
    }
    if (cards_job.running) return;
    if (menu && !cards.active && !cards.pending &&
        (!cards.asked_at || cards.asked_level/5 != level_current()/5 || sceKernelGetProcessTime()-cards.asked_at > CARDS_REFRESH)) cards_request_page();
    if (!cards.pending) return;
    cards_job.op = cards.pending;
    cards.pending = CARDS_IDLE;
    strcpy(cards_job.origin, cards.origin);
    strcpy(cards_job.token, cards.token);
    strcpy(cards_job.body, cards.body);
    cards_job.response[0] = 0;
    cards_job.done = cards_job.status = 0;
    net_chat_prepare(NET_CARDS);
    cards_job.running = 1;
    if (kz_thread_start(&cards_job.thread, cards_worker, NULL, KZ_THREAD_STACK, 0)) {
        cards_job.running = 0;
        cards.error = CARDS_OFFLINE;
    }
}

void cards_refresh(void) { cards.asked_at = 0; }

int cards_active(void) { return cards.active; }

void cards_enter(int packs)
{
    cards.active = 1;
    cards.packs_only = packs;
    cards.view = packs ? CARDS_PACK : CARDS_ALBUM;
    cards.button = cards.confirm = cards.opened = 0;
    if (!cards.selected) cards.selected = 1;
    cards_request_page();
}

/* Eine laufende Anfrage darf fertig werden: Ein Pack ist auf dem Server schon geoeffnet. */
void cards_leave(void) { cards.active = 0; }

void cards_shutdown(void)
{
    cards_leave();
    if (!cards_job.running) return;
    net_chat_cancel(NET_CARDS);
    pthread_join(cards_job.thread, NULL);
    cards_job.running = 0;
}

CardsSummary cards_summary(void)
{
    return (CardsSummary){cards.loaded, cards.page.owned, cards.page.pack_count};
}

const char *cards_song(void) { return cards.song[cards.selected-1].id; }

/* ---- Bedienung ------------------------------------------------------------ */

static int cards_busy(void) { return cards.pending || (cards_job.running && cards_job.op != CARDS_ART); }

static void cards_send(int op, int number)
{
    cards.error = 0;
    cards.sent_card = number;
    cards.pending = op;
    if (op == CARDS_OPEN) {
        snprintf(cards.source, sizeof(cards.source), "%s", cards.page.packs[0]);
        snprintf(cards.body, sizeof(cards.body), "{\"source\":\"%s\"}", cards.source);
    } else snprintf(cards.body, sizeof(cards.body), "{\"card\":%d}", number);
}

static void cards_select(int number)
{
    if (number < 1 || number > CARD_COUNT) return;
    cards.selected = number;
    int row = (number-1)/CARD_COLS;
    if (row < cards.top) cards.top = row;
    if (row >= cards.top+CARD_ROWS) cards.top = row-CARD_ROWS+1;
}

static int cards_album_input(uint32_t pressed, uint32_t repeat)
{
    int number = cards.selected, column = (number-1)%CARD_COLS, tier = card_tier(number);
    if (pressed & PAD_BUTTON_CROSS) { cards.view = CARDS_DETAIL; cards.button = cards.confirm = 0; }
    else if (pressed & PAD_BUTTON_SQUARE) { cards.view = CARDS_PACK; cards.opened = 0; cards.error = 0; }
    else if (pressed & PAD_BUTTON_TRIANGLE) cards.view = CARDS_HELP;
    else if (pressed & (PAD_BUTTON_L1|PAD_BUTTON_R1)) {
        tier += pressed & PAD_BUTTON_R1 ? 1 : number == tier_start(tier) ? -1 : 0;
        if (tier < 0 || tier >= CARD_TIERS) return CARDS_STAY;
        cards_select(tier_start(tier));
        cards.top = (cards.selected-1)/CARD_COLS;
        if (cards.top > (CARD_COUNT-1)/CARD_COLS-CARD_ROWS+1) cards.top = (CARD_COUNT-1)/CARD_COLS-CARD_ROWS+1;
    }
    else if (repeat & PAD_BUTTON_LEFT && column > 0) cards_select(number-1);
    else if (repeat & PAD_BUTTON_RIGHT && column < CARD_COLS-1) cards_select(number+1);
    else if (repeat & PAD_BUTTON_UP) cards_select(number-CARD_COLS);
    else if (repeat & PAD_BUTTON_DOWN)
        cards_select(number+CARD_COLS <= CARD_COUNT || (number-1)/CARD_COLS == (CARD_COUNT-1)/CARD_COLS ? number+CARD_COLS : CARD_COUNT);
    return CARDS_STAY;
}

static int cards_detail_input(uint32_t pressed, uint32_t repeat)
{
    int number = cards.selected, owned = cards.page.serial[number-1] >= 0;
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (cards.confirm) cards.confirm = 0; else cards.view = CARDS_ALBUM;
        return CARDS_STAY;
    }
    if (owned && repeat & PAD_BUTTON_UP) cards.button = 0;
    if (owned && repeat & PAD_BUTTON_DOWN) cards.button = 1;
    if (!(pressed & PAD_BUTTON_CROSS)) return CARDS_STAY;
    if (owned && !cards.button) return CARDS_PLAY;
    if (cards_busy()) return CARDS_STAY;
    if (owned) { if (cards.page.favorite != number) cards_send(CARDS_FAVORITE, number); }
    else if (cards.page.shards >= card_costs[card_tier(number)]) {
        if (cards.confirm) cards_send(CARDS_CRAFT, number);
        cards.confirm = !cards.confirm;
    }
    return CARDS_STAY;
}

static void cards_pack_input(uint32_t pressed)
{
    uint64_t now = sceKernelGetProcessTime();
    int cross = pressed & PAD_BUTTON_CROSS;
    if (pressed & PAD_BUTTON_CIRCLE) {
        if (cards.opened && cards.revealed < 3) { cards.revealed = 3; return; }     /* ueberspringen */
        if (cards.packs_only) { cards_leave(); cards_refresh(); }        /* das Menue holt den neuen Stand */
        else if (cards.opened) cards_request_page();
        cards.view = CARDS_ALBUM;
        cards.opened = 0;
        return;
    }
    if (!cross) return;
    if (cards.opened && cards.revealed < 3) {
        if (now-cards.opened_at >= CARDS_TEAR) cards.flipped[cards.revealed++] = now;
        return;
    }
    if (cards_busy()) return;
    if (cards.opened) { cards.opened = 0; return; }          /* zum naechsten Pack */
    if (cards.page.pack_count) cards_send(CARDS_OPEN, 0);
}

int cards_input(uint32_t pressed, uint32_t repeat)
{
    int cross = pressed & PAD_BUTTON_CROSS, circle = pressed & PAD_BUTTON_CIRCLE;
    if (!cards.loaded) {
        if (circle) cards_leave();
        else if (cross && !cards_busy()) {
            if (cards.error == CARDS_NO_ACCOUNT || cards.error == 401) return CARDS_SIGN_UP;
            if (cards.error != CARDS_NO_SERVER && cards.error != 423 && cards.error != 480) cards_request_page();
        }
        return CARDS_STAY;
    }
    if (cards.view == CARDS_HELP) { if (cross || circle) cards.view = CARDS_ALBUM; return CARDS_STAY; }
    if (cards.view == CARDS_PACK) { cards_pack_input(pressed); return CARDS_STAY; }
    if (cards.view == CARDS_DETAIL) return cards_detail_input(pressed, repeat);
    if (circle) { cards_leave(); return CARDS_STAY; }
    return cards_album_input(pressed, repeat);
}

/* ---- Zeichnen ------------------------------------------------------------- */

int cards_paths(const char **paths, char (*keys)[128])
{
    int count = 0;
    if (!cards.loaded) return 0;
    if (cards.view == CARDS_PACK) {
        for (; cards.opened && count < 3; count++)
            snprintf(keys[count], 128, "@id:%s", cards.song[cards.drawn[count].number-1].id);
    } else {
        for (; count < CARD_CELLS; count++) {
            int i = cards.top*CARD_COLS+count;
            if (i < CARD_COUNT && cards.page.serial[i] >= 0) snprintf(keys[count], 128, "@id:%s", cards.song[i].id);
            else *keys[count] = 0;
        }
        snprintf(keys[count++], 128, "@id:%s", cards_song());
    }
    for (int i = 0; i < count; i++) paths[i] = keys[i];
    return count;
}

static const char *cards_error(void)
{
    switch (cards.error) {
    case CARDS_NO_ACCOUNT: case 401:
        return KZ_TR("Du brauchst einen Namen. X öffnet die Anmeldung im Live-Chat.", "You need a name. Press X to sign up in the live chat.");
    case CARDS_NO_SERVER: return KZ_TR("In dieser Version ist kein Server eingerichtet.", "No server is set up in this build.");
    case CARDS_OFFLINE: return KZ_TR("Keine Verbindung. Versuch es noch einmal.", "No connection. Please try again.");
    case 423: return KZ_TR("Dieses Konto ist gesperrt.", "This account is banned.");
    case 480: return KZ_TR("Update nötig, um Karten zu sammeln.", "Update required to collect cards.");
    case 429: return KZ_TR("Zu viele Anfragen. Warte kurz.", "Too many requests. Wait a moment.");
    default: return KZ_TR("Die Sammlung ist gerade nicht verfügbar.", "The collection is unavailable right now.");
    }
}

/* Schrift so weit verkleinern, dass der Text passt; darunter kuerzt ui_text. */
static void card_line(const char *text, float x, float y, int px, int least, uint32_t color, float width)
{
    while (px > least && ui_text_width(text, px) > width) px--;
    ui_text(text, x, y, px, color, width);
}

static void card_draw(int number, int tier, int serial, const CardSong *song, UiTexture *cover, int size, float x, float y)
{
    static const uint32_t labels[] = {0xC2CCCFFF, 0xA8DEFFFF, 0xECC6FFFF, 0x3F2B0AFF};
    float w = card_width[size], h = card_height(w), s = w/391;
    int compact = size <= SIZE_CELL;
    uint32_t ink = tier == 3 ? 0x231703FF : THEME_TEXT, soft = tier == 3 ? 0x231703FF : 0xDDE7E6FF;
    char text[48];
    ui_rect(x+.07f*w, y+.115f*h, .86f*w, .574f*h, 0x0B1012FF);
    if (cover && cover->px) ui_album_cover(cover, x+.075f*w, y+.1185f*h, .85f*w, 1);
    ui_texture(&card_art.frame[tier][size], x, y, w, h, 1);
    if (size == SIZE_MINI) {
        card_line(song->title, x+.08f*w, y+.74f*h, 11, 9, ink, .84f*w);
        return;
    }
    ui_text(tier_label(tier), x+.076f*w, y+(compact ? .042f : .05f)*h, (int)(s*(compact ? 31 : 25)+.5f), labels[tier], .6f*w);
    if (serial > 0) {
        snprintf(text, sizeof(text), "#%03d", serial);
        int px = (int)(s*(compact ? 25 : 21)+.5f);
        float pill = ui_text_width(text, px)+20*s, tall = 36*s;
        ui_round_rect(x+.93f*w-pill, y+.045f*h, pill, tall, tall/2, 0x8A6A2CFF);
        ui_round_rect(x+.93f*w-pill+.7f, y+.045f*h+.7f, pill-1.4f, tall-1.4f, tall/2, 0xE6CC92FF);
        ui_text_centered(text, x+.93f*w-pill/2, y+.045f*h+(tall-px)/2-1, px, 0x2E1F05FF);
    }
    card_line(song->title, x+.076f*w, y+(compact ? .705f : .715f)*h, (int)(s*(compact ? 38 : 34)+.5f), compact ? 9 : 14, ink, .85f*w);
    int px = (int)(s*(compact ? 32 : 23)+.5f);
    float low = y+(compact ? .815f : .855f)*h;
    if (!compact) ui_text(song->era, x+.076f*w, y+.795f*h, px, soft, .85f*w);
    if (compact || !*song->length) snprintf(text, sizeof(text), "%s", song->year);
    else snprintf(text, sizeof(text), "%s%s%s", song->year, *song->year ? " · " : "", song->length);
    ui_text(text, x+.076f*w, low, px, soft, .5f*w);
    snprintf(text, sizeof(text), "%d/%d", number, CARD_COUNT);
    ui_text_right(text, x+.922f*w, low, px, soft);
}

static void card_glow(int tier, float x, float y, float w, int strength)
{
    if (tier) ui_glow(x+w/2, y+card_height(w)/2, w*1.05f, card_hues[tier] << 8 | (unsigned)strength);
}

/* Lichtstreifen nur auf der gewaehlten Karte und nur ab Episch */
static void card_shine(int tier, float x, float y, float w)
{
    if (tier < 2 || emblem_reduced_motion()) return;
    ui_sheen(x+.012f*w, y+.012f*w, .976f*w, card_height(w)-.024f*w, .04f*w, (sceKernelGetProcessTime()%3600000)/2000000.f);
}

static void card_button(const char *label, float x, float y, float w, float h, int focused, int enabled)
{
    ui_round_rect(x, y, w, h, 12, focused ? THEME_CARD_SEL : THEME_CARD_SEL_DIM);
    if (focused) ui_round_outline(x, y, w, h, 12, 2, THEME_FOCUS);
    int px = 16;
    while (px > 12 && ui_text_width(label, px) > w-50) px--;
    float left = x+(w-ui_text_width(label, px)-(focused ? 26 : 0))/2;
    if (focused) { ui_key_hints("X  ", left, y+(h-18)/2, left+80); left += 26; }
    ui_text(label, left, y+(h-px)/2-2, px, enabled ? THEME_TEXT : THEME_TEXT_FAINT, w-20);
}

static void cards_draw_detail(UiTexture *cover)
{
    const CardPage *p = &cards.page;
    int number = cards.selected, tier = card_tier(number), serial = p->serial[number-1], owned = serial >= 0;
    int focused = cards.view == CARDS_DETAIL, cost = card_costs[tier];
    const CardSong *song = &cards.song[number-1];
    char line[96];
    ui_round_rect(966, 114, 244, 555, 16, THEME_CARD);
    if (owned) card_glow(tier, 980, 129, 216, 34);
    card_draw(number, tier, owned ? serial : 0, song, cover, SIZE_DETAIL, 980, 129);
    if (owned) card_shine(tier, 980, 129, 216);
    else ui_round_rect(980, 129, 216, card_height(216), 12, 0x161210B0u);
    if (owned) {
        card_button(KZ_TR("Song abspielen", "Play song"), 980, 470, 216, 40, focused && !cards.button, 1);
        card_button(p->favorite == number ? KZ_TR("Deine Lieblingskarte", "Your favorite card") : KZ_TR("Als Lieblingskarte", "Set as favorite"),
                    980, 520, 216, 40, focused && cards.button, p->favorite != number);
        ui_text(KZ_TR("Die Lieblingskarte steht im", "Your favorite card is shown"), 982, 578, 14, THEME_TEXT_DIM, 214);
        ui_text(KZ_TR("Wochen-Turnier bei deinem Namen.", "next to your name in the cup."), 982, 598, 14, THEME_TEXT_DIM, 214);
        return;
    }
    snprintf(line, sizeof(line), cards.confirm ? KZ_TR("%d Punkte ausgeben?", "Spend %d points?") : KZ_TR("Für %d Punkte holen", "Get for %d points"), cost);
    card_button(line, 980, 470, 216, 40, focused, p->shards >= cost);
    ui_text(KZ_TR("Noch nicht gefunden", "Not found yet"), 982, 530, 16, THEME_TEXT, 214);
    if (p->shards < cost) {
        snprintf(line, sizeof(line), KZ_TR("Dir fehlen %d Wunschpunkte.", "You need %d more wish points."), cost-p->shards);
        ui_text(line, 982, 556, 14, THEME_TEXT_DIM, 214);
    } else if (cards.confirm) ui_text(KZ_TR("Noch einmal X zum Bestätigen.", "Press X again to confirm."), 982, 556, 14, THEME_ACCENT, 214);
    else ui_text(KZ_TR("Deine Wunschpunkte reichen.", "You have enough wish points."), 982, 556, 14, THEME_TEXT_DIM, 214);
}

static void cards_pack_total(char *line, size_t size)
{
    int count = cards.page.pack_count;
    snprintf(line, size, count == 1 ? KZ_TR("%d Pack bereit", "%d pack ready") : KZ_TR("%d Packs bereit", "%d packs ready"), count);
}

static void cards_draw_album(UiTexture *covers)
{
    const CardPage *p = &cards.page;
    char line[160];
    int have[CARD_TIERS] = {0}, used = 0;
    for (int i = 0; i < CARD_COUNT; i++) have[card_tier(i+1)] += p->serial[i] >= 0;
    for (int t = 0; t < CARD_TIERS; t++)
        used += snprintf(line+used, sizeof(line)-(size_t)used, "%s%s %d/%d", t ? "  ·  " : "", tier_name(t), have[t], p->tiers[t]);
    ui_text(line, 70, 86, 14, THEME_TEXT_FAINT, 560);
    snprintf(line, sizeof(line), p->shards == 1 ? KZ_TR("%d Wunschpunkt", "%d wish point") : KZ_TR("%d Wunschpunkte", "%d wish points"), p->shards);
    ui_text_right(line, 1210, 54, 20, 0xB79BFFFFu);
    float right = 1210-ui_text_width(line, 20)-28;
    snprintf(line, sizeof(line), KZ_TR("%d von %d Karten", "%d of %d cards"), p->owned, CARD_COUNT);
    ui_text_right(line, right, 54, 20, THEME_ACCENT);
    if (cards.error) ui_text_right(cards_error(), 1210, 85, 15, THEME_TEXT);
    else {
        cards_pack_total(line, sizeof(line));
        size_t used_line = strlen(line);
        snprintf(line+used_line, sizeof(line)-used_line, "%s", p->pack_count ? KZ_TR(", Viereck öffnet", ", press Square")
                                                                             : KZ_TR(", Viereck zeigt, wie du welche bekommst", ", Square shows how to get more"));
        ui_text_right(line, 1210, 85, 15, 0xFFD98AFFu);
    }
    for (int cell = 0; cell < CARD_CELLS; cell++) {
        int number = cards.top*CARD_COLS+cell+1;
        if (number > CARD_COUNT) break;
        float x = 70+cell%CARD_COLS*125.6f, y = 114+cell/CARD_COLS*189.6f, w = 117, h = card_height(w);
        int tier = card_tier(number);
        if (p->serial[number-1] >= 0) {
            card_draw(number, tier, p->serial[number-1], &cards.song[number-1], &covers[cell], SIZE_CELL, x, y);
            if (number == cards.selected) card_shine(tier, x, y, w);
        } else {
            ui_round_rect(x, y, w, h, 8, 0x221B16FFu);
            ui_round_outline(x, y, w, h, 8, 1, 0x4A3B2EFFu);
            ui_round_outline(x+8, y+8, w-16, h-16, 5, 1, card_hues[tier] << 8 | 0x38);
            snprintf(line, sizeof(line), "%d", number);
            ui_text_centered(line, x+w/2, y+h/2-11, 19, THEME_TEXT_FAINT);
        }
        if (number == cards.selected)
            ui_round_outline(x-5, y-5, w+10, h+10, 12, 2, cards.view == CARDS_DETAIL ? THEME_TEXT_FAINT : THEME_FOCUS);
    }
    int rows = (CARD_COUNT-1)/CARD_COLS+1;
    ui_round_rect(951, 114, 3, 555, 1.5f, THEME_TRACK_BG);
    ui_round_rect(951, 114+(555-48)*(float)cards.top/(rows-CARD_ROWS), 3, 48, 1.5f, THEME_ACCENT);
    cards_draw_detail(&covers[CARD_CELLS]);
}

/* Die drei Wege zu einem Pack: wie viele offen sind und wann es das naechste gibt. */
static void cards_pack_sources(float y)
{
    static const uint32_t colors[] = {THEME_ACCENT, THEME_ROSE, 0xFFD98AFF};
    const char *const names[] = {KZ_TR("Tagespack", "Daily pack"), KZ_TR("Turnier-Packs", "Cup packs"), KZ_TR("Level-Packs", "Level packs")};
    const char *const ways[] = {KZ_TR("Jeden Tag eins geschenkt", "One for free every day"),
                                KZ_TR("Eins je Medaille: Bronze, Silber, Gold", "One per medal: bronze, silver, gold"),
                                KZ_TR("Eins alle 5 Level", "One every 5 levels")};
    static const char first[] = "dcl";
    int level = level_current();
    for (int kind = 0; kind < 3; kind++) {
        float x = 70+kind*385;
        char line[96];
        int count = 0;
        for (int i = 0; i < cards.page.pack_count; i++) count += cards.page.packs[i][0] == first[kind];
        ui_round_rect(x, y, 370, 88, 14, THEME_CARD);
        ui_text(names[kind], x+18, y+12, 18, colors[kind], 200);
        snprintf(line, sizeof(line), KZ_TR("%d bereit", "%d ready"), count);
        ui_text_right(line, x+352, y+13, 16, count ? THEME_TEXT : THEME_TEXT_FAINT);
        ui_text(ways[kind], x+18, y+38, 14, THEME_TEXT, 334);
        if (kind == 0) snprintf(line, sizeof(line), "%s", KZ_TR("Neu um 0 Uhr deutscher Zeit", "New at midnight, German time"));
        else if (kind == 1) snprintf(line, sizeof(line), "%s", KZ_TR("Bis zu 3 pro Woche im Wochen-Turnier", "Up to 3 per week in the Weekly Cup"));
        else if (level >= 50) snprintf(line, sizeof(line), "%s", KZ_TR("Höchstes Level erreicht", "Highest level reached"));
        else snprintf(line, sizeof(line), KZ_TR("Nächstes bei Level %d, du bist Level %d", "Next at level %d, you are level %d"), level/5*5+5, level);
        ui_text(line, x+18, y+60, 13, THEME_TEXT_DIM, 334);
    }
}

/* Ausschnitt aus dem Packbild: Zeilen von..bis, damit der obere Rand abreissen kann. */
static void cards_pack_part(float x, float y, float from, float to, float opacity)
{
    UiTexture part = card_art.pack;
    int first = (int)(part.h*from), last = (int)(part.h*to);
    if (!part.px || opacity <= 0) return;
    part.px += (size_t)first*part.w;
    part.h = last-first;
    ui_texture(&part, x, y+first/1.5f, part.w/1.5f, part.h/1.5f, opacity);
}

static void cards_sparks(float cx, float cy, int count, uint32_t hue, float age, uint64_t now)
{
    if (emblem_reduced_motion()) return;
    for (int i = 0; i < count; i++) {
        unsigned r = (unsigned)i*2654435761u ^ (unsigned)i*40503u << 7;
        float angle = (r & 1023)*.0061359f, reach = 190+(r >> 10 & 127), size = 1.2f+(r >> 17 & 3)*.7f;
        float grow = age < .5f ? age/.5f : 1, light = .5f+.5f*sinf(now/420000.f+i*1.7f);
        ui_circle(cx+cosf(angle)*reach*.6f*grow, cy+sinf(angle)*reach*.75f*grow+6*light, size,
                  (i%4 ? hue : 0xFFE4BC) << 8 | (unsigned)(70+130*light));
    }
}

static void cards_draw_reveal(UiTexture *covers, uint64_t now)
{
    char line[96];
    float since = (now-cards.opened_at)/1000000.f;
    for (int i = 0; i < 3; i++) {
        const CardDraw *card = &cards.drawn[i];
        const CardSong *song = &cards.song[card->number-1];
        int tier = card_tier(card->number), next = i == cards.revealed, back = tier < 2 ? 0 : tier-1;
        float x = 140+i*380, y = 158, w = 240, h = card_height(w);
        float turn = i >= cards.revealed ? 0 : cards.flipped[i] ? (now-cards.flipped[i])/(float)CARDS_FLIP : 1;
        /* Seltene Karten verraten sich schon verdeckt durch ihre Farbe. */
        if (tier > 1 || turn >= .5f) card_glow(tier, x, y, w, tier == 3 ? 64 : 44);
        if (tier > 1 && (next || (turn > 0 && turn < 6)))
            cards_sparks(x+w/2, y+h/2, tier == 3 ? 56 : 30, card_hues[tier], turn > 0 ? 1 : since-CARDS_TEAR/1e6f, now);
        if (turn >= 1) {
            card_draw(card->number, tier, card->serial, song, &covers[i], SIZE_PACK, x, y);
            card_shine(tier, x, y, w);
            if (card->fresh) snprintf(line, sizeof(line), "%s", KZ_TR("Neu in deiner Sammlung", "New in your collection"));
            else snprintf(line, sizeof(line), card->shards == 1 ? KZ_TR("Doppelt: +%d Wunschpunkt", "Duplicate: +%d wish point")
                                                                  : KZ_TR("Doppelt: +%d Wunschpunkte", "Duplicate: +%d wish points"), card->shards);
            ui_text_centered(line, x+w/2, y+h+18, 16, card->fresh ? THEME_ACCENT : THEME_TEXT_DIM);
        } else {
            float width = w*fabsf(cosf(turn*3.14159265f));
            if (turn < .5f) ui_texture(&card_art.back[back][SIZE_PACK], x+(w-width)/2, y, width, h, 1);
            else {
                float left = x+(w-width)/2;
                ui_rect(left+.07f*width, y+.115f*h, .86f*width, .574f*h, 0x0B1012FF);
                ui_texture(&covers[i], left+.075f*width, y+.1185f*h, .85f*width, .567f*h, 1);
                ui_texture(&card_art.frame[tier][SIZE_PACK], left, y, width, h, 1);
            }
            if (next) {
                float text = ui_text_width(KZ_TR("Aufdecken", "Reveal"), 20), left = x+(w-text-28)/2;
                ui_round_outline(x-6, y-6, w+12, h+12, 18, 2, card_hues[tier < 2 ? 0 : tier] << 8 | 0xFF);
                ui_key_hints("X  ", left, y+h+20, left+80);
                ui_text(KZ_TR("Aufdecken", "Reveal"), left+28, y+h+17, 20, THEME_TEXT, 0);
            }
        }
    }
    if (cards.revealed < 3) snprintf(line, sizeof(line), KZ_TR("Karte %d von 3", "Card %d of 3"), cards.revealed+1);
    else snprintf(line, sizeof(line), KZ_TR("%d von %d Karten", "%d of %d cards"), cards.page.owned, CARD_COUNT);
    ui_text_right(line, 1210, 54, 20, THEME_ACCENT);
    if (cards.revealed < 3) ui_draw_footer(KZ_TR("X  Aufdecken     O  Überspringen", "X  Reveal     O  Skip"), "");
    else if (cards.packs_only) ui_draw_footer(cards.page.pack_count ? KZ_TR("X  Nächstes Pack     O  Zurück", "X  Next pack     O  Back") : KZ_TR("X  Weiter     O  Zurück", "X  Continue     O  Back"), "");
    else if (cards.page.pack_count) ui_draw_footer(KZ_TR("X  Nächstes Pack     O  Zur Sammlung", "X  Next pack     O  Collection"), "");
    else ui_draw_footer(KZ_TR("X  Weiter     O  Zur Sammlung", "X  Continue     O  Collection"), "");
}

static void cards_draw_pack(UiTexture *covers)
{
    uint64_t now = sceKernelGetProcessTime(), age = now-cards.opened_at;
    ui_text(KZ_TR("Pack öffnen", "Open pack"), 70, 40, 36, THEME_TEXT, 500);
    if (cards.opened && (cards.revealed || age >= CARDS_TEAR)) { cards_draw_reveal(covers, now); return; }
    float x = 512, y = 104, tear = 0;
    if (cards.opened) {
        if (age < CARDS_SHAKE) x += 5*sinf(age/28000.f)*age/CARDS_SHAKE;
        else tear = (float)(age-CARDS_SHAKE)/(CARDS_TEAR-CARDS_SHAKE);
    }
    int count = cards.page.pack_count, ready = count || cards.opened;
    ui_glow(640, 320, 300, THEME_GLOW | 34);
    char line[64];
    cards_pack_total(line, sizeof(line));
    ui_text_right(line, 1210, 54, 20, count ? 0xFFD98AFFu : THEME_TEXT_DIM);
    if (count > 1) {
        ui_texture(&card_art.side[0], 238, 138, 267, 338, 1-tear);
        ui_texture(&card_art.side[1], 775, 138, 267, 338, 1-tear);
    }
    if (tear > 0) {
        ui_glow(640, 200, 120+260*tear, 0xFFE4BC00u | (unsigned)(150*(1-tear)));
        cards_pack_part(x+90*tear, y-130*tear, 0, .09f, 1-tear);
        cards_pack_part(x, y+60*tear*tear, .09f, 1, 1-tear*tear);
    } else cards_pack_part(x, y, 0, 1, ready ? 1 : .3f);
    if (!tear) {
        ui_text_centered(KZ_TR("999 SAMMLUNG", "999 COLLECTION"), x+128, y+248, 24, ready ? THEME_TEXT : THEME_TEXT_FAINT);
        ui_text_centered(KZ_TR("3 Song-Karten", "3 song cards"), x+128, y+284, 15, ready ? THEME_TEXT : THEME_TEXT_FAINT);
    }
    if (cards.opened) { ui_draw_footer(KZ_TR("O  Überspringen", "O  Skip"), ""); return; }
    if (count) {
        card_button(cards_busy() ? KZ_TR("Wird geöffnet …", "Opening …") : KZ_TR("Öffnen", "Open"), 512, 484, 256, 44, 1, 1);
        ui_text_centered(cards.error ? cards_error() : KZ_TR("Mindestens eine Karte ist Selten oder besser.", "At least one card is Rare or better."),
                         640, 538, 16, cards.error ? THEME_TEXT : THEME_TEXT_DIM);
    } else ui_text_centered(cards_busy() ? T(S_CHARTS_LOADING) : KZ_TR("Gerade ist kein Pack bereit. So bekommst du neue:", "No pack ready right now. Here is how to get more:"),
                            640, 512, 18, THEME_TEXT);
    cards_pack_sources(576);
    ui_draw_footer(count ? KZ_TR("X  Öffnen     O  Zurück", "X  Open     O  Back") : T(S_QUIZ_EXIT), "");
}

void cards_draw(UiTexture *covers)
{
    ui_glow(436, 160, 380, THEME_GLOW | 30);
    if (cards.loaded && card_art.ready && cards.view == CARDS_PACK) { cards_draw_pack(covers); return; }
    ui_text(cards.view == CARDS_PACK ? KZ_TR("Pack öffnen", "Open pack") : KZ_TR("999 Sammlung", "999 Collection"), 70, 40, 36, THEME_TEXT, 560);
    if (!cards.loaded || !card_art.ready) {
        ui_text_centered(cards.error ? cards_error() : T(S_CHARTS_LOADING), 640, 322, 24, THEME_TEXT);
        ui_draw_footer(cards.error ? KZ_TR("X  Weiter     O  Zurück", "X  Continue     O  Back") : T(S_QUIZ_EXIT), "");
        return;
    }
    cards_draw_album(covers);
    if (cards.view == CARDS_HELP) {
        const char *const lines[] = {
            KZ_TR("Jedes Pack hat 3 Song-Karten, mindestens eine ist Selten oder besser.", "Every pack has 3 song cards, at least one is Rare or better."),
            KZ_TR("Packs gibt es jeden Tag, für Turnier-Medaillen und alle 5 Level.", "You get packs every day, for cup medals and every 5 levels."),
            KZ_TR("Chance je Karte: Standard 63 %, Selten 34 %, Episch 3 %, Legendär 0,3 %.", "Chance per card: Common 63%, Rare 34%, Epic 3%, Legendary 0.3%."),
            KZ_TR("Spätestens das 200. Pack ohne Legendäre enthält eine.", "You get a Legendary in the 200th pack without one at the latest."),
            KZ_TR("Doppelte Karten werden zu Wunschpunkten: 1, 3, 10 oder 40 je nach Stufe.", "Duplicates turn into wish points: 1, 3, 10 or 40 by rarity."),
            KZ_TR("Damit holst du fehlende Karten für 5, 15, 50 oder 300 Punkte.", "Use them to get missing cards for 5, 15, 50 or 300 points."),
            KZ_TR("Gezogene Legendäre sind nummeriert. #001 war der erste Fund.", "Legendaries from packs are numbered. #001 was found first.") };
        ui_info_panel(KZ_TR("So geht's", "How it works"), lines, 7);
        ui_draw_footer(T(S_QUIZ_EXIT), "");
    } else if (cards.view == CARDS_DETAIL) ui_draw_footer(KZ_TR("X  Auswählen     O  Zurück", "X  Select     O  Back"), "");
    else ui_draw_footer(KZ_TR("X  Ansehen     L1 / R1  Stufe wechseln     Viereck  Pack öffnen     Dreieck  So geht's     O  Zurück",
                              "X  View     L1 / R1  Switch rarity     Square  Open pack     Triangle  How it works     O  Back"), "");
}

void cards_menu_art(float x, float y, int pack)
{
    if (!card_art.ready) return;
    if (pack) { ui_texture(&card_art.pack_menu, x, y, 36, 51, 1); return; }
    for (int i = 0; i < 3; i++)
        ui_texture(&card_art.back[i][SIZE_MENU], x+i*20, y, card_width[SIZE_MENU], card_height(card_width[SIZE_MENU]), 1);
}

void cards_draw_favorite(int number, const char *song, UiTexture *cover, float x, float y)
{
    static CardSong shown;
    if (!card_art.ready || !cards.loaded) return;           /* erst dann ist die Stufe bekannt */
    if (strcmp(shown.id, song)) card_song(song, &shown);
    card_draw(number, card_tier(number), 0, &shown, cover, SIZE_MINI, x, y);
}
