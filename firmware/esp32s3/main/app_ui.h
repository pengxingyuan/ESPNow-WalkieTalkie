/**
 * @file app_ui.h
 * @brief Walkie-talkie UI (LVGL 8.4, portrait 240x320, black/neon-green)
 */
#ifndef APP_UI_H
#define APP_UI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_LINK_DISCONNECTED = 0,
    UI_LINK_SEARCHING,
    UI_LINK_CONNECTED,
} ui_link_state_t;

typedef struct {
    void (*on_send_text)(const char *text);
    void (*on_ptt_start)(void);
    void (*on_ptt_stop)(void);
    void (*on_pair_request)(const char *peer_name);
    void (*on_scan_request)(void);
    /** user edited the local node name (settings / NODES page) */
    void (*on_name_set)(const char *name);
    /** speaker volume percent 0..100 */
    void (*on_volume_set)(int percent);
    /** backlight brightness percent 0..100 */
    void (*on_brightness_set)(int percent);
} ui_callbacks_t;

void ui_app_init(void);
void ui_app_set_callbacks(const ui_callbacks_t *cbs);
void ui_app_set_link(ui_link_state_t state, const char *peer_name);
void ui_app_set_battery(uint8_t percent);
void ui_app_add_message(const char *text, bool outgoing);
/** incoming message with sender label prefix */
void ui_app_add_message_from(const char *sender, const char *text);
void ui_app_add_system_message(const char *text);
void ui_app_set_voice_level(uint8_t level);
/** show TALK/RX indicator with a level bar (tx/rx false = hide) */
void ui_app_set_voice_state(bool tx, bool rx, uint8_t level);
void ui_app_set_name(const char *name);

typedef struct {
    char name[24];
    int8_t rssi;
} ui_peer_t;

void ui_app_set_peers(const ui_peer_t *peers, int count);

/** Open the FIND (RSSI locator) page for a peer name (NULL/"" = no target). */
void ui_app_open_find(const char *name);

/** Free-form text prompt: opens the keyboard and hands the entered text to cb
 *  (called only for non-empty input). Used e.g. to rename the portal AP. */
void ui_app_prompt_text(const char *initial, uint8_t max_len, void (*cb)(const char *text));

/** 打开同一个横屏键盘，但每次按键都实时交给 cb（BLE HID 透传用）。
 *  不确认、不收集文本 —— 用来把这块屏当成蓝牙键盘。
 *  disc_cb：键盘屏上"断开"按钮的回调（可为 NULL，为 NULL 时不显示该按钮）。 */
void ui_app_open_hid_keys(void (*cb)(const char *key), void (*disc_cb)(void));

/** 关掉上面的横屏键盘（恢复竖屏）。 */
void ui_app_close_typing(void);

/** HID 模式下切换 Ctrl 的预备状态：输入框边框变色，提示"下一键带 Ctrl"。 */
void ui_app_set_hid_ctrl_armed(bool armed);

/** 横屏键盘当前是否正显示着（用户可能已经按 X 关掉了）。 */
bool ui_app_typing_active(void);

/* ── 横屏触摸板（蓝牙鼠标用）── */

typedef struct {
    void (*move)(int8_t dx, int8_t dy);   /* 相对位移，已按灵敏度缩放 */
    void (*click)(uint8_t button);        /* 1 = 左键，2 = 右键 */
    void (*wheel)(int8_t dir);            /* +1 向上，-1 向下 */
    void (*disc)(void);                   /* 触摸板上的 DISC：真的断开连接 */
} ui_mouse_cb_t;

/** 打开横屏触摸板。拖动 = 移动，轻点 = 左键单击。 */
void ui_app_open_mouse(const ui_mouse_cb_t *cb);

/** 关掉触摸板，恢复竖屏。 */
void ui_app_close_mouse(void);

/** 触摸板当前是否正显示着。 */
bool ui_app_mouse_active(void);

/** Update a peer RSSI; only refreshes FIND if it is the current target. */
void ui_app_update_rssi(const char *name, int8_t rssi);

/** Reset the idle timer (touch/message/voice activity). */
void ui_app_note_activity(void);

/** Called from the main loop: auto-standby after 60 s of no activity. */
void ui_app_process_idle(void);

/** Switch from the boot animation to the main screen. */
void ui_app_show_main(void);

/** Called from the main loop: horizontal swipe-back gesture. */
void ui_app_gesture_process(void);

/** A drawing-board packet arrived from ESP-NOW (called from net_link_process). */
void ui_app_draw_packet(const uint8_t *payload, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* APP_UI_H */
