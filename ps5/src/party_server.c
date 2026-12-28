#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ps5.h>
#include "log.h"
#include "party_server.h"

enum { CLIENTS = 8 };
typedef struct {
    int fd, received, sent, size;
    uint64_t deadline;
    uint32_t ip;
    char request[PARTY_LIMIT+2], reply[PARTY_REPLY];
} Client;
static Client clients[CLIENTS];
static pthread_t worker;
static atomic_int stop;
static struct sockaddr_in local;
static int listener;

static uint32_t address(const struct sockaddr_in *a) { return ntohl(a->sin_addr.s_addr); }

static void close_fd(int fd)
{
    if (close(fd) < 0) kz_log("[party] socket close failed");
}

int party_random_id(char key[33])
{
    unsigned char bytes[16] = {0};
    int filled = 0;
    int fd = sceKernelOpen("/dev/urandom", 0, 0);   /* libSceRandom laedt die PS5 nicht in eine App */
    if (fd >= 0) {
        filled = sceKernelRead(fd, bytes, sizeof(bytes)) == sizeof(bytes);
        sceKernelClose(fd);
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
    /* Nur die eigene Adresse ermitteln: UDP-connect sendet nichts. */
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return 0;
    struct sockaddr_in probe = {.sin_len=sizeof(probe), .sin_family=AF_INET, .sin_port=htons(9),
                                .sin_addr.s_addr=htonl(0xC0A80101)};   /* 192.168.1.1 */
    socklen_t len = sizeof(local);
    int ok = connect(fd,(struct sockaddr *)&probe,sizeof(probe)) == 0 &&
             getsockname(fd,(struct sockaddr *)&local,&len) == 0 && len == sizeof(local);
    close_fd(fd);
    if (!ok) return 0;
    uint32_t ip = address(&local);
    if (local.sin_family != AF_INET || !party_private(ip)) return 0;
    local.sin_port = htons(8999);
    snprintf(host,24,"%u.%u.%u.%u:8999",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);
    return 1;
}

/* fcntl lehnt die PS5 bei Sockets einer App ab (EINVAL), dafuer gibt es die eigene Option SO_NBIO. */
static int nonblocking(int fd)
{
    int on = 1;
    return setsockopt(fd,SOL_SOCKET,0x1200,&on,sizeof(on)) == 0;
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
        struct sockaddr_in peer = {0};
        socklen_t len = sizeof(peer);
        int fd = accept(listener,(struct sockaddr *)&peer,&len);
        if (fd < 0) return;
        if (len != sizeof(peer) || peer.sin_family != AF_INET ||
            !party_private(address(&peer)) || !nonblocking(fd)) {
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
        int got = (int)recv(c->fd,c->request+c->received,PARTY_LIMIT+1-c->received,0);
        if (got < 0) return; /* including would-block, bounded by deadline */
        if (!got) { drop(c); return; }
        c->received += got;
        c->request[c->received] = 0;
        if (!memchr(c->request,0,c->received) && !strstr(c->request,"\r\n\r\n") &&
            c->received < PARTY_LIMIT) return;
        c->size = party_request(c->request,c->received,c->ip,c->reply);
    }
    int sent = (int)send(c->fd,c->reply+c->sent,c->size-c->sent,MSG_NOSIGNAL);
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
    listener = socket(AF_INET,SOCK_STREAM,0);
    if (listener < 0) return 0;
    atomic_store(&stop,0);
    for (int i = 0; i < CLIENTS; i++) clients[i].fd = -1;
    int on = 1;
    if (!nonblocking(listener) || setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&on,sizeof(on)) ||
        bind(listener,(struct sockaddr *)&local,sizeof(local)) < 0 || listen(listener,CLIENTS) < 0 ||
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
