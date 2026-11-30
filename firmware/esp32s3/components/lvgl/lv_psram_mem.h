/**
 * @file lv_psram_mem.h
 * @brief LVGL 8.4 的自定义内存分配器：把 LVGL 对象池放进 PSRAM。
 *
 * 为什么必须这样做：
 *   ESP32-S3 内部 DRAM 只有 ~92 KB，而默认 LVGL 内存池是 64 KB 静态数组
 *   （.bss），一开机就吃掉内部 RAM 的三分之二。剩下的空间要同时容纳
 *   I2S 音频 DMA（~30 KB）、WiFi 驱动（~50 KB）、BLE 控制器（~40 KB），
 *   三者根本不可能共存 —— 这就是"语音发不出去"和"BLE 起不来"的根因。
 *
 *   本板有 8 MB octal PSRAM，LVGL 全部放进去绰绰有余，内部 RAM 也就
 *   彻底解放了。UI 用 PSRAM 只是稍慢一点点，240x320 完全感觉不到。
 *
 * 用法：sdkconfig 里设置
 *   CONFIG_LV_MEM_CUSTOM=y
 *   CONFIG_LV_MEM_CUSTOM_INCLUDE="lv_psram_mem.h"
 *   CONFIG_LV_MEM_CUSTOM_ALLOC="lv_psram_malloc"
 *   CONFIG_LV_MEM_CUSTOM_FREE="lv_psram_free"
 *   CONFIG_LV_MEM_CUSTOM_REALLOC="lv_psram_realloc"
 */
#ifndef LV_PSRAM_MEM_H
#define LV_PSRAM_MEM_H

#include <stddef.h>
#include <stdlib.h>

#include "esp_heap_caps.h"

/* 优先 PSRAM；万一 PSRAM 不可用（例如配置错误）再退回内部 RAM，
 * 保证 LVGL 一定能起来，不会因为没内存直接挂掉。 */
static inline void *lv_psram_malloc(size_t size)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return p;
}

static inline void lv_psram_free(void *ptr)
{
    heap_caps_free(ptr);
}

static inline void *lv_psram_realloc(void *ptr, size_t size)
{
    if (ptr == NULL) {
        return lv_psram_malloc(size);
    }
    /* newlib 的 realloc 会按指针所属区域重新分配，PSRAM / 内部 RAM 都能处理 */
    return realloc(ptr, size);
}

/* LVGL 在 lv_mem.c 中先 include 本头文件，之后才使用这三个宏，因此这里
 * 覆盖 lv_conf_internal.h 给出的默认值（malloc/free/realloc）是生效的。
 *
 * 注意：不能通过 Kconfig 的 string 选项来指定函数名 —— Kconfig 生成的
 * sdkconfig.h 里是带引号的字符串字面量，LVGL 调用位置写的是
 * `LV_MEM_CUSTOM_ALLOC(size)`，会展开成 `"lv_psram_malloc"(size)`，
 * 报 "called object is not a function"。 */
#undef LV_MEM_CUSTOM_ALLOC
#undef LV_MEM_CUSTOM_FREE
#undef LV_MEM_CUSTOM_REALLOC

#define LV_MEM_CUSTOM_ALLOC    lv_psram_malloc
#define LV_MEM_CUSTOM_FREE     lv_psram_free
#define LV_MEM_CUSTOM_REALLOC  lv_psram_realloc

#endif /* LV_PSRAM_MEM_H */
