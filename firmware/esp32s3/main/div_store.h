/**
 * @file div_store.h
 * @brief On-flash storage for toolkit data (SPIFFS on the `storage` partition).
 *
 * The board has no SD slot, so captures, portal pages and payload lists live
 * in a 4 MB SPIFFS partition mounted at /spiffs.
 */
#ifndef DIV_STORE_H
#define DIV_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_STORE_ROOT "/spiffs"

/** Mount the partition (idempotent). Returns false when formatting failed. */
bool div_store_init(void);

/** 后台挂载：首次挂载如果分区没格式化过，会触发整片格式化（约 30 秒）。
 *  放在后台任务里做，界面就不会卡住。进入工具箱时调用一次即可。 */
void div_store_init_async(void);

bool div_store_mounted(void);

/** 批量写：一次 open，多次 put，最后一次 close。
 *  比逐条 div_store_write 快得多（后者每写一次都开关文件）。 */
void *div_store_open(const char *path, const char *mode);
bool div_store_put(void *fh, const void *data, size_t len);
void div_store_close(void *fh);

size_t div_store_total(void);
size_t div_store_free(void);

/** Open/append helper: creates parent-less paths only, e.g. "/spiffs/a.pcap". */
bool div_store_write(const char *path, const void *data, size_t len, bool append);

/** Count files in a directory ("" or "/"). */
int div_store_count(const char *dir);

#ifdef __cplusplus
}
#endif

#endif /* DIV_STORE_H */
