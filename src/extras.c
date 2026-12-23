#include <math.h>
#include <stdio.h>
#include "extras.h"
#include "cards.h"
#include "party.h"
#include "chat.h"
#include "theme.h"
#include "level.h"
#include "i18n.h"

static const struct { int count, kind[3]; float y, h; } rows[] = {
    {3, {EXTRA_QUIZ, EXTRA_CUP, EXTRA_LEVEL}, 142, 147}, {2, {EXTRA_CARDS, EXTRA_PACKS}, 327, 127}, {3, {EXTRA_SPACE, EXTRA_PARTY, EXTRA_CHAT}, 492, 120}};
static int selected = EXTRA_QUIZ, active;
static uint64_t focus_time;

int extras_selection(void) { return selected; }
void extras_select(int index)
{
    if (index > EXTRA_NONE && index < EXTRA_COUNT && index != selected) {
        selected = index;
        focus_time = extras_menu_state().elapsed_us;
    }
}

void extras_move(int dx, int dy)
{
    for (int r = 0; r < 3; r++)
        for (int at = 0; at < rows[r].count; at++) {
            if (rows[r].kind[at] != selected) continue;
            if (dx) { if (at+dx >= 0 && at+dx < rows[r].count) extras_select(rows[r].kind[at+dx]); }
            else if (dy && r+dy >= 0 && r+dy < 3)           /* zur Karte ueber oder unter der Mitte */
                extras_select(rows[r+dy].kind[(2*at+1)*rows[r+dy].count/(2*rows[r].count)]);
            return;
        }
}

static void chip(const char *text, float right, float y, unsigned dot)
{
    float width = ui_text_width(text, 10) + 17 + (dot ? 10 : 0);
    ui_round_rect(right-width, y, width, 16, 8, 0x171717ff);
    if (dot) ui_circle(right-width+8, y+8, 2, (0x4be09b00 | dot));
    ui_text_right(text, right-8, y+2, 10, 0xeaeaeaff);
}

static void section(const char *name, float x, float y)
{
    ui_text(name, x, y, 10, 0xb0b0b0ff, 140);
    ui_rect(x+ui_text_width(name, 10)+10, y+6, 21, 1, 0x292929ff);
}

void extras_draw(int focused)
{
    ExtrasMenu menu = extras_menu_state();
    int still = emblem_reduced_motion();
    const float x = UI_SIDEBAR_W+UI_PAD, w = UI_W-x-UI_PAD;
    int level = level_current(), next = 40*level*(level+1);
    float progress = level_progress();
    float opening = still ? 1 : fminf(1, menu.elapsed_us/400000.f);
    float seconds = (menu.elapsed_us%1800000)/1800000.f;
    float live = still ? 1 : .65f+.35f*cosf(seconds*6.2831853f);
    const char *names[] = {"", T(S_QUIZ), T(S_LEVEL), T(S_SPACE),
                           "WRLD Party", "Live-Chat", KZ_TR("Wochen-Turnier", "Weekly Cup"), KZ_TR("999 Sammlung", "999 Collection"), "Packs"};
    const StrId desc[] = {0, S_QUIZ_DESC, S_LEVEL_DESC,
                         S_SPACE_DESC, S_PARTY_DESC, S_CHAT_DESC};
    CardsSummary cards = cards_summary();
    const char *cup_text = KZ_TR("Gewinne XP, Kartenpacks und die Krone", "Win XP, card packs and the crown");
    ui_text(T(S_TAB_EXTRAS), x, 69, 24, 0xeaeaeaff, w);
    ui_text(KZ_TR("Spiele, Sammlung und Community.", "Games, collection and community."), x, 90, 12, 0xa2a2a2ff, w);
    section(KZ_TR("SPIELEN", "PLAY"), x, 122);
    section(KZ_TR("SAMMELN", "COLLECT"), x, 307);
    section(KZ_TR("ENTDECKEN", "DISCOVER"), x, 472);
    for (int i = 0; i < 9; i++) {
        int row = i/3, at = i%3, big = !row;
        if (at >= rows[row].count) continue;
        int kind = rows[row].kind[at];
        int on = focused && selected == kind;
        float gap = 13, width = (w-(rows[row].count-1)*gap)/rows[row].count;
        float left = x+at*(width+gap);
        float enter = still ? 1 : fminf(1, fmaxf(0, (menu.elapsed_us/1000.f-i*25)/95));
        float lift = still || menu.elapsed_us < focus_time ? 1
                   : fminf(1, (menu.elapsed_us-focus_time)/160000.f);
        float y = rows[row].y + 5*(1-enter) - (on ? 2*lift : 0);
        float h = rows[row].h;
        ui_round_rect(left, y, width, h, 8, 0x0a0a0aff);
        uint32_t hue = menu.hue ? menu.hue : 0x4be09b;
        ui_glow(left+width-49, y+47, 45, (hue<<8)|31);
        ui_round_outline(left, y, width, h, 8, 1, on ? 0x292929ff : 0x1c1c1cff);
        if (on) ui_round_rect(left+1, y+13, 2, h-26, 1, 0x4be09bff);
        if (kind == EXTRA_QUIZ && menu.cover && menu.cover->px)
            ui_texture(menu.cover, left+width-101, y+43, 80, 80, .18f);
        if (kind == EXTRA_LEVEL) ui_extras_badge(level, left+14, y+12);
        else if (kind == EXTRA_CARDS || kind == EXTRA_PACKS) cards_menu_art(left+14, y+9, kind == EXTRA_PACKS);
        else {
            ui_round_rect(left+14, y+13, 38, 38, 7, 0x101010ff);
            if (kind == EXTRA_CUP) emoji_crown(left+20, y+19, 26);
            else ui_icon(UI_ICON_QUIZ+kind-EXTRA_QUIZ, left+23, y+22, 20, 0x4be09bcc);
        }
        ui_text(names[kind], left+14, y+64, big ? 20 : 16, 0xeaeaeaff, width-28);
        ui_text(kind == EXTRA_CUP ? cup_text : kind == EXTRA_CARDS ? KZ_TR("300 Song-Karten aus Packs", "300 song cards from packs") :
                kind == EXTRA_PACKS ? cards.known && !cards.packs ? KZ_TR("Nächstes Pack spätestens morgen", "Next pack tomorrow at the latest") :
                KZ_TR("Täglich, für Turnier-Medaillen und alle 5 Level", "Daily, for cup medals and every 5 levels") : T(desc[kind]), left+14, y+91, 12, 0xa2a2a2ff, width-28);
        char label[64];
        float right = left+width-12;
        if (kind == EXTRA_QUIZ) {
            if (level == 50) snprintf(label, sizeof(label), "Level 50 · MAX");
            else snprintf(label, sizeof(label), "Level %d · %d/%d XP", level,
                          next-(int)lroundf(80*level*(1-progress)), next);
            chip(label, right, y+13, 0);
            if (on) ui_text_right(">", right, y+89, 15, 0x4be09bff);
        } else if (kind == EXTRA_CUP) chip(KZ_TR("Täglich neu", "New every day"), right, y+13, 0);
        else if (kind == EXTRA_CARDS && cards.known) {
            snprintf(label, sizeof(label), KZ_TR("%d von 300", "%d of 300"), cards.owned);
            chip(label, right, y+13, 0);
        } else if (kind == EXTRA_PACKS && cards.known) {
            snprintf(label, sizeof(label), cards.packs == 1 ? KZ_TR("%d Pack bereit", "%d pack ready") : KZ_TR("%d Packs bereit", "%d packs ready"), cards.packs);
            chip(label, right, y+13, cards.packs ? 255 : 0);
        }
        else if (kind == EXTRA_LEVEL) chip("18 Emojis", right, y+13, 0);
        else if (kind == EXTRA_SPACE) {
            snprintf(label, sizeof(label), "%d / %d %s", menu.album, menu.albums, T(S_TAB_ALBUMS));
            chip(label, right, y+13, 0);
        } else if (kind == EXTRA_PARTY) chip("LIVE", right, y+13, (unsigned)(live*255));
        else if (kind == EXTRA_CHAT) chip("Community", right, y+13, 0);
        if (big && kind != EXTRA_CUP) {
            float fill = (width-28)*progress*opening;
            ui_round_rect(left+14, y+h-13, width-28, 3, 1, 0x242424ff);
            if (fill >= 1) ui_round_rect(left+14, y+h-13, fill, 3, 1, 0x4be09bff);
        }
    }
}

int extras_active(void) { return active; }
void extras_leave(void) { if (active == EXTRA_PARTY) party_leave(); active = 0; }
void extras_enter(const ApiTrack *tracks, int n)
{
    active = selected;
    if (active == EXTRA_SPACE) universe_enter(tracks, n);
}

void extras_draw_live(const char *title, double pos, double dur, uint64_t now)
{
    if (active == EXTRA_SPACE) universe_draw(now / 1000000.0);
    else if (active == EXTRA_PARTY) party_draw(title, pos, dur);
    else emoji_overview();
}
