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
static uint32_t s_deauth;
static uint32_t s_beacon;
static uint8_t s_last_channel;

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
    if (type != WIFI_PKT_MGMT || buf == NULL) return;

    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    if (pkt->rx_ctrl.sig_len < 2) return;

    const uint8_t fc0 = pkt->payload[0];
    const uint8_t subtype = (uint8_t)((fc0 >> 4) & 0x0f);

    portENTER_CRITICAL_ISR(&s_mux);
    s_mgmt++;
    if (subtype == 12 || subtype == 10) { /* deauth / disassoc */
        s_deauth++;
    } else if (subtype == 8) {            /* beacon */
        s_beacon++;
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
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT,
    };
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(promisc_cb);
    if (esp_wifi_set_promiscuous(true) == ESP_OK) {
        s_monitor_active = true;
    } else {
        ESP_LOGW(TAG, "promiscuous enable failed");
    }
}

static void do_scan(void)
{
    static wifi_ap_record_t recs[RF_MAX_APS];

    if (s_monitor_active) stop_promisc_locked();

    rf_lock();
    s_snap.scanning = true;
    rf_unlock();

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
        if (now - last_ms >= 1000) {
            uint32_t d, b, m, ch;
            portENTER_CRITICAL(&s_mux);
            d = s_deauth;
            b = s_beacon;
            m = s_mgmt;
            ch = s_last_channel;
            portEXIT_CRITICAL(&s_mux);

            uint32_t dt = now - last_ms;
            uint32_t dr = dt ? ((d - last_deauth) * 1000 / dt) : 0;
            uint32_t br = dt ? ((b - last_beacon) * 1000 / dt) : 0;
            last_ms = now;
            last_deauth = d;
            last_beacon = b;

            rf_lock();
            s_snap.deauth_total = d;
            s_snap.beacon_total = b;
            s_snap.mgmt_total = m;
            s_snap.deauth_rate = dr;
            s_snap.beacon_rate = br;
            s_snap.channel = ch;
            s_snap.alert_deauth = (dr >= 5);
            s_snap.alert_beacon = (br >= 80);
            s_snap.monitor = s_monitor_active;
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
