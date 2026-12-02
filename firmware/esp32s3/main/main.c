/**
 * @file main.c
 * @brief 程序入口：双系统启动（启动动画 -> 模式选择 -> 对讲机 / 工具箱）。
 *
 * 初始化顺序很关键，这里按“谁对内存最挑剔谁先来”排：
 *   1. 日志环形缓冲、LVGL、显示/触摸
 *   2. 对讲机 UI 与启动器（一次性建好，之后只切屏不重建）
 *   3. 音频 + 语音引擎（需要内部 RAM 的连续 DMA 缓冲，必须早）
 *   4. Wi-Fi 驱动预留（缓冲区已配置为走 PSRAM，晚一点也能起来）
 *   5. 启动动画、电源、LED、时间同步、频谱
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "lvgl.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"

#include "app_ui.h"
#include "app_mode.h"
#include "assist.h"
#include "launcher.h"
#include "net_link.h"
#include "power.h"
#include "audio.h"
#include "voice.h"
#include "led.h"
#include "ble_time.h"
#include "rf_monitor.h"
#include "logbuf.h"
#include "boot_anim.h"

#include "driver/i2c.h"

/* 调试开关：1 = 进入对讲机模式后自动按一次 PTT（用于无人工介入验证语音）。
 * 正式固件必须为 0。 */
#ifndef VOICE_SELFTEST
#define VOICE_SELFTEST 0
#endif
/* 自动 PTT 前等待的时间，避开启动动画和用户操作。 */
#define SELFTEST_WAIT_MS 6000
#define SELFTEST_TALK_MS 3000

static const char *TAG = "MAIN";

/* 开机扫一遍 I2C，确认触摸与 ES8311 codec 都在总线上。 */
static void i2c_scan_bus(void)
{
    ESP_LOGI(TAG, "I2C scan on port 0...");
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        i2c_cmd_handle_t cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, true);
        i2c_master_stop(cmd);
        esp_err_t err = i2c_master_cmd_begin(I2C_NUM_0, cmd, pdMS_TO_TICKS(20));
        i2c_cmd_link_delete(cmd);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "I2C device found: 0x%02X", addr);
        }
    }
    ESP_LOGI(TAG, "I2C scan done");
}

/* 打印内部 RAM 与 PSRAM 余量，方便定位“谁把内存吃光了”。 */
static void log_heap(const char *stage)
{
    ESP_LOGI(TAG, "[heap] %-22s int free=%u largest=%u | psram free=%u",
             stage,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static void inc_lvgl_tick(void *arg)
{
    LV_UNUSED(arg);
    lv_tick_inc(10);
}

/* ---- UI 事件回调 ---- */

static void on_send_text(const char *text)
{
    ESP_LOGI(TAG, "UI send text: %s", text);
    net_link_send_text(text);
}

static void on_ptt_start(void)
{
    ESP_LOGI(TAG, "PTT start (TALK)");
    if (app_mode_get() == APP_MODE_ASSIST) {
        assist_ptt_start();
        return;
    }
    voice_ptt_start();
}

static void on_ptt_stop(void)
{
    ESP_LOGI(TAG, "PTT stop (release)");
    if (app_mode_get() == APP_MODE_ASSIST) {
        assist_ptt_stop();
        return;
    }
    voice_ptt_stop();
}

static void on_pair_request(const char *peer_name)
{
    ESP_LOGI(TAG, "Pair request: %s", peer_name ? peer_name : "?");
}

static void on_volume_set(int percent)
{
    audio_set_volume(percent);
    audio_play_beep(); /* 调音量时给个可听反馈 */
}

static void on_brightness_set(int percent)
{
    power_set_backlight(percent);
}

static void on_name_set(const char *name)
{
    ESP_LOGI(TAG, "UI set node name: %s", name);
    net_link_set_name(name);
    ui_app_set_name(name);
}

static void on_scan_request(void)
{
    ESP_LOGI(TAG, "Scan request");
    net_link_send_hello();
}

static const ui_callbacks_t s_ui_cbs = {
    .on_send_text = on_send_text,
    .on_ptt_start = on_ptt_start,
    .on_ptt_stop = on_ptt_stop,
    .on_pair_request = on_pair_request,
    .on_scan_request = on_scan_request,
    .on_name_set = on_name_set,
    .on_volume_set = on_volume_set,
    .on_brightness_set = on_brightness_set,
};

void app_main(void)
{
    /* 先把 ESP_LOG 抓进 RAM 环形缓冲，设备上不开串口也能看启动日志。 */
    logbuf_init();
    log_heap("boot");

    lv_init();

    lv_port_disp_init();
    lv_port_indev_init();
    i2c_scan_bus();
    log_heap("after lvgl+panel");

    /* 给 LVGL 提供时基 */
    const esp_timer_create_args_t lvgl_tick_timer_args = {
        .callback = &inc_lvgl_tick,
        .name = "lvgl_tick",
    };
    esp_timer_handle_t lvgl_tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, 10 * 1000));

    /* 对讲机界面只建一次，之后靠切屏复用，省 LVGL 内存也省时间。 */
    ui_app_init();
    ui_app_set_callbacks(&s_ui_cbs);

    /* 启动器必须在启动动画交出控制权之前就存在。 */
    launcher_build();
    app_mode_init();
    log_heap("after ui build");

    net_link_preinit();

    /* ---- 音频优先：I2S DMA 需要内部 RAM 的连续块 ---- */
    esp_err_t aerr = audio_init();
    if (aerr != ESP_OK) {
        ESP_LOGE(TAG, "audio_init failed: %s -- retry once", esp_err_to_name(aerr));
        vTaskDelay(pdMS_TO_TICKS(100));
        aerr = audio_init();
    }
    if (aerr == ESP_OK) {
        voice_init();
        assist_init();
        ESP_LOGI(TAG, "audio+voice ready");
    } else {
        ESP_LOGE(TAG, "audio_init FAILED: %s -- voice disabled!", esp_err_to_name(aerr));
    }
    log_heap("after audio+voice");

    /* ---- 再起 Wi-Fi：缓冲区已配置走 PSRAM，可以晚于音频 ---- */
    if (!net_link_radio_prepare()) {
        ESP_LOGE(TAG, "net_link_radio_prepare failed");
    }
    log_heap("after wifi prepare");

    boot_anim_run(net_link_get_name());

    power_init();
    led_init();

    setenv("TZ", "CST-8", 1);
    tzset();
    ble_time_init();
    rf_monitor_init();
    ui_app_set_name(net_link_get_name());
    char hello[48];
    snprintf(hello, sizeof(hello), "%s | CH 6", net_link_get_name());
    ui_app_add_system_message(hello);

    log_heap("app started");
    ESP_LOGI(TAG, "app started (audio=%s, voice=%s)",
             (aerr == ESP_OK) ? "ok" : "FAIL",
             voice_is_ready() ? "ok" : "FAIL");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10));
        power_process();
        app_mode_process();

#if VOICE_SELFTEST
        /* 无人工介入的自检：进对讲机后自动按住 PTT 说 3 秒。 */
        if (app_mode_get() == APP_MODE_WALKIE) {
            static int st_phase;
            static uint32_t st_t0;
            uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
            if (st_phase == 0) {
                st_phase = 1;
                st_t0 = now;
            } else if (st_phase == 1 && (now - st_t0) > SELFTEST_WAIT_MS) {
                ESP_LOGW(TAG, "SELFTEST: ptt start");
                voice_ptt_start();
                st_phase = 2;
                st_t0 = now;
            } else if (st_phase == 2 && (now - st_t0) > SELFTEST_TALK_MS) {
                ESP_LOGW(TAG, "SELFTEST: ptt stop, tx=%u mic_err=%u level=%u",
                         (unsigned)voice_get_tx_count(),
                         (unsigned)voice_get_mic_errors(),
                         (unsigned)voice_get_level());
                voice_ptt_stop();
                st_phase = 3;
            }
        }
#endif

        if (app_mode_get() == APP_MODE_WALKIE) {
            net_link_process(); /* 把收到的消息刷新到 LVGL（UI 线程） */

            /* 一台 S3 做授时主节点，广播时间给其它 S3 与 8266 中继；
             * 每 15 秒重播一次，新开机的节点能快速对齐。 */
            uint32_t sync_epoch;
            if (ble_time_take_sync(&sync_epoch)) {
                net_link_send_time(sync_epoch);
            }
            static uint32_t last_time_bcast;
            uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
            if (ble_time_is_synced() && now_ms - last_time_bcast >= 15000) {
                last_time_bcast = now_ms;
                net_link_send_time((uint32_t)time(NULL));
            }

            /* 还没有时钟：开机问一次附近的节点，之后每分钟问一次。
             * 任何时钟有效的 S3 都会应答，没有 BLE 也能用。 */
            static bool first_time_req = true;
            static uint32_t last_time_req;
            if (!ble_time_time_valid() &&
                (first_time_req || now_ms - last_time_req >= 60000)) {
                first_time_req = false;
                last_time_req = now_ms;
                net_link_send_time_request();
            }

            ui_app_set_voice_state(voice_is_tx_active(), voice_is_rx_active(),
                                   voice_get_level());
        }

        lv_task_handler();

        if (app_mode_get() == APP_MODE_WALKIE) {
            ui_app_process_idle();
            ui_app_gesture_process();
        }
        led_process();
    }
}
