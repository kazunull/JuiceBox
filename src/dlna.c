/* DLNA/UPnP-Ankuendigung des aktuell spielenden Titels, siehe include/dlna.h.
 * Ein Worker-Thread macht drei Dinge, alles mit normalen sceNet-Sockets:
 *   - sendet alle paar Sekunden eine SSDP-"ssdp:alive"-Ankuendigung per
 *     Multicast (braucht keine Mitgliedschaft, nur zum Senden),
 *   - beantwortet, wenn moeglich, eingehende M-SEARCH-Anfragen direkt,
 *   - bedient eine winzige HTTP-Gegenstelle (Geraetebeschreibung, die beiden
 *     UPnP-Dienste, Browse liefert genau den einen aktuellen Titel).
 * Faellt die Multicast-Mitgliedschaft weg (auf dieser Firmware unbestaetigt),
 * macht der Dienst mit der aktiven Ankuendigung allein weiter - kein Absturz,
 * nur im Log vermerkt. Die eigentlichen Audiodaten kommen nie von uns: das
 * <res>-Element zeigt direkt auf die schon vorhandene Quelle (Radio-Stream
 * oder Song-Download-Adresse). */
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include <pthread.h>
#include <orbis/libkernel.h>
#include <orbis/Net.h>
#include <orbis/NetCtl.h>
#include "dlna.h"
#include "log.h"
#include "party_server.h" /* party_private(): dieselbe Pruefung auf eigenes Heimnetz */

#ifdef KZ_PREVIEW
#define DLNA_FLAG "build/preview/dlna_on.txt"
#else
#define DLNA_FLAG "/data/juicebox/dlna_on.txt"
#endif

#define JB_TRACE_DEFINE
#include "jb_trace.inc"
#include "jb_wire.inc"
#include "jb_soap.inc"
enum { SOL = 0xffff, REUSE = 4, IP_LEVEL = 0, IP_ADD_MEMBERSHIP = 12, CLIENTS = 4 };
static pthread_t worker;
static atomic_int running, stop_flag;
static int listener = -1, ssdp_fd = -1;
static OrbisNetSockaddr local;
static int enabled_cache = -1;

static void close_fd(int fd) {
    if (fd >= 0) {
        int rc = sceNetSocketClose(fd);
        if (rc < 0) {
            JB_DETAIL("close_error", "rc=%d", rc);
            (void)rc;
        }
    }
}

/* Wie party_server.c: nur Exporte bereits geladener Module aufloesen, kein
 * Modul-Laden, kein Kernel-Zugriff. */
static void *loaded_export(const char *name) {
    OrbisKernelModule ids[256];
    size_t count = 0;
    if (sceKernelGetModuleList(ids, sizeof(ids), &count) < 0 || count > 256)
        return NULL;
    for (size_t i = 0; i < count; i++) {
        void *fn = NULL;
        if (sceKernelDlsym(ids[i], name, &fn) == 0 && fn)
            return fn;
    }
    return NULL;
}

static void make_uuid(char out[48]) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)"JuiceBox-DLNA-7-" KZ_TITLE_ID; *p; p++)
        h = (h ^ *p) * 1099511628211ULL;
    snprintf(out, 48, "4a5c3b2e-%04x-4bbb-8ccc-%012llx", (unsigned)((h >> 48) & 0xffff),
             (unsigned long long)(h & 0xffffffffffffULL));
}

static int enable(int fd, int option) {
    int on = 1;
    return sceNetSetsockopt(fd, SOL, option, &on, sizeof(on)) == 0;
}

/* Confirmed on the target FW by test5. Fail closed if unsupported. */
static int enable_nbio(int fd) { return enable(fd, 0x1200); }
static Song current = {.version = 1};
static pthread_mutex_t meta_lock = PTHREAD_MUTEX_INITIALIZER;
static Client clients[CLIENTS];
static unsigned session, requests, searches, udp_packets;
static struct {
    unsigned rejected, unknown, limited, full, expired, malformed, answer, notify, misses, rxneg,
        acceptneg, httpok, httperr, timeouts, dropped, late, maxloop;
    int rxrc, acceptrc;
} diag;
static void jb_stats(void) {
    JB_EVT("discovery",
           "udp=%u search=%u notify=%u answer=%u unknown=%u limited=%u full=%u expired=%u malformed=%u "
           "rejected=%u misses=%u",
           udp_packets, searches, diag.notify, diag.answer, diag.unknown, diag.limited, diag.full,
           diag.expired, diag.malformed, diag.rejected, diag.misses);
    JB_EVT("transport",
           "tcp=%u success=%u errors=%u timeout=%u dropped=%u rxneg=%u rxrc=%d acceptneg=%u acceptrc=%d "
           "late=%u maxloop=%u suppressed=%u",
           requests, diag.httpok, diag.httperr, diag.timeouts, diag.dropped, diag.rxneg, diag.rxrc,
           diag.acceptneg, diag.acceptrc, diag.late, diag.maxloop, jb_suppressed());
    JB_EVT("audio",
           "frames=%u route_samples=%u route=%u route_rc=%d failures=%u last_error=%d reopened=%u",
           JB_VAL(JB_FRAMES), JB_VAL(JB_ROUTE_COUNT), JB_VAL(JB_ROUTE), (int)JB_VAL(JB_PORT_RC),
           JB_VAL(JB_AUDIO_FAIL), (int)JB_VAL(JB_OUTPUT_RC), JB_VAL(JB_REOPEN));
    JB_EVT("stream",
           "opens=%u open_rc=%d status=%u bytes=%u retries=%u errors=%u last_read=%d buffered=%u "
           "fills=%u wait_ms=%u stall_ms=%u",
           JB_VAL(JB_OPEN_COUNT), (int)JB_VAL(JB_OPEN_RC), JB_VAL(JB_HTTP), JB_VAL(JB_BYTES_IN),
           JB_VAL(JB_RETRIES), JB_VAL(JB_READ_ERR), (int)JB_VAL(JB_LAST_READ), JB_VAL(JB_BUFFER),
           JB_VAL(JB_REFILL), JB_VAL(JB_LAST_WAIT), JB_VAL(JB_LAST_GAP));
}

static uint32_t iface_ip;
static atomic_int stop_reason, worker_failed;
typedef struct {
    OrbisNetSockaddr to;
    unsigned mask;
    uint64_t due;
} Pending;
static Pending queue[16];
static OrbisNetSockaddr group;
static const char *peer_class(const OrbisNetSockaddr *a) {
    uint32_t ip;
    memcpy(&ip, a->sa_data + 2, 4);
    if (ip == iface_ip)
        return "self";
    unsigned host = sceNetNtohl(ip);
    if ((host >> 24) == 127)
        return "loopback";
    return party_private(host) ? "lan" : NULL;
}
static void send_set(const OrbisNetSockaddr *to, int kind, unsigned mask) {
    int sent = 0, expected = 0;
    char buf[768];
    for (int i = 0; i < NT_COUNT; i++)
        if (mask & (1u << i)) {
            expected++;
            int n = packet(buf, sizeof(buf), kind, i);
            int rc = n ? sceNetSendto(ssdp_fd, buf, n, 0, to, sizeof(*to)) : -1;
            if (n && rc == n)
                sent++;
            else {
                diag.misses++;
                JB_DETAIL("send_fail", "kind=%d target=%d expected=%d rc=%d", kind, i, n, rc);
            }
        }
    (void)expected;
    if (kind == ANSWER)
        diag.answer += sent;
    if (kind == BYE) {
        JB_EVT("byebye", "sent=%d expected=%d", sent, expected);
    } else
        JB_DETAIL("ssdp_tx", "kind=%d mask=%u sent=%d expected=%d", kind, mask, sent, expected);
}
static void discover(uint64_t now) {
    static uint64_t window;
    static unsigned accepted;
    if (now < window || now - window >= 1000000) {
        window = now;
        accepted = 0;
    }
    for (int k = 0; k < 8; k++) {
        char buf[2049];
        OrbisNetSockaddr from = {0};
        OrbisNetSocklen_t n = sizeof(from);
        int got = sceNetRecvfrom(ssdp_fd, buf, sizeof(buf) - 1, 0, &from, &n);
        if (got < 0) {
            if (got != diag.rxrc)
                JB_DETAIL("udp_poll", "rc=%d", got);
            diag.rxneg++;
            diag.rxrc = got;
            break;
        }
        if (!got || got >= 2048 || n != sizeof(from) || from.sa_family != ORBIS_NET_AF_INET ||
            memchr(buf, 0, got)) {
            diag.malformed++;
            continue;
        }
        const char *peer = peer_class(&from);
        if (!peer) {
            diag.rejected++;
            continue;
        }
        buf[got] = 0;
        udp_packets++;
        if (strncmp(buf, "M-SEARCH ", 9)) {
            if (!strncmp(buf, "NOTIFY ", 7))
                diag.notify++;
            else
                diag.unknown++;
            continue;
        }
        searches++;
        uint16_t port;
        memcpy(&port, from.sa_data, 2);
        if (sceNetNtohs(port) < 1024 || accepted >= 8) {
            diag.limited++;
            continue;
        }
        unsigned mx = 0, why = 0, mask = search_detail(buf, &mx, &why);
        accepted++;
        JB_DETAIL("search", "peer=%d mask=%u mx=%u bytes=%d cause=%u",
                  peer[0] == 's'   ? 1
                  : peer[1] == 'o' ? 2
                                   : 3,
                  mask, mx, got, why);
        if (!mask) {
            diag.unknown++;
            continue;
        }
        diag.full++; /* decremented on insertion */
        for (unsigned j = 0; j < sizeof(queue) / sizeof(queue[0]); j++) {
            if (queue[j].mask)
                continue;
            uint32_t jitter = ((uint32_t)now ^ (uint32_t)port ^ session) * 2654435761u;
            diag.full--;
            queue[j] = (Pending){from, mask, now + (mx ? jitter % (mx * 1000000u - 50000u) : 0)};
            JB_DETAIL("queued", "mask=%u delay_ms=%u", mask, (unsigned)((queue[j].due - now) / 1000));
            break;
        }
    }
    for (unsigned j = 0; j < sizeof(queue) / sizeof(queue[0]); j++) {
        if (queue[j].mask && now >= queue[j].due) {
            if (now - queue[j].due < 1000000)
                send_set(&queue[j].to, ANSWER, queue[j].mask);
            else
                diag.expired++;
            queue[j].mask = 0;
        }
    }
}
static void drop(Client *c) {
    close_fd(c->fd);
    c->fd = -1;
    c->size = c->received = c->sent = 0;
}
static void finish_http(Client *c, uint64_t now, int cause) {
    int status =
        c->size ? (c->reply[9] - '0') * 100 + (c->reply[10] - '0') * 10 + c->reply[11] - '0' : 0;
    if (cause == 1)
        diag.timeouts++;
    if (cause)
        diag.dropped++;
    else if (status >= 400)
        diag.httperr++;
    else
        diag.httpok++;
    JB_DETAIL("http_end",
              "id=%u cause=%d status=%d rx=%d tx=%d expected=%d chunks=%u writes=%u rxneg=%u txneg=%u "
              "rxrc=%d txrc=%d elapsed=%llu",
              c->id, cause, status, c->received, c->sent, c->size, c->chunks, c->writes, c->reads_again,
              c->sends_again, c->last_rx, c->last_tx, (unsigned long long)((now - c->opened) / 1000));
    (void)now;
    drop(c);
}
static void serve(Client *c, uint64_t now) {
    if (c->fd < 0) {
        OrbisNetSockaddr peer = {0};
        OrbisNetSocklen_t len = sizeof(peer);
        int fd = sceNetAccept(listener, &peer, &len);
        if (fd < 0) {
            if (fd != diag.acceptrc)
                JB_DETAIL("tcp_poll", "rc=%d", fd);
            diag.acceptneg++;
            diag.acceptrc = fd;
            return;
        }
        const char *who =
            len == sizeof(peer) && peer.sa_family == ORBIS_NET_AF_INET ? peer_class(&peer) : NULL;
        if (!who || !enable_nbio(fd)) {
            diag.rejected++;
            JB_DETAIL("reject", "peer_ok=%d", !!who);
            close_fd(fd);
            return;
        }
        requests++;
        c->id = requests;
        c->chunks = c->writes = c->reads_again = c->sends_again = 0;
        c->opened = now;
        c->last_rx = c->last_tx = 0;
        c->fd = fd;
        c->hard = now + 10000000;
        c->deadline = now + 3000000;
        JB_DETAIL("accept", "id=%u slot=%d peer=%d", c->id, (int)(c - clients),
                  who[0] == 's'   ? 1
                  : who[1] == 'o' ? 2
                                  : 3);
    }
    if (now >= c->deadline || now >= c->hard) {
        finish_http(c, now, 1);
        return;
    }
    if (!c->size) {
        int n = sceNetRecv(c->fd, c->request + c->received, JB_MAX_REQ - c->received, 0);
        if (n < 0) {
            c->reads_again++;
            c->last_rx = n;
            return;
        }
        if (!n) {
            finish_http(c, now, 2);
            return;
        }
        c->chunks++;
        c->received += n;
        c->request[c->received] = 0;
        c->deadline = now + 3000000;
        int state = framing(c);
        if (!state) {
            if (c->chunks == 1)
                JB_DETAIL("waiting", "id=%u header=%d rx=%d", c->id, !!strstr(c->request, "\r\n\r\n"),
                          c->received);
            return;
        }
        if (state == 1) {
            Song s;
            pthread_mutex_lock(&meta_lock);
            s = current;
            pthread_mutex_unlock(&meta_lock);
            handle(c, &s);
        } else
            reply(c, state, "", 0, 0);
    }
    int sent = sceNetSend(c->fd, c->reply + c->sent, c->size - c->sent, 0);
    if (sent > 0) {
        c->writes++;
        c->sent += sent;
        c->deadline = now + 3000000;
    }
    if (sent < 0) {
        c->sends_again++;
        c->last_tx = sent;
    }
    if (!sent || c->sent == c->size)
        finish_http(c, now, sent ? 0 : 3);
}
static int ssdp_listen(const uint8_t *iface) {
    int fd = sceNetSocket("dlnaSsdp", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_DGRAM, 0);
    if (fd < 0) {
        JB_EVT("udp_socket", "rc=%d", fd);
        return -1;
    }
    int reuse = enable(fd, REUSE);
    OrbisNetSockaddr addr = {.len = sizeof(addr), .sa_family = ORBIS_NET_AF_INET};
    uint16_t p = sceNetHtons(1900);
    memcpy(addr.sa_data, &p, 2);
    if (!JB_BIND_ANY)
        memcpy(addr.sa_data + 2, iface, 4);
    int rc = sceNetBind(fd, &addr, sizeof(addr));
    int nbio = rc >= 0 && enable_nbio(fd);
    JB_EVT("udp_bind", "rc=%d nbio=%d reuse=%d", rc, nbio, reuse);
    if (rc < 0 || !nbio) {
        kz_log("[dlna] UDP bind=%08x NBIO required", (unsigned)rc);
        close_fd(fd);
        return -1;
    }
    uint8_t membership[8] = {239, 255, 255, 250, 0, 0, 0, 0};
    if (JB_JOIN_IFACE)
        memcpy(membership + 4, iface, 4);
    rc = sceNetSetsockopt(fd, IP_LEVEL, IP_ADD_MEMBERSHIP, membership, sizeof(membership));
    kz_log("[dlna] any=%d explicit=%d reuse=%d join=%08x", JB_BIND_ANY, JB_JOIN_IFACE, reuse,
           (unsigned)rc);
    JB_EVT("membership", "join=%d any=%d explicit=%d", rc, JB_BIND_ANY, JB_JOIN_IFACE);
    group = addr;
    memcpy(group.sa_data + 2, membership, 4);
    return fd;
}
static void *dlna_worker(void *arg) {
    (void)arg;
    uint64_t last = 0;
    time_t wall = 0;
    unsigned beat = 0;
    unsigned seen_version = 0;
    uint64_t prev = 0;
    memset(&diag, 0, sizeof(diag));
    JB_EVT("worker_start", "level=%d", JB_TRACE_LEVEL);
    int error = 0;
    memset(queue, 0, sizeof(queue));
    requests = searches = udp_packets = 0;
    while (!atomic_load(&stop_flag)) {
        uint64_t now = sceKernelGetProcessTime();
        if (prev && now >= prev) {
            uint64_t dt = (now - prev) / 1000;
            if (dt > diag.maxloop)
                diag.maxloop = dt > 0xffffffffu ? 0xffffffffu : (unsigned)dt;
            if (dt >= 500) {
                diag.late++;
                JB_DETAIL("loop_gap", "elapsed=%llu", (unsigned long long)dt);
            }
        }
        prev = now;
        time_t t = time(NULL);
        if (!beat || t < wall || t - wall >= 5) {
            JB_EVT("beat", "index=%u gap=%lld", beat, beat ? (long long)(t - wall) : 0);
            jb_stats();
            beat++;
            wall = t;
        }
        pthread_mutex_lock(&meta_lock);
        unsigned version = current.version;
        int source = !current.url[0] ? 0 : strstr(current.url, "/radio/") ? 1 : 2;
        pthread_mutex_unlock(&meta_lock);
        if (!beat || version != seen_version || !last) {
            seen_version = version;
            JB_DETAIL("catalog", "version=%u source=%d", version, source);
            (void)source;
        }
        if (!last || now - last >= 8000000) {
            send_set(&group, ALIVE, ALL_TARGETS);
            last = now;
        }
        discover(now);
        for (int i = 0; i < CLIENTS; i++)
            serve(&clients[i], now);
        if (sceKernelUsleep(20000) < 0) {
            error = 1;
            break;
        }
    }
    kz_log("[dlna] session=%u shutdown=%s", session,
           error                            ? "sleep_error"
           : atomic_load(&stop_reason) == 1 ? "toggle"
                                            : "exit");
    JB_EVT("shutdown", "reason=%d", error ? 3 : atomic_load(&stop_reason));
    send_set(&group, BYE, ALL_TARGETS);
    for (int i = 0; i < CLIENTS; i++)
        if (clients[i].fd >= 0)
            finish_http(&clients[i], sceKernelGetProcessTime(), 4);
    jb_stats();
    close_fd(listener);
    listener = -1;
    close_fd(ssdp_fd);
    ssdp_fd = -1;
    JB_EVT("worker_end", "error=%d", error);
    atomic_store(&worker_failed, error);
    kz_log("[dlna] session=%u worker end", session);
    return NULL;
}
static int dlna_bring_up(void) {
    session = (unsigned)time(NULL) ^ (unsigned)sceKernelGetProcessTime();
    jb_service_id(session);
    JB_EVT("start", "stage=%d any=%d explicit=%d", JB_STAGE, JB_BIND_ANY, JB_JOIN_IFACE);
    char host[16];
    int (*info)(int32_t, OrbisNetCtlInfo *) = loaded_export("sceNetCtlGetInfo");
    if (!info) {
        JB_EVT("netinfo", "rc=-1");
        kz_log("[dlna] sceNetCtlGetInfo nicht aufloesbar, breche ab");
        return 0;
    }
    OrbisNetCtlInfo net = {0};
    int rc = info(ORBIS_NET_CTL_INFO_IP_ADDRESS, &net);
    JB_EVT("netinfo", "rc=%d", rc);
    if (rc < 0 || !memchr(net.ip_address, 0, sizeof(net.ip_address))) {
        kz_log("[dlna] keine IP-Adresse ermittelbar (rc=0x%08X), breche ab", (unsigned)rc);
        return 0;
    }
    snprintf(host, sizeof(host), "%s", net.ip_address);
    uint32_t ip = 0;
    int parsed = sceNetInetPton(ORBIS_NET_AF_INET, host, &ip);
    if (parsed != 1) {
        JB_EVT("address_error", "rc=%d", parsed);
        kz_log("[dlna] Adresse nicht lesbar");
        return 0;
    }
    JB_EVT("interface", "private_net=%d", !!party_private(sceNetNtohl(ip)));
    if (!party_private(sceNetNtohl(ip))) {
        kz_log("[dlna] kein privates Heimnetz");
        return 0;
    }

    /* Echter PS4-Test (14.02/GoldHEN): TCP-Bind auf FESTE Ports (49200, 8999, 18080)
     * scheitert immer mit EACCES, Port 0 (die Konsole waehlt) klappt - UDP auf 1900
     * auch. Deshalb HTTP immer mit Port 0 binden, den echten Port auslesen. */
    listener = sceNetSocket("dlnaHttp", ORBIS_NET_AF_INET, ORBIS_NET_SOCK_STREAM, 0);
    if (listener < 0) {
        JB_EVT("tcp_socket", "rc=%d", listener);
        kz_log("[dlna] HTTP-Socket 0x%08X, breche ab", (unsigned)listener);
        return 0;
    }
    local = (OrbisNetSockaddr){.len = sizeof(local), .sa_family = ORBIS_NET_AF_INET};
    memcpy(local.sa_data + 2, &ip, 4); /* Port 0 = von der Konsole gewaehlt */
    int nbio_ok = enable_nbio(listener), reuse_ok = enable(listener, REUSE);
    int bind_rc = nbio_ok && reuse_ok ? sceNetBind(listener, &local, sizeof(local)) : -1;
    int listen_rc = bind_rc >= 0 ? sceNetListen(listener, CLIENTS) : -1;
    uint16_t chosen_port = 0;
    if (listen_rc >= 0) {
        OrbisNetSockaddr got = {.len = sizeof(got)};
        OrbisNetSocklen_t gotlen = sizeof(got);
        int grc = sceNetGetsockname(listener, &got, &gotlen);
        JB_EVT("tcp_name", "rc=%d size=%u", grc, (unsigned)gotlen);
        if (grc == 0 && gotlen == sizeof(got)) {
            uint16_t p;
            memcpy(&p, got.sa_data, 2);
            chosen_port = sceNetNtohs(p);
        }
    }
    JB_EVT("tcp_bind", "nbio=%d reuse=%d bind_rc=%d listen_rc=%d port=%u", nbio_ok, reuse_ok, bind_rc,
           listen_rc, (unsigned)chosen_port);
    if (!chosen_port) {
        kz_log("[dlna] HTTP-Aufbau fehlgeschlagen (nbio=%d reuse=%d bind=0x%08X listen=0x%08X, Port "
               "nicht lesbar), breche ab",
               nbio_ok, reuse_ok, (unsigned)bind_rc, (unsigned)listen_rc);
        close_fd(listener);
        listener = -1;
        return 0;
    }
    snprintf(base_url, sizeof(base_url), "http://%s:%d", host, chosen_port);
    make_uuid(device_uuid);
    /* Give different description variants distinct UDNs to avoid old cache entries. */
    device_uuid[7] = (char)('0' + JB_STAGE);

    int docsize = describe();
    JB_EVT("description", "bytes=%d", docsize);
    if (!docsize) {
        kz_log("[dlna] invalid stage/origin");
        close_fd(listener);
        listener = -1;
        return 0;
    }
    iface_ip = ip;

    ssdp_fd = ssdp_listen((const uint8_t *)&ip);
    if (ssdp_fd < 0) {
        close_fd(listener);
        listener = -1;
        return 0;
    }
    atomic_store(&stop_reason, 0);
    atomic_store(&worker_failed, 0);
    for (int i = 0; i < CLIENTS; i++)
        clients[i].fd = -1;
    atomic_store(&stop_flag, 0);
    int trc = kz_thread_start(&worker, dlna_worker, NULL, KZ_THREAD_STACK, 0);
    JB_EVT("thread", "rc=%d", trc);
    if (trc != 0) {
        close_fd(listener);
        listener = -1;
        close_fd(ssdp_fd);
        ssdp_fd = -1;
        return 0;
    }

    kz_log("[dlna] session=%u stage=%d port=%u", session, JB_STAGE, (unsigned)chosen_port);
    return 1;
}
static void dlna_bring_down(int reason) {
    kz_log("[dlna] shutdown entry session=%u reason=%d", session, reason);
    JB_EVT("stop_request", "reason=%d", reason);
    atomic_store(&stop_reason, reason);
    atomic_store(&stop_flag, 1);
    int joined = pthread_join(worker, NULL);
    JB_EVT("joined", "rc=%d", joined);
    (void)joined;
    jb_service_id(0);
    pthread_mutex_lock(&meta_lock);
    current = (Song){.version = current.version + 1};
    pthread_mutex_unlock(&meta_lock);
}
int dlna_enabled(void) {
    if (enabled_cache < 0) {
        FILE *f = fopen(DLNA_FLAG, "rb");
        enabled_cache = f != NULL;
        if (f)
            fclose(f);
    }
    return enabled_cache && !atomic_load(&worker_failed);
}

void dlna_set_enabled(int on) {
    on = !!on;
    JB_EVT("toggle", "on=%d", on);
    if (on) {
        FILE *f = fopen(DLNA_FLAG, "wb");
        int result = f ? fclose(f) : -1;
        JB_EVT("flag_write", "on=1 rc=%d", result);
        (void)result;
    } else {
        int result = remove(DLNA_FLAG);
        JB_EVT("flag_write", "on=0 rc=%d", result);
        (void)result;
    }
    enabled_cache = on;
    int was = atomic_load(&running);
    if (was && atomic_load(&worker_failed)) {
        dlna_bring_down(1);
        atomic_store(&running, 0);
        was = 0;
    }
    if (on && !was) {
        kz_log("[dlna] eingeschaltet, versuche zu starten");
        int ok = dlna_bring_up();
        JB_EVT("start_result", "ok=%d", ok);
        if (!ok)
            kz_log("[dlna] Start fehlgeschlagen (siehe Zeilen oben), Hintergrund bleibt aus");
        atomic_store(&running, ok);
        if (!ok)
            enabled_cache = 0;
    } else if (!on && was) {
        kz_log("[dlna] ausgeschaltet");
        dlna_bring_down(1);
        atomic_store(&running, 0);
    }
}

void dlna_now_playing(const char *title, const char *artist, const char *url) {
    if (!title || strlen(title) >= sizeof(current.title))
        title = "JuiceBox";
    if (!artist || strlen(artist) >= sizeof(current.artist))
        artist = "";
    static const char prefix[] = "https://juicewrldapi.com/juicewrld/files/download/?path=";
    if (!url || strlen(url) >= sizeof(current.url) ||
        (strcmp(url, "https://juicewrldapi.com/juicewrld/radio/stream.mp3") &&
         (strncmp(url, prefix, sizeof(prefix) - 1) || !url[sizeof(prefix) - 1] ||
          strpbrk(url + sizeof(prefix) - 1, "&?#\r\n"))))
        url = "";
    pthread_mutex_lock(&meta_lock);
    if (strcmp(current.title, title) || strcmp(current.artist, artist) || strcmp(current.url, url)) {
        snprintf(current.title, sizeof(current.title), "%s", title);
        snprintf(current.artist, sizeof(current.artist), "%s", artist);
        snprintf(current.url, sizeof(current.url), "%s", url);
        current.version++;
    }
    pthread_mutex_unlock(&meta_lock);
}
void dlna_shutdown(void) {
    if (atomic_load(&running)) {
        dlna_bring_down(2);
        atomic_store(&running, 0);
    }
}
