/**
 * @file div_ble.h
 * @brief BLE toolkit (NimBLE): scanner, sniffer, jammer, Apple/AirTag spoofers.
 */
#ifndef DIV_BLE_H
#define DIV_BLE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  addr[6];
    int8_t   rssi;
    char     name[24];
    uint16_t company;     /* manufacturer id, 0x004C = Apple */
    uint8_t  apple_type;  /* Apple continuity type byte, 0 = none */
    uint32_t last_ms;     /* 最后一次听到的时刻（开机毫秒），用来剔除已离开的设备 */
} div_ble_dev_t;

typedef enum {
    DIV_SPOOF_SOUR_APPLE = 0,   /* Proximity Pairing (0x07)，AirPods 配对弹窗 */
    DIV_SPOOF_AIRTAG,           /* Find My (0x12)，基本不会被识别，见实现注释 */
    DIV_SPOOF_NEARBY,           /* Nearby Action (0x0F)，Apple TV / 迁移 / Wi-Fi 等弹窗 */
    DIV_SPOOF_FASTPAIR,         /* Google Fast Pair (0xFE2C)，安卓"发现附近设备" */
    DIV_SPOOF_GENERIC,
} div_spoof_kind_t;

/** Bring the NimBLE host up (reuses ble_time's instance when present). */
bool div_ble_init(void);
bool div_ble_ready(void);

/** Stop scanning / advertising and hand BLE back to the time service. */
void div_ble_stop_all(void);

/* ---- scanner / sniffer ---- */

bool div_ble_scan_start(void);
/** active=true 时发扫描请求，能拿到只放在 scan response 里的名字，
 *  代价是对面能看到有人在扫描。 */
bool div_ble_scan_start_ex(bool active);
void div_ble_scan_stop(void);
bool div_ble_scan_running(void);
bool div_ble_scan_is_active(void);
int  div_ble_scan_count(void);
/** 按信号强度从强到弱返回前 max 个设备（不是按发现顺序）。 */
int  div_ble_scan_results(div_ble_dev_t *out, int max);
uint32_t div_ble_adv_total(void);
/** Devices matching known card-skimmer heuristics (bluetooth serial modules). */
int  div_ble_skimmers(void);

/** 单台设备是否像侧录器：出厂默认名（HM-10 / JDY- / HC-05 …）
 *  或模块厂家的 OUI 段。给列表逐条标注用。 */
bool div_ble_is_skimmer(const div_ble_dev_t *d);

/* ---- advertiser attacks ---- */

bool div_ble_jam_start(void);
void div_ble_jam_stop(void);
bool div_ble_jam_running(void);
uint32_t div_ble_adv_sent(void);

bool div_ble_spoof_start(div_spoof_kind_t kind);
void div_ble_spoof_stop(void);
bool div_ble_spoof_running(void);

/** 轮播模式已发出多少份载荷。每份都换一个随机 MAC，等于一台"新设备"——
 *  换 MAC 是关键：手机按广播地址去重，地址不变就只算同一台，不会重复弹窗。 */
uint32_t div_ble_spoof_bursts(void);

#ifdef __cplusplus
}
#endif

#endif /* DIV_BLE_H */
