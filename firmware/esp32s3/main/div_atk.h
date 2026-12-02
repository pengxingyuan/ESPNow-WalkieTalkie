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
/** 洪泛诱饵上限。空口大约 850 fps 封顶，128 个 SSID 每个还能刷新 ~6 次/秒，
 *  再往上加只会互相稀释。内存 128×33 B = 4.2 KB，从 PSRAM 分配。 */
#define DIV_ATK_MAX_SSID 128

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

/** CSA 信道切换攻击（Action 帧 + 克隆信标，都在白名单内）。
 *  冒充目标 AP 宣告"立刻切到 new_ch"，客户端会跟着跳信道，
 *  效果是让客户端反复掉线重连。
 *
 *  @param privacy 目标 AP 是否加密（决定信标里的 Privacy 能力位）。
 *                 WIFI_AUTH_OPEN 传 false，其余传 true —— 能力位和目标对不上
 *                 会让客户端怀疑这条信标的真实性。
 *  @note 广播 Action 帧多数客户端会丢弃；真正起作用的是信标里的 CSA IE
 *        （信标永不加密，开了 PMF 也照样被处理）。实现上以信标为主。
 *  调用前先 div_atk_set_channel() 锁定目标 AP 的信道。 */
bool div_atk_csa_start(const uint8_t bssid[6], const char *ssid, uint8_t new_ch,
                       uint16_t pps, bool privacy);
void div_atk_csa_stop(void);

/** Beacon flood: up to DIV_ATK_MAX_SSID SSIDs cycled, channel hopping. `pps` clamped 1..1000. */
bool div_atk_beacon_start(const char *const *ssids, int count, uint16_t pps);
void div_atk_beacon_stop(void);

/** Probe-request flood impersonating clients looking for `ssids`. `pps` clamped 1..1000.
 *
 *  每帧会换一个本地管理(locally administered)的随机源 MAC，并带随机序列号、
 *  extended supported rates 与 HT capabilities IE；每 4 帧夹一帧广播探测
 *  （SSID 长度 0）。这样在 AP / WIDS 眼里是"很多台设备在扫"，而不是一台。 */
bool div_atk_probe_start(const char *const *ssids, int count, uint16_t pps);
void div_atk_probe_stop(void);

/** 用一份现成的 SSID 列表起探测洪泛，典型用法是扫描到的**真实 AP 名**——
 *  定向探测只有名字完全匹配时对方才会应答，用编造的名字等于空放空口。
 *
 *  @param fixed_ch 0 = 1-13 自动轮询；1..13 = 锁在该信道
 */
bool div_atk_probe_list_start(const char *const *ssids, int count,
                              uint16_t pps, uint8_t fixed_ch);

/** 自动生成诱饵 SSID 再起洪泛 —— 上层不用自己维护 128 个字符串。
 *
 *  @param beacon   true = 信标洪泛，false = 探测请求洪泛
 *  @param prefix   NULL/"" → 随机 8 位字母数字；否则生成 "prefix-01" .. "prefix-NN"
 *  @param count    诱饵数量，夹到 1..DIV_ATK_MAX_SSID
 *  @param pps      总发射速率，夹到 1..1000
 *  @param fixed_ch 0 = 1-13 自动轮询；1..13 = 锁在该信道
 */
bool div_atk_flood_auto(bool beacon, const char *prefix, int count,
                        uint16_t pps, uint8_t fixed_ch);

/** 实测发射速率（帧/秒），每 0.5 秒刷新一次。
 *  撞到空口上限后这个数就涨不动了——调 pps 时看它最准。 */
uint32_t div_atk_pps_now(void);

/** 当前生效的配置回读（任一项可传 NULL）。 */
void div_atk_get_cfg(uint16_t *pps, int *ssid_n, uint8_t *fixed_ch);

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
