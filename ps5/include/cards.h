#pragma once
#include <stdint.h>
#include "ui.h"
/* 999 Sammlung: Album, Packs und Wunschpunkte. Gezogen und gespeichert wird auf dem Server. */
enum { CARDS_STAY, CARDS_SIGN_UP, CARDS_PLAY };
enum { CARDS_COVERS = 22 };                             /* 21 im Album, eine gross */

int cards_active(void);
void cards_enter(int packs);                             /* 1: gleich zur Pack-Seite, O fuehrt zurueck ins Menue */
void cards_leave(void);
int cards_input(uint32_t pressed, uint32_t repeat);     /* CARDS_...: was die Hauptschleife tun soll */
const char *cards_song(void);                           /* Song-ID der gewaehlten Karte */
void cards_poll(int menu);                              /* Hauptschleife. menu: 999 Modus ist sichtbar */
int cards_paths(const char **paths, char (*keys)[128]);
void cards_draw(UiTexture *covers);
void cards_shutdown(void);

typedef struct { int known, owned, packs; } CardsSummary;
CardsSummary cards_summary(void);
void cards_refresh(void);                               /* Stand beim naechsten Blick ins Menue neu holen */
void cards_menu_art(float x, float y, int pack);
/* Lieblingskarte auf der Spielerkarte im Turnier, 77 breit und 116 hoch */
void cards_draw_favorite(int number, const char *song, UiTexture *cover, float x, float y);
