/**
 * @file rf_monitor.h
 * @brief Passive 2.4 GHz Wi-Fi analyzer / defensive deauth/beacon monitor.
 *
 * This module never transmits 802.11 frames. It only scans APs and receives
 * management frames in promiscuous mode for statistics and alerts.
 */
#ifndef RF_MONITOR_H
#define RF_MONITOR_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_wifi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RF_MAX_APS 24
#define RF_MAX_ROWS 4

typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    wifi_auth_mode_t auth;
} rf_ap_t;

typedef struct {
    rf_ap_t aps[RF_MAX_APS];
    int ap_count;
    uint32_t scan_gen;
    bool scanning;
    bool monitor;

    uint32_t mgmt_total;
    uint32_t deauth_total;
    uint32_t beacon_total;
    uint32_t deauth_rate;
    uint32_t beacon_rate;
    uint8_t channel;
    bool alert_deauth;
    bool alert_beacon;
} rf_snapshot_t;

void rf_monitor_init(void);
void rf_monitor_request_scan(void);
void rf_monitor_set_monitor(bool on);
void rf_monitor_get_snapshot(rf_snapshot_t *out);

#ifdef __cplusplus
}
#endif

#endif /* RF_MONITOR_H */
