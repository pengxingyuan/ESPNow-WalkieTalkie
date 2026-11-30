/**
 * @file rf_monitor.h
 * @brief Passive 2.4 GHz Wi-Fi analyzer / defensive monitor.
 *
 * This module never transmits 802.11 frames. It only scans APs and receives
 * frames in promiscuous mode for statistics and alerts.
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
#define RF_CHANNELS 13
#define RF_MAX_DUP_SSID 8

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

    /* --- v1.2 toolbox additions (all from passive reception only) --- */
    uint32_t ctrl_total;
    uint32_t data_total;
    uint32_t mgmt_rate;
    uint32_t ctrl_rate;
    uint32_t data_rate;

    uint32_t probe_req;
    uint32_t probe_resp;
    uint32_t auth_frames;
    uint32_t assoc_frames;
    uint32_t action_frames;

    /** number of APs seen per channel (from the last scan) */
    uint16_t ch_aps[RF_CHANNELS];
    /** 0..100 relative occupancy per channel */
    uint8_t ch_energy[RF_CHANNELS];
    /** channel with the most APs, 0 when unknown */
    uint8_t top_channel;

    /** APs sharing one SSID (possible evil twin / repeater) */
    uint8_t dup_ssid_count;
    /** hidden (empty SSID) APs */
    uint8_t hidden_count;
    /** open (no encryption) APs */
    uint8_t open_count;
    /** SSIDs that appear more than once */
    char dup_ssid[RF_MAX_DUP_SSID][33];

    /** watchdog: how many times the monitor was restarted */
    uint32_t heal_count;
} rf_snapshot_t;

void rf_monitor_init(void);
void rf_monitor_request_scan(void);
void rf_monitor_set_monitor(bool on);
void rf_monitor_get_snapshot(rf_snapshot_t *out);

#ifdef __cplusplus
}
#endif

#endif /* RF_MONITOR_H */
