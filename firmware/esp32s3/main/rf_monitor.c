/**
 * @file rf_monitor.c
 * @brief Passive 2.4 GHz Wi-Fi analyzer and defensive monitor.
 *
 * IMPORTANT: this file only scans and receives. It never calls
 * esp_wifi_80211_tx() or transmits management/control frames.
 */
#include "rf_monitor.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "RF_MON";

static SemaphoreHandle_t s_lock;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static rf_snapshot_t s_snap;
static volatile bool s_scan_req;
static volatile bool s_monitor_req;
static bool s_monitor_active;
static StaticTask_t s_rf_task_buf;
static StackType_t s_rf_stack[4096 / sizeof(StackType_t)];

static uint32_t s_mgmt;
static uint32_t s_ctrl;
static uint32_t s_data;
static uint32_t s_deauth;
static uint32_t s_beacon;
static uint32_t s_probe_req;
static uint32_t s_probe_resp;
static uint32_t s_auth_frames;
static uint32_t s_assoc;
static uint32_t s_action;
static uint8_t s_last_channel;
static uint32_t s_heal_count;
static uint32_t s_scan_started_ms;

static void rf_lock(void)
{
    if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void rf_unlock(void)
{
    if (s_lock != NULL) xSemaphoreGive(s_lock);
}

static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (buf == NULL) return;

    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    if (pkt->rx_ctrl.sig_len < 2) return;

    const uint8_t fc0 = pkt->payload[0];
    const uint8_t subtype = (uint8_t)((fc0 >> 4) & 0x0f);

    portENTER_CRITICAL_ISR(&s_mux);
    if (type == WIFI_PKT_MGMT) {
        s_mgmt++;
        switch (subtype) {
        case 8:  s_beacon++; break;               /* beacon */
        case 4:  s_probe_req++; break;            /* probe request */
        case 5:  s_probe_resp++; break;           /* probe response */
        case 10: /* disassoc */
        case 12: s_deauth++; break;               /* deauth */
        case 11: s_auth_frames++; break;          /* authentication */
        case 0:  s_assoc++; break;                /* association request */
        case 1:  s_assoc++; break;                /* association response */
        case 13: s_action++; break;               /* action */
        default: break;
        }
    } else if (type == WIFI_PKT_CTRL) {
        s_ctrl++;
    } else {
        s_data++;
    }
    s_last_channel = pkt->rx_ctrl.channel;
    portEXIT_CRITICAL_ISR(&s_mux);
}

static void stop_promisc_locked(void)
{
    if (!s_monitor_active) return;
    esp_wifi_set_promiscuous(false);
    s_monitor_active = false;
}

static void start_promisc_locked(void)
{
    if (s_monitor_active) return;
    wifi_promiscuous_filter_t filter = {
        /* all three classes, counters only: no payload parsing, no TX */
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT |
                       WIFI_PROMIS_FILTER_MASK_CTRL |
                       WIFI_PROMIS_FILTER_MASK_DATA,
    };
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(promisc_cb);
    if (esp_wifi_set_promiscuous(true) == ESP_OK) {
        s_monitor_active = true;
    } else {
        ESP_LOGW(TAG, "promiscuous enable failed");
    }
}

/* --- helpers used by do_scan() --- */

static void analyse_scan_results(void)
{
    memset(s_snap.ch_aps, 0, sizeof(s_snap.ch_aps));
    memset(s_snap.ch_energy, 0, sizeof(s_snap.ch_energy));
    memset(s_snap.dup_ssid, 0, sizeof(s_snap.dup_ssid));
    s_snap.dup_ssid_count = 0;
    s_snap.hidden_count = 0;
    s_snap.open_count = 0;

    uint16_t energy[RF_CHANNELS];
    memset(energy, 0, sizeof(energy));

    for (int i = 0; i < s_snap.ap_count; i++) {
        rf_ap_t *ap = &s_snap.aps[i];

        if (ap->channel >= 1 && ap->channel <= RF_CHANNELS) {
            s_snap.ch_aps[ap->channel - 1]++;
            /* -30 dBm -> 100, -95 dBm -> 0 */
            int s = (int)ap->rssi + 95;
            if (s < 0) s = 0;
            if (s > 65) s = 65;
            energy[ap->channel - 1] += (uint16_t)(s * s / 42);
        }

        if (ap->ssid[0] == '\0') {
            s_snap.hidden_count++;
        }
        if (ap->auth == WIFI_AUTH_OPEN) {
            s_snap.open_count++;
        }
    }

    /* duplicate SSID detection (>=2 BSSIDs sharing one SSID) */
    for (int i = 0; i < s_snap.ap_count; i++) {
        const char *a = s_snap.aps[i].ssid;
        if (a[0] == '\0') continue;

        bool already = false;
        for (int k = 0; k < s_snap.dup_ssid_count; k++) {
            if (strcmp(s_snap.dup_ssid[k], a) == 0) { already = true; break; }
        }
        if (already) continue;

        int hits = 0;
        for (int j = 0; j < s_snap.ap_count; j++) {
            if (j == i) continue;
            if (strcmp(s_snap.aps[j].ssid, a) == 0) hits++;
        }
        if (hits > 0 && s_snap.dup_ssid_count < RF_MAX_DUP_SSID) {
            strncpy(s_snap.dup_ssid[s_snap.dup_ssid_count], a, 32);
            s_snap.dup_ssid_count++;
        }
    }

    uint8_t top = 0;
    uint16_t top_n = 0;
    for (int c = 0; c < RF_CHANNELS; c++) {
        uint16_t e = energy[c];
        if (e > 100) e = 100;
        s_snap.ch_energy[c] = (uint8_t)e;
        if (s_snap.ch_aps[c] > top_n) {
            top_n = s_snap.ch_aps[c];
            top = (uint8_t)(c + 1);
        }
    }
    s_snap.top_channel = top;
}

static void do_scan(void)
{
    static wifi_ap_record_t recs[RF_MAX_APS];

    if (s_monitor_active) stop_promisc_locked();

    rf_lock();
    s_snap.scanning = true;
    rf_unlock();
    s_scan_started_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

    wifi_scan_config_t cfg = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
    };
    esp_err_t err = esp_wifi_scan_start(&cfg, true);
    uint16_t count = 0;
    if (err == ESP_OK) {
        esp_wifi_scan_get_ap_num(&count);
        if (count > RF_MAX_APS) count = RF_MAX_APS;
        if (count > 0) {
            err = esp_wifi_scan_get_ap_records(&count, recs);
        }
    }
    ESP_LOGI(TAG, "scan done: %u APs, err=%s", (unsigned)count, esp_err_to_name(err));

    rf_lock();
    if (err == ESP_OK) {
        s_snap.ap_count = 0;
        for (int i = 0; i < count; i++) {
            rf_ap_t *ap = &s_snap.aps[s_snap.ap_count++];
            memset(ap, 0, sizeof(*ap));
            strncpy(ap->ssid, (const char *)recs[i].ssid, sizeof(ap->ssid) - 1);
            memcpy(ap->bssid, recs[i].bssid, 6);
            ap->rssi = recs[i].rssi;
            ap->channel = recs[i].primary;
            ap->auth = recs[i].authmode;
        }
        s_snap.scan_gen++;
        analyse_scan_results();
    } else {
        ESP_LOGW(TAG, "scan failed: %s", esp_err_to_name(err));
    }
    s_snap.scanning = false;
    rf_unlock();

    if (s_monitor_req) start_promisc_locked();
}

static void rf_task(void *arg)
{
    (void)arg;
    uint32_t last_ms = 0;
    uint32_t last_deauth = 0;
    uint32_t last_beacon = 0;
    uint32_t last_mgmt = 0;
    uint32_t last_ctrl = 0;
    uint32_t last_data = 0;
    uint32_t stuck_ms = 0;

    ESP_LOGI(TAG, "rf task started");
    while (1) {
        if (s_scan_req) {
            s_scan_req = false;
            do_scan();
        }

        if (s_monitor_req != s_monitor_active) {
            if (s_monitor_req) {
                start_promisc_locked();
            } else {
                stop_promisc_locked();
            }
        }

        uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);

        /* --- watchdog: requested but not running for 5 s -> restart --- */
        if (s_monitor_req && !s_monitor_active) {
            stuck_ms += 100;
            if (stuck_ms >= 5000) {
                stuck_ms = 0;
                s_heal_count++;
                ESP_LOGW(TAG, "monitor stalled, restarting (%u)", (unsigned)s_heal_count);
                start_promisc_locked();
            }
        } else {
            stuck_ms = 0;
        }

        /* --- watchdog: scan flag stuck for 15 s -> clear it --- */
        rf_lock();
        bool scanning = s_snap.scanning;
        uint32_t scan_ms = s_scan_started_ms;
        rf_unlock();
        if (scanning && (now - scan_ms) > 15000) {
            rf_lock();
            s_snap.scanning = false;
            rf_unlock();
            s_heal_count++;
            ESP_LOGW(TAG, "scan stalled, cleared (%u)", (unsigned)s_heal_count);
        }

        if (now - last_ms >= 1000) {
            uint32_t d, b, m, c, a, ch, pr, ps, au, as, ac;
            portENTER_CRITICAL(&s_mux);
            d = s_deauth;
            b = s_beacon;
            m = s_mgmt;
            c = s_ctrl;
            a = s_data;
            ch = s_last_channel;
            pr = s_probe_req;
            ps = s_probe_resp;
            au = s_auth_frames;
            as = s_assoc;
            ac = s_action;
            portEXIT_CRITICAL(&s_mux);

            uint32_t dt = now - last_ms;
            uint32_t dr = dt ? ((d - last_deauth) * 1000 / dt) : 0;
            uint32_t br = dt ? ((b - last_beacon) * 1000 / dt) : 0;
            uint32_t mr = dt ? ((m - last_mgmt) * 1000 / dt) : 0;
            uint32_t cr = dt ? ((c - last_ctrl) * 1000 / dt) : 0;
            uint32_t ar = dt ? ((a - last_data) * 1000 / dt) : 0;
            last_ms = now;
            last_deauth = d;
            last_beacon = b;
            last_mgmt = m;
            last_ctrl = c;
            last_data = a;

            rf_lock();
            s_snap.deauth_total = d;
            s_snap.beacon_total = b;
            s_snap.mgmt_total = m;
            s_snap.ctrl_total = c;
            s_snap.data_total = a;
            s_snap.deauth_rate = dr;
            s_snap.beacon_rate = br;
            s_snap.mgmt_rate = mr;
            s_snap.ctrl_rate = cr;
            s_snap.data_rate = ar;
            s_snap.probe_req = pr;
            s_snap.probe_resp = ps;
            s_snap.auth_frames = au;
            s_snap.assoc_frames = as;
            s_snap.action_frames = ac;
            s_snap.channel = ch;
            s_snap.alert_deauth = (dr >= 5);
            s_snap.alert_beacon = (br >= 80);
            s_snap.monitor = s_monitor_active;
            s_snap.heal_count = s_heal_count;
            rf_unlock();
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void rf_monitor_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    memset(&s_snap, 0, sizeof(s_snap));
    TaskHandle_t h = xTaskCreateStaticPinnedToCore(
        rf_task, "rf_mon", 4096 / sizeof(StackType_t), NULL, 3,
        s_rf_stack, &s_rf_task_buf, 1);
    ESP_LOGI(TAG, "passive 2.4G monitor ready (no TX), task=%p", (void *)h);
}

void rf_monitor_request_scan(void)
{
    s_scan_req = true;
}

void rf_monitor_set_monitor(bool on)
{
    s_monitor_req = on;
}

void rf_monitor_get_snapshot(rf_snapshot_t *out)
{
    if (out == NULL) return;
    rf_lock();
    *out = s_snap;
    rf_unlock();
}
