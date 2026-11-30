/**
 * @file ble_hid.h
 * @brief BLE Rubber Ducky: HID over GATT keyboard that types a script.
 */
#ifndef BLE_HID_H
#define BLE_HID_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Register the HID service and start connectable advertising. */
bool ble_hid_start(void);
void ble_hid_stop(void);
bool ble_hid_running(void);
bool ble_hid_connected(void);

/** Human-readable state for the UI ("ADVERTISING", "CONNECTED", "TYPING"). */
const char *ble_hid_status(void);

/** Number of scripts found in /spiffs/ducky. */
int ble_hid_script_count(void);

/** Optional: pick a specific script path (default /spiffs/ducky/default.txt). */
void ble_hid_set_script(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* BLE_HID_H */
