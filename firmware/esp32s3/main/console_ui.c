/**
 * @file console_ui.c
 * @brief CAIBUDIAN 远程台界面（240x320，Siri 风格极简版）。
 *
 * 结构：顶部细状态栏（CAIBUDIAN + PC:ON）→ 中央状态球（光晕/波纹/呼吸/跳动）
 *       → 球下一行文字（READY / 正在聆听 / 正在思考 / 回答文本）
 *       → 底部四个等宽极简按钮（BIG / STAT / CALL / PAUSE）。
 *
 * 动效全部由 60ms 定时器按相位计算，不用 LVGL 动画对象，开销可控。
 */
#include "console_ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#include "app_mode.h"
#include "assist.h"
#include "ble_link.h"

/* 生成的中文字库（tools/gen_cn_font.py） */
extern lv_font_t lv_font_zh_16;

#define SCR_W 240
#define SCR_H 320

#define COL_BLACK   0x000000
#define COL_TEXT    0xF2F6FC
#define COL_DIM     0x6C7684
#define COL_LINE    0x2A3240
#define COL_GREEN   0x35D07A

#define COL_READY   0xF2F7FF
#define COL_LISTEN  0x6FB6FF
#define COL_THINK   0xB69BFF
#define COL_SPEAK   0x66E0E8

#define ORB_CX      120
#define ORB_CY      116
#define ORB_MIN     96

static lv_obj_t *s_scr;
static lv_obj_t *s_link_pill;
static lv_obj_t *s_link_label;
static lv_obj_t *s_ripple;
static lv_obj_t *s_orb;
static lv_obj_t *s_state_label;
static lv_obj_t *s_btn_model;
static bool s_built;
static uint32_t s_shown_tick;
static char s_answer[400];
static char s_status[64];
static uint32_t s_status_until;

static const lv_font_t *f_small;
static const lv_font_t *f_mid;

/* ---------------- helpers ---------------- */

static lv_obj_t *c_label(lv_obj_t *parent, const char *text, uint32_t color,
                         const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text ? text : "");
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font ? font : f_small, 0);
    return l;
}

static lv_obj_t *c_circle(lv_obj_t *parent, lv_coord_t size, uint32_t color, lv_opa_t bg_opa,
                          lv_coord_t border_w, uint32_t border)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, bg_opa, 0);
    lv_obj_set_style_border_width(o, border_w, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void place_centered(lv_obj_t *o, lv_coord_t size)
{
    lv_obj_set_size(o, size, size);
    lv_obj_set_pos(o, ORB_CX - size / 2, ORB_CY - size / 2);
}

static uint32_t state_color(assist_state_t st)
{
    switch (st) {
    case ASSIST_LISTENING: return COL_LISTEN;
    case ASSIST_WAITING:   return COL_THINK;
    case ASSIST_PLAYING:   return COL_SPEAK;
    default:               return COL_READY;
    }
}

/* ---------------- 事件 ---------------- */

static bool input_ready(void)
{
    return (lv_tick_get() - s_shown_tick) > 400;
}

static void orb_pressed(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    assist_ptt_start();
}

static void orb_released(lv_event_t *e)
{
    LV_UNUSED(e);
    assist_ptt_stop();
}

static void send_cmd(uint8_t cmd)
{
    uint8_t frame[2] = {BLE_FRAME_CMD, cmd};
    ble_link_send_frame(frame, sizeof(frame));
}

static void back_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    app_mode_switch_to_launcher();
}

static void model_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    uint8_t next = assist_persona() ? 0 : 1;
    assist_set_persona(next);
    if (s_btn_model != NULL) {
        lv_label_set_text(s_btn_model, next ? "SMALL" : "BIG");
        lv_obj_set_style_text_color(s_btn_model, lv_color_hex(next ? COL_THINK : COL_TEXT), 0);
    }
    {
        uint8_t frame[3] = {BLE_FRAME_CMD, BLE_CMD_PERSONA, next};
        ble_link_send_frame(frame, sizeof(frame));
    }
}

static void status_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    send_cmd(BLE_CMD_STATUS);
}

static void call_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    send_cmd(BLE_CMD_SUMMON);
}

static void pause_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    if (!input_ready()) return;
    send_cmd(BLE_CMD_PAUSE);
}

/* ---------------- 动效 ---------------- */

static void anim_timer_cb(lv_timer_t *t)
{
    LV_UNUSED(t);
    if (s_scr == NULL || lv_scr_act() != s_scr) {
        return;
    }

    assist_state_t st = assist_state();
    uint32_t phase = lv_tick_get() % 1600u;
    float p = (float)phase / 1600.0f;          /* 0..1 */
    lv_coord_t size = ORB_MIN;

    switch (st) {
    case ASSIST_LISTENING: {
        /* 淡蓝：单层波纹缓缓向外扩散 */
        float s = 1.0f + 0.06f * sinf(p * 6.2832f);
        size = (lv_coord_t)(ORB_MIN * s);
        lv_coord_t rip = (lv_coord_t)(ORB_MIN + 10 + 34 * p);
        float fade = 1.0f - p;
        place_centered(s_ripple, rip);
        lv_obj_set_style_border_opa(s_ripple, (lv_opa_t)(150 * fade), 0);
        lv_obj_clear_flag(s_ripple, LV_OBJ_FLAG_HIDDEN);
        break;
    }
    case ASSIST_WAITING: {
        /* 淡紫：呼吸脉动 */
        float s = 1.0f + 0.05f * sinf(p * 6.2832f);
        size = (lv_coord_t)(ORB_MIN * s);
        lv_obj_add_flag(s_ripple, LV_OBJ_FLAG_HIDDEN);
        break;
    }
    case ASSIST_PLAYING: {
        /* 淡青：小幅跳动 */
        float s = 1.0f + 0.035f * sinf(p * 12.566f);
        size = (lv_coord_t)(ORB_MIN * s);
        lv_obj_add_flag(s_ripple, LV_OBJ_FLAG_HIDDEN);
        break;
    }
    default:
        lv_obj_add_flag(s_ripple, LV_OBJ_FLAG_HIDDEN);
        break;
    }

    uint32_t c = state_color(st);
    place_centered(s_orb, size);
    lv_obj_set_style_bg_color(s_orb, lv_color_hex(c), 0);
    lv_obj_set_style_shadow_color(s_orb, lv_color_hex(c), 0);
    lv_obj_set_style_shadow_width(s_orb, st == ASSIST_IDLE ? 12 : 20, 0);

    const char *txt;
    if (st == ASSIST_LISTENING) {
        txt = "正在聆听";
    } else if (st == ASSIST_WAITING) {
        txt = "正在思考";
    } else if (st == ASSIST_PLAYING && s_answer[0] != '\0') {
        txt = s_answer;
    } else if (st == ASSIST_IDLE) {
        if (s_status[0] != '\0' && (int32_t)(s_status_until - lv_tick_get()) > 0) {
            txt = s_status;
        } else {
            txt = ble_link_is_connected() ? "READY" : "未连接电脑";
        }
    } else {
        txt = "";
    }
    lv_label_set_text(s_state_label, txt);
}

/* ---------------- 公共接口 ---------------- */

void console_ui_build(void)
{
    if (s_built) return;
    s_built = true;

    f_small = &lv_font_montserrat_14;
    f_mid = &lv_font_montserrat_16;

    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(COL_BLACK), 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶部状态栏 */
    lv_obj_t *back = lv_obj_create(s_scr);
    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, 30, 22);
    lv_obj_set_pos(back, 8, 6);
    lv_obj_set_style_radius(back, 8, 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(back, 1, 0);
    lv_obj_set_style_border_color(back, lv_color_hex(COL_LINE), 0);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = c_label(back, "<", COL_TEXT, f_small);
    lv_obj_center(bl);

    lv_obj_t *title = c_label(s_scr, "CAIBUDIAN", COL_TEXT, f_mid);
    lv_obj_set_pos(title, 48, 8);

    s_link_pill = lv_obj_create(s_scr);
    lv_obj_remove_style_all(s_link_pill);
    lv_obj_set_size(s_link_pill, 56, 20);
    lv_obj_set_pos(s_link_pill, 172, 6);
    lv_obj_set_style_radius(s_link_pill, 10, 0);
    lv_obj_set_style_bg_color(s_link_pill, lv_color_hex(COL_GREEN), 0);
    lv_obj_set_style_bg_opa(s_link_pill, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_link_pill, LV_OBJ_FLAG_SCROLLABLE);
    s_link_label = c_label(s_link_pill, "PC:ON", 0x06220F, f_small);
    lv_obj_center(s_link_label);

    /* 状态球 + 波纹 */
    s_ripple = c_circle(s_scr, ORB_MIN, COL_LISTEN, LV_OPA_TRANSP, 2, COL_LISTEN);
    place_centered(s_ripple, ORB_MIN);
    lv_obj_add_flag(s_ripple, LV_OBJ_FLAG_HIDDEN);

    s_orb = c_circle(s_scr, ORB_MIN, COL_READY, LV_OPA_COVER, 0, COL_READY);
    place_centered(s_orb, ORB_MIN);
    lv_obj_set_style_shadow_color(s_orb, lv_color_hex(COL_READY), 0);
    lv_obj_set_style_shadow_width(s_orb, 18, 0);
    lv_obj_set_style_shadow_opa(s_orb, 140, 0);
    lv_obj_add_flag(s_orb, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_orb, orb_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_orb, orb_released, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_orb, orb_released, LV_EVENT_PRESS_LOST, NULL);

    /* 球下文字 */
    s_state_label = c_label(s_scr, "READY", COL_TEXT, &lv_font_zh_16);
    lv_obj_set_width(s_state_label, SCR_W - 24);
    lv_obj_set_style_text_align(s_state_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_state_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_state_label, 12, 176);

    /* 底部四个极简按钮 */
    const lv_coord_t by = 296 - 26;
    const struct {
        const char *label;
        lv_coord_t x;
        lv_event_cb_t cb;
        lv_obj_t **keep;
    } btns[] = {
        {"BIG", 8, model_cb, &s_btn_model},
        {"STAT", 66, status_cb, NULL},
        {"CALL", 124, call_cb, NULL},
        {"PAUSE", 182, pause_cb, NULL},
    };
    for (size_t i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        lv_obj_t *b = lv_obj_create(s_scr);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 50, 24);
        lv_obj_set_pos(b, btns[i].x, by);
        lv_obj_set_style_radius(b, 6, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(COL_LINE), 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, btns[i].cb, LV_EVENT_CLICKED, NULL);
        lv_obj_set_style_border_color(b, lv_color_hex(COL_TEXT), LV_STATE_PRESSED);
        lv_obj_t *l = c_label(b, btns[i].label, COL_DIM, f_small);
        lv_obj_center(l);
        if (btns[i].keep != NULL) {
            *btns[i].keep = l;
        }
    }

    lv_timer_create(anim_timer_cb, 60, NULL);
    (void)SCR_H;
}

void console_ui_show(void)
{
    if (!s_built) {
        console_ui_build();
    }
    lv_scr_load(s_scr);
    lv_refr_now(NULL);
    s_shown_tick = lv_tick_get();
}

void console_ui_set_peer_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    const char *a = strstr(text, "\nA: ");
    if (a == NULL) {
        a = strstr(text, "\nA:");
    }
    if (a != NULL) {
        a += 4;
    } else {
        a = text;
        if (strncmp(a, "Q: ", 3) == 0) {
            a += 3;
        }
    }
    /* 球下区域只有 4 行，太长就按 UTF-8 字符边界截断（完整内容在电脑上听/看） */
    size_t len = strlen(a);
    const size_t max_bytes = sizeof(s_answer) - 4;
    if (len <= max_bytes) {
        snprintf(s_answer, sizeof(s_answer), "%s", a);
    } else {
        size_t cut = max_bytes;
        while (cut > 0 && ((unsigned char)a[cut] & 0xC0) == 0x80) {
            cut--;
        }
        memcpy(s_answer, a, cut);
        s_answer[cut] = '\0';
        strncat(s_answer, "…", sizeof(s_answer) - cut - 1);
    }
}

void console_ui_set_remote_status(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }
    /* "model=ollama:qwen2.5-7b;paused=0;hud=1;voice=1" → "qwen2.5-7b 就绪" */
    char model[32] = "";
    bool paused = false;
    const char *p = strstr(text, "model=");
    if (p != NULL) {
        p += 6;
        if (strncmp(p, "ollama:", 7) == 0) {
            p += 7;
        }
        size_t n = 0;
        while (*p != '\0' && *p != ';' && n < sizeof(model) - 1) {
            model[n++] = *p++;
        }
        model[n] = '\0';
    }
    const char *q = strstr(text, "paused=1");
    paused = (q != NULL);
    if (model[0] != '\0') {
        snprintf(s_status, sizeof(s_status), "%s %s", model, paused ? "已暂停" : "就绪");
    } else {
        snprintf(s_status, sizeof(s_status), "%s", paused ? "已暂停" : "就绪");
    }
    s_status_until = lv_tick_get() + 6000;
}
