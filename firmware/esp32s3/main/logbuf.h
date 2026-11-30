/**
 * @file logbuf.h
 * @brief In-RAM ring buffer for ESP_LOG output, viewable on screen.
 */
#ifndef LOGBUF_H
#define LOGBUF_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LOGBUF_LINES 64
#define LOGBUF_LINE_LEN 88

/** Hook esp_log_set_vprintf() and start collecting. Call once at boot. */
void logbuf_init(void);

/** Number of stored lines (0..LOGBUF_LINES). */
int logbuf_count(void);

/** Line index 0 = newest. Returns "" when out of range. */
const char *logbuf_line(int idx);

/** Drop everything. */
void logbuf_clear(void);

#ifdef __cplusplus
}
#endif

#endif /* LOGBUF_H */
