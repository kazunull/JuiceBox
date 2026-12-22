/*
 * cred_patch.c — System-Credential-Patch ueber GoldHENs kexec (syscall 11).
 *
 * Setzt auf den AKTUELLEN Prozess die drei Sony-Felder (BackSound/jkpatch-Werte):
 *   ucred+0x58 = 0x3801000000000013   (sceProcType)
 *   ucred+0x60 = 0xffffffffffffffff   (sonyCred -> b60/b62)
 *   ucred+0x68 = 0xffffffffffffffff   (sceProcCap -> b63)
 * Mechanik: td = kexec(%gs:0), proc = *(td+8), ucred = *(proc+0x40);
 * lesen/schreiben per k_kcpy (rep movsb) im Kernel-Kontext.
 * Nur RAM, nur eigener Prozess, Reboot setzt zurueck.
 */
#include <stdint.h>
#include <stdio.h>
#include "log.h"
#include "cred_patch.h"

static int k_kcall(void *td, uint64_t **uap)
{
    uint64_t *args = uap[1];
    args[0] = ((uint64_t(*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t))args[0])(args[1], args[2], args[3], args[4], args[5], args[6]);
    return 0;
}
__asm__("kexec:\nmov $11, %rax\nmov %rcx, %r10\nsyscall\nret\n");
void kexec(void *, void *);

__asm__("kasm_td:\nmov %gs:0, %rax\nret\n");
extern char kasm_td[];

__asm__("kasm_cpy:\nmov %rdx, %rcx\nrep movsb\nret\n");
extern char kasm_cpy[];

static uint64_t kcall(uint64_t fn, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6)
{
    uint64_t uap[7];
    uap[0] = fn; uap[1] = a1; uap[2] = a2; uap[3] = a3; uap[4] = a4; uap[5] = a5; uap[6] = a6;
    kexec((void *)k_kcall, uap);
    return uap[0];
}

static uint64_t kr_read64(uint64_t addr)
{
    uint64_t v = 0;
    kcall((uint64_t)(uintptr_t)kasm_cpy, (uint64_t)(uintptr_t)&v, addr, 8, 0, 0, 0);
    return v;
}

static void kr_write64(uint64_t addr, uint64_t v)
{
    kcall((uint64_t)(uintptr_t)kasm_cpy, addr, (uint64_t)(uintptr_t)&v, 8, 0, 0, 0);
}

int patch_creds(void)
{
    uint64_t td = kcall((uint64_t)(uintptr_t)kasm_td, 0, 0, 0, 0, 0, 0);
    if ((td >> 48) != 0xffff) {
        kz_log("[cred] kexec liefert kein Kernel-td (0x%llx), Patch uebersprungen", (unsigned long long)td);
        return 0;
    }
    uint64_t proc  = kr_read64(td + 8);
    if ((proc >> 48) != 0xffff) {
        kz_log("[cred] proc ungueltig (0x%llx), Patch uebersprungen", (unsigned long long)proc);
        return 0;
    }
    uint64_t ucred = kr_read64(proc + 0x40);
    if ((ucred >> 48) != 0xffff) {
        kz_log("[cred] ucred ungueltig (0x%llx), Patch uebersprungen", (unsigned long long)ucred);
        return 0;
    }
    uint64_t b58 = kr_read64(ucred + 0x58), b60 = kr_read64(ucred + 0x60), b68 = kr_read64(ucred + 0x68);
    kz_log("[cred] BEFORE f58=0x%llx f60=0x%llx f68=0x%llx",
           (unsigned long long)b58, (unsigned long long)b60, (unsigned long long)b68);

    kr_write64(ucred + 0x58, 0x3801000000000013ULL);
    kr_write64(ucred + 0x60, 0xffffffffffffffffULL);
    kr_write64(ucred + 0x68, 0xffffffffffffffffULL);

    uint64_t a58 = kr_read64(ucred + 0x58), a60 = kr_read64(ucred + 0x60), a68 = kr_read64(ucred + 0x68);
    int ok = (a58 == 0x3801000000000013ULL) && (a60 == 0xffffffffffffffffULL) && (a68 == 0xffffffffffffffffULL);
    kz_log("[cred] AFTER f58=0x%llx f60=0x%llx f68=0x%llx match=%d",
           (unsigned long long)a58, (unsigned long long)a60, (unsigned long long)a68, ok);
    return ok;
}
