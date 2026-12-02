/**
 * @file ble_hid.h
 * @brief BLE Rubber Ducky: HID over GATT keyboard that types a script.
 */
#ifndef BLE_HID_H
#define BLE_HID_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register the HID service and start connectable advertising. */
bool ble_hid_start(void);

/** 当前 HID profile：键盘 / 鼠标，两者互斥。
 *
 *  服务结构完全相同，只有 Report Map 的内容不一样，所以不需要两套服务定义。
 *  但必须在 NimBLE host sync **之前**选定 —— sync 之后 GATT 表就锁死了。
 *  切换 profile 需要重启蓝牙栈（约 0.5 秒，主机侧会看到断开重连）。 */
typedef enum {
    BLE_HID_MODE_KEYBOARD = 0,
    BLE_HID_MODE_MOUSE = 1,
} ble_hid_mode_t;

void ble_hid_set_mode(ble_hid_mode_t m);
ble_hid_mode_t ble_hid_mode(void);

/* ── 鼠标（仅 BLE_HID_MODE_MOUSE 有效）── */

/** 相对移动。dx/dy 范围 -127..127，超出会被截断。 */
bool ble_hid_mouse_move(int8_t dx, int8_t dy);

/** 直接设置按键状态位：bit0 左键、bit1 右键、bit2 中键。 */
bool ble_hid_mouse_buttons(uint8_t mask);

/** 完整点击一次（按下 → 保持 hold_ms → 松开）。1 = 左键，2 = 右键。 */
bool ble_hid_mouse_click(uint8_t button, uint16_t hold_ms);

/** 滚轮：正数向上，负数向下。 */
bool ble_hid_mouse_wheel(int8_t dz);

/** 在 NimBLE host sync 之前注册 HID 服务。
 *  由 ble_time_start() 调用 —— sync 之后 GATT 表就锁定了，
 *  那时再 add_svcs 服务进不去，查句柄必然失败。 */
bool ble_hid_register_svcs(void);
void ble_hid_stop(void);
bool ble_hid_running(void);
bool ble_hid_connected(void);

/** Human-readable state for the UI ("ADVERTISING", "CONNECTED", "TYPING"). */
const char *ble_hid_status(void);

/** 清空所有绑定密钥（NVS 里的配对记录）。
 *  对端还残留旧配对时，两边密钥对不上会卡在"正在连接"，
 *  需要两边都清掉再重新配对。 */
void ble_hid_clear_bonds(void);

/** Number of scripts found in /spiffs/ducky. */
int ble_hid_script_count(void);

/** Optional: pick a specific script path (default /spiffs/ducky/default.txt). */
void ble_hid_set_script(const char *path);

/* ── 交互式键盘（触摸屏打字） ── */

/** 发送一个字符，自动处理需要 Shift 的符号。未连接时返回 false。 */
bool ble_hid_type_char(char c);

/** 同上，但叠加一个修饰键（1=CTRL 2=SHIFT 4=ALT 8=GUI）。
 *  用来实现触摸屏上的 Ctrl+C / Ctrl+V 这类组合。 */
bool ble_hid_type_char_mod(char c, uint8_t extra_mod);

/** 直接发组合键：mod 是修饰键位掩码（1=CTRL 2=SHIFT 4=ALT 8=GUI），
 *  key 是 HID usage code（0x04..0x65）。用于方向键、退格、回车等。 */
bool ble_hid_send_key(uint8_t mod, uint8_t key);

#ifdef __cplusplus
}
#endif

#endif /* BLE_HID_H */
