#pragma once
#include <stdint.h>
/* Der Chat lebt nur im Radio: ein Fenster rechts, zum Schreiben eine Tastatur darueber. */
void chat_enter(void);
void chat_leave(void);
void chat_tick(int open);
void chat_shutdown(void);
/* 1 permitted or server unreachable, 0 awaiting server reply, -1 permanently banned. */
int chat_app_access(void);
/* Serveradresse und Konto fuer das Turnier; 0 ohne Konto, origin leer ohne Server. */
int chat_credentials(char origin[272], char token[65]);
void chat_panel_draw(float x, float y, float w, float h, int focused);
void chat_overlay_draw(void);
void chat_panel_open(int select);
/* Verlauf blaettern (-1 aelter, 1 neuer); 0 = nichts mehr in dieser Richtung. */
int chat_scroll(int delta);      /* 0: schreiben bzw. anmelden, 1: Nachricht waehlen */
int  chat_panel_active(void);          /* Tastatur oder Auswahl offen: alle Tasten gehoeren dem Chat */
void chat_panel_input(uint32_t pressed, uint32_t repeat);
unsigned chat_revision(void);
/* einmalig 1 direkt nach erfolgreicher Anmeldung */
int chat_registered(void);
