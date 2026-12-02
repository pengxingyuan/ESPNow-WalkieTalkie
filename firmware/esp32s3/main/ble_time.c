/**
 * @file ble_time.c
 * @brief NimBLE peripheral exposing a Nordic-UART-style service.
 *
 * Service 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
 *   RX (write) 6E400002-... : ASCII "T<unix_seconds>" or 4-byte LE epoch
 *   TX (read)  6E400003-... : ASCII "T<unix_seconds>"
 *
 * Test with nRF Connect: connect to "ESPNow-Clock", write the RX value as
 * UTF-8 "T1764280000", then read TX or look at the S3 clock screen.
 */
#include "ble_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_log.h"
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_hid.h"

static const char *TAG = "BLE_TIME";

/* Nordic UART Service UUIDs, 128-bit little-endian byte order. */
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_rx_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_tx_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static uint8_t s_own_addr_type;
static volatile bool s_synced;
static volatile uint32_t s_pending_epoch;

static int ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg);
static int ble_gap_event_cb(struct ble_gap_event *event, void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_rx_uuid.u,
                .access_cb = ble_gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_tx_uuid.u,
                .access_cb = ble_gatt_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {0},
        },
    },
    {0},
};

bool ble_time_set_epoch(uint32_t epoch)
{
    if (epoch < 1600000000u || epoch > 4102444800u) {
        return false;
    }
    struct timeval tv = {
        .tv_sec = (time_t)epoch,
        .tv_usec = 0,
    };
    if (settimeofday(&tv, NULL) != 0) {
        return false;
    }
    s_synced = true;
    s_pending_epoch = epoch;
    ESP_LOGI(TAG, "time synced to %lu", (unsigned long)epoch);
    return true;
}

bool ble_time_apply_epoch(uint32_t epoch)
{
    if (epoch < 1600000000u || epoch > 4102444800u) {
        return false;
    }
    struct timeval tv = {
        .tv_sec = (time_t)epoch,
        .tv_usec = 0,
    };
    if (settimeofday(&tv, NULL) != 0) {
        return false;
    }
    ESP_LOGI(TAG, "time synced from network: %lu", (unsigned long)epoch);
    return true;
}

bool ble_time_take_sync(uint32_t *epoch)
{
    uint32_t pending = s_pending_epoch;
    if (pending == 0) {
        return false;
    }
    s_pending_epoch = 0;
    if (epoch != NULL) {
        *epoch = pending;
    }
    return true;
}

bool ble_time_time_valid(void)
{
    return time(NULL) >= 1600000000;
}

bool ble_time_is_synced(void)
{
    return s_synced;
}

static int ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        char buf[32];
        time_t now = time(NULL);
        int n = snprintf(buf, sizeof(buf), "T%lu", (unsigned long)now);
        if (os_mbuf_append(ctxt->om, buf, (uint16_t)n) != 0) {
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t buf[40];
        uint16_t len = 0;
        int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf) - 1, &len);
        if (rc != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        buf[len] = '\0';

        uint32_t epoch = 0;
        if (len >= 2 && (buf[0] == 'T' || buf[0] == 't')) {
            epoch = (uint32_t)strtoul((char *)buf + 1, NULL, 10);
        } else if (len >= 4) {
            memcpy(&epoch, buf, 4);
        } else {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }

        if (!ble_time_set_epoch(epoch)) {
            ESP_LOGW(TAG, "bad time value len=%u", (unsigned)len);
            return BLE_ATT_ERR_UNLIKELY;
        }
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static bool s_adv_suspended;

static void ble_advertise(void)
{
    struct ble_gap_adv_params adv_params;

    if (s_adv_suspended) return;   /* toolkit owns the advertiser */

    /* 广播数据自己拼，不用 ble_gap_adv_set_fields()。
     *
     * 那个接口在本版 NimBLE 里是这么实现的：
     *   #if NIMBLE_BLE_ADVERTISE && !MYNEWT_VAL(BLE_EXT_ADV)
     *       ...正常写字段...
     *   #else
     *       return BLE_HS_ENOTSUP;
     *   #endif
     * 只要那个条件不成立就直接返回 8(ENOTSUP)，原来这里打个日志就 return，
     * 于是时间服务的广播从来没真正发出去过。改成手写 AD 结构 +
     * ble_gap_adv_set_data()，和 ble_hid.c 走同一条可靠路径。 */
    uint8_t adv[31];
    int n = 0;

    adv[n++] = 0x02; adv[n++] = 0x01; adv[n++] = 0x06;   /* Flags: 可发现 + 无 BR/EDR */

    const char *name = ble_svc_gap_device_name();
    size_t nl = (name != NULL) ? strlen(name) : 0;
    if (nl > 26) nl = 26;                                 /* 31 - 3(flags) - 2(AD 头) */

    adv[n++] = (uint8_t)(nl + 1);                         /* AD 长度 */
    adv[n++] = 0x09;                                      /* Complete Local Name */
    memcpy(adv + n, name, nl);
    n += (int)nl;

    int rc = ble_gap_adv_set_data(adv, n);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv data rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, ble_gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv start rc=%d", rc);
    }
}

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ESP_LOGI(TAG, "phone connected");
        } else {
            ble_advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone disconnected");
        ble_advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        ble_advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void ble_on_sync(void)
{
    int rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "id infer rc=%d", rc);
        return;
    }
    ble_advertise();
    ESP_LOGI(TAG, "BLE advertising as ESPNow-Clock");
}

static void ble_on_reset(int reason){
    ESP_LOGW(TAG, "BLE host reset reason=%d", reason);
}

/* ─────────── toolkit handover ─────────── */

void ble_time_suspend(void)
{
    s_adv_suspended = true;
    if (ble_gap_adv_active()) {
        ble_gap_adv_stop();
    }
    ESP_LOGW(TAG, "BLE advertising suspended (toolkit mode)");
}

void ble_time_resume(void)
{
    if (!s_adv_suspended) return;
    s_adv_suspended = false;
    if (ble_hs_synced()) {
        ble_advertise();
    }
}

static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ─────────── 按需启停（工具箱 BLE 页面用） ───────────
 *
 * 背景：ESP32-S3 内部 DRAM 只有 ~157 KB。Wi-Fi(约 59 KB) + I2S 音频(约 30 KB)
 * + NimBLE(约 28 KB) 三者同时存在时只剩 3 KB，任何一次分配都可能失败，
 * 而且会触发 "wifi:Coexist!!!" 让 Wi-Fi 进入按需唤醒，直接破坏 ESP-NOW 的
 * 实时语音。所以 BLE 不再常驻：
 *   - 对讲机模式：只用 Wi-Fi，BLE 完全不在内存里（对讲机行为零变化）
 *   - 工具箱 Wi-Fi 页面：只用 Wi-Fi
 *   - 工具箱 BLE 页面：先 net_link_radio_release() 放掉 Wi-Fi，再 ble_time_start()
 *   - 离开 BLE 页面：ble_time_stop() 归还内存，net_link_radio_prepare() 重建 Wi-Fi
 */

static bool s_ble_up;

bool ble_time_is_up(void)
{
    return s_ble_up;
}

bool ble_time_start(void)
{
    if (s_ble_up) {
        return true;
    }

    /* 回收 Classic-BT 的预留内存：S3 没有 BR/EDR 射频，这块本来就是浪费。 */
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);

    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_LOGW(TAG, "BLE start: free %u B, largest %u B",
             (unsigned)free_int, (unsigned)largest);
    if (largest < 24 * 1024) {
        ESP_LOGE(TAG, "BLE skipped: internal heap %u B, largest block %u B",
                 (unsigned)free_int, (unsigned)largest);
        return false;
    }

    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(ret));
        return false;
    }

    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sync_cb = ble_on_sync;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("ESPNow-Clock");

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_count_cfg rc=%d", rc);
        nimble_port_deinit();
        return false;
    }
    rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "gatts_add_svcs rc=%d", rc);
        nimble_port_deinit();
        return false;
    }

    /* HID 键盘服务必须在这里注册 —— 此刻 host 还没 sync，GATT 表可写。
     * 等 sync 之后再 add_svcs 是无效的（ble_gatts_mutable() 会拒绝），
     * 服务进不去，查句柄必然失败。 */
    ble_hid_register_svcs();

    nimble_port_freertos_init(ble_host_task);
    s_adv_suspended = false;
    s_ble_up = true;
    ESP_LOGW(TAG, "BLE up, internal free=%u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
}

void ble_time_stop(void)
{
    if (!s_ble_up) {
        return;
    }
    s_adv_suspended = true;

    if (ble_hs_synced() && ble_gap_adv_active()) {
        ble_gap_adv_stop();
    }

    esp_err_t err = nimble_port_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nimble_port_stop: %s", esp_err_to_name(err));
    }
    nimble_port_deinit();

    /* 注意：绝对不能在这里调 esp_bt_mem_release(ESP_BT_MODE_BLE)。
     * 它会永久释放蓝牙静态内存池，再次 esp_bt_controller_init() 时控制器
     * 会去清理已经释放的信号量句柄，直接 LoadProhibited 死机
     * （实测第二次进 BLE 页面必崩，栈落在 vQueueDelete）。
     * nimble_port_deinit() 已经把运行时内存还回来了，够用。 */
    s_ble_up = false;
    ESP_LOGW(TAG, "BLE down, internal free=%u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

/* 兼容旧调用：BLE 现在按需启动，开机不再拉起控制器。 */
void ble_time_init(void)
{
    ESP_LOGI(TAG, "BLE is on-demand now (toolbox BLE pages only)");
}
