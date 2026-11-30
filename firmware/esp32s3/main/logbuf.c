/**
 * @file logbuf.c
 * @brief Captures ESP_LOG output into a ring so the device can show its own
 *        log without a serial cable.
 *
 * The ring lives in PSRAM: internal DRAM is the scarce resource here (Wi-Fi,
 * ESP-NOW, BLE and the LVGL pool all compete for it). Falls back to internal
 * RAM only if PSRAM is unavailable.
 */
#include "logbuf.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static char *s_ring;                     /* LOGBUF_LINES * LOGBUF_LINE_LEN */
static char s_fallback[16][LOGBUF_LINE_LEN];
static bool s_have_ring;

static volatile int s_head;   /* next slot to write */
static volatile int s_count;  /* number of valid lines */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_prev_vprintf;
static bool s_inited;

static inline char *slot(int idx)
{
    if (s_have_ring) {
        return s_ring + (size_t)idx * LOGBUF_LINE_LEN;
    }
    return s_fallback[idx % 16];
}

static inline int capacity(void)
{
    return s_have_ring ? LOGBUF_LINES : 16;
}

static void push_line(const char *text)
{
    if (text == NULL || text[0] == '\0') return;

    portENTER_CRITICAL(&s_mux);
    int cap = capacity();
    char *dst = slot(s_head);
    strncpy(dst, text, LOGBUF_LINE_LEN - 1);
    dst[LOGBUF_LINE_LEN - 1] = '\0';
    s_head = (s_head + 1) % cap;
    if (s_count < cap) s_count++;
    portEXIT_CRITICAL(&s_mux);
}

static void feed(const char *buf)
{
    /* Split on newlines; long lines are truncated, not wrapped. */
    char tmp[LOGBUF_LINE_LEN];
    size_t n = strlen(buf);
    size_t start = 0;

    for (size_t i = 0; i <= n; i++) {
        if (i == n || buf[i] == '\n') {
            size_t len = i - start;
            if (len > 0) {
                if (len > LOGBUF_LINE_LEN - 1) len = LOGBUF_LINE_LEN - 1;
                memcpy(tmp, buf + start, len);
                tmp[len] = '\0';
                /* strip trailing CR */
                while (len > 0 && (tmp[len - 1] == '\r')) {
                    tmp[--len] = '\0';
                }
                push_line(tmp);
            }
            start = i + 1;
        }
    }
}

static int log_hook(const char *fmt, va_list args)
{
    /* Keep the stack footprint small: this runs in every logging task,
     * including the 3.5 KB main task during start-up. */
    char buf[LOGBUF_LINE_LEN + 32];

    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(buf, sizeof(buf), fmt, copy);
    va_end(copy);

    if (n > 0) {
        feed(buf);
    }

    if (s_prev_vprintf != NULL) {
        return s_prev_vprintf(fmt, args);
    }
    return n;
}

void logbuf_init(void)
{
    if (s_inited) return;
    s_inited = true;

    s_ring = (char *)heap_caps_malloc((size_t)LOGBUF_LINES * LOGBUF_LINE_LEN,
                                      MALLOC_CAP_SPIRAM);
    s_have_ring = (s_ring != NULL);
    if (s_have_ring) {
        memset(s_ring, 0, (size_t)LOGBUF_LINES * LOGBUF_LINE_LEN);
    } else {
        memset(s_fallback, 0, sizeof(s_fallback));
    }
    s_head = 0;
    s_count = 0;

    s_prev_vprintf = esp_log_set_vprintf(log_hook);
}

int logbuf_count(void)
{
    int c;
    portENTER_CRITICAL(&s_mux);
    c = s_count;
    portEXIT_CRITICAL(&s_mux);
    return c;
}

const char *logbuf_line(int idx)
{
    static char out[LOGBUF_LINE_LEN];
    int c;
    int head;

    portENTER_CRITICAL(&s_mux);
    c = s_count;
    head = s_head;
    if (idx >= 0 && idx < c) {
        int cap = capacity();
        int s = (head - 1 - idx + cap * 2) % cap;
        strncpy(out, slot(s), LOGBUF_LINE_LEN - 1);
        out[LOGBUF_LINE_LEN - 1] = '\0';
    } else {
        out[0] = '\0';
    }
    portEXIT_CRITICAL(&s_mux);
    return out;
}

void logbuf_clear(void)
{
    portENTER_CRITICAL(&s_mux);
    s_head = 0;
    s_count = 0;
    if (s_have_ring) {
        memset(s_ring, 0, (size_t)LOGBUF_LINES * LOGBUF_LINE_LEN);
    } else {
        memset(s_fallback, 0, sizeof(s_fallback));
    }
    portEXIT_CRITICAL(&s_mux);
}
