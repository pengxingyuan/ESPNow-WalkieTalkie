/**
 * @file ble_time.h
 * @brief BLE time-sync peripheral (NUS-style service) for the S3 clock
 */
#ifndef BLE_TIME_H
#define BLE_TIME_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ble_time_init(void);

/** 按需启动 BLE（工具箱 BLE 页面用）。返回 false 表示内部 RAM 不足。
 *  调用前必须先 net_link_radio_release() 把 Wi-Fi 驱动放掉，否则装不下。 */
bool ble_time_start(void);

/** 关闭 BLE 并把控制器占用的内部 RAM 归还堆。 */
void ble_time_stop(void);

/** BLE 控制器当前是否在运行。 */
bool ble_time_is_up(void);

/** Set the system clock from a Unix epoch (seconds). */
bool ble_time_set_epoch(uint32_t epoch);

/** Apply a time received from another S3 (no BLE master flag). */
bool ble_time_apply_epoch(uint32_t epoch);

/** Take a pending BLE-synced epoch (0 if none) so the main loop can broadcast it. */
bool ble_time_take_sync(uint32_t *epoch);

/** True if the system clock has a plausible value. */
bool ble_time_time_valid(void);

/** True after a BLE time write has been accepted. */
bool ble_time_is_synced(void);

/** Stop advertising so the toolkit can own the advertiser (BLE jam/spoof/ducky). */
void ble_time_suspend(void);

/** Resume time-sync advertising after the toolkit releases BLE. */
void ble_time_resume(void);

#ifdef __cplusplus
}
#endif

#endif /* BLE_TIME_H */
