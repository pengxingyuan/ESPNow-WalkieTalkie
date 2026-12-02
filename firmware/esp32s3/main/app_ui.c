/**
 * @file app_ui.c
 * @brief Walkie-talkie UI (LVGL 8.4, portrait 240x320, black + neon-green theme)
 *
 * Layout:
 *   ┌──────────────────────┐ 0
 *   │ [gear] ● NO LINK [bat]85%│ 28  status bar (1px neon-green hairline on top)
 *   ├──────────────────────┤
 *   │     bubble list      │       chat area
 *   ├──────────────────────┤ 250
 *   │ ┌────┐  [OK]  [HI]   │
 *   │ │HOLD│  [COMING][TEXT]│ 320  bottom bar
 *   │ │TALK│                │
 *   └──────┘───────────────┘
 *
 * Style: pure black + neon green (Great Scott Gadgets homepage vibe).
 * Font: LVGL built-in Montserrat 16 (includes LV_SYMBOL_* icons).
 */
#include "app_ui.h"

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <stdlib.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "lvgl.h"

#include "net_link.h"
#include "audio.h"
#include "voice.h"
#include "power.h"
#include "esp_wifi.h"
#include "led.h"
#include "ble_time.h"
#include "rf_monitor.h"
#include "toolbox.h"
#include "app_mode.h"

#include "lv_port_disp.h"
#include "lv_port_indev.h"

static const char *TAG = "APP_UI";

/* ---------------- size (portrait) ---------------- */
#define SCR_W           240
#define SCR_H           320
#define STATUS_H        34
#define TIME_H          22
#define BOTTOM_H        70
#define CHAT_H          (SCR_H - STATUS_H - TIME_H - BOTTOM_H)
#define BUBBLE_MAX_W    196
#define LABEL_MAX_W     176
#define MAX_MESSAGES    40

/* auto standby after 60 s without touch/message/voice */
#define STANDBY_IDLE_MS 60000

/* ---------------- palette: pure black + neon green ---------------- */
#define COL_BG          0x000000
#define COL_BAR         0x080808
#define COL_LINE        0x242424
#define COL_TEXT        0xF2F2F2
#define COL_MUTED       0x8A8A8A
#define COL_ACCENT      0x39FF14
#define COL_WARN        0xFFC53D
#define COL_DANGER      0xFF4D4D
#define COL_TIME        0xFFA500
#define COL_IN_BUBBLE   0x141414
#define COL_IN_BORDER   0x2E2E2E
#define COL_OUT_BUBBLE  0x39FF14

/* ---------------- state ---------------- */
static const lv_font_t *ui_font;
static const lv_font_t *ui_font_big;
static const lv_font_t *ui_font_clock;
static ui_callbacks_t s_cbs;
static ui_link_state_t s_link = UI_LINK_DISCONNECTED;
static uint8_t s_battery = 85;
static uint8_t s_voice_level = 0;
static int s_peer_count = 0;
static uint32_t s_msg_count = 0;

/* main screen */
static lv_obj_t *scr_main;
static lv_obj_t *chat_list;
static lv_obj_t *link_dot;
static lv_obj_t *link_label;
static lv_obj_t *battery_icon;
static lv_obj_t *battery_label;
static lv_obj_t *ptt_btn;
static lv_obj_t *ptt_label;
static lv_obj_t *main_time_lab;

/* pairing screen */
static lv_obj_t *scr_pair;
static lv_obj_t *scr_settings;
static lv_obj_t *vol_label;
static lv_obj_t *bri_label;
static int s_volume = 85;
static int s_brightness = 70;
static lv_obj_t *pair_peer_list;

/* landscape typing screen */
static lv_obj_t *scr_typing;
static lv_obj_t *typing_ta;
static lv_obj_t *s_prev_scr;
static lv_obj_t *settings_name_label;
static lv_obj_t *own_name_label;
static char s_my_name[24] = "NODE";
static int kb_mode; /* 0=message, 1=name, 2=generic prompt, 3=HID 透传 */
/* kb_mode==2 时，用户敲回车后把文本交给谁 */
static void (*s_typing_cb)(const char *text) = NULL;
/* kb_mode==3 时，每按一个键就交给谁（BLE HID） */
static void (*s_key_cb)(const char *key) = NULL;
/* kb_mode==3 时，键盘屏上"断开"按钮按下的动作 */
static void (*s_disc_cb)(void) = NULL;
static lv_obj_t *s_typing_kb;
static lv_obj_t *s_typing_disc;

/* drawing board */
#define DRAW_TOP        34
#define DRAW_H          (SCR_H - DRAW_TOP)
#define DRAW_MAX_POINTS 80
static lv_obj_t *scr_draw;
static lv_obj_t *canvas_draw;
static uint8_t *s_canvas_buf;
static int16_t s_pen_x, s_pen_y;
static int16_t s_remote_x, s_remote_y;
static bool s_remote_have;
static uint8_t s_tx_pts[2 * DRAW_MAX_POINTS];
static uint8_t s_tx_count;
static bool s_tx_first = true;
static uint8_t s_tx_last_nx, s_tx_last_ny;
static bool s_tx_have_last;
static uint32_t s_tx_last_ms;
static uint8_t s_draw_color = 2; /* 1=red 2=green 3=blue */
static lv_obj_t *s_color_btn[3];

/* voice TALK/RX indicator */
static lv_obj_t *voice_ind;
static lv_obj_t *voice_lab;
static lv_obj_t *voice_fill;

/* find / RSSI locator */
#define UI_MAX_PEERS 8
static lv_obj_t *scr_find;
static lv_obj_t *scr_off;
static bool s_standby;
static uint32_t s_standby_ms;
static uint32_t s_last_activity;

/* clock */
static lv_obj_t *scr_clock;
static lv_obj_t *clock_time_lab;
static lv_obj_t *clock_date_lab;
static lv_obj_t *clock_ble_lab;
static lv_timer_t *clock_timer;

/* manual clock set */
static lv_obj_t *scr_clock_set;
static lv_obj_t *clock_field_box[5];
static lv_obj_t *clock_field_lab[5];
static lv_obj_t *clock_field_sel_lab;
static int clock_field_sel;
static int clock_vals[5]; /* year, month, day, hour, minute */

/* passive RF analyzer */
static lv_obj_t *scr_rf;
static lv_obj_t *rf_status_lab;
static lv_obj_t *rf_alert_lab;
static lv_obj_t *rf_mon_btn_lab;
static lv_obj_t *rf_list;
static lv_obj_t *rf_ap_lab[RF_MAX_APS];
static lv_obj_t *rf_bar[13];
static lv_timer_t *rf_timer;
static uint32_t rf_last_scan_tick;
static rf_snapshot_t rf_snap;

static lv_obj_t *find_target_lab;
static lv_obj_t *find_rssi_lab;
static lv_obj_t *find_dist_lab;
static lv_obj_t *find_state_lab;
static lv_obj_t *find_bars[5];
static lv_timer_t *find_timer;
static char s_find_target[24];
static int8_t s_find_rssi;
static int8_t s_find_smooth;
static bool s_find_have_rssi;
static uint32_t s_find_last_update;
static uint32_t s_find_last_beep;
static uint32_t s_find_last_ping;
static ui_peer_t s_ui_peers[UI_MAX_PEERS];
static int s_ui_peer_count;
static char s_find_names[UI_MAX_PEERS][24];
static int s_find_name_count;

/* ---------------- helpers ---------------- */
static void build_draw_screen(void);
static void draw_back_cb(lv_event_t *e);
static void build_voice_indicator(lv_obj_t *parent);
static void open_draw_cb(lv_event_t *e);
static void build_find_screen(void);
static void find_back_cb(lv_event_t *e);
static void find_best_cb(lv_event_t *e);
static void find_peer_cb(lv_event_t *e);
static void find_timer_cb(lv_timer_t *timer);
static void settings_power_cb(lv_event_t *e);
static void standby_wake_cb(lv_event_t *e);
static void build_clock_screen(void);
static void clock_timer_cb(lv_timer_t *timer);
static void settings_clock_cb(lv_event_t *e);
static void build_clock_set_screen(void);
static void clock_set_cb(lv_event_t *e);
static void clock_field_cb(lv_event_t *e);
static void clock_adj_cb(lv_event_t *e);
static void clock_save_cb(lv_event_t *e);
static void clock_set_back_cb(lv_event_t *e);
static void clock_edit_refresh(void);
static void build_rf_screen(void);
static void rf_refresh_cb(lv_timer_t *timer);
static void rf_back_cb(lv_event_t *e);
static void rf_scan_cb(lv_event_t *e);
static void rf_mon_cb(lv_event_t *e);
static void settings_rf_cb(lv_event_t *e);
static void rf_refresh_now(void);
static void settings_tools_cb(lv_event_t *e);

static void style_reset(lv_obj_t *obj)
{
    lv_obj_remove_style_all(obj);
}

/* enlarge the touchable area without changing the visible box size */
static void touch_pad(lv_obj_t *obj, lv_coord_t pad)
{
    lv_obj_set_ext_click_area(obj, pad);
}

static lv_obj_t *make_label(lv_obj_t *parent, const char *text, lv_color_t color,
                            const lv_font_t *font)
{
    lv_obj_t *lab = lv_label_create(parent);
    lv_label_set_text(lab, text);
    lv_obj_set_style_text_color(lab, color, 0);
    lv_obj_set_style_text_font(lab, font ? font : ui_font, 0);
    return lab;
}

static lv_obj_t *make_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                          lv_coord_t w, lv_coord_t h, lv_coord_t radius,
                          lv_color_t bg, lv_opa_t bg_opa,
                          lv_color_t border, lv_coord_t border_w)
{
    lv_obj_t *obj = lv_obj_create(parent);
    style_reset(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_set_style_bg_color(obj, bg, 0);
    lv_obj_set_style_bg_opa(obj, bg_opa, 0);
    lv_obj_set_style_border_width(obj, border_w, 0);
    lv_obj_set_style_border_color(obj, border, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

/* ---------------- main screen ---------------- */
static void link_update_visual(void)
{
    lv_color_t dot;
    switch (s_link) {
    case UI_LINK_CONNECTED:
        dot = lv_color_hex(COL_ACCENT);
        break;
    case UI_LINK_SEARCHING:
        dot = lv_color_hex(COL_WARN);
        break;
    default:
        dot = lv_color_hex(COL_MUTED);
        break;
    }
    lv_obj_set_style_bg_color(link_dot, dot, 0);
}

static void settings_btn_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_settings, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void ptt_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        ui_app_note_activity();
        led_notify_tx();
        lv_label_set_text(ptt_label, "ON\nAIR");
        lv_obj_set_style_bg_opa(ptt_btn, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(ptt_btn, lv_color_hex(COL_ACCENT), 0);
        lv_obj_set_style_border_color(ptt_btn, lv_color_hex(COL_ACCENT), 0);
        lv_obj_set_style_text_color(ptt_label, lv_color_hex(0x000000), 0);
        if (s_cbs.on_ptt_start) {
            s_cbs.on_ptt_start();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        ui_app_note_activity();
        lv_label_set_text(ptt_label, "HOLD\nTALK");
        lv_obj_set_style_bg_opa(ptt_btn, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(ptt_btn, lv_color_hex(COL_ACCENT), 0);
        lv_obj_set_style_text_color(ptt_label, lv_color_hex(COL_TEXT), 0);
        if (s_cbs.on_ptt_stop) {
            s_cbs.on_ptt_stop();
        }
    }
}

static void send_text_internal(const char *text)
{
    if (!text || text[0] == '\0') {
        return;
    }
    ui_app_add_message(text, true);
    led_notify_tx();
    if (s_cbs.on_send_text) {
        s_cbs.on_send_text(text);
    }
}

static void chip_click_cb(lv_event_t *e)
{
    const char *text = (const char *)lv_event_get_user_data(e);
    send_text_internal(text);
}

/* ---------------- landscape typing screen ---------------- */
static void build_typing_screen(void);

static void typing_close(void)
{
    lv_port_disp_set_landscape(false);
    lv_port_indev_set_landscape(false);
    if (s_prev_scr != NULL) {
        lv_scr_load(s_prev_scr);
    }
}

static void typing_confirm(void)
{
    /* HID 透传模式：按键已经实时发出去了，回车不退屏 */
    if (kb_mode == 3) return;

    const char *text = lv_textarea_get_text(typing_ta);
    if (kb_mode == 1) {
        if (text != NULL && text[0] != '\0' && s_cbs.on_name_set != NULL) {
            s_cbs.on_name_set(text);
        }
    } else if (kb_mode == 2) {
        if (text != NULL && text[0] != '\0' && s_typing_cb != NULL) {
            s_typing_cb(text);
        }
    } else if (text != NULL && text[0] != '\0') {
        send_text_internal(text);
    }
    typing_close();
}

/** Free-form text prompt. cb is called only when the user enters non-empty text. */
void ui_app_prompt_text(const char *initial, uint8_t max_len, void (*cb)(const char *text))
{
    if (cb == NULL) return;

    s_typing_cb = cb;
    kb_mode = 2;
    s_prev_scr = lv_scr_act();
    lv_port_disp_set_landscape(true);
    lv_port_indev_set_landscape(true);

    if (scr_typing == NULL) {
        build_typing_screen();
    }
    lv_textarea_set_max_length(typing_ta, max_len);
    lv_textarea_set_text(typing_ta, (initial != NULL) ? initial : "");
    lv_keyboard_set_textarea(s_typing_kb, typing_ta);   /* HID 模式下解绑过，这里绑回来 */
    if (s_typing_disc != NULL) {
        lv_obj_add_flag(s_typing_disc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(typing_ta, 252);
    }
    lv_scr_load(scr_typing);
}

static void typing_kb_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        typing_confirm();
    } else if (code == LV_EVENT_CANCEL) {
        typing_close();
    }
}

static void typing_close_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    typing_close();
}

/** 打开横屏键盘，每次按键实时交给 cb（BLE HID 透传用）。 */
void ui_app_open_hid_keys(void (*cb)(const char *key), void (*disc_cb)(void))
{
    if (cb == NULL) return;

    s_key_cb = cb;
    s_disc_cb = disc_cb;
    kb_mode = 3;
    s_prev_scr = lv_scr_act();
    lv_port_disp_set_landscape(true);
    lv_port_indev_set_landscape(true);

    if (scr_typing == NULL) {
        build_typing_screen();
    }
    lv_textarea_set_max_length(typing_ta, 40);
    lv_textarea_set_text(typing_ta, "");
    /* 不绑 textarea：默认处理器会把 "Ctrl"、布局切换键的文字也插进框里。
     * 回显在 typing_kb_value_cb 里自己做。 */
    lv_keyboard_set_textarea(s_typing_kb, NULL);

    /* 给"断开"按钮腾地方 */
    if (s_typing_disc != NULL) {
        if (s_disc_cb != NULL) {
            lv_obj_set_width(typing_ta, 196);
            lv_obj_clear_flag(s_typing_disc, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_set_width(typing_ta, 252);
            lv_obj_add_flag(s_typing_disc, LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_scr_load(scr_typing);
}

static void typing_disc_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_disc_cb != NULL) s_disc_cb();
}

void ui_app_set_hid_ctrl_armed(bool armed)
{
    if (typing_ta == NULL) return;
    /* 用输入框边框颜色表示 Ctrl 已按下，下一次按键会带上 Ctrl */
    lv_obj_set_style_border_color(typing_ta,
                                  lv_color_hex(armed ? 0xFF5A3C : COL_ACCENT), 0);
}

void ui_app_close_typing(void)
{
    if (scr_typing != NULL && lv_scr_act() == scr_typing) {
        typing_close();
    }
}

bool ui_app_typing_active(void)
{
    return (scr_typing != NULL && lv_scr_act() == scr_typing);
}

/* ───────────────────────── 横屏触摸板（蓝牙鼠标） ─────────────────────────
 *
 * 和输入键盘共用同一套横屏开关（lv_port_disp_set_landscape），所以两者
 * 不能同时开 —— 调用方负责保证这一点。
 *
 * 交互：
 *   拖动     -> 发相对位移（×2 灵敏度，因为这块屏只有 200px 宽）
 *   轻点     -> 左键单击（累计位移 ≤ 3px 才算轻点，否则视为拖动）
 *   左右按钮 -> 完整点击一次
 *   ▲▼      -> 滚轮
 */

static lv_obj_t *scr_mouse;
static lv_obj_t *mouse_pad;
static ui_mouse_cb_t s_mouse_cb;
static lv_coord_t s_mouse_acc;   /* 本次按下的累计位移 */

#define MOUSE_PAD_W 196
#define MOUSE_PAD_H 188

static void mouse_close(void)
{
    lv_port_disp_set_landscape(false);
    lv_port_indev_set_landscape(false);
    if (s_prev_scr != NULL) lv_scr_load(s_prev_scr);
}

static void mouse_pad_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        s_mouse_acc = 0;
        return;
    }

    if (code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_indev_get_act();
        if (indev == NULL || s_mouse_cb.move == NULL) return;

        lv_point_t v;
        lv_indev_get_vect(indev, &v);
        if (v.x == 0 && v.y == 0) return;

        s_mouse_acc += (v.x < 0 ? -v.x : v.x) + (v.y < 0 ? -v.y : v.y);

        int dx = (int)v.x * 2;
        int dy = (int)v.y * 2;
        if (dx > 127) dx = 127;
        if (dx < -127) dx = -127;
        if (dy > 127) dy = 127;
        if (dy < -127) dy = -127;
        s_mouse_cb.move((int8_t)dx, (int8_t)dy);
        return;
    }

    if (code == LV_EVENT_RELEASED) {
        /* 几乎没动 = 轻点 = 左键 */
        if (s_mouse_acc <= 3 && s_mouse_cb.click != NULL) s_mouse_cb.click(1);
    }
}

static void mouse_btn_cb(lv_event_t *e)
{
    intptr_t what = (intptr_t)lv_event_get_user_data(e);
    switch (what) {
    case 0: if (s_mouse_cb.click) s_mouse_cb.click(1); break;    /* LEFT  */
    case 1: if (s_mouse_cb.click) s_mouse_cb.click(2); break;    /* RIGHT */
    case 2: if (s_mouse_cb.wheel) s_mouse_cb.wheel(1);  break;   /* 上滚  */
    case 3: if (s_mouse_cb.wheel) s_mouse_cb.wheel(-1); break;   /* 下滚  */
    default: break;
    }
}

static void mouse_close_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    mouse_close();
}

/* DISC：真的断开连接（由调用方实现），不只是把界面收起来 */
static void mouse_disc_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_mouse_cb.disc != NULL) s_mouse_cb.disc();
}

/* 右侧一个方形按钮 */
static void mouse_btn(lv_obj_t *parent, lv_coord_t y, const char *text,
                      uint32_t color, intptr_t id)
{
    lv_obj_t *b = make_box(parent, 6, y, 100, 40, 10,
                           lv_color_hex(0x141414), LV_OPA_COVER,
                           lv_color_hex(color), 2);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 3);
    lv_obj_t *l = make_label(b, text, lv_color_hex(color), ui_font);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(b, mouse_btn_cb, LV_EVENT_CLICKED, (void *)id);
}

static void build_mouse_screen(void)
{
    scr_mouse = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_mouse, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_mouse, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_mouse, LV_OBJ_FLAG_SCROLLABLE);

    /* 横屏坐标系 320×240 */
    lv_obj_t *title = make_label(scr_mouse, "BT MOUSE", lv_color_hex(COL_ACCENT),
                                 ui_font);
    lv_obj_set_pos(title, 8, 4);

    /* 和键盘页一样：左边 DISC（真的断开），右边 X（只收起界面） */
    lv_obj_t *disc = make_box(scr_mouse, 204, 2, 58, 22, 6,
                              lv_color_hex(0x121212), LV_OPA_COVER,
                              lv_color_hex(0xFF5A3C), 1);
    lv_obj_add_flag(disc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(disc, 3);
    lv_obj_t *dl = make_label(disc, "DISC", lv_color_hex(0xFF5A3C), ui_font);
    lv_obj_align(dl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(disc, mouse_disc_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *x = make_box(scr_mouse, 268, 2, 46, 22, 6,
                           lv_color_hex(0x121212), LV_OPA_COVER,
                           lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(x, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(x, 3);
    lv_obj_t *xl = make_label(x, "X", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_align(xl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(x, mouse_close_cb, LV_EVENT_CLICKED, NULL);

    /* 触摸板 */
    mouse_pad = make_box(scr_mouse, 4, 26, MOUSE_PAD_W, MOUSE_PAD_H, 12,
                         lv_color_hex(0x101010), LV_OPA_COVER,
                         lv_color_hex(COL_LINE), 1);
    lv_obj_add_flag(mouse_pad, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(mouse_pad, LV_OBJ_FLAG_PRESS_LOCK);

    lv_obj_t *pl = make_label(mouse_pad,
                              "TOUCHPAD\ndrag = move   tap = left click",
                              lv_color_hex(0x2E2E2E), ui_font);
    lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, 0);

    lv_obj_add_event_cb(mouse_pad, mouse_pad_cb, LV_EVENT_PRESSED,  NULL);
    lv_obj_add_event_cb(mouse_pad, mouse_pad_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(mouse_pad, mouse_pad_cb, LV_EVENT_RELEASED, NULL);

    /* 右侧按键列 */
    lv_obj_t *col = make_box(scr_mouse, 204, 26, 112, MOUSE_PAD_H, 0,
                             lv_color_hex(COL_BG), LV_OPA_COVER,
                             lv_color_hex(COL_BG), 0);
    mouse_btn(col, 0,   "LEFT",  COL_DANGER, 0);
    mouse_btn(col, 48,  "RIGHT", COL_WARN,   1);
    mouse_btn(col, 108, LV_SYMBOL_UP,   COL_ACCENT, 2);
    mouse_btn(col, 146, LV_SYMBOL_DOWN, COL_ACCENT, 3);
}

void ui_app_open_mouse(const ui_mouse_cb_t *cb)
{
    if (cb == NULL) return;

    s_mouse_cb = *cb;
    s_prev_scr = lv_scr_act();
    lv_port_disp_set_landscape(true);
    lv_port_indev_set_landscape(true);

    if (scr_mouse == NULL) {
        build_mouse_screen();
    }
    lv_scr_load(scr_mouse);
}

void ui_app_close_mouse(void)
{
    if (scr_mouse != NULL && lv_scr_act() == scr_mouse) {
        mouse_close();
    }
}

bool ui_app_mouse_active(void)
{
    return (scr_mouse != NULL && lv_scr_act() == scr_mouse);
}

/* 只在 HID 透传模式下转发按键；其它模式让 LVGL 的默认处理继续往 textarea 写字 */
static void typing_kb_value_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (kb_mode != 3 || s_key_cb == NULL || s_typing_kb == NULL) return;

    uint16_t id = lv_keyboard_get_selected_btn(s_typing_kb);
    const char *txt = lv_btnmatrix_get_btn_text(s_typing_kb, id);
    if (txt == NULL) return;

    /* 自己补回显（textarea 没绑，LVGL 不会替我们写） */
    if (txt[1] == '\0') {
        lv_textarea_add_text(typing_ta, txt);
    } else if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0) {
        lv_textarea_del_char(typing_ta);
    }

    s_key_cb(txt);
}

static void open_typing(int mode, const char *initial)
{
    kb_mode = mode;
    s_prev_scr = lv_scr_act();
    lv_port_disp_set_landscape(true);
    lv_port_indev_set_landscape(true);

    if (scr_typing == NULL) {
        build_typing_screen();
    }
    lv_textarea_set_max_length(typing_ta, (mode == 1) ? 23 : 48);
    lv_textarea_set_text(typing_ta, (initial != NULL) ? initial : "");
    lv_keyboard_set_textarea(s_typing_kb, typing_ta);   /* HID 模式下解绑过，这里绑回来 */
    if (s_typing_disc != NULL) {
        lv_obj_add_flag(s_typing_disc, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(typing_ta, 252);
    }
    lv_scr_load(scr_typing);
}

static void open_keyboard_msg_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    open_typing(0, "");
}

static void open_draw_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_draw, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void open_keyboard_name_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    open_typing(1, s_my_name);
}

/* ── 自定义键盘布局：左下角那颗从"收起键盘"换成 Ctrl ──
 *
 * LVGL 默认布局左下角是 LV_SYMBOL_KEYBOARD（按下等于取消），这里换成 Ctrl。
 * lv_keyboard_set_map() 写的是**全局** kb_map[]，所以设一次就持久生效，
 * 切大小写/符号布局也不会变回去。
 *
 * 注意：默认处理器对不认识的键会把文字插进 textarea，所以 HID 模式下
 * 干脆不绑 textarea（见 ui_app_open_hid_keys），回显由我们自己补。 */
static const char * const kb_map_lc[] = {
    "1#", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", LV_SYMBOL_BACKSPACE, "\n",
    "ABC", "a", "s", "d", "f", "g", "h", "j", "k", "l", LV_SYMBOL_NEW_LINE, "\n",
    "_", "-", "z", "x", "c", "v", "b", "n", "m", ".", ",", ":", "\n",
    "Ctrl", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const char * const kb_map_uc[] = {
    "1#", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "A", "S", "D", "F", "G", "H", "J", "K", "L", LV_SYMBOL_NEW_LINE, "\n",
    "_", "-", "Z", "X", "C", "V", "B", "N", "M", ".", ",", ":", "\n",
    "Ctrl", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

static const char * const kb_map_sp[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "abc", "+", "&", "/", "*", "=", "%", "!", "?", "#", "<", ">", "\n",
    "\\", "@", "$", "(", ")", "{", "}", "[", "]", ";", "\"", "'", "\n",
    "Ctrl", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

/* 宽度表和默认布局保持一致，按键位置不变 */
#define LV_KB_BTN_T(w)  (LV_BTNMATRIX_CTRL_CHECKED | (w))

static const lv_btnmatrix_ctrl_t kb_ctrl_lc[] = {
    LV_KEYBOARD_CTRL_BTN_FLAGS | 5, LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_BTNMATRIX_CTRL_CHECKED | 7,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 6, LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_BTNMATRIX_CTRL_CHECKED | 7,
    LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1),
    LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_BTNMATRIX_CTRL_CHECKED | 2, 6, LV_BTNMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BTN_FLAGS | 2
};

static const lv_btnmatrix_ctrl_t kb_ctrl_uc[] = {
    LV_KEYBOARD_CTRL_BTN_FLAGS | 5, LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_KB_BTN_T(4), LV_BTNMATRIX_CTRL_CHECKED | 7,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 6, LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_KB_BTN_T(3), LV_BTNMATRIX_CTRL_CHECKED | 7,
    LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | LV_KB_BTN_T(1),
    LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_BTNMATRIX_CTRL_CHECKED | 2, 6, LV_BTNMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BTN_FLAGS | 2
};

static const lv_btnmatrix_ctrl_t kb_ctrl_sp[] = {
    LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_BTNMATRIX_CTRL_CHECKED | 2,
    LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1),
    LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1), LV_KB_BTN_T(1),
    LV_KEYBOARD_CTRL_BTN_FLAGS | 2, LV_BTNMATRIX_CTRL_CHECKED | 2, 6, LV_BTNMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BTN_FLAGS | 2
};

static void apply_boot_kb_maps(void)
{
    lv_keyboard_set_map(s_typing_kb, LV_KEYBOARD_MODE_TEXT_LOWER, kb_map_lc, kb_ctrl_lc);
    lv_keyboard_set_map(s_typing_kb, LV_KEYBOARD_MODE_TEXT_UPPER, kb_map_uc, kb_ctrl_uc);
    lv_keyboard_set_map(s_typing_kb, LV_KEYBOARD_MODE_SPECIAL,    kb_map_sp, kb_ctrl_sp);
}

static void build_typing_screen(void)
{
    scr_typing = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_typing, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_typing, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_typing, LV_OBJ_FLAG_SCROLLABLE);

    typing_ta = lv_textarea_create(scr_typing);
    lv_obj_set_pos(typing_ta, 8, 8);
    lv_obj_set_size(typing_ta, 252, 36);
    lv_textarea_set_one_line(typing_ta, true);
    lv_textarea_set_max_length(typing_ta, 48);
    lv_textarea_set_placeholder_text(typing_ta, "type...");
    lv_obj_set_style_text_font(typing_ta, ui_font, 0);
    lv_obj_set_style_text_color(typing_ta, lv_color_hex(COL_TEXT), 0);
    lv_obj_set_style_bg_color(typing_ta, lv_color_hex(0x121212), 0);
    lv_obj_set_style_border_color(typing_ta, lv_color_hex(COL_ACCENT), 0);

    /* 断开按钮：只在 HID 模式下显示，位置在 X 左边 */
    s_typing_disc = make_box(scr_typing, 206, 8, 58, 36, 6,
                             lv_color_hex(0x121212), LV_OPA_COVER,
                             lv_color_hex(0xFF5A3C), 1);
    lv_obj_add_flag(s_typing_disc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_typing_disc, LV_OBJ_FLAG_HIDDEN);   /* 默认不显示 */
    lv_obj_t *disc_lab = make_label(s_typing_disc, "DISC",
                                    lv_color_hex(0xFF5A3C), ui_font);
    lv_obj_align(disc_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(s_typing_disc, typing_disc_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *close_btn = make_box(scr_typing, 272, 8, 40, 36, 6,
                                   lv_color_hex(0x121212), LV_OPA_COVER,
                                   lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(close_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *close_lab = make_label(close_btn, "X", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_align(close_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(close_btn, typing_close_cb, LV_EVENT_CLICKED, NULL);

    s_typing_kb = lv_keyboard_create(scr_typing);
    lv_obj_set_size(s_typing_kb, 320, 190);
    lv_obj_align(s_typing_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(s_typing_kb, typing_ta);
    lv_keyboard_set_mode(s_typing_kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    apply_boot_kb_maps();          /* 左下角换成 Ctrl */
    lv_obj_add_event_cb(s_typing_kb, typing_kb_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(s_typing_kb, typing_kb_cb, LV_EVENT_CANCEL, NULL);
    /* HID 透传模式靠这个拿每一次按键 */
    lv_obj_add_event_cb(s_typing_kb, typing_kb_value_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

static lv_obj_t *make_chip(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                           lv_coord_t w, lv_coord_t h, const char *text,
                           lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *chip = make_box(parent, x, y, w, h, 6,
                              lv_color_hex(0x0D0D0D), LV_OPA_COVER,
                              lv_color_hex(COL_LINE), 1);
    lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *lab = make_label(chip, text, lv_color_hex(COL_TEXT), ui_font);
    lv_obj_align(lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(chip, cb, LV_EVENT_CLICKED, user_data);
    lv_obj_set_ext_click_area(chip, 4);
    /* pressed state: neon-green fill so taps feel responsive */
    lv_obj_set_style_bg_color(chip, lv_color_hex(COL_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_text_color(chip, lv_color_hex(0x000000), LV_STATE_PRESSED);
    return chip;
}

static void build_status_bar(lv_obj_t *parent)
{
    /* neon-green hairline on top */
    make_box(parent, 0, 0, SCR_W, 1, 0, lv_color_hex(COL_ACCENT), LV_OPA_COVER,
             lv_color_hex(COL_ACCENT), 0);

    lv_obj_t *bar = make_box(parent, 0, 1, SCR_W, STATUS_H - 1, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    /* settings entry: bigger box + extra click area for the 3D case lip */
    lv_obj_t *gear = make_box(bar, 0, 0, 38, 34, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(gear, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(gear, 6);
    lv_obj_t *gear_lab = make_label(gear, LV_SYMBOL_SETTINGS, lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_align(gear_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(gear, settings_btn_cb, LV_EVENT_CLICKED, NULL);

    /* link dot + peer name */
    link_dot = make_box(bar, 42, 13, 8, 8, 4, lv_color_hex(COL_MUTED),
                        LV_OPA_COVER, lv_color_hex(COL_MUTED), 0);
    link_label = make_label(bar, "NO LINK", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(link_label, 54, 6);
    lv_obj_set_width(link_label, 102);
    lv_label_set_long_mode(link_label, LV_LABEL_LONG_DOT);

    /* battery */
    battery_icon = make_label(bar, LV_SYMBOL_BATTERY_3, lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_set_pos(battery_icon, 158, 5);
    battery_label = make_label(bar, "85%", lv_color_hex(COL_TEXT), ui_font);
    lv_obj_align(battery_label, LV_ALIGN_RIGHT_MID, -6, 0);
}

static void build_chat_list(lv_obj_t *parent)
{
    chat_list = make_box(parent, 0, STATUS_H + TIME_H, SCR_W, CHAT_H, 0,
                         lv_color_hex(COL_BG), LV_OPA_COVER,
                         lv_color_hex(COL_BG), 0);
    lv_obj_set_style_pad_all(chat_list, 8, 0);
    lv_obj_set_style_pad_row(chat_list, 6, 0);
    lv_obj_set_flex_flow(chat_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(chat_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    /* make_box() clears SCROLLABLE; chat must scroll to keep newest visible */
    lv_obj_add_flag(chat_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(chat_list, 8, 0);
    lv_obj_set_scroll_dir(chat_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(chat_list, LV_SCROLLBAR_MODE_ON);
}

static void build_bottom_bar(lv_obj_t *parent)
{
    lv_obj_t *bar = make_box(parent, 0, SCR_H - BOTTOM_H, SCR_W, BOTTOM_H, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);

    /* PTT: black circle + neon-green outline; pressed = green fill + black text */
    ptt_btn = make_box(bar, 8, 5, 60, 60, 30, lv_color_hex(0x0A0A0A), LV_OPA_TRANSP,
                       lv_color_hex(COL_ACCENT), 2);
    lv_obj_add_flag(ptt_btn, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(ptt_btn, 4);
    ptt_label = make_label(ptt_btn, "HOLD\nTALK", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_set_style_text_align(ptt_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ptt_label, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(ptt_btn, ptt_event_cb, LV_EVENT_ALL, NULL);

    /* 2x2 quick chips */
    make_chip(bar, 74, 2, 78, 30, "OK", chip_click_cb, (void *)"OK");
    make_chip(bar, 156, 2, 78, 30, "FIND", find_best_cb, NULL);
    make_chip(bar, 74, 34, 78, 30, "DRAW", open_draw_cb, NULL);
    make_chip(bar, 156, 34, 78, 30, LV_SYMBOL_KEYBOARD " TEXT",
              open_keyboard_msg_cb, NULL);
}

/* ---------------- settings screen (volume / brightness) ---------------- */
static void settings_refresh_labels(void)
{
    if (vol_label != NULL) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d%%", s_volume);
        lv_label_set_text(vol_label, buf);
    }
    if (bri_label != NULL) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d%%", s_brightness);
        lv_label_set_text(bri_label, buf);
    }
}

static void settings_set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    s_volume = v;
    settings_refresh_labels();
    if (s_cbs.on_volume_set != NULL) {
        s_cbs.on_volume_set(v);
    }
}

static void settings_set_brightness(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    s_brightness = v;
    settings_refresh_labels();
    if (s_cbs.on_brightness_set != NULL) {
        s_cbs.on_brightness_set(v);
    }
}

static void vol_minus_cb(lv_event_t *e) { LV_UNUSED(e); settings_set_volume(s_volume - 10); }
static void vol_plus_cb(lv_event_t *e) { LV_UNUSED(e); settings_set_volume(s_volume + 10); }
static void bri_minus_cb(lv_event_t *e) { LV_UNUSED(e); settings_set_brightness(s_brightness - 10); }
static void bri_plus_cb(lv_event_t *e) { LV_UNUSED(e); settings_set_brightness(s_brightness + 10); }

static void settings_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_main, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void settings_nodes_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_pair, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void settings_draw_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_draw, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void standby_wake_now(void)
{
    if (!s_standby) return;
    s_standby = false;
    s_last_activity = lv_tick_get();
    esp_wifi_set_ps(WIFI_PS_NONE);
    power_set_backlight(s_brightness);
    audio_set_volume(s_volume);
    led_set_standby(false);
    lv_scr_load_anim(scr_main, LV_SCR_LOAD_ANIM_MOVE_LEFT, 150, 0, false);
}

static void standby_enter(void)
{
    if (s_standby || scr_off == NULL) return;
    s_standby = true;
    s_standby_ms = lv_tick_get();
    s_last_activity = s_standby_ms;
    /* Keep the radio awake while the screen is off so an incoming PTT frame
     * can wake the display immediately. Modem sleep was dropping voice. */
    esp_wifi_set_ps(WIFI_PS_NONE);
    power_set_backlight(0);
    audio_set_volume(0);
    led_set_standby(true);
    lv_scr_load(scr_off);
    ESP_LOGI(TAG, "standby: screen/audio off, wifi awake for PTT wake");
}

static void settings_power_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    standby_enter();
}

static void standby_wake_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!s_standby) return;
    if (lv_tick_get() - s_standby_ms < 800) return; /* ignore the tap that powered off */
    standby_wake_now();
    ESP_LOGI(TAG, "standby: wake");
}

static void clock_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_settings, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void clock_timer_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (clock_time_lab == NULL) return;

    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    char time_buf[16];
    char date_buf[24];

    if (now < 1600000000) {
        lv_label_set_text(clock_time_lab, "--:--:--");
        lv_label_set_text(clock_date_lab, "NO TIME");
        if (main_time_lab != NULL) lv_label_set_text(main_time_lab, "--:--:--");
    } else {
        strftime(time_buf, sizeof(time_buf), "%H:%M:%S", &tm_now);
        strftime(date_buf, sizeof(date_buf), "%Y-%m-%d", &tm_now);
        lv_label_set_text(clock_time_lab, time_buf);
        lv_label_set_text(clock_date_lab, date_buf);
        if (main_time_lab != NULL) lv_label_set_text(main_time_lab, time_buf);
    }
    lv_label_set_text(clock_ble_lab,
                      ble_time_time_valid() ? "SYNCED" : "WAITING");
}

static void build_clock_screen(void)
{
    scr_clock = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_clock, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_clock, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_clock, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_clock, 0, 0, SCR_W, 32, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 32, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, clock_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "CLOCK", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *set = make_box(bar, 176, 1, 62, 30, 6, lv_color_hex(0x121212),
                             LV_OPA_COVER, lv_color_hex(COL_TIME), 1);
    lv_obj_add_flag(set, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(set, 4);
    lv_obj_t *set_lab = make_label(set, "SET", lv_color_hex(COL_TIME), ui_font);
    lv_obj_align(set_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(set, clock_set_cb, LV_EVENT_CLICKED, NULL);

    clock_time_lab = make_label(scr_clock, "--:--:--", lv_color_hex(COL_ACCENT), ui_font_clock);
    lv_obj_set_width(clock_time_lab, SCR_W);
    lv_obj_set_style_text_align(clock_time_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(clock_time_lab, 0, 58);

    clock_date_lab = make_label(scr_clock, "NO TIME", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_set_width(clock_date_lab, SCR_W);
    lv_obj_set_style_text_align(clock_date_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(clock_date_lab, 0, 112);

    clock_ble_lab = make_label(scr_clock, "WAITING", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(clock_ble_lab, SCR_W);
    lv_obj_set_style_text_align(clock_ble_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(clock_ble_lab, 0, 152);

    lv_obj_t *hint1 = make_label(scr_clock, "BLE: ESPNow-Clock", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint1, SCR_W);
    lv_obj_set_style_text_align(hint1, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint1, 0, 205);

    lv_obj_t *hint2 = make_label(scr_clock, "nRF Connect: WRITE", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint2, SCR_W);
    lv_obj_set_style_text_align(hint2, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint2, 0, 230);

    lv_obj_t *hint3 = make_label(scr_clock, "RX: T<epoch>", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint3, SCR_W);
    lv_obj_set_style_text_align(hint3, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint3, 0, 255);

    clock_timer_cb(NULL);
}

static void settings_clock_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_clock, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

/* ---------------- manual clock set ---------------- */
static int clock_days_in_month(int year, int month)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 31;
    int d = days[month - 1];
    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) {
        d = 29;
    }
    return d;
}

static void clock_edit_defaults(void)
{
    time_t now = time(NULL);
    struct tm tm_now;
    if (now >= 1600000000) {
        localtime_r(&now, &tm_now);
        clock_vals[0] = tm_now.tm_year + 1900;
        clock_vals[1] = tm_now.tm_mon + 1;
        clock_vals[2] = tm_now.tm_mday;
        clock_vals[3] = tm_now.tm_hour;
        clock_vals[4] = tm_now.tm_min;
        return;
    }

    /* No RTC yet: start near the firmware build date so the user only has to
     * adjust the clock, not type a whole date from 1970. */
    int year = 2026, month = 1, day = 1, hour = 0, minute = 0;
    char mon[4] = {0};
    int bday = 1, byear = 2026;
    if (sscanf(__DATE__, "%3s %d %d", mon, &bday, &byear) == 3) {
        static const char *names[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        for (int i = 0; i < 12; i++) {
            if (strcmp(mon, names[i]) == 0) {
                month = i + 1;
                break;
            }
        }
        year = byear;
        day = bday;
    }
    int bh = 0, bm = 0, bs = 0;
    if (sscanf(__TIME__, "%d:%d:%d", &bh, &bm, &bs) == 3) {
        hour = bh;
        minute = bm;
    }
    clock_vals[0] = year;
    clock_vals[1] = month;
    clock_vals[2] = day;
    clock_vals[3] = hour;
    clock_vals[4] = minute;
}

static void clock_edit_refresh(void)
{
    char buf[4][8];
    snprintf(buf[0], sizeof(buf[0]), "%04d", clock_vals[0]);
    snprintf(buf[1], sizeof(buf[1]), "%02d", clock_vals[1]);
    snprintf(buf[2], sizeof(buf[2]), "%02d", clock_vals[2]);
    snprintf(buf[3], sizeof(buf[3]), "%02d", clock_vals[3]);
    char minute_buf[8];
    snprintf(minute_buf, sizeof(minute_buf), "%02d", clock_vals[4]);

    const char *texts[5] = {buf[0], buf[1], buf[2], buf[3], minute_buf};
    for (int i = 0; i < 5; i++) {
        lv_label_set_text(clock_field_lab[i], texts[i]);
        bool sel = (i == clock_field_sel);
        lv_obj_set_style_border_width(clock_field_box[i], sel ? 2 : 1, 0);
        lv_obj_set_style_border_color(clock_field_box[i],
                                      sel ? lv_color_hex(COL_TIME) : lv_color_hex(COL_LINE), 0);
    }

    static const char *names[5] = {"YEAR", "MONTH", "DAY", "HOUR", "MINUTE"};
    if (clock_field_sel_lab != NULL) {
        lv_label_set_text(clock_field_sel_lab, names[clock_field_sel]);
    }
}

static void clock_field_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx > 4) return;
    clock_field_sel = idx;
    clock_edit_refresh();
}

static void clock_adj(int delta)
{
    int *v = &clock_vals[clock_field_sel];
    switch (clock_field_sel) {
    case 0:
        *v += delta;
        if (*v < 2020) *v = 2020;
        if (*v > 2099) *v = 2099;
        break;
    case 1:
        *v += delta;
        if (*v < 1) *v = 12;
        if (*v > 12) *v = 1;
        break;
    case 2: {
        int dim = clock_days_in_month(clock_vals[0], clock_vals[1]);
        *v += delta;
        if (*v < 1) *v = dim;
        if (*v > dim) *v = 1;
        break;
    }
    case 3:
        *v += delta;
        if (*v < 0) *v = 23;
        if (*v > 23) *v = 0;
        break;
    case 4:
        *v += delta;
        if (*v < 0) *v = 59;
        if (*v > 59) *v = 0;
        break;
    default:
        break;
    }
    clock_edit_refresh();
}

static void clock_adj_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    clock_adj(delta);
}

static void clock_set_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_clock, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void clock_save_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    struct tm t = {0};
    t.tm_year = clock_vals[0] - 1900;
    t.tm_mon = clock_vals[1] - 1;
    t.tm_mday = clock_vals[2];
    t.tm_hour = clock_vals[3];
    t.tm_min = clock_vals[4];
    t.tm_sec = 0;
    t.tm_isdst = -1;
    time_t epoch = mktime(&t);
    if (epoch < 1600000000) {
        lv_label_set_text(clock_field_sel_lab, "INVALID DATE");
        return;
    }
    ble_time_set_epoch((uint32_t)epoch);
    clock_timer_cb(NULL);
    lv_scr_load_anim(scr_clock, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void clock_set_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    clock_edit_defaults();
    clock_field_sel = 4;
    clock_edit_refresh();
    lv_scr_load_anim(scr_clock_set, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void build_clock_set_screen(void)
{
    scr_clock_set = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_clock_set, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_clock_set, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_clock_set, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_clock_set, 0, 0, SCR_W, 32, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 32, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, clock_set_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "SET TIME", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *save = make_box(bar, 176, 1, 62, 30, 6, lv_color_hex(0x121212),
                              LV_OPA_COVER, lv_color_hex(COL_TIME), 1);
    lv_obj_add_flag(save, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(save, 4);
    lv_obj_t *sl = make_label(save, "SAVE", lv_color_hex(COL_TIME), ui_font);
    lv_obj_align(sl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(save, clock_save_cb, LV_EVENT_CLICKED, NULL);

    const lv_coord_t xs[5] = {6, 64, 104, 148, 188};
    const lv_coord_t ws[5] = {50, 34, 34, 34, 34};
    for (int i = 0; i < 5; i++) {
        clock_field_box[i] = make_box(scr_clock_set, xs[i], 58, ws[i], 38, 5,
                                      lv_color_hex(0x121212), LV_OPA_COVER,
                                      lv_color_hex(COL_LINE), 1);
        lv_obj_add_flag(clock_field_box[i], LV_OBJ_FLAG_CLICKABLE);
        touch_pad(clock_field_box[i], 2);
        clock_field_lab[i] = make_label(clock_field_box[i], "--", lv_color_hex(COL_TEXT), ui_font_big);
        lv_obj_align(clock_field_lab[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_event_cb(clock_field_box[i], clock_field_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)i);
    }
    lv_obj_t *dash1 = make_label(scr_clock_set, "-", lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_set_pos(dash1, 56, 66);
    lv_obj_t *dash2 = make_label(scr_clock_set, "-", lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_set_pos(dash2, 98, 66);
    lv_obj_t *colon = make_label(scr_clock_set, ":", lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_set_pos(colon, 183, 66);

    clock_field_sel_lab = make_label(scr_clock_set, "MINUTE", lv_color_hex(COL_TIME), ui_font_big);
    lv_obj_set_width(clock_field_sel_lab, SCR_W);
    lv_obj_set_style_text_align(clock_field_sel_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(clock_field_sel_lab, 0, 108);

    lv_obj_t *minus = make_box(scr_clock_set, 40, 138, 70, 60, 8, lv_color_hex(0x121212),
                               LV_OPA_COVER, lv_color_hex(COL_ACCENT), 2);
    lv_obj_add_flag(minus, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(minus, 4);
    lv_obj_t *ml = make_label(minus, "-", lv_color_hex(COL_ACCENT), ui_font_clock);
    lv_obj_align(ml, LV_ALIGN_CENTER, 0, -2);
    lv_obj_add_event_cb(minus, clock_adj_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);

    lv_obj_t *plus = make_box(scr_clock_set, 130, 138, 70, 60, 8, lv_color_hex(0x121212),
                              LV_OPA_COVER, lv_color_hex(COL_ACCENT), 2);
    lv_obj_add_flag(plus, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(plus, 4);
    lv_obj_t *pl = make_label(plus, "+", lv_color_hex(COL_ACCENT), ui_font_clock);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, -2);
    lv_obj_add_event_cb(plus, clock_adj_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);

    lv_obj_t *hint1 = make_label(scr_clock_set, "TAP A FIELD, THEN -/+", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint1, SCR_W);
    lv_obj_set_style_text_align(hint1, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint1, 0, 222);

    lv_obj_t *hint2 = make_label(scr_clock_set, "SAVE = BROADCAST TO PEERS", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint2, SCR_W);
    lv_obj_set_style_text_align(hint2, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint2, 0, 248);

    clock_edit_defaults();
    clock_field_sel = 4;
    clock_edit_refresh();
}

/* ---------------- passive RF analyzer ---------------- */
static const char *rf_auth_name(wifi_auth_mode_t m)
{
    switch (m) {
    case WIFI_AUTH_OPEN: return "OPEN";
    case WIFI_AUTH_WEP: return "WEP";
    case WIFI_AUTH_WPA_PSK: return "WPA";
    case WIFI_AUTH_WPA2_PSK: return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK: return "WPA/WPA2";
    case WIFI_AUTH_WPA3_PSK: return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK: return "WPA2/WPA3";
    default: return "?";
    }
}

static int rf_rssi_cmp(const void *a, const void *b)
{
    const rf_ap_t *aa = (const rf_ap_t *)a;
    const rf_ap_t *bb = (const rf_ap_t *)b;
    return (int)bb->rssi - (int)aa->rssi;
}

static void rf_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    rf_monitor_set_monitor(false);
    lv_scr_load_anim(scr_settings, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void rf_scan_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    rf_last_scan_tick = lv_tick_get();
    rf_monitor_request_scan();
    lv_label_set_text(rf_status_lab, "SCANNING...");
}

static void rf_mon_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    bool on = !rf_snap.monitor;
    rf_monitor_set_monitor(on);
    lv_label_set_text(rf_mon_btn_lab, on ? "MON ON" : "MON OFF");
}

static void settings_rf_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    rf_monitor_set_monitor(true);
    rf_last_scan_tick = lv_tick_get();
    rf_monitor_request_scan();
    lv_scr_load_anim(scr_rf, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);
}

static void settings_tools_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    /* Hand the radio over to the toolkit (mode switch owns the handoff). */
    app_mode_enter(APP_MODE_TOOLKIT);
}

static void rf_refresh_now(void)
{
    if (scr_rf == NULL) return;
    rf_monitor_get_snapshot(&rf_snap);

    char buf[64];
    if (rf_snap.scanning) {
        lv_label_set_text(rf_status_lab, "SCANNING...");
    } else {
        char chbuf[4];
        if (rf_snap.channel) {
            snprintf(chbuf, sizeof(chbuf), "%d", rf_snap.channel);
        } else {
            snprintf(chbuf, sizeof(chbuf), "-");
        }
        snprintf(buf, sizeof(buf), "AP:%d  CH:%s  MON:%s",
                 rf_snap.ap_count, chbuf,
                 rf_snap.monitor ? "ON" : "OFF");
        lv_label_set_text(rf_status_lab, buf);
    }
    lv_label_set_text(rf_mon_btn_lab, rf_snap.monitor ? "MON ON" : "MON OFF");

    uint32_t counts[14] = {0};
    for (int i = 0; i < rf_snap.ap_count; i++) {
        uint8_t ch = rf_snap.aps[i].channel;
        if (ch >= 1 && ch <= 13) counts[ch]++;
    }
    uint32_t max_count = 1;
    for (int ch = 1; ch <= 13; ch++) {
        if (counts[ch] > max_count) max_count = counts[ch];
    }
    const lv_coord_t base = 118;
    for (int i = 0; i < 13; i++) {
        uint32_t c = counts[i + 1];
        lv_coord_t h = c ? (lv_coord_t)(4 + (c * 58) / max_count) : 2;
        lv_obj_set_height(rf_bar[i], h);
        lv_obj_set_y(rf_bar[i], base - h);
        lv_obj_set_style_bg_color(rf_bar[i],
                                  lv_color_hex(c ? COL_ACCENT : COL_LINE), 0);
    }

    if (rf_snap.alert_deauth) {
        snprintf(buf, sizeof(buf), "ALERT: DEAUTH %lu/s", (unsigned long)rf_snap.deauth_rate);
        lv_obj_set_style_text_color(rf_alert_lab, lv_color_hex(COL_DANGER), 0);
    } else if (rf_snap.alert_beacon) {
        snprintf(buf, sizeof(buf), "ALERT: BEACON %lu/s", (unsigned long)rf_snap.beacon_rate);
        lv_obj_set_style_text_color(rf_alert_lab, lv_color_hex(COL_WARN), 0);
    } else {
        snprintf(buf, sizeof(buf), "PASSIVE / OK  D:%lu/s B:%lu/s",
                 (unsigned long)rf_snap.deauth_rate,
                 (unsigned long)rf_snap.beacon_rate);
        lv_obj_set_style_text_color(rf_alert_lab, lv_color_hex(COL_MUTED), 0);
    }
    lv_label_set_text(rf_alert_lab, buf);

    rf_ap_t sorted[RF_MAX_APS];
    int n = rf_snap.ap_count;
    if (n > RF_MAX_APS) n = RF_MAX_APS;
    if (n > 0) {
        memcpy(sorted, rf_snap.aps, sizeof(rf_ap_t) * (size_t)n);
        qsort(sorted, (size_t)n, sizeof(rf_ap_t), rf_rssi_cmp);
    }
    for (int i = 0; i < RF_MAX_APS; i++) {
        if (i < n) {
            const rf_ap_t *ap = &sorted[i];
            const char *name = (ap->ssid[0] != '\0') ? ap->ssid : "(hidden)";
            snprintf(buf, sizeof(buf), "%.9s  %ddBm  CH%d  %s",
                     name, (int)ap->rssi, ap->channel, rf_auth_name(ap->auth));
            lv_label_set_text(rf_ap_lab[i], buf);
        } else {
            lv_label_set_text(rf_ap_lab[i], "");
        }
    }
}

static void rf_refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (scr_rf == NULL || lv_scr_act() != scr_rf) return;

    if (!rf_snap.scanning && lv_tick_get() - rf_last_scan_tick >= 15000) {
        rf_last_scan_tick = lv_tick_get();
        rf_monitor_request_scan();
    }
    rf_refresh_now();
}

static void build_rf_screen(void)
{
    scr_rf = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_rf, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_rf, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_rf, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_rf, 0, 0, SCR_W, 32, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 32, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, rf_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "RF SCAN", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    rf_status_lab = make_label(scr_rf, "AP:0  CH:-  MON:OFF", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(rf_status_lab, SCR_W);
    lv_obj_set_style_text_align(rf_status_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(rf_status_lab, 0, 36);

    for (int i = 0; i < 13; i++) {
        rf_bar[i] = make_box(scr_rf, 8 + i * 17, 116, 14, 2, 0,
                             lv_color_hex(COL_LINE), LV_OPA_COVER,
                             lv_color_hex(COL_BG), 0);
        lv_obj_clear_flag(rf_bar[i], LV_OBJ_FLAG_CLICKABLE);
    }
    const int marks[5] = {1, 4, 7, 10, 13};
    for (int i = 0; i < 5; i++) {
        char chbuf[4];
        snprintf(chbuf, sizeof(chbuf), "%d", marks[i]);
        lv_obj_t *lab = make_label(scr_rf, chbuf, lv_color_hex(COL_MUTED), ui_font);
        lv_obj_set_pos(lab, 8 + (marks[i] - 1) * 17 - 2, 120);
    }

    rf_alert_lab = make_label(scr_rf, "PASSIVE / OK", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(rf_alert_lab, SCR_W);
    lv_obj_set_style_text_align(rf_alert_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(rf_alert_lab, 0, 146);

    rf_list = make_box(scr_rf, 8, 168, 224, 96, 4,
                       lv_color_hex(0x080808), LV_OPA_COVER,
                       lv_color_hex(COL_LINE), 0);
    lv_obj_add_flag(rf_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(rf_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(rf_list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_all(rf_list, 0, 0);

    for (int i = 0; i < RF_MAX_APS; i++) {
        lv_obj_t *row = make_box(rf_list, 0, i * 22, 224, 22, 0,
                                 lv_color_hex(i % 2 ? 0x0b0b0b : 0x0f0f0f), LV_OPA_COVER,
                                 lv_color_hex(COL_LINE), 0);
        rf_ap_lab[i] = make_label(row, "", lv_color_hex(COL_TEXT), ui_font);
        lv_obj_set_pos(rf_ap_lab[i], 4, 2);
        lv_obj_set_width(rf_ap_lab[i], 216);
        lv_label_set_long_mode(rf_ap_lab[i], LV_LABEL_LONG_CLIP);
    }

    lv_obj_t *scan = make_box(scr_rf, 8, 270, 104, 38, 6, lv_color_hex(0x121212),
                              LV_OPA_COVER, lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(scan, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(scan, 4);
    lv_obj_t *sl = make_label(scan, "SCAN", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(sl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(scan, rf_scan_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *mon = make_box(scr_rf, 128, 270, 104, 38, 6, lv_color_hex(0x121212),
                             LV_OPA_COVER, lv_color_hex(COL_LINE), 1);
    lv_obj_add_flag(mon, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(mon, 4);
    rf_mon_btn_lab = make_label(mon, "MON OFF", lv_color_hex(COL_TEXT), ui_font);
    lv_obj_align(rf_mon_btn_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(mon, rf_mon_cb, LV_EVENT_CLICKED, NULL);

    rf_refresh_now();
}

static void make_adj_row(lv_obj_t *parent, lv_coord_t y, const char *title,
                         lv_obj_t **value_label,
                         lv_event_cb_t minus_cb, lv_event_cb_t plus_cb)
{
    lv_obj_t *row = make_box(parent, 8, y, 224, 46, 6,
                             lv_color_hex(0x121212), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_t *tag = make_label(row, title, lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(tag, 10, 4);

    *value_label = make_label(row, "0%", lv_color_hex(COL_TEXT), ui_font);
    lv_obj_set_pos(*value_label, 10, 24);

    lv_obj_t *minus = make_box(row, 140, 8, 32, 30, 6, lv_color_hex(0x000000),
                               LV_OPA_TRANSP, lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(minus, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *ml = make_label(minus, "-", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_align(ml, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(minus, minus_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *plus = make_box(row, 180, 8, 32, 30, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(plus, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *pl = make_label(plus, "+", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_align(pl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(plus, plus_cb, LV_EVENT_CLICKED, NULL);
}

static void build_settings_screen(void)
{
    scr_settings = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_settings, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_settings, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_settings, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_settings, 0, 0, SCR_W, 34, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 34, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, settings_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "SETTINGS", lv_color_hex(COL_TEXT), ui_font);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    make_adj_row(scr_settings, 12, "VOLUME", &vol_label,
                 vol_minus_cb, vol_plus_cb);
    make_adj_row(scr_settings, 62, "BRIGHTNESS", &bri_label,
                 bri_minus_cb, bri_plus_cb);

    /* 2x2 grid: much less crowded than six full-width rows. */
    struct {
        const char *label;
        lv_event_cb_t cb;
        bool danger;
    } items[4] = {
        {"NODES", settings_nodes_cb, false},
        {"DRAW", settings_draw_cb, false},
        {"CLOCK", settings_clock_cb, false},
        {"POWER", settings_power_cb, true},
    };
    for (int i = 0; i < 4; i++) {
        lv_coord_t x = 8 + (i % 2) * 112;
        lv_coord_t y = 112 + (i / 2) * 56;
        lv_obj_t *box = make_box(scr_settings, x, y, 108, 46, 6,
                                 lv_color_hex(0x121212), LV_OPA_COVER,
                                 lv_color_hex(items[i].danger ? COL_WARN : COL_LINE), 1);
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        touch_pad(box, 4);
        lv_obj_t *label = make_label(box, items[i].label, lv_color_hex(COL_TEXT), ui_font_big);
        lv_obj_align(label, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_t *arrow = make_label(box, LV_SYMBOL_RIGHT,
                                     lv_color_hex(items[i].danger ? COL_WARN : COL_ACCENT),
                                     ui_font_big);
        lv_obj_align(arrow, LV_ALIGN_RIGHT_MID, -8, 0);
        lv_obj_add_event_cb(box, items[i].cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t *rf_row = make_box(scr_settings, 8, 224, 108, 46, 6,
                                lv_color_hex(0x121212), LV_OPA_COVER,
                                lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(rf_row, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(rf_row, 4);
    lv_obj_t *rf_lab = make_label(rf_row, "RF SCAN", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(rf_lab, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_add_event_cb(rf_row, settings_rf_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *tb_row = make_box(scr_settings, 124, 224, 108, 46, 6,
                                lv_color_hex(0x121212), LV_OPA_COVER,
                                lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(tb_row, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(tb_row, 4);
    lv_obj_t *tb_lab = make_label(tb_row, "TOOLS", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(tb_lab, LV_ALIGN_LEFT_MID, 10, 0);
    lv_obj_t *tb_arrow = make_label(tb_row, LV_SYMBOL_RIGHT, lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(tb_arrow, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_event_cb(tb_row, settings_tools_cb, LV_EVENT_CLICKED, NULL);

    settings_refresh_labels();
}

static void build_main_screen(void)
{
    scr_main = lv_scr_act();
    lv_obj_set_style_bg_opa(scr_main, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_main, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_main, LV_OBJ_FLAG_SCROLLABLE);

    build_status_bar(scr_main);

    /* Big orange clock line above the CH 6 | READY message. */
    main_time_lab = make_label(scr_main, "--:--:--", lv_color_hex(COL_TIME), ui_font_big);
    lv_obj_set_width(main_time_lab, SCR_W);
    lv_obj_set_style_text_align(main_time_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(main_time_lab, 0, STATUS_H);

    build_chat_list(scr_main);
    build_bottom_bar(scr_main);
    build_voice_indicator(scr_main);
}

static void build_voice_indicator(lv_obj_t *parent)
{
    voice_ind = make_box(parent, 166, 38, 66, 30, 6,
                         lv_color_hex(0x0A0A0A), LV_OPA_COVER,
                         lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(voice_ind, LV_OBJ_FLAG_HIDDEN);

    voice_lab = make_label(voice_ind, "TALK", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_set_pos(voice_lab, 6, 2);

    lv_obj_t *track = make_box(voice_ind, 6, 21, 54, 4, 2,
                               lv_color_hex(COL_LINE), LV_OPA_COVER,
                               lv_color_hex(COL_LINE), 0);
    voice_fill = make_box(track, 0, 0, 0, 4, 2,
                          lv_color_hex(COL_ACCENT), LV_OPA_COVER,
                          lv_color_hex(COL_ACCENT), 0);
}

/* ---------------- pairing screen ---------------- */
static void pair_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_main, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void scan_btn_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (s_cbs.on_scan_request) {
        s_cbs.on_scan_request();
    }
    ui_app_add_system_message("SCANNING...");
}

static void find_best_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    int best = -1;
    int8_t best_rssi = -128;
    for (int i = 0; i < s_ui_peer_count; i++) {
        if (s_ui_peers[i].name[0] == '\0') continue;
        if (s_ui_peers[i].rssi > best_rssi) {
            best_rssi = s_ui_peers[i].rssi;
            best = i;
        }
    }
    if (best >= 0) {
        ui_app_open_find(s_ui_peers[best].name);
    } else {
        ui_app_open_find(NULL);
    }
}

static void find_peer_cb(lv_event_t *e)
{
    const char *name = (const char *)lv_event_get_user_data(e);
    ui_app_open_find(name);
}

static lv_obj_t *make_peer_row(lv_obj_t *parent, const char *name, const char *rssi_text)
{
    lv_obj_t *row = make_box(parent, 0, 0, 224, 44, 6,
                             lv_color_hex(0x121212), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_width(row, lv_pct(100));

    lv_obj_t *name_lab = make_label(row, name, lv_color_hex(COL_TEXT), ui_font);
    lv_obj_set_pos(name_lab, 10, 12);

    lv_obj_t *rssi_lab = make_label(row, rssi_text, lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(rssi_lab, 130, 12);
    return row;
}

static void build_pair_screen(void)
{
    scr_pair = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_pair, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_pair, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_pair, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_pair, 0, 0, SCR_W, 32, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 32, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, pair_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "NODES", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(title, LV_ALIGN_CENTER, -8, 0);

    lv_obj_t *scan = make_box(bar, 208, 1, 30, 30, 4, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(scan, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(scan, 5);
    lv_obj_t *scan_lab = make_label(scan, LV_SYMBOL_REFRESH, lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_align(scan_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(scan, scan_btn_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *find = make_box(bar, 156, 1, 48, 30, 4, lv_color_hex(0x121212),
                              LV_OPA_COVER, lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(find, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(find, 4);
    lv_obj_t *find_lab = make_label(find, "FIND", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(find_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(find, find_best_cb, LV_EVENT_CLICKED, NULL);

    /* local node card */
    lv_obj_t *own = make_box(scr_pair, 8, 38, 224, 46, 6,
                             lv_color_hex(0x121212), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    own_name_label = make_label(own, s_my_name, lv_color_hex(COL_TEXT), ui_font);
    lv_obj_set_pos(own_name_label, 10, 4);
    lv_obj_t *own_info = make_label(own, "CH 6 | NO LINK", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(own_info, 10, 24);

    /* editable local node name */
    lv_obj_t *name_row = make_box(scr_pair, 8, 88, 224, 44, 6,
                                  lv_color_hex(0x121212), LV_OPA_COVER,
                                  lv_color_hex(COL_LINE), 1);
    lv_obj_t *name_tag = make_label(name_row, "MY NAME", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(name_tag, 10, 4);
    settings_name_label = make_label(name_row, s_my_name, lv_color_hex(COL_TEXT), ui_font);
    lv_obj_set_pos(settings_name_label, 10, 22);
    lv_obj_t *edit_btn = make_box(name_row, 160, 8, 54, 28, 6,
                                  lv_color_hex(0x000000), LV_OPA_TRANSP,
                                  lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(edit_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *edit_lab = make_label(edit_btn, "EDIT", lv_color_hex(COL_ACCENT), ui_font);
    lv_obj_align(edit_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(edit_btn, open_keyboard_name_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *section = make_label(scr_pair, "NEARBY", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_pos(section, 10, 138);

    pair_peer_list = make_box(scr_pair, 8, 156, 224, 150, 0,
                              lv_color_hex(0x000000), LV_OPA_TRANSP,
                              lv_color_hex(0x000000), 0);
    lv_obj_add_flag(pair_peer_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(pair_peer_list, LV_DIR_VER);
    lv_obj_set_style_pad_row(pair_peer_list, 4, 0);
    lv_obj_set_flex_flow(pair_peer_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(pair_peer_list, LV_SCROLLBAR_MODE_OFF);

    ui_app_set_peers(NULL, 0);
}

/* ---------------- drawing board ---------------- */
static lv_color_t draw_color_from_idx(uint8_t idx)
{
    if (idx == 1) return lv_color_hex(0xFF3B30); /* red */
    if (idx == 3) return lv_color_hex(0x0A84FF); /* blue */
    return lv_color_hex(COL_ACCENT);             /* green (2/default) */
}

static void draw_line_local(int x1, int y1, int x2, int y2, lv_color_t color)
{
    if (canvas_draw == NULL) return;
    lv_point_t pts[2] = {{(lv_coord_t)x1, (lv_coord_t)y1},
                         {(lv_coord_t)x2, (lv_coord_t)y2}};
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = color;
    d.width = 2;
    d.opa = LV_OPA_COVER;
    lv_canvas_draw_line(canvas_draw, pts, 2, &d);
    lv_obj_invalidate(canvas_draw);
}

static void draw_dot(int x, int y, lv_color_t color)
{
    if (canvas_draw == NULL) return;
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = color;
    r.bg_opa = LV_OPA_COVER;
    r.radius = 1;
    lv_canvas_draw_rect(canvas_draw, x - 1, y - 1, 3, 3, &r);
    lv_obj_invalidate(canvas_draw);
}

static void draw_clear_local(void)
{
    if (canvas_draw == NULL) return;
    lv_canvas_fill_bg(canvas_draw, lv_color_black(), LV_OPA_COVER);
    lv_obj_invalidate(canvas_draw);
    s_remote_have = false;
    s_tx_count = 0;
    s_tx_first = true;
    s_tx_have_last = false;
}

static void draw_flush(bool end_flag)
{
    if (canvas_draw == NULL) return;
    if (s_tx_count == 0 && !end_flag) return;

    uint8_t payload[3 + 2 * (DRAW_MAX_POINTS + 1)];
    int pc = 0;
    if (!s_tx_first && s_tx_have_last) {
        payload[3 + pc++] = s_tx_last_nx;
        payload[3 + pc++] = s_tx_last_ny;
    }
    for (uint8_t i = 0; i < s_tx_count; i++) {
        payload[3 + pc++] = s_tx_pts[i * 2];
        payload[3 + pc++] = s_tx_pts[i * 2 + 1];
    }
    uint8_t flags = 0;
    if (s_tx_first) flags |= 0x01;
    if (end_flag) flags |= 0x02;
    payload[0] = flags;
    payload[1] = s_draw_color;
    payload[2] = (uint8_t)(pc / 2);
    if (pc > 0) {
        net_link_send_draw(payload, (uint16_t)(3 + pc));
    }

    if (s_tx_count > 0) {
        s_tx_last_nx = s_tx_pts[(s_tx_count - 1) * 2];
        s_tx_last_ny = s_tx_pts[(s_tx_count - 1) * 2 + 1];
        s_tx_have_last = true;
    }
    s_tx_count = 0;
    s_tx_first = false;
    if (end_flag) {
        s_tx_first = true;
        s_tx_have_last = false;
    }
}

static void draw_add_point(int x, int y)
{
    uint8_t nx = (uint8_t)((x * 255) / (SCR_W - 1));
    uint8_t ny = (uint8_t)(((y - DRAW_TOP) * 255) / (DRAW_H - 1));
    if (s_tx_count >= DRAW_MAX_POINTS) draw_flush(false);
    s_tx_pts[s_tx_count * 2] = nx;
    s_tx_pts[s_tx_count * 2 + 1] = ny;
    s_tx_count++;
    if (s_tx_count >= 8 || (lv_tick_get() - s_tx_last_ms) > 60) {
        s_tx_last_ms = lv_tick_get();
        draw_flush(false);
    }
}

static void draw_touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (indev == NULL || canvas_draw == NULL) return;

    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        if (p.y < DRAW_TOP) return;
        ui_app_note_activity();
        led_notify_tx();
        s_pen_x = p.x;
        s_pen_y = p.y - DRAW_TOP;
        s_tx_first = true;
        s_tx_have_last = false;
        s_tx_count = 0;
        s_tx_last_ms = lv_tick_get();
        draw_dot(s_pen_x, s_pen_y, draw_color_from_idx(s_draw_color));
        draw_add_point(p.x, p.y);
        draw_flush(false);
    } else if (code == LV_EVENT_PRESSING) {
        if (p.y < DRAW_TOP) return;
        int x = p.x;
        int y = p.y - DRAW_TOP;
        if (x == s_pen_x && y == s_pen_y) return;
        draw_line_local(s_pen_x, s_pen_y, x, y, draw_color_from_idx(s_draw_color));
        s_pen_x = x;
        s_pen_y = y;
        draw_add_point(p.x, p.y);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        draw_flush(true);
    }
}

static void draw_clear_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    draw_clear_local();
    uint8_t p[3] = {0x04, 0, 0};
    net_link_send_draw(p, 3);
}

static void draw_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    lv_scr_load_anim(scr_main, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void draw_color_cb(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    if (idx < 1 || idx > 3) return;
    s_draw_color = (uint8_t)idx;
    for (int i = 0; i < 3; i++) {
        bool sel = (i + 1 == idx);
        lv_obj_set_style_border_width(s_color_btn[i], sel ? 2 : 1, 0);
        lv_obj_set_style_border_color(s_color_btn[i],
                                      sel ? lv_color_white() : lv_color_hex(COL_LINE), 0);
    }
}

static void build_draw_screen(void)
{
    scr_draw = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_draw, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_draw, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_draw, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_draw, 0, 0, SCR_W, DRAW_TOP, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 34, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, draw_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "DRAW", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_set_pos(title, 40, 5);

    static const uint32_t cols[3] = {0xFF3B30, 0x39FF14, 0x0A84FF};
    for (int i = 0; i < 3; i++) {
        s_color_btn[i] = make_box(bar, 100 + i * 26, 5, 24, 24, 12,
                                  lv_color_hex(cols[i]), LV_OPA_COVER,
                                  lv_color_hex(COL_LINE), 1);
        lv_obj_add_flag(s_color_btn[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s_color_btn[i], 5);
        lv_obj_add_event_cb(s_color_btn[i], draw_color_cb, LV_EVENT_CLICKED,
                            (void *)(uintptr_t)(i + 1));
        if (i == 1) {
            lv_obj_set_style_border_width(s_color_btn[i], 2, 0);
            lv_obj_set_style_border_color(s_color_btn[i], lv_color_white(), 0);
        }
    }

    lv_obj_t *clear = make_box(bar, 180, 1, 58, 32, 6, lv_color_hex(0x121212),
                               LV_OPA_COVER, lv_color_hex(COL_ACCENT), 1);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(clear, 4);
    lv_obj_t *cl = make_label(clear, "CLR", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_align(cl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(clear, draw_clear_cb, LV_EVENT_CLICKED, NULL);

    s_canvas_buf = (uint8_t *)heap_caps_malloc(SCR_W * DRAW_H * sizeof(lv_color_t),
                                                MALLOC_CAP_SPIRAM);
    if (s_canvas_buf == NULL) {
        ESP_LOGE(TAG, "draw canvas: PSRAM alloc failed");
        return;
    }
    canvas_draw = lv_canvas_create(scr_draw);
    lv_canvas_set_buffer(canvas_draw, s_canvas_buf, SCR_W, DRAW_H, LV_IMG_CF_TRUE_COLOR);
    lv_obj_set_size(canvas_draw, SCR_W, DRAW_H);
    lv_obj_set_pos(canvas_draw, 0, DRAW_TOP);
    lv_obj_add_flag(canvas_draw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(canvas_draw, draw_touch_cb, LV_EVENT_ALL, NULL);
    lv_canvas_fill_bg(canvas_draw, lv_color_black(), LV_OPA_COVER);
}

void ui_app_draw_packet(const uint8_t *payload, uint16_t len)
{
    if (canvas_draw == NULL || payload == NULL || len < 3) return;
    ui_app_note_activity();
    led_notify_rx();

    uint8_t flags = payload[0];
    uint8_t count = payload[2];
    if (flags & 0x04) {
        draw_clear_local();
        return;
    }
    if (count == 0) return;
    if ((int)len < 3 + 2 * (int)count) {
        count = (uint8_t)((len - 3) / 2);
    }
    if (count == 0) return;
    if (flags & 0x01) {
        s_remote_have = false;
    }
    lv_color_t color = draw_color_from_idx(payload[1]);

    int16_t prev_x = 0, prev_y = 0;
    bool have = false;
    for (uint8_t i = 0; i < count; i++) {
        int nx = payload[3 + i * 2];
        int ny = payload[3 + i * 2 + 1];
        int x = nx * (SCR_W - 1) / 255;
        int y = ny * (DRAW_H - 1) / 255;
        if (i == 0) {
            if (s_remote_have) {
                draw_line_local(s_remote_x, s_remote_y, x, y, color);
            }
        } else {
            draw_line_local(prev_x, prev_y, x, y, color);
        }
        prev_x = x;
        prev_y = y;
        have = true;
    }
    if (have) {
        s_remote_x = prev_x;
        s_remote_y = prev_y;
        s_remote_have = true;
    }
}

/* ---------------- find / RSSI locator ---------------- */
static int find_bars_for(int8_t rssi)
{
    if (rssi >= -50) return 5;
    if (rssi >= -60) return 4;
    if (rssi >= -70) return 3;
    if (rssi >= -80) return 2;
    if (rssi >= -90) return 1;
    return 0;
}

static void find_format_distance(int8_t rssi, char *buf, size_t n)
{
    float d = powf(10.0f, (-45.0f - (float)rssi) / 22.0f);
    if (d < 0.3f) d = 0.3f;
    if (d > 200.0f) d = 200.0f;
    if (d < 1.0f) {
        snprintf(buf, n, "~%.1f m", (double)d);
    } else {
        snprintf(buf, n, "~%d m", (int)(d + 0.5f));
    }
}

static uint16_t find_beep_interval(int8_t rssi)
{
    if (rssi >= -50) return 160;
    if (rssi >= -60) return 280;
    if (rssi >= -70) return 450;
    if (rssi >= -80) return 700;
    if (rssi >= -90) return 1000;
    return 1500;
}

static void find_update_display(void)
{
    if (find_rssi_lab == NULL) return;

    if (!s_find_have_rssi) {
        lv_label_set_text(find_rssi_lab, "-- dBm");
        lv_label_set_text(find_dist_lab, "-- m");
        lv_label_set_text(find_state_lab, "NO SIGNAL");
        lv_obj_set_style_text_color(find_state_lab, lv_color_hex(COL_MUTED), 0);
        for (int i = 0; i < 5; i++) {
            lv_obj_set_style_bg_color(find_bars[i], lv_color_hex(COL_LINE), 0);
        }
        return;
    }

    char buf[32];
    snprintf(buf, sizeof(buf), "%d dBm", (int)s_find_rssi);
    lv_label_set_text(find_rssi_lab, buf);
    find_format_distance(s_find_rssi, buf, sizeof(buf));
    lv_label_set_text(find_dist_lab, buf);
    lv_label_set_text(find_state_lab, "TRACKING");
    lv_obj_set_style_text_color(find_state_lab, lv_color_hex(COL_ACCENT), 0);

    int n = find_bars_for(s_find_rssi);
    for (int i = 0; i < 5; i++) {
        lv_obj_set_style_bg_color(find_bars[i],
                                  i < n ? lv_color_hex(COL_ACCENT) : lv_color_hex(COL_LINE), 0);
    }
}

static void find_mark_offline(void)
{
    s_find_have_rssi = false;
    find_update_display();
}

static void find_timer_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if (scr_find == NULL || lv_scr_act() != scr_find) return;

    uint32_t now = lv_tick_get();
    if (now - s_find_last_ping >= 250) {
        s_find_last_ping = now;
        net_link_find_ping();
    }

    if (!s_find_have_rssi || (now - s_find_last_update) > 2500) {
        find_mark_offline();
        return;
    }

    if (now - s_find_last_beep >= find_beep_interval(s_find_smooth)) {
        if (!voice_is_tx_active() && !voice_is_rx_active()) {
            audio_play_tone(2000, 40);
        }
        s_find_last_beep = now;
    }
}

static void find_back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (find_timer != NULL) {
        lv_timer_del(find_timer);
        find_timer = NULL;
    }
    lv_scr_load_anim(scr_pair, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 180, 0, false);
}

static void build_find_screen(void)
{
    scr_find = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_find, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_find, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_find, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bar = make_box(scr_find, 0, 0, SCR_W, 32, 0,
                             lv_color_hex(COL_BAR), LV_OPA_COVER,
                             lv_color_hex(COL_LINE), 1);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);

    lv_obj_t *back = make_box(bar, 0, 0, 38, 32, 6, lv_color_hex(0x000000),
                              LV_OPA_TRANSP, lv_color_hex(0x000000), 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    touch_pad(back, 6);
    lv_obj_t *back_lab = make_label(back, LV_SYMBOL_LEFT, lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(back_lab, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(back, find_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = make_label(bar, "FIND", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

    find_target_lab = make_label(scr_find, "NO TARGET", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_set_width(find_target_lab, SCR_W);
    lv_obj_set_style_text_align(find_target_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(find_target_lab, 0, 38);

    find_rssi_lab = make_label(scr_find, "-- dBm", lv_color_hex(COL_TEXT), ui_font_big);
    lv_obj_set_width(find_rssi_lab, SCR_W);
    lv_obj_set_style_text_align(find_rssi_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(find_rssi_lab, 0, 67);

    find_dist_lab = make_label(scr_find, "-- m", lv_color_hex(COL_ACCENT), ui_font_big);
    lv_obj_set_width(find_dist_lab, SCR_W);
    lv_obj_set_style_text_align(find_dist_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(find_dist_lab, 0, 95);

    for (int i = 0; i < 5; i++) {
        int h = (i + 1) * 14;
        find_bars[i] = make_box(scr_find, 37 + i * 34, 190 - h, 30, h, 3,
                                lv_color_hex(COL_LINE), LV_OPA_COVER,
                                lv_color_hex(COL_LINE), 0);
    }

    find_state_lab = make_label(scr_find, "NO SIGNAL", lv_color_hex(COL_MUTED), ui_font_big);
    lv_obj_set_width(find_state_lab, SCR_W);
    lv_obj_set_style_text_align(find_state_lab, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(find_state_lab, 0, 202);

    lv_obj_t *hint1 = make_label(scr_find, "NEAR = FASTER BEEP", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint1, SCR_W);
    lv_obj_set_style_text_align(hint1, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint1, 0, 240);

    lv_obj_t *hint2 = make_label(scr_find, "RSSI: PROXIMITY ONLY", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint2, SCR_W);
    lv_obj_set_style_text_align(hint2, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint2, 0, 262);

    lv_obj_t *hint3 = make_label(scr_find, "NO DIRECTION / MAP", lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(hint3, SCR_W);
    lv_obj_set_style_text_align(hint3, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint3, 0, 284);

    find_update_display();
}

void ui_app_open_find(const char *name)
{
    if (scr_find == NULL) return;

    if (name != NULL && name[0] != '\0') {
        strncpy(s_find_target, name, sizeof(s_find_target) - 1);
        s_find_target[sizeof(s_find_target) - 1] = '\0';
    } else {
        s_find_target[0] = '\0';
    }

    s_find_have_rssi = false;
    s_find_smooth = -100;
    s_find_last_update = 0;
    s_find_last_beep = 0;
    s_find_last_ping = 0;

    if (s_find_target[0] != '\0') {
        for (int i = 0; i < s_ui_peer_count; i++) {
            if (strcmp(s_ui_peers[i].name, s_find_target) == 0) {
                s_find_rssi = s_ui_peers[i].rssi;
                s_find_smooth = s_ui_peers[i].rssi;
                s_find_have_rssi = true;
                s_find_last_update = lv_tick_get();
                break;
            }
        }
    }

    lv_label_set_text(find_target_lab,
                      s_find_target[0] ? s_find_target : "NO NODES");
    find_update_display();
    lv_scr_load_anim(scr_find, LV_SCR_LOAD_ANIM_MOVE_LEFT, 180, 0, false);

    if (find_timer == NULL) {
        find_timer = lv_timer_create(find_timer_cb, 50, NULL);
    } else {
        lv_timer_resume(find_timer);
    }
    s_find_last_ping = 0;
    net_link_find_ping();
}

void ui_app_update_rssi(const char *name, int8_t rssi)
{
    if (name == NULL || name[0] == '\0' || name[0] == '?') return;

    for (int i = 0; i < s_ui_peer_count; i++) {
        if (strcmp(s_ui_peers[i].name, name) == 0) {
            s_ui_peers[i].rssi = rssi;
        }
    }

    if (scr_find == NULL || lv_scr_act() != scr_find) return;
    if (s_find_target[0] == '\0' || strcmp(name, s_find_target) != 0) return;

    s_find_rssi = rssi;
    if (!s_find_have_rssi) {
        s_find_smooth = rssi;
    } else {
        s_find_smooth = (int8_t)(((int)s_find_smooth * 3 + (int)rssi) / 4);
    }
    s_find_have_rssi = true;
    s_find_last_update = lv_tick_get();
    find_update_display();
}

/* ---------------- public API ---------------- */
static void build_standby_screen(void)
{
    scr_off = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr_off, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr_off, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(scr_off, LV_OBJ_FLAG_SCROLLABLE);

    /* Full-screen transparent catcher: any touch wakes the device. */
    lv_obj_t *wake = make_box(scr_off, 0, 0, SCR_W, SCR_H, 0,
                              lv_color_hex(COL_BG), LV_OPA_TRANSP,
                              lv_color_hex(COL_BG), 0);
    lv_obj_add_flag(wake, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(wake, standby_wake_cb, LV_EVENT_CLICKED, NULL);
}

void ui_app_init(void)
{
    ui_font = &lv_font_montserrat_16;
    ui_font_big = &lv_font_montserrat_18;
    ui_font_clock = &lv_font_montserrat_32;

    memset(&s_cbs, 0, sizeof(s_cbs));

    build_main_screen();
    build_pair_screen();
    build_find_screen();
    build_standby_screen();
    build_settings_screen();
    build_draw_screen();
    build_clock_screen();
    build_clock_set_screen();
    build_rf_screen();
    /* Toolbox screens are built lazily on the first toolkit entry, so walkie
     * mode never pays for them (RAM + startup time). */
    clock_timer = lv_timer_create(clock_timer_cb, 1000, NULL);
    rf_timer = lv_timer_create(rf_refresh_cb, 1000, NULL);
    ui_app_set_name(s_my_name);

    ui_app_set_battery(s_battery);
    ui_app_set_link(UI_LINK_DISCONNECTED, NULL);
    s_last_activity = lv_tick_get();

    ui_app_add_system_message("CH 6 | READY");

    ESP_LOGI(TAG, "UI ready (240x320 portrait, black/neon-green theme)");
}

void ui_app_set_callbacks(const ui_callbacks_t *cbs)
{
    if (cbs) {
        s_cbs = *cbs;
    } else {
        memset(&s_cbs, 0, sizeof(s_cbs));
    }
}

void ui_app_set_link(ui_link_state_t state, const char *peer_name)
{
    s_link = state;
    link_update_visual();

    if (peer_name && peer_name[0] != '\0') {
        lv_label_set_text(link_label, peer_name);
    } else {
        lv_label_set_text(link_label,
                          state == UI_LINK_SEARCHING ? "SEARCHING" : "NO LINK");
    }
}

void ui_app_set_battery(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    s_battery = percent;
    if (!battery_icon) {
        return;
    }

    const char *symbol;
    lv_color_t color;
    if (percent >= 80) {
        symbol = LV_SYMBOL_BATTERY_FULL;
        color = lv_color_hex(COL_ACCENT);
    } else if (percent >= 55) {
        symbol = LV_SYMBOL_BATTERY_3;
        color = lv_color_hex(COL_ACCENT);
    } else if (percent >= 30) {
        symbol = LV_SYMBOL_BATTERY_2;
        color = lv_color_hex(COL_WARN);
    } else if (percent >= 10) {
        symbol = LV_SYMBOL_BATTERY_1;
        color = lv_color_hex(COL_WARN);
    } else {
        symbol = LV_SYMBOL_BATTERY_EMPTY;
        color = lv_color_hex(COL_DANGER);
    }
    lv_label_set_text(battery_icon, symbol);
    lv_obj_set_style_text_color(battery_icon, color, 0);

    char buf[8];
    snprintf(buf, sizeof(buf), "%u%%", (unsigned)percent);
    lv_label_set_text(battery_label, buf);
}

static void trim_oldest_message(void)
{
    while (s_msg_count >= MAX_MESSAGES) {
        lv_obj_t *first = lv_obj_get_child(chat_list, 0);
        if (!first) {
            s_msg_count = 0;
            break;
        }
        lv_obj_del(first);
        s_msg_count--;
    }
}

void ui_app_add_message(const char *text, bool outgoing)
{
    if (!text || text[0] == '\0' || !chat_list) {
        return;
    }
    ui_app_note_activity();
    trim_oldest_message();

    lv_obj_t *row = lv_obj_create(chat_list);
    style_reset(row);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row,
                          outgoing ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *bubble = lv_obj_create(row);
    style_reset(bubble);
    /* Width MUST be set: lv_obj's default is LV_DPI_DEF (130 px), which made
     * every bubble 130 px wide and clipped longer texts at the bubble edge. */
    lv_obj_set_width(bubble, LV_SIZE_CONTENT);
    lv_obj_set_height(bubble, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(bubble, 8, 0);
    lv_obj_set_style_bg_opa(bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bubble,
                              lv_color_hex(outgoing ? COL_OUT_BUBBLE : COL_IN_BUBBLE), 0);
    lv_obj_set_style_border_width(bubble, outgoing ? 0 : 1, 0);
    lv_obj_set_style_border_color(bubble, lv_color_hex(COL_IN_BORDER), 0);
    lv_obj_set_style_pad_hor(bubble, 9, 0);
    lv_obj_set_style_pad_ver(bubble, 6, 0);
    lv_obj_set_style_max_width(bubble, BUBBLE_MAX_W, 0);
    lv_obj_clear_flag(bubble, LV_OBJ_FLAG_SCROLLABLE);

    lv_point_t txt_size;
    lv_txt_get_size(&txt_size, text, ui_font, 0, 0, LABEL_MAX_W, LV_TEXT_FLAG_NONE);

    lv_obj_t *label = make_label(bubble, text,
                                 lv_color_hex(outgoing ? 0x000000 : COL_TEXT), ui_font);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(label, txt_size.x > 0 ? txt_size.x : 1);

    s_msg_count++;
    lv_obj_update_layout(chat_list);
    lv_obj_scroll_to_y(chat_list, LV_COORD_MAX, LV_ANIM_OFF);
}

void ui_app_add_system_message(const char *text)
{
    if (!text || text[0] == '\0' || !chat_list) {
        return;
    }
    trim_oldest_message();

    lv_obj_t *row = lv_obj_create(chat_list);
    style_reset(row);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *label = make_label(row, text, lv_color_hex(COL_MUTED), ui_font);
    lv_obj_set_width(label, lv_pct(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);

    s_msg_count++;
    lv_obj_update_layout(chat_list);
    lv_obj_scroll_to_y(chat_list, LV_COORD_MAX, LV_ANIM_OFF);
}

void ui_app_set_voice_level(uint8_t level)
{
    s_voice_level = level > 100 ? 100 : level;
    (void)s_voice_level;
}

void ui_app_note_activity(void)
{
    s_last_activity = lv_tick_get();
    if (s_standby) {
        standby_wake_now();
    }
}

void ui_app_show_main(void)
{
    if (scr_main != NULL) {
        lv_scr_load(scr_main);
    }
}

void ui_app_process_idle(void)
{
    if (s_standby) return;
    if (s_last_activity == 0) {
        s_last_activity = lv_tick_get();
        return;
    }

    lv_indev_t *indev = lv_indev_get_next(NULL);
    if (indev != NULL && indev->proc.state == LV_INDEV_STATE_PRESSED) {
        s_last_activity = lv_tick_get();
    }
    if (voice_is_tx_active() || voice_is_rx_active()) {
        s_last_activity = lv_tick_get();
    }
    /* Keep FIND visible while the user is walking around locating a node. */
    if (scr_find != NULL && lv_scr_act() == scr_find) {
        s_last_activity = lv_tick_get();
    }
    /* A clock must not auto-sleep while it is being used as a clock. */
    if (scr_clock != NULL && lv_scr_act() == scr_clock) {
        s_last_activity = lv_tick_get();
    }
    if (scr_clock_set != NULL && lv_scr_act() == scr_clock_set) {
        s_last_activity = lv_tick_get();
    }
    if (scr_rf != NULL && lv_scr_act() == scr_rf) {
        s_last_activity = lv_tick_get();
    }
    /* Do not sleep in the landscape keyboard screen (rotation would be wrong). */
    if (scr_typing != NULL && lv_scr_act() == scr_typing) {
        s_last_activity = lv_tick_get();
    }

    if (lv_tick_get() - s_last_activity >= STANDBY_IDLE_MS) {
        standby_enter();
    }
}

/* ---------------- edge-swipe back gesture ---------------- */
static bool s_gesture_active;
static lv_point_t s_gesture_start;
static lv_point_t s_gesture_last;

void ui_app_gesture_process(void)
{
    if (s_standby) return;
    lv_obj_t *act = lv_scr_act();
    if (act == scr_main || act == scr_off || act == scr_draw ||
        (scr_typing != NULL && act == scr_typing)) {
        s_gesture_active = false;
        return;
    }

    lv_indev_t *indev = lv_indev_get_next(NULL);
    if (indev == NULL) return;

    bool pressed = (indev->proc.state == LV_INDEV_STATE_PRESSED);
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (pressed && !s_gesture_active) {
        s_gesture_active = true;
        s_gesture_start = p;
        s_gesture_last = p;
    } else if (pressed) {
        s_gesture_last = p;
    } else if (!pressed && s_gesture_active) {
        s_gesture_active = false;
        p = s_gesture_last;
        int dx = (int)p.x - (int)s_gesture_start.x;
        int dy = (int)p.y - (int)s_gesture_start.y;
        int adx = dx < 0 ? -dx : dx;
        int ady = dy < 0 ? -dy : dy;
        if (adx >= 60 && ady <= 45) {
            if (toolbox_gesture_back()) {
                /* swipe consumed by a toolbox screen */
            } else if (act == scr_settings) {
                settings_back_cb(NULL);
            } else if (act == scr_pair) {
                pair_back_cb(NULL);
            } else if (act == scr_find) {
                find_back_cb(NULL);
            } else if (act == scr_clock) {
                clock_back_cb(NULL);
            } else if (act == scr_rf) {
                rf_back_cb(NULL);
            }
        }
    }
}

void ui_app_set_voice_state(bool tx, bool rx, uint8_t level)
{
    /* Incoming PTT wakes the screen, just like an incoming text message. */
    if (rx && s_standby) {
        standby_wake_now();
    }
    led_set_voice(tx, rx);

    if (voice_ind == NULL) return;
    if (!tx && !rx) {
        lv_obj_add_flag(voice_ind, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(voice_ind, LV_OBJ_FLAG_HIDDEN);

    lv_color_t c = tx ? lv_color_hex(COL_DANGER) : lv_color_hex(COL_ACCENT);
    lv_label_set_text(voice_lab, tx ? "TALK" : "RX");
    lv_obj_set_style_text_color(voice_lab, c, 0);
    lv_obj_set_style_border_color(voice_ind, c, 0);

    if (level > 100) level = 100;
    lv_obj_set_width(voice_fill, (lv_coord_t)(54 * level / 100));
    lv_obj_set_style_bg_color(voice_fill, c, 0);
}

/* ---------------- flat-mesh peer list ---------------- */
void ui_app_set_peers(const ui_peer_t *peers, int count)
{
    if (count < 0) {
        count = 0;
    }
    s_peer_count = count;

    if (count == 0) {
        lv_label_set_text(link_label, "NO LINK");
    } else if (count == 1 && peers != NULL && peers[0].name[0] != '\0') {
        lv_label_set_text(link_label, peers[0].name);
    } else {
        char buf[24];
        snprintf(buf, sizeof(buf), "%d NODES", count);
        lv_label_set_text(link_label, buf);
    }
    s_link = (count > 0) ? UI_LINK_CONNECTED : UI_LINK_DISCONNECTED;
    link_update_visual();

    /* keep a UI-owned copy for the FIND button / row click */
    s_ui_peer_count = 0;
    s_find_name_count = 0;
    for (int i = 0; i < count && i < UI_MAX_PEERS; i++) {
        if (peers == NULL || peers[i].name[0] == '\0') continue;
        strncpy(s_ui_peers[s_ui_peer_count].name, peers[i].name,
                sizeof(s_ui_peers[0].name) - 1);
        s_ui_peers[s_ui_peer_count].name[sizeof(s_ui_peers[0].name) - 1] = '\0';
        s_ui_peers[s_ui_peer_count].rssi = peers[i].rssi;
        s_ui_peer_count++;
    }

    bool target_found = false;
    if (s_find_target[0] != '\0') {
        for (int i = 0; i < s_ui_peer_count; i++) {
            if (strcmp(s_ui_peers[i].name, s_find_target) == 0) {
                target_found = true;
                break;
            }
        }
        if (!target_found) {
            find_mark_offline();
        }
    }

    if (pair_peer_list == NULL) {
        return;
    }
    lv_obj_clean(pair_peer_list);
    if (count == 0 || peers == NULL) {
        lv_obj_t *empty = make_label(pair_peer_list, "NO NODES FOUND",
                                     lv_color_hex(COL_MUTED), ui_font);
        lv_obj_set_pos(empty, 10, 12);
        return;
    }
    for (int i = 0; i < count && s_find_name_count < UI_MAX_PEERS; i++) {
        if (peers[i].name[0] == '\0') {
            continue;
        }
        char rssi_buf[24];
        snprintf(rssi_buf, sizeof(rssi_buf), "%d dBm", (int)peers[i].rssi);
        strncpy(s_find_names[s_find_name_count], peers[i].name,
                sizeof(s_find_names[0]) - 1);
        s_find_names[s_find_name_count][sizeof(s_find_names[0]) - 1] = '\0';
        lv_obj_t *row = make_peer_row(pair_peer_list, peers[i].name, rssi_buf);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, find_peer_cb, LV_EVENT_CLICKED,
                            s_find_names[s_find_name_count]);
        s_find_name_count++;
    }
}


void ui_app_set_name(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return;
    }
    strncpy(s_my_name, name, sizeof(s_my_name) - 1);
    s_my_name[sizeof(s_my_name) - 1] = '\0';
    if (settings_name_label != NULL) {
        lv_label_set_text(settings_name_label, s_my_name);
    }
    if (own_name_label != NULL) {
        lv_label_set_text(own_name_label, s_my_name);
    }
}

void ui_app_add_message_from(const char *sender, const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }
    led_notify_rx();
    if (sender != NULL && sender[0] != '\0') {
        char buf[128];
        snprintf(buf, sizeof(buf), "%s: %s", sender, text);
        ui_app_add_message(buf, false);
    } else {
        ui_app_add_message(text, false);
    }
}
