/* Test8 telemetry. Never pass network strings or user metadata as a format argument.
 * Only the main thread and DLNA worker write lines. Audio updates relaxed counters. */
#ifndef JUICEBOX_TRACE_INC
#define JUICEBOX_TRACE_INC
#include <stdatomic.h>
#include <stdint.h>
#include <time.h>
#ifndef JB_TRACE_LEVEL
#define JB_TRACE_LEVEL 2
#endif
#if JB_TRACE_LEVEL < 0 || JB_TRACE_LEVEL > 2
#error Invalid JB_TRACE_LEVEL
#endif
enum {
    JB_FRAMES,
    JB_ROUTE,
    JB_PORT_RC,
    JB_ROUTE_COUNT,
    JB_AUDIO_FAIL,
    JB_OUTPUT_RC,
    JB_REOPEN,
    JB_BYTES_IN,
    JB_RETRIES,
    JB_BUFFER,
    JB_REFILL,
    JB_LAST_WAIT,
    JB_LAST_READ,
    JB_LAST_GAP,
    JB_OPEN_COUNT,
    JB_OPEN_RC,
    JB_HTTP,
    JB_READ_ERR,
    JB_METRIC_COUNT
};
#if JB_TRACE_LEVEL > 0 && !defined(KZ_BGM_MODULE)
extern atomic_uint jb_metric[JB_METRIC_COUNT];
#define JB_SET(i, v) atomic_store_explicit(&jb_metric[i], (unsigned)(v), memory_order_relaxed)
#define JB_ADD(i, v)                                                                                    \
    ((void)atomic_fetch_add_explicit(&jb_metric[i], (unsigned)(v), memory_order_relaxed))
#define JB_VAL(i) atomic_load_explicit(&jb_metric[i], memory_order_relaxed)
void jb_trace_start(void);
void jb_trace_event(int detail, const char *event, const char *format, ...)
    __attribute__((format(printf, 3, 4)));
#define JB_EVT(...) jb_trace_event(0, __VA_ARGS__)
#define JB_DETAIL(...) jb_trace_event(1, __VA_ARGS__)
#ifdef JB_TRACE_DEFINE
#include <stdarg.h>
atomic_uint jb_metric[JB_METRIC_COUNT];
static atomic_uint jb_run_id, jb_service, jb_sequence, jb_skipped;
static unsigned jb_budget;
static uint64_t jb_window;
void jb_trace_event(int detail, const char *event, const char *format, ...) {
    if (detail && JB_TRACE_LEVEL < 2)
        return;
    uint64_t now = sceKernelGetProcessTime();
    /* Detail events are only issued by the worker. Never throttle lifecycle/summary. */
    if (detail) {
        if (now < jb_window || now - jb_window >= 1000000) {
            jb_window = now;
            jb_budget = 0;
        }
        if (jb_budget >= 20) {
            atomic_fetch_add(&jb_skipped, 1);
            return;
        }
        jb_budget++;
    }
    char data[320];
    va_list ap;
    va_start(ap, format);
    int len = vsnprintf(data, sizeof(data), format, ap);
    va_end(ap);
    if (len < 0 || (size_t)len >= sizeof(data)) {
        atomic_fetch_add(&jb_skipped, 1);
        return;
    }
    kz_log("[jb8] run=%u svc=%u seq=%u ms=%llu event=%s %s", atomic_load(&jb_run_id),
           atomic_load(&jb_service), atomic_fetch_add(&jb_sequence, 1) + 1,
           (unsigned long long)(now / 1000), event, data);
}
void jb_trace_start(void) {
    unsigned id = (unsigned)time(NULL) ^ ((unsigned)sceKernelGetProcessTime() * 2654435761u);
    atomic_store(&jb_run_id, id ? id : 1);
    JB_EVT("app_start", "level=%d", JB_TRACE_LEVEL);
}
static void jb_service_id(unsigned id) { atomic_store(&jb_service, id); }
static unsigned jb_suppressed(void) { return atomic_exchange(&jb_skipped, 0); }
#endif
#else
#define JB_SET(i, v) ((void)0)
#define JB_ADD(i, v) ((void)0)
#define JB_VAL(i) 0u
#define jb_trace_start() ((void)0)
#define JB_EVT(...) ((void)0)
#define JB_DETAIL(...) ((void)0)
#define jb_service_id(x) ((void)0)
#define jb_suppressed() 0u
#endif
#endif
