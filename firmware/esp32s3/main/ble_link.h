/**
 * @file ble_link.h
 * @brief BLE 传输层：手台 ⇄ 电脑（CAIBUDIAN 远程台）
 *
 * 服务 8f7a0001-…；上行 TX（notify）8f7a0002-…；下行 RX（write）8f7a0003-…
 * 帧格式见 docs/空（本文件顶部注释即协议真源）：
 *   [0] type  [1] persona  [2..3] seq  [4..5] pred  [6] index  [7] rsv  [8..] 载荷
 */
#ifndef BLE_LINK_H
#define BLE_LINK_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_FRAME_AUDIO_START 0x01
#define BLE_FRAME_AUDIO_DATA  0x02
#define BLE_FRAME_AUDIO_END   0x03
#define BLE_FRAME_ASK_TEXT    0x10
#define BLE_FRAME_CMD         0x11
#define BLE_FRAME_ANSWER_TEXT 0x20
#define BLE_FRAME_STATUS      0x21

/* 命令号（BLE_FRAME_CMD 的载荷第一个字节） */
#define BLE_CMD_STATUS      1
#define BLE_CMD_SUMMON      2
#define BLE_CMD_PAUSE       3
#define BLE_CMD_RESUME      4
#define BLE_CMD_PERSONA     5
#define BLE_CMD_START_STACK 6
#define BLE_CMD_STOP_STACK  7

#define BLE_AUDIO_HDR_LEN 8
#define BLE_FRAME_MAX     240

/** 收到一整帧时回调（在 NimBLE host 任务里执行，回调里只做拷贝/入队）。 */
typedef void (*ble_link_rx_cb_t)(const uint8_t *frame, uint16_t len);

/** 启动 BLE（调用前必须先 net_link_radio_release() 放掉 Wi-Fi）。 */
bool ble_link_start(void);

/** 停止 BLE 并归还内存。 */
void ble_link_stop(void);

bool ble_link_is_up(void);
bool ble_link_is_connected(void);
uint16_t ble_link_mtu(void);

/** 发送一整帧（不分片；超过 MTU-3 直接失败）。 */
esp_err_t ble_link_send_frame(const uint8_t *data, uint16_t len);

/** 组一个音频帧并发送。adpcm 可为 NULL（START/END）。 */
esp_err_t ble_link_send_audio(uint8_t type, uint8_t persona, uint16_t seq,
                              int16_t pred, int8_t index,
                              const uint8_t *adpcm, uint16_t len);

/** 发送文本类帧（type = ANSWER_TEXT / STATUS），自动分片。 */
esp_err_t ble_link_send_text(uint8_t type, const char *text);

void ble_link_set_rx_callback(ble_link_rx_cb_t cb);

/** 诊断计数 */
uint32_t ble_link_tx_frames(void);
uint32_t ble_link_rx_frames(void);

#ifdef __cplusplus
}
#endif

#endif /* BLE_LINK_H */
