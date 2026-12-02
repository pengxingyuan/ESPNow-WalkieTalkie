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
    uint8_t bssid[6];   /* 隐藏 AP 的 BSSID（揭示它的那一帧的来源） */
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

/** 当前配置的 AP 名称（存 NVS，没设过就回落到内置默认值）。 */
const char *div_portal_ssid(void);

/** 改 AP 名称并存进 NVS。长度 1..32 字节；门户正开着会立即改名。 */
bool div_portal_set_ssid(const char *ssid);

/** 启动门户。ssid 传 NULL/"" 就用 div_portal_ssid() 里存的名称。 */
bool div_portal_start(const char *ssid);
void div_portal_stop(void);
bool div_portal_running(void);
int div_portal_clients(void);
/** 所有 HTTP 请求数（含系统探测）。 */
uint32_t div_portal_hits(void);

/** 一笔被捕获的提交。 */
typedef struct {
    char user[40];
    char pass[40];
} div_portal_hit_t;

/** 累计提交次数（掉电清零）。 */
uint32_t div_portal_submits(void);

/** 最近提交的账号密码，最新的在前。返回实际条数（最多 max）。 */
int div_portal_recent(div_portal_hit_t *out, int max);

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
