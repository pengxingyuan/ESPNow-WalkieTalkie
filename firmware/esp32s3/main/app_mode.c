/**
 * @file app_mode.c
 * @brief Mode state machine + exclusive RF ownership arbitration.
 */
#include "app_mode.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"

#include "app_ui.h"
#include "assist.h"
#include "ble_hid.h"
#include "ble_link.h"
#include "console_ui.h"
#include "ble_time.h"
#include "div_atk.h"
#include "div_ble.h"
#include "esp_heap_caps.h"
#include "launcher.h"
#include "net_link.h"
#include "rf_monitor.h"
#include "toolbox.h"
#include "voice.h"

static const char *TAG = "APP_MODE";

#define NVS_NS  "boot"
#define NVS_KEY "mode"

static app_mode_t s_mode = APP_MODE_BOOT;

/* ───────────────────────── NVS ───────────────────────── */

static void mode_save(app_mode_t mode)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint8_t v = (uint8_t)mode;
    nvs_set_u8(h, NVS_KEY, v);
    nvs_commit(h);
    nvs_close(h);
}

static app_mode_t mode_load(void)
{
    nvs_handle_t h;
    uint8_t v = APP_MODE_WALKIE;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, NVS_KEY, &v) != ESP_OK) {
            v = APP_MODE_WALKIE;
        }
        nvs_close(h);
    }
    if (v != APP_MODE_WALKIE && v != APP_MODE_TOOLKIT && v != APP_MODE_ASSIST) {
        v = APP_MODE_WALKIE;
    }
    return (app_mode_t)v;
}

/* ───────────────────────── arbitration ───────────────────────── */

static void release_radio(void)
{
    /* Voice first: it is the only owner that can be mid-stream. */
    voice_ptt_stop();

    /* Any transmitter from the toolkit: stop before deinit. */
    div_atk_stop_all();
    div_atk_deinit();

    /* Passive monitor also drives the promiscuous callback. */
    rf_monitor_set_monitor(false);

    if (net_link_is_running()) {
        net_link_stop();
    }

    /* 离开远程台：先把语音通道切回 ESP-NOW，再放掉 BLE。
     * 否则对讲机 PTT 还在往 BLE 发，别的手台收不到，Wi-Fi 也抢不到内部 RAM。 */
    if (s_mode == APP_MODE_ASSIST) {
        assist_exit();
        ble_link_stop();
        ESP_LOGW(TAG, "assist exit (voice->ESP-NOW, BLE released)");
    }
}

bool app_mode_toolkit_radio(bool need_ble)
{
    if (need_ble) {
        if (ble_time_is_up()) {
            return true;
        }
        /* 先把所有 Wi-Fi 侧的使用者停干净，再整块放掉驱动。 */
        div_atk_stop_all();
        div_atk_deinit();
        rf_monitor_set_monitor(false);
        net_link_radio_release();

        bool ok = ble_time_start();
        ESP_LOGW(TAG, "toolkit radio -> BLE (%s, internal free=%u B)",
                 ok ? "ok" : "FAILED",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        return ok;
    }

    /* 切回 Wi-Fi 侧 */
    if (ble_time_is_up()) {
        /* 先让 HID 把自己的状态复位（s_svcs_registered / started），
         * 否则 host 拆掉重建之后它还以为服务已注册，第二次进来就是个死键盘。 */
        ble_hid_stop();
        div_ble_stop_all();
        ble_time_stop();
    }
    bool ok = net_link_radio_prepare();
    ESP_LOGW(TAG, "toolkit radio -> WiFi (%s, internal free=%u B)",
             ok ? "ok" : "FAILED",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return ok;
}

void app_mode_init(void)
{
    app_mode_t last = mode_load();
    s_mode = APP_MODE_BOOT;
    ESP_LOGI(TAG, "last mode was %d", (int)last);
}

app_mode_t app_mode_get(void)
{
    return s_mode;
}

app_mode_t app_mode_saved(void)
{
    return mode_load();
}

bool app_mode_enter(app_mode_t mode)
{
    if (mode == s_mode && (mode == APP_MODE_WALKIE || mode == APP_MODE_TOOLKIT)) {
        return true;
    }

    switch (mode) {
    case APP_MODE_WALKIE:
        release_radio();
        net_link_start();
        s_mode = APP_MODE_WALKIE;
        mode_save(s_mode);
        ui_app_show_main();
        ESP_LOGI(TAG, "mode: WALKIE (channel 6, ESP-NOW up)");
        return true;

    case APP_MODE_TOOLKIT:
        release_radio();
        s_mode = APP_MODE_TOOLKIT;
        mode_save(s_mode);
        /* Toolbox widgets are built on first use: zero cost in walkie mode. */
        toolbox_build_once(launcher_screen());
        toolbox_open();
        ESP_LOGI(TAG, "mode: TOOLKIT (radio released by link)");
        return true;

    case APP_MODE_ASSIST:
        release_radio();
        /* BLE 与 Wi-Fi 抢内部 RAM，进远程台必须先整块放掉 Wi-Fi 驱动。 */
        net_link_radio_release();
        if (!ble_link_start()) {
            ESP_LOGE(TAG, "mode: ASSIST failed (BLE unavailable), back to walkie");
            net_link_radio_prepare();
            net_link_start();
            s_mode = APP_MODE_WALKIE;
            ui_app_show_main();
            return false;
        }
        assist_enter();
        s_mode = APP_MODE_ASSIST;
        mode_save(s_mode);
        console_ui_show();
        ESP_LOGI(TAG, "mode: ASSIST (BLE advertising, Wi-Fi released)");
        return true;

    case APP_MODE_LAUNCHER:
        app_mode_switch_to_launcher();
        return true;

    default:
        return false;
    }
}

void app_mode_switch_to_launcher(void)
{
    release_radio();
    s_mode = APP_MODE_LAUNCHER;
    launcher_show();
    ESP_LOGI(TAG, "mode: LAUNCHER");
}

void app_mode_process(void)
{
    /* Nothing periodic yet; the launcher countdown is driven by its lv_timer. */
}
