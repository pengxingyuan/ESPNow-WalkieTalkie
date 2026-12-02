/**
 * @file launcher.c
 * @brief Mode selection screen: WALKIE-TALKIE or RF TOOLKIT.
 *
 * Shown right after the boot animation. Auto-selects the walkie-talkie after
 * the timeout so the device is always usable as a radio without a tap.
 */
#include "launcher.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "esp_log.h"

#include "app_mode.h"
#include "net_link.h"

#define SCR_W 240
#define SCR_H 320
/* 面板实际可见高度只有约 300px，按 320 排版会把最底部切掉。
 * 所有纵向布局都以这个值为准，留出安全余量。 */
#define UI_USABLE_H 300

#define COL_BG     0x000000
#define COL_CARD   0x121212
#define COL_LINE   0x2A2A2A
#define COL_TEXT   0xF2F2F2
#define COL_MUTED  0x8A8A8A
#define COL_ACCENT 0x39FF14
#define COL_WARN   0xFFA500

/* 调试：1 = 在左侧画一把 y 坐标尺子，用来量出屏幕实际可见高度。
 * 量完必须改回 0。 */
#ifndef UI_RULER
#define UI_RULER 0
#endif

/* Debug hook: 0 = normal (auto-pick walkie), 2 = auto-pick toolkit. */
#ifndef LAUNCHER_FORCE_MODE
#define LAUNCHER_FORCE_MODE 0
#endif

static lv_obj_t *s_scr;
static lv_obj_t *s_footer;
static lv_obj_t *s_card_walkie;
static lv_obj_t *s_card_tool;
static lv_obj_t *s_card_assist;

static uint32_t s_timeout_ms = 10000;
static uint32_t s_left_ms;
static bool s_built;

static const lv_font_t *f_small;
static const lv_font_t *f_mid;
static const lv_font_t *f_big;

/* ---------------- helpers ---------------- */

static lv_obj_t *l_box(lv_obj_t *parent, lv_coord_t x, lv_coord_t y,
                       lv_coord_t w, lv_coord_t h, lv_coord_t r,
                       uint32_t bg, uint32_t border)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *l_label(lv_obj_t *parent, const char *text, uint32_t color,
                         const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : f_small, 0);
    return l;
}

/* ---------------- actions ---------------- */

static uint32_t s_shown_tick;
#define LAUNCHER_INPUT_GUARD_MS 600

static bool input_ready(void)
{
    /* A capacitive panel keeps reporting the old press through a screen load,
     * which would "tap" the first card on arrival. Ignore the first frames. */
    return (lv_tick_get() - s_shown_tick) > LAUNCHER_INPUT_GUARD_MS;
}

static void pick_walkie(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    app_mode_enter(APP_MODE_WALKIE);
}

static void pick_toolkit(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    app_mode_enter(APP_MODE_TOOLKIT);
}

static void pick_assist(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    app_mode_enter(APP_MODE_ASSIST);
}

static void card_build(lv_obj_t **out, lv_coord_t y, const char *symbol,
                       const char *title, const char *sub, uint32_t accent,
                       lv_event_cb_t cb)
{
    lv_obj_t *box = l_box(s_scr, 8, y, SCR_W - 16, 78, 10, COL_CARD, COL_LINE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(box, 6);
    lv_obj_set_style_border_color(box, lv_color_hex(accent), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x1B1B1B), LV_STATE_PRESSED);

    lv_obj_t *ic = l_label(box, symbol, accent, f_big);
    lv_obj_set_pos(ic, 12, 20);

    lv_obj_t *t = l_label(box, title, COL_TEXT, f_mid);
    lv_obj_set_pos(t, 54, 14);

    lv_obj_t *s = l_label(box, sub, COL_MUTED, f_small);
    lv_obj_set_pos(s, 54, 38);
    /* 原来用 LV_LABEL_LONG_DOT + 150px 固定宽，长一点的副标题会被截成省略号
     * （看起来就是"显示不全"）。改成换行，卡片内高度足够放两行。 */
    lv_obj_set_width(s, 158);
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);

    lv_obj_add_event_cb(box, cb, LV_EVENT_CLICKED, NULL);
    *out = box;
}

/* ---------------- countdown ---------------- */

static void update_footer(void)
{
    if (s_footer == NULL) return;
    char buf[64];
    unsigned sec = (s_left_ms + 999) / 1000;
    /* 一行放不下 "NODE-xxxx | auto WALKIE 10s"（240px 宽会被截断），缩短 */
    snprintf(buf, sizeof(buf), "%s  |  %us", net_link_get_name(), sec);
    lv_label_set_text(s_footer, buf);
}

static void tick_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (!launcher_active()) return;
    if (s_timeout_ms == 0) return;

    if (s_left_ms <= 1000) {
        s_left_ms = 0;
        ESP_LOGE("LAUNCHER", "timeout -> force=%d", LAUNCHER_FORCE_MODE);
#if LAUNCHER_FORCE_MODE
        app_mode_enter((app_mode_t)LAUNCHER_FORCE_MODE);
#else
        app_mode_enter(app_mode_saved());
#endif
        return;
    }
    s_left_ms -= 1000;
    update_footer();
}

static void touch_reset_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    s_left_ms = s_timeout_ms;
    update_footer();
}

/* ---------------- public ---------------- */

void launcher_build(void)
{
    if (s_built) return;
    s_built = true;

    f_small = &lv_font_montserrat_16;
    f_mid = &lv_font_montserrat_18;
    f_big = &lv_font_montserrat_32;

    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(COL_BG), 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_scr, touch_reset_cb, LV_EVENT_PRESSED, NULL);

    lv_obj_t *hdr = l_label(s_scr, "SELECT MODE", COL_ACCENT, f_mid);
    lv_obj_set_width(hdr, SCR_W);
    lv_obj_set_style_text_align(hdr, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hdr, 0, 4);

    card_build(&s_card_walkie, 30, LV_SYMBOL_AUDIO, "WALKIE-TALKIE",
               "ESP-NOW radio, voice + text", COL_ACCENT, pick_walkie);
    card_build(&s_card_tool, 114, LV_SYMBOL_WIFI, "RF TOOLKIT",
               "ESP32-DIV attack tools", COL_WARN, pick_toolkit);
    card_build(&s_card_assist, 198, LV_SYMBOL_KEYBOARD, "CAIBUDIAN",
               "remote console over BLE", 0x39FF14, pick_assist);

    s_footer = l_label(s_scr, "", COL_MUTED, f_small);
    lv_obj_set_width(s_footer, SCR_W);
    lv_obj_set_style_text_align(s_footer, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_footer, 0, UI_USABLE_H - 20);

    s_left_ms = s_timeout_ms;
    update_footer();

#if UI_RULER
    /* 标尺：每 20 像素一个洋红色数字，看屏幕最底下能显示到哪个数，
     * 就知道真实可见高度。看完把 UI_RULER 改回 0。 */
    for (int y = 180; y <= 318; y += 20) {
        char b[8];
        snprintf(b, sizeof(b), "%d", y);
        lv_obj_t *t = l_label(s_scr, b, 0xFF00FF, f_small);
        lv_obj_set_pos(t, 2, y);
    }
#endif

    lv_timer_create(tick_cb, 1000, NULL);
}

void launcher_show(void)
{
    if (!s_built) launcher_build();
    s_left_ms = s_timeout_ms;
    update_footer();
    lv_scr_load(s_scr);
    lv_refr_now(NULL);
    s_shown_tick = lv_tick_get();
}

lv_obj_t *launcher_screen(void)
{
    return s_scr;
}

bool launcher_active(void)
{
    return (s_scr != NULL) && (lv_scr_act() == s_scr);
}

void launcher_set_timeout(uint32_t ms)
{
    s_timeout_ms = ms;
    if (s_left_ms > ms) s_left_ms = ms;
    update_footer();
}
