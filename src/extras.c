#include <math.h>
#include <stdio.h>
#include "extras.h"
#include "party.h"
#include "chat.h"
#include "theme.h"
#include "level.h"
#include "i18n.h"
#include "player.h"

static const int featured[] = {EXTRA_QUIZ, EXTRA_LEVEL};
static const int discover[] = {EXTRA_DNA, EXTRA_SPACE, EXTRA_PARTY, EXTRA_CHAT};
static int selected = EXTRA_QUIZ, active;
static uint64_t focus_time;
static float pulse;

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
    for (int i = 0; i < 2; i++) {
        if (featured[i] != selected) continue;
        if (dx && i+dx >= 0 && i+dx < 2) extras_select(featured[i+dx]);
        else if (dy > 0) extras_select(discover[2*i]);
        return;
    }
    for (int i = 0; i < 4; i++) {
        if (discover[i] != selected) continue;
        if (dx && i+dx >= 0 && i+dx < 4) extras_select(discover[i+dx]);
        else if (dy < 0) extras_select(featured[i/2]);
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
    const char *names[] = {"", T(S_QUIZ), "Song DNA", T(S_LEVEL), T(S_SPACE),
                           "WRLD Party", "Live-Chat"};
    const StrId desc[] = {0, S_QUIZ_DESC, S_DNA_DESC, S_LEVEL_DESC,
                         S_SPACE_DESC, S_PARTY_DESC, S_CHAT_DESC};
    ui_text(T(S_TAB_EXTRAS), x, 69, 24, 0xeaeaeaff, w);
    ui_text("Spiele, Fortschritt und Community.", x, 90, 12, 0xa2a2a2ff, w);
    section("SPIELEN", x, 122);
    section("ENTDECKEN", x, 307);
    for (int i = 0; i < 6; i++) {
        int big = i < 2;
        int kind = big ? featured[i] : discover[i-2];
        int on = focused && selected == kind;
        float gap = big ? 13 : 11;
        float width = big ? (w-gap)/2 : (w-3*gap)/4;
        float left = x+(big ? i : i-2)*(width+gap);
        float enter = still ? 1 : fminf(1, fmaxf(0, (menu.elapsed_us/1000.f-i*25)/95));
        float lift = still || menu.elapsed_us < focus_time ? 1
                   : fminf(1, (menu.elapsed_us-focus_time)/160000.f);
        float y = (big ? 142 : 327) + 5*(1-enter) - (on ? 2*lift : 0);
        float h = big ? 147 : 127;
        ui_round_rect(left, y, width, h, 8, 0x0a0a0aff);
        uint32_t hue = menu.hue ? menu.hue : 0x4be09b;
        ui_glow(left+width-49, y+47, 45, (hue<<8)|31);
        ui_round_outline(left, y, width, h, 8, 1, on ? 0x292929ff : 0x1c1c1cff);
        if (on) ui_round_rect(left+1, y+13, 2, h-26, 1, 0x4be09bff);
        if (kind == EXTRA_QUIZ && menu.cover && menu.cover->px)
            ui_texture(menu.cover, left+width-101, y+43, 80, 80, .18f);
        if (kind == EXTRA_LEVEL) ui_extras_badge(level, left+14, y+12);
        else {
            ui_round_rect(left+14, y+13, 38, 38, 7, 0x101010ff);
            ui_icon(UI_ICON_QUIZ+kind-EXTRA_QUIZ, left+23, y+22, 20, 0x4be09bcc);
        }
        ui_text(names[kind], left+14, y+64, big ? 20 : 16, 0xeaeaeaff, width-28);
        ui_text(T(desc[kind]), left+14, y+91, 12, 0xa2a2a2ff, width-28);
        char label[64];
        float right = left+width-12;
        if (kind == EXTRA_QUIZ) {
            if (level == 50) snprintf(label, sizeof(label), "Level 50 · MAX");
            else snprintf(label, sizeof(label), "Level %d · %d/%d XP", level,
                          next-(int)lroundf(80*level*(1-progress)), next);
            chip(label, right, y+13, 0);
            if (on) ui_text_right(">", right, y+89, 15, 0x4be09bff);
        } else if (kind == EXTRA_LEVEL) chip("18 Emojis", right, y+13, 0);
        else if (kind == EXTRA_SPACE) {
            snprintf(label, sizeof(label), "%d / %d %s", menu.album, menu.albums, T(S_TAB_ALBUMS));
            chip(label, right, y+13, 0);
        } else if (kind == EXTRA_PARTY) chip("LIVE", right, y+13, (unsigned)(live*255));
        else if (kind == EXTRA_CHAT) chip("Community", right, y+13, 0);
        if (big) {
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
    pulse = 0;
    if (active == EXTRA_SPACE) universe_enter(tracks, n);
    else if (active == EXTRA_DNA) dna_reset();
}

void extras_draw_live(const char *title,
                      double pos, double dur, int playing, uint64_t now)
{
    double time = now / 1000000.0;
    if (active == EXTRA_SPACE) { universe_draw(time); return; }
    if (active == EXTRA_PARTY) { party_draw(title, pos, dur); return; }
    if (active == EXTRA_LEVEL) { emoji_overview(); return; }
    ui_text("Song DNA", 34, 26, 28, THEME_BRAND, 320);
    uint32_t b, t;
    player_levels(&b, &t);
    pulse += .16f*((playing ? fminf(1, sqrtf(b)/7000) : 0)-pulse);
    if (!title || !*title) {
        dna_reset();
        ui_text_centered(T(S_DNA_EMPTY), 640, 335, 30, THEME_TEXT);
    } else {
        dna_draw(title, pos, dur, pulse, fminf(1, sqrtf(t)/9500), playing);
        float width = fminf(1120, ui_text_width(title, 30));
        ui_text(title, 640-width/2, 618, 30, THEME_TEXT, 1120);
    }
    ui_draw_footer(T(S_QUIZ_EXIT), "");
}
