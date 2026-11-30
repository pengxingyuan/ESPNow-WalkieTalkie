/**
 * @file div_wifi.h
 * @brief Wi-Fi toolkit layer on top of div_atk: hidden-SSID revealer, Karma,
 *        captive portal and packet monitor (with PCAP capture to SPIFFS).
 */
#ifndef DIV_WIFI_H
#define DIV_WIFI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- hidden SSID revealer ---- */

typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    uint8_t channel;
} div_hidden_t;

/** Make sure the radio/AP interface is ready. */
bool div_wifi_init(void);

/** Pick the strongest hidden AP and start deauth + sniff. */
bool div_hidden_start(void);
void div_hidden_stop(void);
bool div_hidden_running(void);
/** Number of revealed SSIDs (may be 0 while still probing). */
int div_hidden_results(div_hidden_t *out, int max);
uint32_t div_hidden_deauths(void);

/* ---- Karma ---- */

bool div_karma_start(void);
void div_karma_stop(void);
bool div_karma_running(void);
/** SSIDs harvested from probe requests. */
int div_karma_ssids(char out[][33], int max);
uint32_t div_karma_probes(void);

/** Called from the toolbox refresh timer: rotate harvested SSIDs into beacons. */
void div_karma_tick(void);

/* ---- captive portal ---- */

bool div_portal_start(const char *ssid);
void div_portal_stop(void);
bool div_portal_running(void);
int div_portal_clients(void);
uint32_t div_portal_hits(void);

/* ---- packet monitor ---- */

typedef struct {
    uint32_t mgmt, ctrl, data;
    uint32_t beacon, probe_req, deauth, assoc;
    uint8_t channel;
    bool running;
    uint32_t captured;   /* frames buffered for PCAP */
} div_mon_stats_t;

bool div_mon_start(void);
void div_mon_stop(void);
void div_mon_get(div_mon_stats_t *out);
/** Channel hop while the monitor page is visible. */
void div_mon_tick(void);
/** Flush the captured frames to /spiffs/captures/pcap_NNNN.pcap */
bool div_mon_save_pcap(char *path, size_t path_len);

/* ───────── MANA：主动应答探测请求 ───────── */
bool div_mana_start(void);
void div_mana_stop(void);
bool div_mana_running(void);
uint32_t div_mana_sent(void);

/* ───────── WPA 握手 / PMKID 抓取（纯被动） ───────── */
void div_crack_start(void);
void div_crack_stop(void);
bool div_crack_running(void);
int  div_crack_pmkid_count(void);
int  div_crack_hs_count(void);
/** 导出 hashcat 22000 到 /spiffs/captures/wpa_NNNN.22000 */
bool div_crack_save(char *path, size_t path_len);

#ifdef __cplusplus
}
#endif

#endif /* DIV_WIFI_H */
