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
} div_ble_dev_t;

typedef enum {
    DIV_SPOOF_SOUR_APPLE = 0,
    DIV_SPOOF_AIRTAG,
    DIV_SPOOF_GENERIC,
} div_spoof_kind_t;

/** Bring the NimBLE host up (reuses ble_time's instance when present). */
bool div_ble_init(void);
bool div_ble_ready(void);

/** Stop scanning / advertising and hand BLE back to the time service. */
void div_ble_stop_all(void);

/* ---- scanner / sniffer ---- */

bool div_ble_scan_start(void);
void div_ble_scan_stop(void);
bool div_ble_scan_running(void);
int  div_ble_scan_count(void);
int  div_ble_scan_results(div_ble_dev_t *out, int max);
uint32_t div_ble_adv_total(void);
/** Devices matching known card-skimmer heuristics. */
int  div_ble_skimmers(void);

/* ---- advertiser attacks ---- */

bool div_ble_jam_start(void);
void div_ble_jam_stop(void);
bool div_ble_jam_running(void);
uint32_t div_ble_adv_sent(void);

bool div_ble_spoof_start(div_spoof_kind_t kind);
void div_ble_spoof_stop(void);
bool div_ble_spoof_running(void);

#ifdef __cplusplus
}
#endif

#endif /* DIV_BLE_H */
