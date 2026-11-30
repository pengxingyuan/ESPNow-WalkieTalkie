/**
 * @file net_link.h
 * @brief ESP-NOW 点对点链路（文本消息最小闭环）
 *
 * 架构：
 *   - WiFi STA 模式 + 固定信道（ESP-NOW 双方必须同信道）
 *   - 广播发现（HELLO）+ 文本消息（TEXT）
 *   - 接收回调里只做组包，通过 FreeRTOS 队列交给 LVGL 线程（net_link_process）
 *
 * 双模式：WiFi 射频由 app_mode 统一调度。
 *   net_link_preinit() 只读 NVS + 建队列（不碰射频）
 *   net_link_start()   启动/恢复 ESP-NOW（信道 6、心跳、HELLO）
 *   net_link_stop()    释放射频（工具箱模式占用前必须调用）
 */
#ifndef NET_LINK_H
#define NET_LINK_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 一次性初始化：NVS + 名称 + 接收队列（不启动 WiFi） */
void net_link_preinit(void);

/** 预分配 WiFi 驱动（不启动射频）。必须在启动后期内存碎片化之前调用。 */
bool net_link_radio_prepare(void);

/** 启动（或从 net_link_stop 恢复）ESP-NOW：WiFi STA / 信道 6 / 心跳 / HELLO。 */
void net_link_start(void);

/** 停止 ESP-NOW 并释放射频；WiFi 驱动保持已初始化状态，信道回 6。 */
void net_link_stop(void);

/** 当前 ESP-NOW 是否在运行（工具箱模式下为 false，发送接口全部 no-op）。 */
bool net_link_is_running(void);

/** 彻底释放 WiFi 驱动（含 esp_wifi_deinit），把内部 RAM 让给 BLE。
 *  之后如需再用，直接调用 net_link_radio_prepare() 即可重建。 */
void net_link_radio_release(void);

/** preinit + start 的便捷组合（兼容旧调用）。 */
void net_link_init(void);

/** 在 LVGL 主循环里调用：把收到的消息更新到界面 */
void net_link_process(void);

/** 发送一条文本（广播） */
void net_link_send_text(const char *text);

/** Send a voice payload (ESP-NOW broadcast) */
esp_err_t net_link_send_voice(const uint8_t *payload, uint16_t len);

/** Send a drawing-board packet (ESP-NOW broadcast, relayed by mesh) */
esp_err_t net_link_send_draw(const uint8_t *payload, uint16_t len);

/** Broadcast a FIND ping; peers answer with a pong so the S3 can sample RSSI */
void net_link_find_ping(void);

/** Broadcast a time-sync epoch to all S3/8266 nodes (mesh relayed) */
void net_link_send_time(uint32_t epoch);

/** Ask nearby nodes if any of them has a valid clock (mesh relayed) */
void net_link_send_time_request(void);

/** 立即广播一次 HELLO（配对页“扫描/刷新”用） */
void net_link_send_hello(void);

/** Set local node name (stored in NVS + re-announced) */
void net_link_set_name(const char *name);

/** 本机名称，例如 "对讲机-3F2A" */
const char *net_link_get_name(void);

#ifdef __cplusplus
}
#endif

#endif /* NET_LINK_H */
