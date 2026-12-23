#pragma once
#include <stdint.h>
#include "ui.h"
/* Wochen-Turnier: Seite im 999 Modus und Tagesrunde. Regeln und Wertung liegen auf dem Server. */
int cup_active(void);
void cup_enter(void);
void cup_leave(void);
int cup_input(uint32_t pressed, uint32_t repeat);   /* 1: Nutzer will sich im Live-Chat anmelden */
void cup_poll(void);                                /* Hauptschleife, auch ausserhalb der Seite */
void cup_draw(const UiTexture *avatar, UiTexture *favorite);   /* Profilbild oder NULL, Cover der Lieblingskarte */
const char *cup_favorite(void);                      /* Song-ID der Lieblingskarte oder "" */
void cup_shutdown(void);
