#pragma once
#include <stddef.h>
#include <stdint.h>

/* Eigener vServer: Adresse, Song-Meldungen, Sperrliste und der Schutz der Kontodatei. */
int  cloud_app_key(char *out, size_t cap);     /* 1: Schluessel des offiziellen Builds */
int  cloud_origin(char *out, size_t cap);       /* 1: Serveradresse vorhanden */
void cloud_tick(void);                          /* Hauptschleife: Netzarbeit im Hintergrund */
void cloud_shutdown(void);
int  cloud_report(const char *title, const char *artist, const char *reason); /* 0: nicht moeglich */
int  cloud_bug(const char *kind, const char *text);      /* Fehlermeldung, 0: nicht moeglich */
/* Einmalig: 1 gesendet, -1 Fehler, 0 nichts. *bug: 1, wenn es die Fehlermeldung war. */
int  cloud_report_done(int *bug);
int  cloud_blocked(const char *title);          /* vom Admin gesperrt */
int  cloud_marked(const char *title);           /* Titel nennt selbst Remix, AI, sped up ... */
void cloud_blocklist_set(const char *json);
/* Verschluesseln/Entschluesseln (dieselbe Funktion) mit dem in die App eingebauten Schluessel. */
void cloud_seal(const uint8_t nonce[12], uint8_t *data, size_t size);
