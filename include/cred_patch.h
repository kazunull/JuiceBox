#pragma once

/* Setzt (wenn aufgerufen) die drei Sony-Credential-Felder des AKTUELLEN Prozesses auf
 * Systemwerte — ueber GoldHENs kexec (syscall 11), nur lesen/schreiben im eigenen ucred.
 * Reboot setzt alles zurueck; kein Flash. Rueckgabe: 1 = Patch erfolgreich (Read-back match),
 * 0 = nicht moeglich (kein Kernel-td, ungueltige Zeiger, oder Read-back mismatch). */
int patch_creds(void);
