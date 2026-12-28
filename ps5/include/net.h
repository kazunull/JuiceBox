#ifndef KAZU_NET_H
#define KAZU_NET_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/*
 * Duenner HTTP(S)-Client ueber sceHttp.
 * - folgt Redirects (sceHttp-Autoredirect + manueller Fallback ueber "Location")
 * - Range-Requests ("Range: bytes=N-")
 * - thread-sicher, solange jeder Thread seinen eigenen NetStream nutzt
 */

typedef struct {
    int      tpl;
    int      conn;
    int      req;
    int      status;          /* HTTP-Statuscode */
    int64_t  content_length;  /* Laenge dieses Bodys, -1 = unbekannt (chunked) */
    int64_t  total_length;    /* Gesamtgroesse der Datei (aus Content-Range), -1 = unbekannt */
    int64_t  range_start;     /* tatsaechlicher Start-Offset (0, falls Server Range ignoriert) */
} NetStream;

int  net_init(void);
void net_term(void);

/* Oeffnet eine GET-Verbindung. range_start > 0 sendet "Range: bytes=<range_start>-".
 * Rueckgabe 0 bei 200/206, sonst <0. */
int  net_open(NetStream *s, const char *url, int64_t range_start);

/* >0 = gelesene Bytes, 0 = Ende, <0 = Fehler */
int  net_read(NetStream *s, void *buf, uint32_t size);

void net_close(NetStream *s);

/* Bricht einen laufenden blockierenden net_read() aus einem anderen Thread ab. */
void net_abort(int req_id);

/* Kompletter Body in einen malloc-Puffer (NUL-terminiert). max_bytes = 0: unbegrenzt. */
int  net_get(const char *url, char **out, size_t *out_len, size_t max_bytes);
int  net_request_json(const char *url, const char *body, char **out, size_t max_bytes);

/* Body in eine Datei schreiben (atomar ueber <dest>.part). */
int  net_download_file(const char *url, const char *dest);
int  net_download_response(const char *url, const char *body, const char *dest);

/* Prozent-Kodierung eines Query-Parameters ('/' bleibt erhalten). */
void net_url_encode(const char *in, char *out, size_t out_size);

#endif
