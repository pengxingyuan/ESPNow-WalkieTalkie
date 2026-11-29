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

#ifdef __cplusplus
}
#endif

#endif /* BLE_TIME_H */
