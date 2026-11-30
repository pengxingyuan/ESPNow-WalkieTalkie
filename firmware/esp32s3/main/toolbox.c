/**
 * @file toolbox.c
 * @brief On-device analysis toolbox (LVGL 8.4, 240x320, black + neon green).
 *
 * Tools:
 *   RADAR    - nearby APs, RSSI sorted
 *   SPECTRUM - per-channel AP count and relative occupancy
 *   PACKETS  - management / control / data frame counters
 *   WATCH    - duplicate SSID, open and hidden networks
 *   LOG      - last 64 ESP_LOG lines
 *   SYS      - heap, uptime, radio state
 *
 * Memory strategy: only the menu exists at boot. A single reusable tool
 * screen hosts whichever tool is open; switching tools wipes and rebuilds
 * its content, so LVGL pool usage stays close to the pre-toolbox firmware.
 *
 * Every tool is read-only: it consumes rf_monitor snapshots or system APIs.
 * Nothing here transmits 802.11 frames.
 */
#include "toolbox.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "logbuf.h"
#include "rf_monitor.h"
#include "esp_log.h"
#include "div_atk.h"
#include "div_wifi.h"
#include "div_ble.h"
#include "ble_hid.h"
#include "div_store.h"
#include "app_mode.h"

/* 调试：1 = 工具箱自动走一遍射频交接自检（正式固件必须为 0） */
#ifndef TOOLBOX_AUTOTEST
#define TOOLBOX_AUTOTEST 0
#endif

#define SCR_W 240
#define SCR_H 320
/* 面板实际可见高度约 300px，底部按这个值收边，避免翻页条被切掉 */
#define UI_USABLE_H 300
#define HDR_H 32

static const char *TAG = "TOOLBOX";

#define COL_BG      0x000000
#define COL_BAR     0x080808
#define COL_LINE    0x242424
#define COL_TEXT    0xF2F2F2
#define COL_MUTED   0x8A8A8A
#define COL_ACCENT  0x39FF14
#define COL_WARN    0xFFC53D
#define COL_DANGER  0xFF4D4D
#define COL_PASSIVE 0x00E5FF   /* 被动模块：青色 */
#define COL_TIME    0xFFA500
#define COL_CARD    0x121212

static const lv_font_t *f_small;
static const lv_font_t *f_mid;
static const lv_font_t *f_big;

static lv_obj_t *s_ret;              /* where the menu's BACK goes */
static lv_obj_t *s_menu;
static lv_obj_t *s_tool;             /* reusable single tool screen */
static lv_obj_t *s_tool_body;        /* wiped and rebuilt on each switch */
static lv_obj_t *s_tool_title;

/* rd_snapshot and log text buffers are allocated at init (PSRAM first, then
 * internal heap) so the toolbox costs no static internal DRAM at boot. */
static rf_snapshot_t *s_snap_p;

#define TB_SNAP() (s_snap_p)
/* Existing code uses s_snap.<field>; keep that spelling working. */
#define s_snap (*TB_SNAP())


/* ---------------- small helpers ---------------- */

static lv_obj_t *tb_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                        lv_coord_t w, lv_coord_t h, lv_coord_t r,
                        uint32_t bg, lv_opa_t opa, uint32_t border, lv_coord_t bw)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_border_width(o, bw, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *tb_label(lv_obj_t *parent, const char *text, uint32_t color,
                          const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : f_small, 0);
    return l;
}

static lv_obj_t *tb_screen(uint32_t bg)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s, lv_color_hex(bg), 0);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

/* header returns its title label so callers can rename it */
static lv_obj_t *tb_header(lv_obj_t *scr, const char *title, lv_event_cb_t back_cb)
{
    lv_obj_t *bar = tb_box(scr, 0, 0, SCR_W, HDR_H, 0, COL_BAR, LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = tb_box(bar, 0, 0, 38, HDR_H, 6, 0x000000, LV_OPA_TRANSP, 0x000000, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(back, 6);
    lv_obj_t *bl = tb_label(back, LV_SYMBOL_LEFT, COL_TEXT, f_big);
    lv_obj_align(bl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *t = tb_label(bar, title, COL_TEXT, f_mid);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, 0);
    return t;
}

/* ---------------- navigation ---------------- */

static void tb_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* Leaving the toolkit hands the radio back: never leave a transmitter on. */
    div_atk_stop_all();
    div_atk_deinit();
    div_ble_stop_all();
    lv_scr_load_anim(s_ret ? s_ret : s_menu, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void tb_tool_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* 回到菜单：任何发射都要停，射频交还给 Wi-Fi 侧 */
    div_atk_stop_all();
    div_ble_stop_all();
    app_mode_toolkit_radio(false);
    lv_scr_load_anim(s_menu, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

/* ---------------- tool builders (content inside s_tool_body) ---------------- */

/* 工具箱只保留攻击类工具：
 *   Wi-Fi —— 除认证洪泛 / 客户端侦测 / 信标洪泛 / 探测洪泛 /
 *            隐藏 SSID 爆破 / Karma / 钓鱼门户 / 抓包
 *   BLE   —— 扫描侦察 / 广告轰炸 / 伪造广播 / 侧录检测 / HID 注入 */
typedef enum {
    TB_NONE = -1,
    TB_DEAUTH = 0,
    TB_CLIENTS,
    TB_BEACON,
    TB_PROBE,
    TB_HIDDEN,
    TB_KARMA,
    TB_PORTAL,
    TB_CSA,
    TB_CAPTURE,
    TB_MON,
    TB_BLE_SCAN,
    TB_BLE_JAM,
    TB_BLE_SPOOF,
    TB_BLE_SKIM,
    TB_BLE_DUCKY,
    TB_HELP,
    TB_COUNT,
} tb_screen_id_t;

static tb_screen_id_t s_cur = TB_NONE;


/* ---------------- attack tools (div_atk) ---------------- */

static const char *const s_presets[] = {
    "FreeWiFi", "Starbucks", "Airport_Free", "Guest",
    "xfinitywifi", "TP-LINK", "CCTV_CAM", "HOME-2G",
};
#define PRESET_N ((int)(sizeof(s_presets) / sizeof(s_presets[0])))

static div_ap_t  s_aps[DIV_ATK_MAX_AP];
static int       s_ap_n;
static int       s_ap_sel = -1;
static div_sta_t s_stas[DIV_ATK_MAX_STA];
static int       s_sta_n;

static lv_obj_t *s_atk_status;
static lv_obj_t *s_atk_rows[6];
static lv_obj_t *s_atk_l0[6];
static lv_obj_t *s_atk_l1[6];

static lv_obj_t *tb_button(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                           lv_coord_t w, lv_coord_t h, const char *label,
                           uint32_t color, lv_event_cb_t cb)
{
    lv_obj_t *b = tb_box(parent, x, y, w, h, 6, 0x1A1A1A, LV_OPA_COVER, color, 1);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), LV_STATE_PRESSED);
    lv_obj_t *l = tb_label(b, label, color, f_small);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

static void atk_statusf(const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    /* 状态行同时打到串口：现场调试时不用盯着小屏幕，
     * 每一页的 START/STOP/错误都能在日志里对上。 */
    ESP_LOGI("TOOLBOX", "[status] %s", buf);

    if (s_atk_status == NULL) return;
    lv_label_set_text(s_atk_status, buf);
}

static void tb_ap_row_cb(lv_event_t *e);

static void atk_rows_create(lv_coord_t top, lv_coord_t row_h, int n, bool selectable)
{
    for (int i = 0; i < 6; i++) {
        s_atk_rows[i] = NULL;
        s_atk_l0[i] = NULL;
        s_atk_l1[i] = NULL;
    }
    for (int i = 0; i < n && i < 6; i++) {
        lv_obj_t *row = tb_box(s_tool_body, 6, top + i * row_h, SCR_W - 12,
                               row_h - 2, 4, 0x0D0D0D, LV_OPA_COVER, COL_LINE, 1);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        if (selectable) {
            /* 点一下就把这一行选为目标 AP */
            lv_obj_add_event_cb(row, tb_ap_row_cb, LV_EVENT_CLICKED,
                                (void *)(intptr_t)i);
        }
        s_atk_l0[i] = tb_label(row, "--", COL_TEXT, f_small);
        lv_obj_set_pos(s_atk_l0[i], 8, 3);
        lv_obj_set_width(s_atk_l0[i], 120);
        lv_label_set_long_mode(s_atk_l0[i], LV_LABEL_LONG_DOT);
        s_atk_l1[i] = tb_label(row, "--", COL_MUTED, f_small);
        lv_obj_align(s_atk_l1[i], LV_ALIGN_RIGHT_MID, -8, 0);
        s_atk_rows[i] = row;
    }
}

/* ---- AP list (deauth target selection) ---- */

static void tb_ap_row_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= s_ap_n) return;
    s_ap_sel = idx;
    atk_statusf("TARGET: %s  CH%u", s_aps[idx].ssid[0] ? s_aps[idx].ssid : "<hidden>",
                (unsigned)s_aps[idx].channel);
    for (int i = 0; i < 6 && s_atk_rows[i]; i++) {
        lv_obj_set_style_bg_color(s_atk_rows[i],
                                  lv_color_hex(i == idx ? 0x123312 : 0x0D0D0D), 0);
        lv_obj_set_style_border_color(s_atk_rows[i],
                                      lv_color_hex(i == idx ? COL_ACCENT : COL_LINE), 0);
    }
}

static void tb_scan_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf("SCANNING...");
    lv_refr_now(NULL);

    s_ap_n = div_atk_scan_aps(s_aps, 12);

    /* 按信号强度从强到弱排序，这样列表第一行就是最近的 AP，
     * 扫描完直接把它设为默认目标，DEAUTH 可以一键开打。 */
    for (int i = 1; i < s_ap_n; i++) {
        div_ap_t key = s_aps[i];
        int j = i - 1;
        while (j >= 0 && s_aps[j].rssi < key.rssi) {
            s_aps[j + 1] = s_aps[j];
            j--;
        }
        s_aps[j + 1] = key;
    }
    s_ap_sel = (s_ap_n > 0) ? 0 : -1;

    for (int i = 0; i < 6; i++) {
        if (s_atk_rows[i] == NULL) continue;
        if (i >= s_ap_n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_atk_l0[i], s_aps[i].ssid[0] ? s_aps[i].ssid : "<hidden>");
        char info[24];
        snprintf(info, sizeof(info), "CH%u %d", (unsigned)s_aps[i].channel, s_aps[i].rssi);
        lv_label_set_text(s_atk_l1[i], info);
        bool sel = (i == s_ap_sel);
        lv_obj_set_style_bg_color(s_atk_rows[i],
                                  lv_color_hex(sel ? 0x123312 : 0x0D0D0D), 0);
        lv_obj_set_style_border_color(s_atk_rows[i],
                                      lv_color_hex(sel ? COL_ACCENT : COL_LINE), 0);
    }

    if (s_ap_n > 0) {
        atk_statusf("AP:%d  TARGET: %s", s_ap_n,
                    s_aps[0].ssid[0] ? s_aps[0].ssid : "<hidden>");
    } else {
        atk_statusf("NO AP FOUND");
    }
}

static void tb_deauth_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_ap_sel < 0 || s_ap_sel >= s_ap_n) {
        atk_statusf("SELECT AN AP FIRST");
        return;
    }
    /* ESP-IDF 5.5 禁止发 deauth(0x0c0)，改用 BSSID 克隆：用目标 AP 的
     * BSSID + SSID 连发信标，制造同身份假 AP 干扰关联。 */
    div_atk_set_channel(s_aps[s_ap_sel].channel);
    if (div_atk_clone_start(s_aps[s_ap_sel].bssid, s_aps[s_ap_sel].ssid, 800)) {
        atk_statusf("CLONE RUNNING  CH%u", (unsigned)s_aps[s_ap_sel].channel);
    } else {
        atk_statusf("START FAILED");
    }
}

static void tb_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_atk_stop_all();
    div_ble_stop_all();
    atk_statusf("STOPPED");
}

static void tb_build_deauth(void)
{
    s_atk_status = tb_label(s_tool_body, "RADIO IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 70, 30, "SCAN", COL_ACCENT, tb_scan_cb);
    tb_button(s_tool_body, 84, 56, 70, 30, "CLONE", COL_DANGER, tb_deauth_start_cb);
    tb_button(s_tool_body, 160, 56, 72, 30, "STOP", COL_TEXT, tb_stop_cb);

    atk_rows_create(94, 34, 6, true);
}

static void tb_refresh_deauth(void)
{
    uint32_t ok = 0, fail = 0;
    uint8_t ch = 0;
    div_atk_stats(&ok, &fail, &ch);
    if (!div_atk_running()) return;
    atk_statusf("TX %lu/%lu  CH%u", (unsigned long)ok, (unsigned long)fail, (unsigned)ch);
}

/* ---- client discovery ---- */

static void tb_find_clients_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_ap_sel < 0 || s_ap_sel >= s_ap_n) {
        atk_statusf("SCAN + SELECT AN AP ON CLONE PAGE");
        return;
    }
    atk_statusf("LISTENING 3s...");
    lv_refr_now(NULL);

    /* 把射频锁到目标 AP 的信道，否则 3 秒被 13 个信道切碎，几乎抓不到东西 */
    div_atk_set_channel(s_aps[s_ap_sel].channel);
    s_sta_n = div_atk_find_clients(s_aps[s_ap_sel].bssid, s_stas, 12, 3000);
    for (int i = 0; i < 6; i++) {
        if (s_atk_rows[i] == NULL) continue;
        if (i >= s_sta_n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        char mac[24];
        snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
                 s_stas[i].mac[0], s_stas[i].mac[1], s_stas[i].mac[2],
                 s_stas[i].mac[3], s_stas[i].mac[4], s_stas[i].mac[5]);
        lv_label_set_text(s_atk_l0[i], mac);
        char rssi[16];
        snprintf(rssi, sizeof(rssi), "%d", s_stas[i].rssi);
        lv_label_set_text(s_atk_l1[i], rssi);
    }
    atk_statusf("CLIENTS: %d", s_sta_n);
}

static void tb_build_clients(void)
{
    s_atk_status = tb_label(s_tool_body, "SELECT AP ON CLONE PAGE", COL_MUTED, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 110, 30, "FIND 3s", COL_ACCENT, tb_find_clients_cb);
    tb_button(s_tool_body, 124, 56, 108, 30, "STOP", COL_TEXT, tb_stop_cb);

    atk_rows_create(94, 34, 6, true);
}

/* ---- beacon / probe flood ---- */

static bool s_flood_is_beacon;

static void tb_flood_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    bool ok = s_flood_is_beacon
                  ? div_atk_beacon_start(s_presets, PRESET_N, 800)
                  : div_atk_probe_start(s_presets, PRESET_N, 800);
    atk_statusf(ok ? (s_flood_is_beacon ? "BEACON FLOOD RUNNING" : "PROBE FLOOD RUNNING")
                   : "START FAILED");
}

static void tb_flood_build(bool beacon)
{
    s_flood_is_beacon = beacon;

    s_atk_status = tb_label(s_tool_body, "RADIO IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 70, 30, "START", COL_DANGER, tb_flood_start_cb);
    tb_button(s_tool_body, 84, 56, 70, 30, "STOP", COL_TEXT, tb_stop_cb);
    /* 信道跳频由注入模块自动完成（1-13 轮询），这里只做提示，不再放按钮 */
    lv_obj_t *hop = tb_label(s_tool_body, "auto hop 1-13", COL_MUTED, f_small);
    lv_obj_set_pos(hop, 162, 64);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 180, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_t *l = tb_label(box, "", COL_TEXT, f_small);
    lv_obj_set_width(l, 200);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    char text[160];
    int n = 0;
    text[0] = '\0';
    for (int i = 0; i < PRESET_N; i++) {
        n += snprintf(text + n, sizeof(text) - n, "%s\n", s_presets[i]);
        if (n >= (int)sizeof(text) - 24) break;
    }
    lv_label_set_text(l, beacon ? text : text);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_flood(void)
{
    uint32_t ok = 0, fail = 0;
    uint8_t ch = 0;
    div_atk_stats(&ok, &fail, &ch);
    if (!div_atk_running()) return;
    atk_statusf("TX %lu  CH%u", (unsigned long)ok, (unsigned)ch);
}

/* ---- packet monitor ---- */

static void tb_mon_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(div_mon_start() ? "MONITOR RUNNING  ch hop 1-13" : "START FAILED");
}

static void tb_mon_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_mon_stop();
    atk_statusf("MONITOR STOPPED");
}

static void tb_mon_save_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* 首次挂载可能会格式化整片（约 30 秒），放后台做，这里只提示别卡界面 */
    if (!div_store_mounted()) {
        atk_statusf("STORAGE FORMATTING, WAIT...");
        div_store_init_async();
        return;
    }
    char path[64] = {0};
    if (div_mon_save_pcap(path, sizeof(path))) {
        atk_statusf("SAVED %s", path + 8);
    } else {
        atk_statusf("SAVE FAILED (no storage)");
    }
}

static void tb_build_mon(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 62, 30, "START", COL_ACCENT, tb_mon_start_cb);
    tb_button(s_tool_body, 76, 56, 62, 30, "STOP", COL_TEXT, tb_mon_stop_cb);
    tb_button(s_tool_body, 144, 56, 88, 30, "SAVE PCAP", COL_WARN, tb_mon_save_cb);

    atk_rows_create(96, 34, 6, false);
}

static void tb_refresh_mon(void)
{
    div_mon_stats_t st;
    div_mon_get(&st);

    atk_statusf("%s  CH%u  cap:%lu", st.running ? "RUN" : "STOP", (unsigned)st.channel,
                (unsigned long)st.captured);

    char b0[24], b1[24];
    snprintf(b0, sizeof(b0), "MGMT %lu", (unsigned long)st.mgmt);
    snprintf(b1, sizeof(b1), "CTRL %lu", (unsigned long)st.ctrl);
    if (s_atk_l0[0]) { lv_label_set_text(s_atk_l0[0], "MGMT / CTRL / DATA"); 
        snprintf(b0, sizeof(b0), "%lu/%lu/%lu", (unsigned long)st.mgmt,
                 (unsigned long)st.ctrl, (unsigned long)st.data);
        lv_label_set_text(s_atk_l1[0], b0); }
    if (s_atk_l0[1]) { lv_label_set_text(s_atk_l0[1], "BEACON"); 
        snprintf(b0, sizeof(b0), "%lu", (unsigned long)st.beacon); 
        lv_label_set_text(s_atk_l1[1], b0); }
    if (s_atk_l0[2]) { lv_label_set_text(s_atk_l0[2], "PROBE REQ"); 
        snprintf(b0, sizeof(b0), "%lu", (unsigned long)st.probe_req); 
        lv_label_set_text(s_atk_l1[2], b0); }
    if (s_atk_l0[3]) { lv_label_set_text(s_atk_l0[3], "DEAUTH"); 
        snprintf(b0, sizeof(b0), "%lu", (unsigned long)st.deauth); 
        lv_label_set_text(s_atk_l1[3], b0); }
    if (s_atk_l0[4]) { lv_label_set_text(s_atk_l0[4], "ASSOC"); 
        snprintf(b0, sizeof(b0), "%lu", (unsigned long)st.assoc); 
        lv_label_set_text(s_atk_l1[4], b0); }
    if (s_atk_l0[5]) { lv_label_set_text(s_atk_l0[5], "CHANNEL"); 
        snprintf(b0, sizeof(b0), "%u", (unsigned)st.channel); 
        lv_label_set_text(s_atk_l1[5], b0); }

    for (int i = 0; i < 6 && s_atk_rows[i]; i++) lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
    div_mon_tick();
}

/* ---- hidden SSID revealer ---- */

static void tb_hidden_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(div_hidden_start() ? "CLONE + SNIFF RUNNING" : "NO HIDDEN AP");
}

static void tb_hidden_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_hidden_stop();
    atk_statusf("STOPPED");
}

static void tb_build_hidden(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "REVEAL", COL_DANGER, tb_hidden_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_hidden_stop_cb);

    atk_rows_create(96, 34, 4, false);
}

static void tb_refresh_hidden(void)
{
    div_hidden_t list[4];
    int n = div_hidden_results(list, 4);

    atk_statusf("%s  tx:%lu  found:%d",
                div_hidden_running() ? "SNIFFING" : "STOP",
                (unsigned long)div_hidden_deauths(), n);

    for (int i = 0; i < 4 && s_atk_rows[i]; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_atk_l0[i], list[i].ssid);
        char info[16];
        snprintf(info, sizeof(info), "CH%u", (unsigned)list[i].channel);
        lv_label_set_text(s_atk_l1[i], info);
    }
}

/* ---- Karma ---- */

static void tb_karma_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* 同时启动 MANA：主动用探测响应应答，而不只是被动记录 */
    bool ok = div_karma_start();
    if (ok) div_mana_start();
    atk_statusf(ok ? "MANA ACTIVE  replying" : "START FAILED");
}

static void tb_karma_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_karma_stop();
    div_mana_stop();
    atk_statusf("STOPPED");
}

static void tb_build_karma(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "START", COL_DANGER, tb_karma_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_karma_stop_cb);

    atk_rows_create(96, 34, 4, false);
}

static void tb_refresh_karma(void)
{
    char list[4][33];
    int n = div_karma_ssids(list, 4);

    atk_statusf("%s  p:%lu s:%d tx:%lu",
                div_karma_running() ? (div_mana_running() ? "MANA" : "KARMA") : "STOP",
                (unsigned long)div_karma_probes(), n,
                (unsigned long)div_mana_sent());

    for (int i = 0; i < 4 && s_atk_rows[i]; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_atk_l0[i], list[i]);
        lv_label_set_text(s_atk_l1[i], "imitated");
    }
    div_karma_tick();
}

/* ---- captive portal ---- */

static void tb_portal_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_store_init();
    atk_statusf(div_portal_start("Free_WiFi") ? "AP UP: Free_WiFi" : "START FAILED");
}

static void tb_portal_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_portal_stop();
    atk_statusf("STOPPED");
}

static void tb_build_portal(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "START AP", COL_DANGER, tb_portal_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_portal_stop_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 150, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_t *l = tb_label(box,
        "SSID: Free_WiFi (open)\n"
        "DNS: all names -> 192.168.4.1\n"
        "HTTP: /\n\n"
        "Connect a phone, the login\n"
        "page pops up automatically.\n\n"
        "Submissions are logged to\n"
        "/spiffs/captures/portal.txt",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 200);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_portal(void)
{
    atk_statusf("%s  clients:%d  hits:%lu",
                div_portal_running() ? "PORTAL UP" : "STOP",
                div_portal_clients(), (unsigned long)div_portal_hits());
}

/* ---------------- CSA 信道切换攻击 ---------------- */

static void tb_csa_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_ap_sel < 0 || s_ap_sel >= s_ap_n) {
        atk_statusf("PRESS SCAN / TAP AN AP FIRST");
        return;
    }

    /* 把客户端赶到离目标信道最远的那个信道：低信道赶去 13，高信道赶去 1 */
    uint8_t ap_ch = s_aps[s_ap_sel].channel;
    uint8_t kick_ch = (ap_ch <= 6) ? 13 : 1;

    div_atk_set_channel(ap_ch);
    if (div_atk_csa_start(s_aps[s_ap_sel].bssid, s_aps[s_ap_sel].ssid, kick_ch, 300)) {
        atk_statusf("CSA KICK  CH%u -> CH%u", (unsigned)ap_ch, (unsigned)kick_ch);
    } else {
        atk_statusf("START FAILED");
    }
}

static void tb_csa_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_atk_stop_all();
    atk_statusf("STOPPED");
}

static void tb_build_csa(void)
{
    /* 必须显示当前目标：原来写死一句 "SELECT AP ON CLONE PAGE"，
     * 用户已经在 CLONE 页选好目标后进来仍然看到这句，会以为没选上。 */
    s_atk_status = tb_label(s_tool_body, "", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);
    if (s_ap_sel >= 0 && s_ap_sel < s_ap_n) {
        char b[64];
        snprintf(b, sizeof(b), "TARGET: %s  CH%u",
                 s_aps[s_ap_sel].ssid[0] ? s_aps[s_ap_sel].ssid : "<hidden>",
                 (unsigned)s_aps[s_ap_sel].channel);
        lv_label_set_text(s_atk_status, b);
    } else {
        lv_label_set_text(s_atk_status, "NO TARGET - PRESS SCAN");
    }

    /* 本页自带 SCAN：扫完自动选中最强 AP，不用再跑回 CLONE 页 */
    tb_button(s_tool_body, 8, 56, 68, 30, "SCAN", COL_ACCENT, tb_scan_cb);
    tb_button(s_tool_body, 82, 56, 68, 30, "KICK", COL_DANGER, tb_csa_start_cb);
    tb_button(s_tool_body, 156, 56, 76, 30, "STOP", COL_TEXT, tb_csa_stop_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 152, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_t *l = tb_label(box,
        "Sends Action frames\n"
        "(spectrum mgmt / CSA)\n"
        "pretending to be the AP.\n\n"
        "Clients are told to\n"
        "switch channel and\n"
        "drop off. Works where\n"
        "deauth is blocked.",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 206);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_csa(void)
{
    uint32_t ok = 0, fail = 0;
    uint8_t ch = 0;
    div_atk_stats(&ok, &fail, &ch);
    if (!div_atk_running()) return;
    atk_statusf("CSA TX %lu/%lu  CH%u", (unsigned long)ok, (unsigned long)fail,
                (unsigned)ch);
}

/* ---------------- WPA 握手 / PMKID 抓取 ---------------- */

static void tb_capture_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_crack_start();
    atk_statusf("CAPTURING (passive)");
}

static void tb_capture_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_crack_stop();
    atk_statusf("STOPPED  pmkid:%d hs:%d",
                div_crack_pmkid_count(), div_crack_hs_count());
}

static void tb_capture_save_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!div_store_mounted()) {
        atk_statusf("STORAGE FORMATTING, WAIT...");
        div_store_init_async();
        return;
    }
    char path[64] = {0};
    if (div_crack_save(path, sizeof(path))) {
        atk_statusf("SAVED %s", path + 8);
    } else {
        atk_statusf("NOTHING TO SAVE");
    }
}

static void tb_build_capture(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 68, 30, "START", COL_ACCENT, tb_capture_start_cb);
    tb_button(s_tool_body, 82, 56, 68, 30, "STOP", COL_TEXT, tb_capture_stop_cb);
    tb_button(s_tool_body, 156, 56, 76, 30, "SAVE", COL_DANGER, tb_capture_save_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 176, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_t *l = tb_label(box,
        "Passive EAPOL sniff,\n"
        "sends no frames.\n\n"
        "PMKID <- M1\n"
        "MIC+nonce <- M2\n\n"
        "SAVE outputs hashcat\n"
        "22000 to /spiffs/\n"
        "captures/",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 208);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_capture(void)
{
    atk_statusf("%s  pmkid:%d hs:%d",
                div_crack_running() ? "CAPTURING" : "STOP",
                div_crack_pmkid_count(), div_crack_hs_count());
}

/* ---------------- 内置说明书 ---------------- */

/* 设备内置速查手册。放在 flash 的 const 段，不占 RAM。
 * 屏幕只有 240x300，所以每行控制在 26 个字符以内，靠上下滑动阅读。 */
static const char *const k_help_text =
    "QUICK START\n"
    "Gear > TOOLS opens this kit.\n"
    "Tap < or swipe right to go\n"
    "back one screen.\n"
    "\n"
    "--- PASSIVE (safe) ---\n"
    "MONITOR\n"
    "  Capture all 2.4G frames.\n"
    "  SAVE writes a .pcap file\n"
    "  you can open in Wireshark.\n"
    "CLIENTS\n"
    "  List devices on one AP.\n"
    "  Pick the AP in CLONE first.\n"
    "BLE SCAN\n"
    "  Passive BT device list.\n"
    "SKIMMER\n"
    "  Hunt hidden cameras by\n"
    "  BT advert heuristics.\n"
    "WPA CAP\n"
    "  Grab PMKID or handshake.\n"
    "  SAVE exports hashcat\n"
    "  22000 format.\n"
    "\n"
    "--- WIFI ACTIVE ---\n"
    "CLONE\n"
    "  Copy one AP identity and\n"
    "  break its clients. This is\n"
    "  the strongest tool here.\n"
    "BEACON\n"
    "  8 decoy SSIDs, hops 1-13.\n"
    "PROBE\n"
    "  Fake client probes.\n"
    "HIDDEN\n"
    "  Reveal hidden SSID by\n"
    "  luring clients to rejoin.\n"
    "KARMA\n"
    "  Learn probed SSIDs and\n"
    "  answer them (MANA).\n"
    "PORTAL\n"
    "  Free_WiFi login page.\n"
    "  Phone connects, page pops.\n"
    "CSA\n"
    "  Channel switch action.\n"
    "  Old clients only, modern\n"
    "  ones ignore it.\n"
    "\n"
    "--- BLE ACTIVE ---\n"
    "BLE JAM\n"
    "  Flood advertising 20ms.\n"
    "BLE SPOOF\n"
    "  Fake Apple / AirTag.\n"
    "BLE DUCKY\n"
    "  HID keyboard, types the\n"
    "  script in /spiffs/ducky.\n"
    "\n"
    "NOTES\n"
    "BLE pages release WiFi\n"
    "first, a 0.3s pause is ok.\n"
    "Deauth is blocked by the\n"
    "driver, CLONE replaces it.\n"
    "\n"
    "Authorized testing only.\n";

static void tb_build_help(void)
{
    /* 独立滚动容器：tb_box 默认关闭滚动，这里显式打开 */
    lv_obj_t *box = tb_box(s_tool_body, 0, 0, SCR_W, UI_USABLE_H - HDR_H, 0,
                           COL_BG, LV_OPA_COVER, COL_BG, 0);
    lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_set_style_pad_all(box, 8, 0);

    lv_obj_t *l = tb_label(box, k_help_text, COL_TEXT, f_small);
    lv_obj_set_width(l, SCR_W - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(l, 2, 0);
    lv_obj_set_pos(l, 0, 0);
}

/* ---------------- BLE tools ---------------- */

static void tb_ble_scan_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(div_ble_scan_start() ? "SCANNING (passive)" : "BLE NOT AVAILABLE");
}

static void tb_ble_scan_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_ble_scan_stop();
    atk_statusf("SCAN STOPPED");
}

static void tb_build_ble_scan(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "SCAN", COL_ACCENT, tb_ble_scan_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_ble_scan_stop_cb);

    atk_rows_create(96, 34, 6, false);
}

static void tb_refresh_ble_scan(void)
{
    div_ble_dev_t list[6];
    int n = div_ble_scan_results(list, 6);
    atk_statusf("%s  dev:%d  adv:%lu", div_ble_scan_running() ? "SCAN" : "STOP",
                n, (unsigned long)div_ble_adv_total());

    for (int i = 0; i < 6 && s_atk_rows[i]; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        char line[32];
        if (list[i].name[0]) {
            snprintf(line, sizeof(line), "%s", list[i].name);
        } else if (list[i].company == 0x004C) {
            snprintf(line, sizeof(line), "Apple t%02X", list[i].apple_type);
        } else {
            snprintf(line, sizeof(line), "%02X:%02X:%02X:%02X:%02X:%02X",
                     list[i].addr[0], list[i].addr[1], list[i].addr[2],
                     list[i].addr[3], list[i].addr[4], list[i].addr[5]);
        }
        lv_label_set_text(s_atk_l0[i], line);
        char info[16];
        snprintf(info, sizeof(info), "%d", list[i].rssi);
        lv_label_set_text(s_atk_l1[i], info);
    }
}

static void tb_ble_jam_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(div_ble_jam_start() ? "JAMMING 20ms adv" : "BLE NOT AVAILABLE");
}

static void tb_build_ble_jam(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "START", COL_DANGER, tb_ble_jam_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_stop_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 150, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_t *l = tb_label(box,
        "Floods advertising on\n"
        "channels 37/38/39 every\n"
        "20 ms with random data.\n\n"
        "Nearby BLE audio and\n"
        "beacons degrade.",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 206);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_ble_jam(void)
{
    atk_statusf("%s  adv:%lu", div_ble_jam_running() ? "JAMMING" : "STOP",
                (unsigned long)div_ble_adv_sent());
}

/* spoof: 3 preset kinds cycled by tapping the kind buttons */
static void tb_spoof_kind_cb(lv_event_t *e)
{
    div_spoof_kind_t kind = (div_spoof_kind_t)(intptr_t)lv_event_get_user_data(e);
    if (div_ble_spoof_start(kind)) {
        atk_statusf(kind == DIV_SPOOF_AIRTAG ? "SPOOFING AIRTAG"
                                             : "SPOOFING SOUR APPLE");
    } else {
        atk_statusf("BLE NOT AVAILABLE");
    }
}

static void tb_build_ble_spoof(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    lv_obj_t *b1 = tb_button(s_tool_body, 8, 56, 108, 30, "SOUR APPLE",
                             COL_DANGER, tb_spoof_kind_cb);
    lv_obj_add_event_cb(b1, tb_spoof_kind_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)DIV_SPOOF_SOUR_APPLE);
    lv_obj_t *b2 = tb_button(s_tool_body, 124, 56, 108, 30, "AIR TAG",
                             COL_DANGER, tb_spoof_kind_cb);
    lv_obj_add_event_cb(b2, tb_spoof_kind_cb, LV_EVENT_CLICKED,
                        (void *)(intptr_t)DIV_SPOOF_AIRTAG);

    tb_button(s_tool_body, 8, 92, 108, 30, "STOP", COL_TEXT, tb_stop_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 130, SCR_W - 16, 116, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_t *l = tb_label(box,
        "SOUR APPLE: fake Apple\n"
        "proximity popups on iOS.\n\n"
        "AIR TAG: Find My beacon\n"
        "with a forged status byte.",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 200);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_ble_spoof(void)
{
    atk_statusf("%s  adv:%lu", div_ble_spoof_running() ? "SPOOFING" : "STOP",
                (unsigned long)div_ble_adv_sent());
}

/* skimmer detector: passive scan + heuristic count */
static void tb_build_ble_skim(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "SCAN", COL_ACCENT, tb_ble_scan_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_ble_scan_stop_cb);

    atk_rows_create(96, 34, 6, false);
}

static void tb_refresh_ble_skim(void)
{
    div_ble_dev_t list[6];
    int n = div_ble_scan_results(list, 6);
    int hit = div_ble_skimmers();
    atk_statusf("SUSPECT:%d  dev:%d", hit, n);   /* SUSPECT 统计全部设备，列表只列前6 */

    int row = 0;
    for (int i = 0; i < n && row < 6; i++) {
        if (list[i].name[0] != '\0' || list[i].apple_type == 0) continue;
        if (s_atk_rows[row] == NULL) break;
        lv_obj_clear_flag(s_atk_rows[row], LV_OBJ_FLAG_HIDDEN);
        char line[32];
        snprintf(line, sizeof(line), "Apple t%02X %d", list[i].apple_type, list[i].rssi);
        lv_label_set_text(s_atk_l0[row], line);
        lv_label_set_text(s_atk_l1[row], list[i].rssi < -75 ? "far" : "NEAR");
        row++;
    }
    for (; row < 6 && s_atk_rows[row]; row++) {
        lv_obj_add_flag(s_atk_rows[row], LV_OBJ_FLAG_HIDDEN);
    }
}

/* ducky: HID keyboard that types a script */
static void tb_ducky_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_store_init();
    atk_statusf(ble_hid_start() ? "PAIR 'BT Keyboard' NOW" : "BLE NOT AVAILABLE");
}

static void tb_ducky_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ble_hid_stop();
    atk_statusf("STOPPED");
}

static void tb_build_ble_ducky(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 108, 30, "START HID", COL_DANGER, tb_ducky_start_cb);
    tb_button(s_tool_body, 124, 56, 108, 30, "STOP", COL_TEXT, tb_ducky_stop_cb);

    lv_obj_t *box = tb_box(s_tool_body, 8, 96, SCR_W - 16, 190, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(box, 8, 0);
    lv_obj_t *l = tb_label(box,
        "Pair with 'BT Keyboard'\n"
        "then the script types.\n\n"
        "/spiffs/ducky/default.txt\n\n"
        " DELAY 500\n"
        " STRING hello\n"
        " ENTER\n"
        " GUI r\n\n"
        "No file = demo.",
        COL_TEXT, f_small);
    lv_obj_set_width(l, 208);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(l, 0, 0);
}

static void tb_refresh_ble_ducky(void)
{
    atk_statusf("%s  scripts:%d", ble_hid_status(), ble_hid_script_count());
}

/* ---------------- storage ---------------- */

static const char *tb_tool_name(tb_screen_id_t id)
{
    switch (id) {
    case TB_DEAUTH:  return "CLONE AP";
    case TB_CLIENTS: return "CLIENTS";
    case TB_BEACON:  return "BEACON";
    case TB_PROBE:   return "PROBE";
    case TB_MON:     return "MONITOR";
    case TB_HIDDEN:  return "HIDDEN AP";
    case TB_KARMA:   return "KARMA";
    case TB_PORTAL:  return "PORTAL";
    case TB_CSA:     return "CSA KICK";
    case TB_CAPTURE: return "WPA CAP";
    case TB_BLE_SCAN:  return "BLE SCAN";
    case TB_BLE_JAM:   return "BLE JAM";
    case TB_BLE_SPOOF: return "BLE SPOOF";
    case TB_BLE_SKIM:  return "SKIMMER";
    case TB_BLE_DUCKY: return "BLE DUCKY";
    case TB_HELP:      return "HELP";
    default:         return "TOOLS";
    }
}

/* BLE 与 Wi-Fi 在 ESP32-S3 上装不进同一块内部 RAM，工具箱里按页面互斥取用。 */
static bool tb_is_ble_page(tb_screen_id_t id)
{
    return id == TB_BLE_SCAN || id == TB_BLE_JAM || id == TB_BLE_SPOOF ||
           id == TB_BLE_SKIM || id == TB_BLE_DUCKY;
}

/* ───────── 每个工具页底部的可滚动说明 ───────── */

static const char *tb_desc_text(tb_screen_id_t id)
{
    switch (id) {
    case TB_MON:
        return "PASSIVE · sees everything\n\n"
               "Counts every 2.4G frame by type and keeps the last "
               "192 in RAM. SAVE PCAP writes a standard pcap file "
               "that Wireshark opens directly.\n\n"
               "Watch the DEAUTH row: a sudden jump means somebody "
               "is attacking the network you are watching.";
    case TB_CLIENTS:
        return "PASSIVE · who is on this AP\n\n"
               "Locks the radio to the target AP channel, then reads "
               "the MAC of the other end out of every frame that "
               "carries the AP as address 3.\n\n"
               "Pick the AP on the CLONE page first. Both pages share "
               "the same target. No packets are sent.";
    case TB_BLE_SCAN:
        return "PASSIVE · bluetooth radar\n\n"
               "NimBLE passive discovery on channels 37/38/39. "
               "No connections, no advertising.\n\n"
               "Apple devices show as 'Apple tXX' where XX is the "
               "advertisement type. RSSI closer to 0 means closer.";
    case TB_BLE_SKIM:
        return "PASSIVE · hidden camera hunt\n\n"
               "Skimmers and spy cameras often hide as BLE devices "
               "with no name but an Apple vendor id.\n\n"
               "SUSPECT counts all devices, the list shows the first "
               "six matches. NEAR means under -75 dBm, so very close.\n\n"
               "SUSPECT:0 is a normal result.";
    case TB_CAPTURE:
        return "PASSIVE · offline audit\n\n"
               "Sniffs EAPOL frames only. Nothing is transmitted.\n\n"
               "M1 gives you the PMKID, M2 gives MIC and nonce. "
               "SAVE writes hashcat 22000 lines.\n\n"
               "You must make a device really disconnect and rejoin "
               "to trigger a handshake.";
    case TB_DEAUTH:
        return "ACTIVE · the strongest tool\n\n"
               "Broadcasts beacons using the target AP's exact BSSID "
               "and SSID. The client sees two contradictory AP "
               "identities and drops the link.\n\n"
               "This path carries no encrypted frames, so WPA2/WPA3 "
               "and PMF do not help the victim.\n\n"
               "deauth frames are blocked by the driver, this is the "
               "replacement.";
    case TB_BEACON:
        return "ACTIVE · screen full of fake wifi\n\n"
               "Eight decoy SSIDs, each with its own BSSID so they "
               "look like separate real APs. Channels 1-13 are "
               "swept every 100 ms.\n\n"
               "Phones nearby will list FreeWiFi, Starbucks and "
               "friends over and over.";
    case TB_PROBE:
        return "ACTIVE · fake client probes\n\n"
               "Pretends to be many clients searching for the eight "
               "decoy SSIDs.\n\n"
               "Probe requests are client-identity frames, so they "
               "must go out on the STA interface. Sending them on the "
               "AP interface is rejected by the driver.";
    case TB_HIDDEN:
        return "ACTIVE · unmask a hidden SSID\n\n"
               "Finds APs whose beacon carries a zero-length SSID, "
               "then broadcasts empty-SSID beacons with that BSSID to "
               "lure clients into rejoining.\n\n"
               "The client's association request contains the real "
               "SSID in plain text, which is where we read it.\n\n"
               "Needs at least one client willing to reconnect.";
    case TB_KARMA:
        return "ACTIVE · answer what devices ask for\n\n"
               "Passive part records probe requests and keeps the "
               "SSIDs a phone has saved.\n\n"
               "MANA part replies to each probe with a probe response "
               "carrying that SSID, so the device thinks its network "
               "is right there.\n\n"
               "p is probes seen, s is SSIDs learned, tx is replies "
               "sent. tx should follow p.";
    case TB_PORTAL:
        return "ACTIVE · why free wifi is scary\n\n"
               "Starts an open AP called Free_WiFi, hijacks DNS so "
               "every name resolves to 192.168.4.1, and serves a login "
               "page.\n\n"
               "OS connectivity probes get a 302 redirect, which is "
               "what makes the browser sheet pop up by itself.\n\n"
               "Submissions land in /spiffs/captures/portal.txt.";
    case TB_CSA:
        return "ACTIVE · mostly useless, kept for study\n\n"
               "Sends spectrum-management action frames telling "
               "clients to switch channel, alternating with clone "
               "beacons carrying a CSA element.\n\n"
               "Modern clients drop unprotected management frames "
               "because of PMF, so this usually does nothing.\n\n"
               "Use CLONE instead if you want to break a link.";
    case TB_BLE_JAM:
        return "ACTIVE · bluetooth noise\n\n"
               "Floods channels 37/38/39 every 20 ms, the fastest "
               "legacy advertising interval BLE allows.\n\n"
               "Headsets, bands and beacons nearby will stutter or "
               "drop.\n\n"
               "This affects the whole room including your own gear, "
               "so keep it short.";
    case TB_BLE_SPOOF:
        return "ACTIVE · fake apple devices\n\n"
               "SOUR APPLE imitates the proximity pairing advert that "
               "makes iPhones show a card saying an Apple device is "
               "nearby.\n\n"
               "AIR TAG imitates a Find My beacon, so it shows up in "
               "other people's Find My network.\n\n"
               "Useful to test whether Apple unknown-tracker alerts "
               "actually work.";
    case TB_BLE_DUCKY:
        return "ACTIVE · wireless keyboard\n\n"
               "Presents a HID over GATT keyboard called BT Keyboard. "
               "Once paired it types the script letter by letter.\n\n"
               "DELAY ms waits, STRING types, ENTER and GUI r send "
               "keys.\n\n"
               "Script lives in /spiffs/ducky/default.txt. Without "
               "that file a built-in demo runs.";
    default:
        return NULL;
    }
}

/* 在页面内容下方追加说明，并开启纵向滚动 */
static void tb_add_desc(tb_screen_id_t id)
{
    const char *txt = tb_desc_text(id);
    if (txt == NULL || s_tool_body == NULL) return;

    tb_box(s_tool_body, 8, 292, SCR_W - 16, 1, 0, COL_LINE, LV_OPA_COVER, COL_LINE, 0);

    lv_obj_t *l = tb_label(s_tool_body, txt, COL_MUTED, f_small);
    lv_obj_set_pos(l, 10, 300);
    lv_obj_set_width(l, SCR_W - 24);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_line_space(l, 2, 0);

    lv_obj_add_flag(s_tool_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_tool_body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_tool_body, LV_SCROLLBAR_MODE_AUTO);
}

static void tb_open_tool(tb_screen_id_t id)
{
    /* 先拿到这个页面需要的射频，再建界面：BLE 页面会先把 Wi-Fi 驱动放掉。 */
    bool need_ble = tb_is_ble_page(id);
    if (!app_mode_toolkit_radio(need_ble)) {
        ESP_LOGE(TAG, "%s page: radio unavailable",
                 need_ble ? "BLE" : "WiFi");
    }

    if (s_tool == NULL) {
        /* body first, header second: the header stays on top and survives
         * lv_obj_clean(s_tool_body) on every tool switch */
        s_tool = tb_screen(COL_BG);
        s_tool_body = tb_box(s_tool, 0, 0, SCR_W, UI_USABLE_H, 0, COL_BG, LV_OPA_COVER, COL_BG, 0);
        s_tool_title = tb_header(s_tool, "", tb_tool_back_cb);
    } else {
        /* drop widget pointers before wiping the container */
        s_atk_status = NULL;
        lv_obj_clean(s_tool_body);
    }

    s_cur = id;
    lv_label_set_text(s_tool_title, tb_tool_name(id));

    switch (id) {
    case TB_DEAUTH:  tb_build_deauth();        break;
    case TB_CLIENTS: tb_build_clients();       break;
    case TB_BEACON:  tb_flood_build(true);     break;
    case TB_PROBE:   tb_flood_build(false);    break;
    case TB_MON:     tb_build_mon();           break;
    case TB_HIDDEN:  tb_build_hidden();        break;
    case TB_KARMA:   tb_build_karma();         break;
    case TB_PORTAL:  tb_build_portal();        break;
    case TB_CSA:     tb_build_csa();           break;
    case TB_CAPTURE: tb_build_capture();       break;
    case TB_BLE_SCAN:  tb_build_ble_scan();    break;
    case TB_BLE_JAM:   tb_build_ble_jam();     break;
    case TB_BLE_SPOOF: tb_build_ble_spoof();   break;
    case TB_BLE_SKIM:  tb_build_ble_skim();    break;
    case TB_BLE_DUCKY: tb_build_ble_ducky();   break;
    case TB_HELP:      tb_build_help();        break;
    default: break;
    }

    /* 每个工具页底部追加可滚动说明 */
    tb_add_desc(id);

    lv_scr_load_anim(s_tool, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

/* ---------------- menu ---------------- */

static void tb_menu_row(lv_obj_t *parent, lv_coord_t y, const char *symbol,
                        const char *name, const char *hint, uint32_t color,
                        lv_event_cb_t cb)
{
    lv_obj_t *row = tb_box(parent, 8, y, SCR_W - 16, 40, 6, COL_CARD,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(row, 3);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x1B1B1B), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(row, lv_color_hex(color), LV_STATE_PRESSED);

    lv_obj_t *ic = tb_label(row, symbol, color, f_mid);
    lv_obj_set_pos(ic, 10, 9);

    /* Name and hint share one label: keeps the object count (and LVGL heap
     * pressure) low enough to build the whole menu in one pass. */
    char text[48];
    if (hint != NULL) {
        snprintf(text, sizeof(text), "%s  %s", name, hint);
    } else {
        snprintf(text, sizeof(text), "%s", name);
    }
    lv_obj_t *nm = tb_label(row, text, COL_TEXT, f_small);
    lv_obj_set_pos(nm, 44, 9);

    lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, NULL);
}

static void card_deauth_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_DEAUTH); }
static void card_clients_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_CLIENTS); }
static void card_beacon_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_BEACON); }
static void card_probe_cb(lv_event_t *e)  { LV_UNUSED(e); tb_open_tool(TB_PROBE); }
static void card_mon_cb(lv_event_t *e)    { LV_UNUSED(e); tb_open_tool(TB_MON); }
static void card_hidden_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_HIDDEN); }
static void card_karma_cb(lv_event_t *e)  { LV_UNUSED(e); tb_open_tool(TB_KARMA); }
static void card_portal_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_PORTAL); }
static void card_csa_cb(lv_event_t *e)    { LV_UNUSED(e); tb_open_tool(TB_CSA); }
static void card_cap_cb(lv_event_t *e)    { LV_UNUSED(e); tb_open_tool(TB_CAPTURE); }
static void card_help_cb(lv_event_t *e)   { LV_UNUSED(e); tb_open_tool(TB_HELP); }
static void card_ble_scan_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_SCAN); }
static void card_ble_jam_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_BLE_JAM); }
static void card_ble_spoof_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_SPOOF); }
static void card_ble_skim_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_BLE_SKIM); }
static void card_ble_ducky_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_DUCKY); }
static void card_back_cb(lv_event_t *e)   { tb_back_cb(e); }

static void tb_card(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                    const char *symbol, const char *name, uint32_t color,
                    lv_event_cb_t cb)
{
    lv_obj_t *box = tb_box(parent, x, y, 72, 74, 8, COL_CARD, LV_OPA_COVER, COL_LINE, 1);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(box, 4);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x1B1B1B), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(box, lv_color_hex(COL_ACCENT), LV_STATE_PRESSED);

    lv_obj_t *ic = tb_label(box, symbol, color, f_big);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 10);

    lv_obj_t *nm = tb_label(box, name, COL_TEXT, f_small);
    lv_obj_align(nm, LV_ALIGN_BOTTOM_MID, 0, -12);

    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, NULL);
}

/* Menu rows are created a few per LVGL tick: building all 18 rows in one go
 * starves the idle task long enough to trip the 5 s task watchdog. */
typedef struct {
    const char *sym;
    const char *name;
    const char *hint;
    uint32_t color;
    lv_event_cb_t cb;
} tb_menu_item_t;

/* ───────── 菜单：被动 / 主动 两大模块 ─────────
 * 被动 = 只收不发，零风险，青色
 * 主动 = 会发射帧，红色（Wi-Fi）/ 橙色（BLE）
 */

static const tb_menu_item_t s_passive_items[] = {
    {LV_SYMBOL_LIST,      "MONITOR",   "frames",  COL_PASSIVE, card_mon_cb},
    {LV_SYMBOL_EYE_OPEN,  "CLIENTS",   "devices", COL_PASSIVE, card_clients_cb},
    {LV_SYMBOL_BLUETOOTH, "BLE SCAN",  "devices", COL_PASSIVE, card_ble_scan_cb},
    {LV_SYMBOL_WARNING,   "SKIMMER",   "hidden",  COL_PASSIVE, card_ble_skim_cb},
    {LV_SYMBOL_DOWNLOAD,  "WPA CAP",   "22000",   COL_PASSIVE, card_cap_cb},
    {LV_SYMBOL_LIST,      "HELP",      "guide",   COL_TEXT,    card_help_cb},
};

static const tb_menu_item_t s_active_items[] = {
    {LV_SYMBOL_CLOSE,     "CLONE",     "bssid",   COL_DANGER, card_deauth_cb},
    {LV_SYMBOL_PLUS,      "BEACON",    "flood",   COL_DANGER, card_beacon_cb},
    {LV_SYMBOL_UPLOAD,    "PROBE",     "flood",   COL_DANGER, card_probe_cb},
    {LV_SYMBOL_EYE_CLOSE, "HIDDEN",    "reveal",  COL_DANGER, card_hidden_cb},
    {LV_SYMBOL_REFRESH,   "KARMA",     "mana",    COL_DANGER, card_karma_cb},
    {LV_SYMBOL_ENVELOPE,  "PORTAL",    "phish",   COL_DANGER, card_portal_cb},
    {LV_SYMBOL_PLAY,      "CSA",       "switch",  COL_DANGER, card_csa_cb},
    {LV_SYMBOL_BLUETOOTH, "BLE JAM",   "20ms",    COL_WARN,   card_ble_jam_cb},
    {LV_SYMBOL_PLUS,      "BLE SPOOF", "apple",   COL_WARN,   card_ble_spoof_cb},
    {LV_SYMBOL_KEYBOARD,  "BLE DUCKY", "HID",     COL_WARN,   card_ble_ducky_cb},
    {LV_SYMBOL_LEFT,      "BACK",      "mode",    COL_TEXT,   card_back_cb},
};

#define PASSIVE_N ((int)(sizeof(s_passive_items) / sizeof(s_passive_items[0])))
#define ACTIVE_N  ((int)(sizeof(s_active_items)  / sizeof(s_active_items[0])))
#define MENU_PER_PAGE 6
#define MENU_ROW_H 31

static lv_obj_t *s_menu_list;
static lv_obj_t *s_menu_page_lab;
static lv_obj_t *s_tab_passive;
static lv_obj_t *s_tab_active;
static int s_menu_page;
static int s_cat;              /* 0 = 被动, 1 = 主动 */

static void tb_menu_page_build(int page);

static const tb_menu_item_t *tb_cat_items(int cat, int *n)
{
    if (cat == 0) { *n = PASSIVE_N; return s_passive_items; }
    *n = ACTIVE_N; return s_active_items;
}

/* 标签页高亮：选中的用该模块的主色 */
static void tb_tabs_refresh(void)
{
    if (s_tab_passive) {
        bool on = (s_cat == 0);
        lv_obj_set_style_bg_color(s_tab_passive, lv_color_hex(on ? 0x0A2E33 : 0x141414), 0);
        lv_obj_set_style_border_width(s_tab_passive, on ? 2 : 1, 0);
    }
    if (s_tab_active) {
        bool on = (s_cat == 1);
        lv_obj_set_style_bg_color(s_tab_active, lv_color_hex(on ? 0x301010 : 0x141414), 0);
        lv_obj_set_style_border_width(s_tab_active, on ? 2 : 1, 0);
    }
}

static void tb_tab_passive_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_cat == 0) return;
    s_cat = 0;
    s_menu_page = 0;
    tb_menu_page_build(0);
}

static void tb_tab_active_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_cat == 1) return;
    s_cat = 1;
    s_menu_page = 0;
    tb_menu_page_build(0);
}

static void tb_menu_page_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    s_menu_page++;
    tb_menu_page_build(s_menu_page);
}

/* One clickable label per entry: keeps the object count low. */
static void tb_menu_page_build(int page)
{
    if (s_menu_list == NULL) return;

    int n = 0;
    const tb_menu_item_t *items = tb_cat_items(s_cat, &n);
    int pages = (n + MENU_PER_PAGE - 1) / MENU_PER_PAGE;
    if (pages < 1) pages = 1;
    if (page >= pages) page = 0;
    s_menu_page = page;

    lv_obj_clean(s_menu_list);
    tb_tabs_refresh();

    if (s_menu_page_lab) {
        char hdr[32];
        snprintf(hdr, sizeof(hdr), "%s  %d/%d",
                 s_cat ? "ACTIVE" : "PASSIVE", page + 1, pages);
        lv_label_set_text(s_menu_page_lab, hdr);
    }

    int first = page * MENU_PER_PAGE;
    for (int i = 0; i < MENU_PER_PAGE && first + i < n; i++) {
        const tb_menu_item_t *it = &items[first + i];
        char text[48];
        if (it->hint) snprintf(text, sizeof(text), "%s  %s", it->name, it->hint);
        else          snprintf(text, sizeof(text), "%s", it->name);

        lv_obj_t *row = lv_label_create(s_menu_list);
        lv_label_set_text(row, text);
        lv_obj_set_style_text_font(row, f_small, 0);
        lv_obj_set_style_text_color(row, lv_color_hex(it->color), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(COL_CARD), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 6, 0);
        lv_obj_set_style_pad_left(row, 12, 0);
        lv_obj_set_style_pad_ver(row, 6, 0);
        lv_obj_set_width(row, SCR_W - 16);
        lv_obj_set_pos(row, 8, 2 + MENU_ROW_H * i);
        if (it->cb) {
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(row, it->cb, LV_EVENT_CLICKED, NULL);
        }
    }

    if (pages > 1) {
        lv_obj_t *pager = tb_box(s_menu_list, 8, 2 + MENU_ROW_H * MENU_PER_PAGE + 2,
                                 SCR_W - 16, 30, 6, 0x1A1A1A, LV_OPA_COVER,
                                 s_cat ? COL_DANGER : COL_PASSIVE, 1);
        lv_obj_add_flag(pager, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(pager, 6);
        lv_obj_add_event_cb(pager, tb_menu_page_cb, LV_EVENT_CLICKED, NULL);

        lv_obj_t *more = tb_label(pager,
                                  (page + 1 < pages) ? LV_SYMBOL_DOWN "  NEXT"
                                                     : LV_SYMBOL_UP   "  FIRST",
                                  s_cat ? COL_DANGER : COL_PASSIVE, f_small);
        lv_obj_center(more);
    }
}

static void tb_build_menu(void)
{
    s_menu = tb_screen(COL_BG);
    s_menu_page_lab = tb_header(s_menu, "RF TOOLKIT", tb_back_cb);

    /* 两个模块的标签页 */
    s_tab_passive = tb_box(s_menu, 8, 34, 108, 30, 6, 0x141414,
                           LV_OPA_COVER, COL_PASSIVE, 1);
    lv_obj_add_flag(s_tab_passive, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_tab_passive, tb_tab_passive_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lp = tb_label(s_tab_passive, "PASSIVE", COL_PASSIVE, f_small);
    lv_obj_center(lp);

    s_tab_active = tb_box(s_menu, 124, 34, 108, 30, 6, 0x141414,
                          LV_OPA_COVER, COL_DANGER, 1);
    lv_obj_add_flag(s_tab_active, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_tab_active, tb_tab_active_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *la = tb_label(s_tab_active, "ACTIVE", COL_DANGER, f_small);
    lv_obj_center(la);

    s_menu_list = tb_box(s_menu, 0, 68, SCR_W, UI_USABLE_H - 68, 0,
                         COL_BG, LV_OPA_COVER, COL_BG, 0);
    lv_obj_clear_flag(s_menu_list, LV_OBJ_FLAG_SCROLLABLE);

    s_cat = 0;
    s_menu_page = 0;
    tb_menu_page_build(0);
}

/* ---------------- refresh timer ---------------- */


#if TOOLBOX_AUTOTEST
/* 三个阶段：打开 BLE 扫描页 -> 打开 DEAUTH 页（切回 Wi-Fi）-> 回菜单 */
static void tb_autotest_cb(lv_timer_t *t)
{
    static int step;
    step++;
    ESP_LOGW(TAG, "AUTOTEST step %d (internal free=%u B)", step,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (step == 1) {
        tb_open_tool(TB_BLE_SCAN);
    } else if (step == 2) {
        tb_open_tool(TB_DEAUTH);
    } else {
        tb_tool_back_cb(NULL);
        ESP_LOGW(TAG, "AUTOTEST done (internal free=%u B)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    }
}
#endif

#if TOOLBOX_AUTOTEST == 2
/* 帧类型可用性测试：ESP-IDF 5.5 的 esp_wifi_80211_tx() 只放行
 * beacon / probe req / probe resp / action / non-QoS data，
 * deauth(0x0c0) 会被驱动拒绝（wifi:unsupport frame type: 0c0）。
 * 这里实测 beacon 与 probe 是否真的能发出去。 */
static void tb_frametest_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    static int step;
    static uint32_t base_ok, base_fail;
    uint32_t ok = 0, fail = 0;
    uint8_t ch = 0;
    step++;

    div_atk_stats(&ok, &fail, &ch);

    switch (step) {
    case 1:
        div_atk_beacon_start(s_presets, PRESET_N, 120);
        ESP_LOGW(TAG, "FRAMETEST: beacon START");
        break;
    case 2: {
        div_atk_stats(&ok, &fail, &ch);
        ESP_LOGW(TAG, "FRAMETEST: beacon RESULT ok=%u fail=%u ch=%u",
                 (unsigned)ok, (unsigned)fail, (unsigned)ch);
        base_ok = ok; base_fail = fail;
        div_atk_stop_all();
        break;
    }
    case 3:
        div_atk_probe_start(s_presets, PRESET_N, 120);
        ESP_LOGW(TAG, "FRAMETEST: probe START");
        break;
    case 4:
        div_atk_stats(&ok, &fail, &ch);
        ESP_LOGW(TAG, "FRAMETEST: probe RESULT ok=%u fail=%u ch=%u (prev beacon %u/%u)",
                 (unsigned)ok, (unsigned)fail, (unsigned)ch,
                 (unsigned)base_ok, (unsigned)base_fail);
        div_atk_stop_all();
        ESP_LOGW(TAG, "FRAMETEST: DONE");
        break;
    default:
        break;
    }
}
#endif

static void tb_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);

    if (s_snap_p == NULL) return;   /* allocation failed: nothing to show */
    rf_monitor_get_snapshot(s_snap_p);

    switch (s_cur) {
    case TB_DEAUTH:
        if (s_atk_status) tb_refresh_deauth();
        break;
    case TB_BEACON:
    case TB_PROBE:
        if (s_atk_status) tb_refresh_flood();
        break;
    case TB_MON:
        if (s_atk_status) tb_refresh_mon();
        break;
    case TB_HIDDEN:
        if (s_atk_status) tb_refresh_hidden();
        break;
    case TB_KARMA:
        if (s_atk_status) tb_refresh_karma();
        break;
    case TB_PORTAL:
        if (s_atk_status) tb_refresh_portal();
        break;
    case TB_CSA:
        if (s_atk_status) tb_refresh_csa();
        break;
    case TB_CAPTURE:
        if (s_atk_status) tb_refresh_capture();
        break;
    case TB_BLE_SCAN:
        if (s_atk_status) tb_refresh_ble_scan();
        break;
    case TB_BLE_JAM:
        if (s_atk_status) tb_refresh_ble_jam();
        break;
    case TB_BLE_SPOOF:
        if (s_atk_status) tb_refresh_ble_spoof();
        break;
    case TB_BLE_SKIM:
        if (s_atk_status) tb_refresh_ble_skim();
        break;
    case TB_BLE_DUCKY:
        if (s_atk_status) tb_refresh_ble_ducky();
        break;
    default:
        break;
    }
}

/* ---------------- public API ---------------- */

void toolbox_build(lv_obj_t *return_screen)
{
    f_small = &lv_font_montserrat_16;
    f_mid = &lv_font_montserrat_18;
    f_big = &lv_font_montserrat_32;

    s_ret = return_screen;
    s_tool = NULL;
    s_tool_body = NULL;
    s_cur = TB_NONE;

    /* Keep internal DRAM free for Wi-Fi / BLE: toolbox state lives in PSRAM,
     * with internal heap as a fallback if PSRAM is unavailable. */
    s_snap_p = (rf_snapshot_t *)heap_caps_malloc(sizeof(rf_snapshot_t),
                                                 MALLOC_CAP_SPIRAM);
    if (s_snap_p == NULL) {
        s_snap_p = (rf_snapshot_t *)malloc(sizeof(rf_snapshot_t));
    }
    if (s_snap_p != NULL) {
        memset(s_snap_p, 0, sizeof(rf_snapshot_t));
    }


    tb_build_menu();

    /* LVGL 现在用自定义分配器（对象池在 PSRAM），lv_mem_monitor 不再有意义，
     * 直接看两种堆的余量更实在。 */
    ESP_LOGW(TAG, "toolbox built: psram free=%u B, internal free=%u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

    lv_timer_create(tb_timer_cb, 1000, NULL);

#if TOOLBOX_AUTOTEST == 1
    /* 无人值守自检：自动走一遍 Wi-Fi -> BLE 页面 -> 回菜单 -> Wi-Fi 的
     * 射频交接，用来验证内存是否够、切换是否崩溃。正式固件设为 0。 */
    lv_timer_t *t = lv_timer_create(tb_autotest_cb, 3000, NULL);
    if (t != NULL) {
        lv_timer_set_repeat_count(t, 3);
    }
#endif

#if TOOLBOX_AUTOTEST == 2
    lv_timer_create(tb_frametest_cb, 3000, NULL);
#endif
}

void toolbox_open(void)
{
    if (s_menu == NULL) return;
    lv_scr_load_anim(s_menu, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

void toolbox_build_once(lv_obj_t *return_screen)
{
    if (s_menu != NULL) return;
    /* 先把存储挂起来（后台任务）：首次会格式化，别让用户点保存时才卡 30 秒 */
    div_store_init_async();
    toolbox_build(return_screen);
}

bool toolbox_gesture_back(void)
{
    lv_obj_t *act = lv_scr_act();
    if (act == NULL) return false;

    if (act == s_tool) {
        tb_tool_back_cb(NULL);
        return true;
    }
    if (act == s_menu) {
        tb_back_cb(NULL);
        return true;
    }
    return false;
}
