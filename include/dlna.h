#ifndef JUICEBOX_DLNA_H
#define JUICEBOX_DLNA_H

/* Reine Ankuendigung des aktuell spielenden Titels im Heimnetz (SSDP +
 * ContentDirectory), damit Sonys eigener, schon vertrauenswuerdiger Media
 * Player ihn findet und abspielt - der tatsaechliche Ton kommt weiter direkt
 * von der ueblichen Quelle, nicht von uns. Nur normale sceNet-Sockets wie
 * src/party_server.c, kein Kernel-Zugriff, kein Laden in Systemprozesse
 * (03 Regeln). Noch nicht auf der PS4 bestaetigt: siehe
 * JuiceBox Wiki/Specs/Hintergrundwiedergabe.md. */

int dlna_enabled(void);
void dlna_set_enabled(int on);

/* Vom Hauptthread bei jeder Aenderung aufrufen (billig, wenn unveraendert).
 * url leer = gerade nichts spielt: der Dienst meldet dann keinen Titel. */
void dlna_now_playing(const char *title, const char *artist, const char *url);

/* Einmal beim Beenden der App. */
void dlna_shutdown(void);

#endif
