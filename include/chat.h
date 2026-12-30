#pragma once
#include <stdint.h>
/* Der Chat lebt nur im Radio: ein Fenster rechts, zum Schreiben eine Tastatur darueber. */
void chat_enter(void);
void chat_leave(void);
/* 0 zu, CHAT_RADIO: volles Fenster, CHAT_PEEK/CHAT_CARD: Startseite, Karte zu bzw. auf den Chat gestellt. */
enum { CHAT_RADIO = 1, CHAT_PEEK, CHAT_CARD };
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
/* Startseite: neueste Nachricht zeichnen; roter Punkt bei Neuem; 1 = Konto da, 0 = erst anmelden. */
void chat_card_draw(float x, float y, float w);
int chat_card_news(void);
int chat_card_joined(void);
void chat_mark_read(void);        /* der Chat im Radio ist frei zu sehen; zurueckgeblaettert zaehlt nicht */
/* einmalig 1 direkt nach erfolgreicher Anmeldung */
int chat_registered(void);
