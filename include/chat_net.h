#pragma once
#include <stddef.h>
#include <string.h>

#define CHAT_READ "/messages?after=0&latest=1"
#define CHAT_NAME_CHARS "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-"

/* Only canonical decimal RFC1918 literals for cleartext. Never resolve a LAN name. */
static inline int chat_origin(const char *s)
{
    int tls = !strncmp(s,"https://",8);
    if (!tls && strncmp(s,"http://",7)) return 0;
    const char *p = s + 7 + tls;
    if (tls) {
        do {
            size_t n = strspn(p,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
            if (!n || n > 63 || *p == '-' || p[n-1] == '-') return 0;
            p += n;
            if (*p != '.') break;
            p++;
        } while (1);
    } else {
        unsigned ip[4] = {0};
        for (int i=0; i<4; i++) {
            size_t n = strspn(p,"0123456789");
            if (!n || n>3 || (n>1 && *p=='0')) return 0;
            while (n--) ip[i] = ip[i]*10 + (*p++-'0');
            if (ip[i]>255 || (i<3 && *p++!='.')) return 0;
        }
        if (ip[0]!=10 && !(ip[0]==172 && ip[1]>=16 && ip[1]<=31) &&
            !(ip[0]==192 && ip[1]==168)) return 0;
    }
    if (!*p) return 1;
    if (*p++!=':') return 0;
    unsigned port = 0;
    while (*p>='0' && *p<='9') {
        port = port*10 + (*p++-'0');
        if (port>65535) return 0;
    }
    return port && !*p;
}

static inline int chat_target(const char *origin, const char *url, int post)
{
    size_t n = strlen(origin);
    if (!chat_origin(origin) || strncmp(origin,url,n)) return 0;
    const char *path = url+n;
    return post ? !strcmp(path,"/register") || !strcmp(path,"/send") || !strcmp(path,"/report") ||
                  !strcmp(path,"/songreport") || !strcmp(path,"/bugreport") || !strcmp(path,"/cup/start") || !strcmp(path,"/cup/answer") ||
                  !strcmp(path,"/cards") || !strcmp(path,"/cards/open") || !strcmp(path,"/cards/craft") ||
                  !strcmp(path,"/cards/favorite")
                : !strcmp(path,CHAT_READ) || !strcmp(path,"/blocked") || !strcmp(path,"/access") ||
                  !strcmp(path,"/cup");
}

/* Chat, Turnier und Sammlung brechen nur ihre eigene Anfrage ab. */
enum { NET_CHAT, NET_CUP, NET_CARDS, NET_SLOTS };
void net_chat_prepare(int slot);
void net_chat_cancel(int slot);
int net_chat(const char *origin, const char *path, const char *token, const char *body,
             char *out, size_t cap);
