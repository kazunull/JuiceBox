#pragma once

/* Meldet "customcore" beim SceMusicCoreServer an und startet den Companion (eboot2.bin).
 * Nur sinnvoll, wenn vorher patch_creds() gelaufen ist (System-Credentials). */
void core_register_customcore(void);

/* Flag-Datei /data/kazumusic_cred_patch.txt: schaltet patch_creds + CustomCore ein.
 * Wird beim naechsten App-Start ausgewertet (main() liest sie). */
int  core_bg_enabled(void);   /* 1 = aktiviert */
void core_bg_set(int enable); /* create/remove der Flag-Datei */
