#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <orbis/libkernel.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include "log.h"
#include "party_server.h"

enum { SOL = 0xffff, NBIO = 0x1100, REUSE = 4, CLIENTS = 8 };
typedef struct {
    int fd, received, sent, size;
    uint64_t deadline;
    uint32_t ip;
    char request[PARTY_LIMIT+2], reply[PARTY_REPLY];
} Client;
static Client clients[CLIENTS];
static pthread_t worker;
static atomic_int stop;
static OrbisNetSockaddr local;
static int listener;

/* Only resolve exports of modules already present in this process.
 * No module load, no clock/PRNG fallback for session secrets. */
static void *loaded_export(const char *name)
{
    OrbisKernelModule ids[256];
    size_t count = 0;
    if (sceKernelGetModuleList(ids, sizeof(ids), &count) < 0 || count > 256) return NULL;
    for (size_t i = 0; i < count; i++) {
        void *fn = NULL;
        if (sceKernelDlsym(ids[i], name, &fn) == 0 && fn) return fn;
    }
    return NULL;
}

static uint32_t address(const OrbisNetSockaddr *a)
{
    const unsigned char *p = (const unsigned char *)a->sa_data + 2;
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static void close_fd(int fd)
{
    if (sceNetSocketClose(fd) < 0) kz_log("[party] socket close failed");
}

int party_random_id(char key[33])
{
    int (*random_bytes)(void *, size_t) = loaded_export("sceRandomGetRandomNumber");
    unsigned char bytes[16] = {0};
    int filled = random_bytes && random_bytes(bytes, sizeof(bytes)) == 0;
    if (!filled) {
        /* libSceRandom ist oft nicht geladen: Kernel-Zufall direkt lesen. */
        int fd = sceKernelOpen("/dev/urandom", 0, 0);
        if (fd >= 0) {
            filled = sceKernelRead(fd, bytes, sizeof(bytes)) == sizeof(bytes);
            sceKernelClose(fd);
        }
    }
    if (!filled || !memcmp(bytes, (unsigned char[16]){0}, 16)) {
        kz_log("[party] no secure random source");
        return 0;
    }
    for (int i = 0; i < 16; i++) snprintf(key+i*2, 3, "%02x", bytes[i]);
    return 1;
}

int party_address(char host[24], char key[33])
{
    if (!party_random_id(key)) return 0;
    int (*info)(int32_t, OrbisNetCtlInfo *) = loaded_export("sceNetCtlGetInfo");
    OrbisNetCtlInfo net = {0};
    local = (OrbisNetSockaddr){.len=sizeof(local), .sa_family=ORBIS_NET_AF_INET};
    if (!info || info(ORBIS_NET_CTL_INFO_IP_ADDRESS, &net) < 0 ||
        !memchr(net.ip_address, 0, sizeof(net.ip_address)) ||
        sceNetInetPton(ORBIS_NET_AF_INET, net.ip_address, local.sa_data+2) != 1) {
        /* UDP route lookup only, no send, no external service. */
        int fd = sceNetSocket("partyIP", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_DGRAM, 0);
        if (fd < 0) return 0;
        OrbisNetSockaddr probe = {.len=sizeof(probe), .sa_family=ORBIS_NET_AF_INET};
        probe.sa_data[1] = 9;
        OrbisNetSocklen_t len = sizeof(local);
        int ok = sceNetInetPton(ORBIS_NET_AF_INET,"192.168.1.1",probe.sa_data+2) == 1 &&
                 sceNetConnect(fd,&probe,sizeof(probe)) == 0 &&
                 sceNetGetsockname(fd,&local,&len) == 0 && len == sizeof(local);
        close_fd(fd);
        if (!ok) return 0;
    }
    uint32_t ip = address(&local);
    if (local.sa_family != ORBIS_NET_AF_INET || !party_private(ip)) return 0;
    uint16_t port = sceNetHtons(8999);
    memcpy(local.sa_data,&port,2);
    snprintf(host,24,"%u.%u.%u.%u:8999",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);
    return 1;
}

static int enable(int fd, int option)
{
    int on = 1;
    return sceNetSetsockopt(fd,SOL,option,&on,sizeof(on)) == 0;
}

static void drop(Client *c)
{
    close_fd(c->fd);
    memset(c,0,sizeof(*c));
    c->fd = -1;
}

static void serve(Client *c, uint64_t now)
{
    if (c->fd < 0) {
        OrbisNetSockaddr peer = {0};
        OrbisNetSocklen_t len = sizeof(peer);
        int fd = sceNetAccept(listener,&peer,&len);
        if (fd < 0) return;
        if (len != sizeof(peer) || peer.sa_family != ORBIS_NET_AF_INET ||
            !party_private(address(&peer)) || !enable(fd,NBIO)) {
            close_fd(fd);
            return;
        }
        c->fd = fd;
        c->ip = address(&peer);
        c->deadline = now+2500000;
    }
    if (now >= c->deadline) { drop(c); return; }
    if (!c->size) {
        /* One sentinel byte detects an oversized read even at a valid header boundary. */
        int got = sceNetRecv(c->fd,c->request+c->received,PARTY_LIMIT+1-c->received,0);
        if (got < 0) return; /* including would-block, bounded by deadline */
        if (!got) { drop(c); return; }
        c->received += got;
        c->request[c->received] = 0;
        if (!memchr(c->request,0,c->received) && !strstr(c->request,"\r\n\r\n") &&
            c->received < PARTY_LIMIT) return;
        c->size = party_request(c->request,c->received,c->ip,c->reply);
    }
    int sent = sceNetSend(c->fd,c->reply+c->sent,c->size-c->sent,0);
    if (sent > 0) c->sent += sent;
    if (!sent || c->sent == c->size) drop(c);
}

static void *party_worker(void *arg)
{
    (void)arg;
    while (!atomic_load(&stop)) {
        uint64_t now = sceKernelGetProcessTime();
        for (int i = 0; i < CLIENTS && !atomic_load(&stop); i++) serve(&clients[i],now);
        if (sceKernelUsleep(15000) < 0) { kz_log("[party] sleep failed"); break; }
    }
    close_fd(listener);
    for (int i = 0; i < CLIENTS; i++) if (clients[i].fd >= 0) drop(&clients[i]);
    return NULL;
}

int party_listen(void)
{
    listener = sceNetSocket("wrldParty",ORBIS_NET_AF_INET,ORBIS_NET_SOCK_STREAM,0);
    if (listener < 0) return 0;
    atomic_store(&stop,0);
    for (int i = 0; i < CLIENTS; i++) clients[i].fd = -1;
    if (!enable(listener,NBIO) || !enable(listener,REUSE) ||
        sceNetBind(listener,&local,sizeof(local)) < 0 || sceNetListen(listener,CLIENTS) < 0 ||
        kz_thread_start(&worker,party_worker,NULL,KZ_THREAD_STACK,0) != 0) {
        close_fd(listener);
        return 0;
    }
    return 1;
}

int party_close(void)
{
    atomic_store(&stop,1);
    return pthread_join(worker,NULL) == 0;
}
