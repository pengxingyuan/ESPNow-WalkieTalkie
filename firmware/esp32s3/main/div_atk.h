/**
 * @file div_atk.h
 * @brief Wi-Fi offensive toolkit ported from ESP32-DIV (MIT).
 *
 * Hardware: ESP32-S3 (internal radio only, no extra parts).
 *
 * Frames are injected with esp_wifi_80211_tx() on the AP interface, so the
 * driver must be in AP (or APSTA) mode. Adding AP mode keeps ESP-NOW alive,
 * but the AP and the ESP-NOW STA interface share one channel: while an attack
 * is running the walkie-talkie link drops to the swept channel. Call
 * div_atk_deinit() (or stop the attack and div_atk_restore_channel()) before
 * resuming voice.
 *
 * Authorized testing only.
 */
#ifndef DIV_ATK_H
#define DIV_ATK_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_wifi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DIV_ATK_MAX_AP  32
#define DIV_ATK_MAX_STA 32

typedef struct {
    uint8_t bssid[6];
    char    ssid[33];
    uint8_t channel;
    int8_t  rssi;
    wifi_auth_mode_t auth;
} div_ap_t;

typedef struct {
    uint8_t mac[6];
    uint8_t bssid[6];
    int8_t  rssi;
} div_sta_t;

/** Bring the radio up in APSTA mode. Safe to call twice; returns false on hard failure. */
bool div_atk_init(void);

/** Stop any running attack and give the radio back (keeps APSTA mode). */
void div_atk_deinit(void);

/** Blocking scan (~1.5 s). Returns AP count, 0 on failure. */
int div_atk_scan_aps(div_ap_t *out, int max);

/** Passive client discovery for one BSSID: sniff `listen_ms` and collect client MACs. */
int div_atk_find_clients(const uint8_t bssid[6], div_sta_t *out, int max, uint32_t listen_ms);

/** Deauth flood. `client` NULL = broadcast deauth of the whole BSSID. `pps` clamped 1..200.
 *  @note ESP-IDF 5.5 的 esp_wifi_80211_tx() 白名单里没有 deauth(0x0c0)，
 *        调用会被驱动拒绝（wifi:unsupport frame type）。保留接口仅为兼容，
 *        实际攻击请用 div_atk_clone_start()。 */
bool div_atk_deauth_start(const uint8_t bssid[6], const uint8_t client[6], uint16_t pps);
void div_atk_deauth_stop(void);

/** BSSID 克隆轰炸（推荐的主力攻击）。
 *  用目标 AP 的 BSSID + SSID 持续广播信标，制造同身份假 AP，
 *  干扰客户端关联。只依赖 beacon 帧，在 IDF 5.5 上实测可用。
 *  调用前先 div_atk_set_channel() 锁定目标信道。
 *  `ssid` 传空字符串时广播隐藏 SSID 信标（用于 HIDDEN 诱导重连）。 */
bool div_atk_clone_start(const uint8_t bssid[6], const char *ssid, uint16_t pps);
void div_atk_clone_stop(void);

/** CSA 信道切换攻击（Action 帧，白名单内）。
 *  冒充目标 AP 广播"立刻切到 new_ch"，客户端会跟着跳信道，
 *  效果接近踢线。deauth 被 IDF 封禁后的替代手段。
 *  调用前先 div_atk_set_channel() 锁定目标 AP 的信道。 */
bool div_atk_csa_start(const uint8_t bssid[6], const char *ssid, uint8_t new_ch, uint16_t pps);
void div_atk_csa_stop(void);

/** Beacon flood: up to 16 SSIDs cycled, channel hopping. `pps` clamped 1..200. */
bool div_atk_beacon_start(const char *const *ssids, int count, uint16_t pps);
void div_atk_beacon_stop(void);

/** Probe-request flood impersonating clients looking for `ssids`. `pps` clamped 1..200. */
bool div_atk_probe_start(const char *const *ssids, int count, uint16_t pps);
void div_atk_probe_stop(void);

/** Stop whatever is running. */
void div_atk_stop_all(void);
bool div_atk_running(void);

/** Counters + current swept channel (0 when idle). */
void div_atk_stats(uint32_t *tx_ok, uint32_t *tx_fail, uint8_t *channel);

/** Park the radio on `channel` (1..13). 0 = auto sweep. */
void div_atk_set_channel(uint8_t channel);

/** Hook for the UI: last deauth seen while sniffing (0 = none yet). */
uint32_t div_atk_deauth_seen(void);

#ifdef __cplusplus
}
#endif

#endif /* DIV_ATK_H */
