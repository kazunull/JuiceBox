#pragma once

/* Meldet "customcore" beim SceMusicCoreServer an und startet den Companion (eboot2.bin).
 * Nur sinnvoll, wenn vorher patch_creds() gelaufen ist (System-Credentials). */
void core_register_customcore(void);
