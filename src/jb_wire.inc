/* Shared by the console worker and the host regression suite. */
#include "jb_config.inc"
#include "jb_scpd.inc"
#include <time.h>
#include <stdarg.h>
#ifndef _WIN32
#include <strings.h>
#endif
typedef struct {
    unsigned id, chunks, writes, reads_again, sends_again;
    uint64_t opened;
    int last_rx, last_tx;
    int fd, received, sent, size;
    uint64_t deadline, hard;
    char request[JB_MAX_REQ + 1], reply[JB_MAX_REPLY];
} Client;
typedef struct {
    char title[256], artist[128], url[2048];
    unsigned version;
} Song;
static char device_uuid[48], udn[56], base_url[80], location_url[320], description_xml[3072];
static const char *targets[] = {"upnp:rootdevice", udn, "urn:schemas-upnp-org:device:MediaServer:1",
                                JB_CD, JB_CM};
enum { NT_COUNT = sizeof(targets) / sizeof(*targets), ALL_TARGETS = (1 << NT_COUNT) - 1 };
static int fmt(char *dst, size_t cap, const char *pattern, ...) {
    va_list ap;
    va_start(ap, pattern);
    int n = vsnprintf(dst, cap, pattern, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap) {
        if (cap)
            dst[0] = 0;
        return 0;
    }
    return n;
}
#define FMT(a, ...) fmt(a, sizeof(a), __VA_ARGS__)
static int valid_origin(const char *s) {
    if (strncmp(s, "https://", 8))
        return 0;
    s += 8;
    size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.");
    return n > 0 && n <= 180 && s[0] != '.' && s[n - 1] != '.' && !strstr(s, "..") &&
           !strcmp(s + n, "/jb-test");
}
static int describe(void) {
    if (!FMT(udn, "uuid:%s", device_uuid))
        return 0;
    if (JB_STAGE >= 2 && !valid_origin(JB_BASE))
        return 0;
    if (JB_STAGE == 4) {
        if (!FMT(location_url, "%s/device/%s.xml", JB_BASE, device_uuid))
            return 0;
    } else if (!FMT(location_url, "%s/description.xml", base_url))
        return 0;
    const char *sc = JB_STAGE == 1 ? base_url : JB_STAGE >= 3 ? JB_BASE : "";
    const char *ctl = JB_STAGE == 1 ? base_url : JB_STAGE >= 2 ? JB_BASE : "";
    return FMT(
        description_xml,
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<root "
        "xmlns=\"urn:schemas-upnp-org:device-1-0\"><specVersion><major>1</major><minor>0</minor></"
        "specVersion>"
        "<device><deviceType>%s</deviceType><friendlyName>JuiceBox</"
        "friendlyName><manufacturer>KazuMusic</manufacturer>"
        "<modelName>JuiceBox</modelName><modelNumber>7</modelNumber><UDN>%s</UDN><serviceList>"
        "<service><serviceType>" JB_CD
        "</serviceType><serviceId>urn:upnp-org:serviceId:ContentDirectory</serviceId>"
        "<SCPDURL>%s/cd_scpd.xml</SCPDURL><controlURL>%s/cd_control</controlURL><eventSubURL/></service>"
        "<service><serviceType>" JB_CM
        "</serviceType><serviceId>urn:upnp-org:serviceId:ConnectionManager</serviceId>"
        "<SCPDURL>%s/cm_scpd.xml</SCPDURL><controlURL>%s/cm_control</controlURL><eventSubURL/></service>"
        "</serviceList></device></root>",
        targets[2], udn, sc, ctl, sc, ctl);
}
/* Input must have a complete CRLF-terminated header block. Return -1 on duplicates. */
static int header(const char *msg, const char *key, char *dst, size_t cap) {
    const char *p = strstr(msg, "\r\n");
    size_t k = strlen(key);
    int found = 0;
    if (!p || !cap)
        return -1;
    dst[0] = 0;
    for (p += 2; *p; p += 2) {
        const char *q = strstr(p, "\r\n");
        if (!q)
            return -1;
        if (q == p)
            return found;
        const char *colon = memchr(p, ':', (size_t)(q - p));
        if (!colon || colon == p)
            return -1;
        for (const char *a = p; a < colon; a++)
            if ((unsigned char)*a <= 32 || *a == 127)
                return -1;
        if ((size_t)(colon - p) == k && !strncasecmp(p, key, k)) {
            if (found)
                return -1;
            const char *v = colon + 1, *e = q;
            while (v < e && (*v == ' ' || *v == '\t'))
                v++;
            while (e > v && (e[-1] == ' ' || e[-1] == '\t'))
                e--;
            if ((size_t)(e - v) >= cap)
                return -1;
            memcpy(dst, v, e - v);
            dst[e - v] = 0;
            found = 1;
        }
        p = q;
    }
    return -1;
}
static int number(const char *s, unsigned max, unsigned *out) {
    if (!*s)
        return 0;
    uint64_t v = 0;
    while (*s) {
        if (*s < '0' || *s > '9')
            return 0;
        v = v * 10 + (*s++ - '0');
        if (v > max)
            return 0;
    }
    *out = (unsigned)v;
    return 1;
}
static int search_detail(const char *msg, unsigned *mx, unsigned *why) {
    char st[180], man[64], delay[16], host[96];
    *why = 0;
    if (strncmp(msg, "M-SEARCH * HTTP/1.1\r\n", sizeof("M-SEARCH * HTTP/1.1\r\n") - 1)) {
        *why = 1;
        return 0;
    }
    if (header(msg, "ST", st, sizeof(st)) != 1) {
        *why = 2;
        return 0;
    }
    if (header(msg, "MAN", man, sizeof(man)) != 1 || strcasecmp(man, "\"ssdp:discover\"")) {
        *why = 3;
        return 0;
    }
    if (header(msg, "HOST", host, sizeof(host)) != 1) {
        *why = 4;
        return 0;
    }
    char self[80];
    if (!FMT(self, "%s", base_url + 7))
        return 0;
    char *port = strchr(self, ':');
    if (port)
        *port = 0;
    char unicast[90];
    FMT(unicast, "%s:1900", self);
    if (!strcmp(host, JB_GROUP)) {
        unsigned v;
        if (header(msg, "MX", delay, sizeof(delay)) != 1 || !number(delay, 0xffffffffU, &v) || !v) {
            *why = 5;
            return 0;
        }
        *mx = v > 5 ? 5 : v;
    } else if (!strcmp(host, unicast))
        *mx = 0;
    else {
        *why = 6;
        return 0;
    }
    if (!strcasecmp(st, "ssdp:all"))
        return ALL_TARGETS;
    for (int i = 0; i < NT_COUNT; i++)
        if (!strcasecmp(st, targets[i]))
            return 1 << i;
    *why = 7;
    return 0;
}
static inline int search(const char *msg, unsigned *mx) {
    unsigned why = 0;
    return search_detail(msg, mx, &why);
}
static void date_line(char *date, size_t cap) {
    static const char *const day[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const month[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t t = time(NULL);
    struct tm v;
    date[0] = 0;
    if (gmtime_r(&t, &v))
        fmt(date, cap, "DATE: %s, %02d %s %04d %02d:%02d:%02d GMT\r\n", day[v.tm_wday], v.tm_mday,
            month[v.tm_mon], v.tm_year + 1900, v.tm_hour, v.tm_min, v.tm_sec);
}
enum { ALIVE, BYE, ANSWER };
static int packet(char *out, size_t cap, int kind, int index) {
    if (index < 0 || index >= NT_COUNT)
        return 0;
    const char *st = targets[index];
    char usn[200], date[64];
    if (!FMT(usn, "%s%s%s", udn, index == 1 ? "" : "::", index == 1 ? "" : st))
        return 0;
    if (kind == BYE)
        return fmt(out, cap,
                   "NOTIFY * HTTP/1.1\r\nHOST: " JB_GROUP
                   "\r\nNT: %s\r\nNTS: ssdp:byebye\r\nUSN: %s\r\n\r\n",
                   st, usn);
    if (kind == ALIVE)
        return fmt(out, cap,
                   "NOTIFY * HTTP/1.1\r\nHOST: " JB_GROUP
                   "\r\nCACHE-CONTROL: max-age=1800\r\nLOCATION: %s\r\nNT: %s\r\nNTS: "
                   "ssdp:alive\r\nSERVER: " JB_SERVER "\r\nUSN: %s\r\n\r\n",
                   location_url, st, usn);
    date_line(date, sizeof(date));
    return fmt(
        out, cap,
        "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\n%sEXT:\r\nLOCATION: %s\r\nSERVER: " JB_SERVER
        "\r\nST: %s\r\nUSN: %s\r\n\r\n",
        date, location_url, st, usn);
}
/* 0 incomplete, 1 complete, otherwise HTTP error. One request per connection. */
static int frame_error(Client *c, int status, int cause) {
    (void)c;
    (void)cause;
    JB_DETAIL("frame_error", "id=%u status=%d cause=%d", c->id, status, cause);
    return status;
}
static int framing(Client *c) {
    char *s = c->request;
    char value[40];
    unsigned n = 0;
    if (memchr(s, 0, c->received))
        return frame_error(c, 400, 1);
    const char *sep = strstr(s, "\r\n\r\n");
    if (!sep)
        return c->received >= JB_MAX_REQ ? frame_error(c, 431, 2) : 0;
    size_t off = (size_t)(sep + 4 - s);
    if (header(s, "Transfer-Encoding", value, sizeof(value)) != 0)
        return frame_error(c, 400, 3);
    int seen = header(s, "Content-Length", value, sizeof(value));
    if (seen < 0 || (seen && !number(value, 0xffffffffU, &n)))
        return frame_error(c, 400, 4);
    if (!strncmp(s, "POST ", 5) && !n)
        return frame_error(c, 400, 5);
    if (n > JB_MAX_REQ - off)
        return frame_error(c, 413, 6);
    if ((size_t)c->received < off + n)
        return 0;
    s[off + n] = 0;
    return 1;
}
static int escape_xml(const char *s, char *dst, size_t cap) {
    size_t n = 0;
    for (; *s; s++) {
        const char *e = *s == '&'   ? "&amp;"
                        : *s == '<' ? "&lt;"
                        : *s == '>' ? "&gt;"
                        : *s == '"' ? "&quot;"
                                    : NULL;
        size_t k = e ? strlen(e) : 1;
        if (n + k >= cap)
            return 0;
        if (e)
            memcpy(dst + n, e, k);
        else
            dst[n] = (unsigned char)*s < 32 ? ' ' : *s;
        n += k;
    }
    dst[n] = 0;
    return 1;
}
static void reply(Client *c, int status, const char *body, int head, int soap) {
    const char *reason = status == 200   ? "OK"
                         : status == 404 ? "Not Found"
                         : status == 413 ? "Payload Too Large"
                         : status == 431 ? "Request Header Fields Too Large"
                         : status == 500 ? "Internal Server Error"
                         : status == 412 ? "Precondition Failed"
                                         : "Bad Request";
    char date[64];
    date_line(date, sizeof(date));
    c->size = FMT(c->reply,
                  "HTTP/1.1 %d %s\r\n%sSERVER: " JB_SERVER
                  "\r\n%sContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: "
                  "%zu\r\nConnection: close\r\n\r\n%s",
                  status, reason, date, soap ? "EXT:\r\n" : "", strlen(body), head ? "" : body);
    if (!c->size)
        c->size =
            FMT(c->reply,
                "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}
#define ENV                                                                                             \
    "<?xml version=\"1.0\" encoding=\"utf-8\"?><s:Envelope "                                            \
    "xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "                                            \
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
#define END_ENV "</s:Body></s:Envelope>"
static void fault(Client *c, int code, const char *reason) {
    JB_DETAIL("fault", "id=%u code=%d", c->id, code);
    char body[1024];
    FMT(body,
        ENV
        "<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError "
        "xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>%d</errorCode><errorDescription>%s</"
        "errorDescription></UPnPError></detail></s:Fault>" END_ENV,
        code, reason);
    reply(c, 500, body, 0, 1);
}
