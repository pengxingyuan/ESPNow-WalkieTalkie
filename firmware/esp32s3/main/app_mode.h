/**
 * @file app_mode.h
 * @brief Top-level mode state machine: launcher / walkie-talkie / RF toolkit.
 *
 * The Wi-Fi radio is a single shared resource, so exactly one mode owns it at
 * a time. app_mode_enter() is the only place allowed to hand it over.
 */
#ifndef APP_MODE_H
#define APP_MODE_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_MODE_BOOT = 0,   /**< before the launcher is shown */
    APP_MODE_LAUNCHER,   /**< mode selection screen, radio released */
    APP_MODE_WALKIE,     /**< ESP-NOW voice/text, channel 6 */
    APP_MODE_TOOLKIT,    /**< ESP32-DIV toolkit, radio owned by div_* modules */
    APP_MODE_ASSIST,     /**< CAIBUDIAN remote console over BLE (Wi-Fi released) */
} app_mode_t;

/** Restore the last used mode from NVS (does not switch anything yet). */
void app_mode_init(void);

app_mode_t app_mode_get(void);

/** 上次保存的模式（重启后 launcher 超时用它，默认 WALKIE）。 */
app_mode_t app_mode_saved(void);

/** Switch mode. Stops the previous owner, starts the new one. */
bool app_mode_enter(app_mode_t mode);

/** Release the radio and show the launcher (also used at the end of boot). */
void app_mode_switch_to_launcher(void);

/** Call from the main loop: keeps mode-specific housekeeping running. */
void app_mode_process(void);

/** 工具箱内部在 Wi-Fi 与 BLE 之间切换射频所有权。
 *
 *  need_ble = true : 放掉 Wi-Fi 驱动（约 59 KB），启动 BLE。
 *  need_ble = false: 关掉 BLE 并归还内存，重新初始化 Wi-Fi 驱动。
 *
 *  ESP32-S3 的内部 RAM 装不下 Wi-Fi + BLE + 音频三者，所以工具箱里这两类
 *  攻击页面互斥使用射频。对讲机模式不受影响（始终只用 Wi-Fi）。
 *  返回 true 表示所需的一方已经就绪。 */
bool app_mode_toolkit_radio(bool need_ble);

#ifdef __cplusplus
}
#endif

#endif /* APP_MODE_H */
