/**
 * @file ble_link.c
 * @brief NimBLE 传输层实现：GATT 服务 + 广播 + 帧收发。
 *
 * 设计约束（来自本项目实测）：
 *   - S3 内部 DRAM 只有 ~157KB，Wi-Fi(59KB)+I2S(30KB)+NimBLE(28KB) 装不下，
 *     所以进入远程台模式前必须先 net_link_radio_release()，退出后再重建 Wi-Fi。
 *   - NimBLE 的 GATT 表必须在 host sync 之前注册，sync 之后 add_svcs 无效。
 */
#include "ble_link.h"

#include <string.h>

#include "esp_bt.h"
#include "esp_mac.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "BLE_LINK";

#define DEVICE_NAME "CAIBUDIAN-AI"

/* 8f7a0001-3c2e-4b6a-9d11-5e0c7a9b0001（128 位 UUID 按小端字节序书写） */
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x01, 0x00, 0x9b, 0x7a, 0x0c, 0x5e, 0x11, 0x9d,
                     0x6a, 0x4b, 0x2e, 0x3c, 0x01, 0x00, 0x7a, 0x8f);
/* 8f7a0002-… 上行通知 */
static const ble_uuid128_t s_tx_uuid =
    BLE_UUID128_INIT(0x02, 0x00, 0x9b, 0x7a, 0x0c, 0x5e, 0x11, 0x9d,
                     0x6a, 0x4b, 0x2e, 0x3c, 0x01, 0x00, 0x7a, 0x8f);
/* 8f7a0003-… 下行写入 */
static const ble_uuid128_t s_rx_uuid =
    BLE_UUID128_INIT(0x03, 0x00, 0x9b, 0x7a, 0x0c, 0x5e, 0x11, 0x9d,
                     0x6a, 0x4b, 0x2e, 0x3c, 0x01, 0x00, 0x7a, 0x8f);

static uint8_t s_own_addr_type;
static uint8_t s_rnd_addr[6];
static volatile bool s_up;
static volatile bool s_synced;
static volatile bool s_connected;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_tx_handle;
static volatile uint16_t s_mtu = 23;
static ble_link_rx_cb_t s_rx_cb;
static SemaphoreHandle_t s_tx_lock;
static volatile uint32_t s_tx_frames;
static volatile uint32_t s_rx_frames;

static int ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg);
static int ble_gap_event_cb(struct ble_gap_event *event, void *arg);

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_tx_uuid.u,
                .access_cb = ble_gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_tx_handle,
            },
            {
                .uuid = &s_rx_uuid.u,
                .access_cb = ble_gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {0},
        },
    },
    {0},
};

/* ─────────────────────────── GATT 访问 ─────────────────────────── */

static int ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        /* TX 特征的读值：给个版本串，方便用 nRF Connect 确认连的是对的设备 */
        const char *ver = "CAIBUDIAN-1";
        if (os_mbuf_append(ctxt->om, ver, (uint16_t)strlen(ver)) != 0) {
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint8_t buf[BLE_FRAME_MAX];
        uint16_t len = 0;
        int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &len);
        if (rc != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }
        s_rx_frames++;
        if (s_rx_cb != NULL) {
            s_rx_cb(buf, len);
        }
        return 0;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

/* ─────────────────────────── 广播 ─────────────────────────── */

static void ble_advertise(void)
{
    if (!s_synced || s_connected) {
        return;
    }

    /* 广播包里放 128 位服务 UUID（18 字节）+ flags（3 字节）= 21 字节；
     * 名字放扫描响应，两边都不超 31 字节。 */
    uint8_t adv[31];
    int n = 0;
    adv[n++] = 0x02;
    adv[n++] = 0x01;
    adv[n++] = 0x06; /* 通用可发现 + 不支持 BR/EDR */
    adv[n++] = 17;
    adv[n++] = 0x07; /* 完整 128 位服务 UUID 列表 */
    memcpy(adv + n, s_svc_uuid.value, 16);
    n += 16;
    int rc = ble_gap_adv_set_data(adv, n);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv data rc=%d", rc);
        return;
    }

    uint8_t rsp[31];
    int m = 0;
    size_t nl = strlen(DEVICE_NAME);
    rsp[m++] = (uint8_t)(nl + 1);
    rsp[m++] = 0x09; /* 完整本地名 */
    memcpy(rsp + m, DEVICE_NAME, nl);
    m += (int)nl;
    rc = ble_gap_adv_rsp_set_data(rsp, m);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv rsp rc=%d", rc);
    }

    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params,
                           ble_gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv start rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "advertising as %s", DEVICE_NAME);
    }
}

/* ─────────────────────────── GAP 事件 ─────────────────────────── */

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            s_connected = true;
            ESP_LOGW(TAG, "PC connected, handle=%d (own_addr_type=%d)", s_conn_handle,
                     (int)s_own_addr_type);
            struct ble_gap_upd_params upd = {
                .itvl_min = 12,  /* 15ms */
                .itvl_max = 24,  /* 30ms */
                .latency = 0,
                .supervision_timeout = 400, /* 4s */
                .min_ce_len = 0,
                .max_ce_len = 0,
            };
            int rc = ble_gap_update_params(s_conn_handle, &upd);
            if (rc != 0) {
                ESP_LOGW(TAG, "conn params update rc=%d", rc);
            }
        } else {
            ESP_LOGW(TAG, "connect failed status=%d", event->connect.status);
            ble_advertise();
        }
        break;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGW(TAG, "PC disconnected reason=%d", event->disconnect.reason);
        s_connected = false;
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        ble_advertise();
        break;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ble_advertise();
        break;

    case BLE_GAP_EVENT_MTU:
        s_mtu = event->mtu.value;
        ESP_LOGI(TAG, "MTU=%u", (unsigned)s_mtu);
        break;

    case BLE_GAP_EVENT_SUBSCRIBE:
        ESP_LOGI(TAG, "subscribe attr=%d notify=%d",
                 event->subscribe.attr_handle, event->subscribe.cur_notify);
        break;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "enc change status=%d", event->enc_change.status);
        break;

    default:
        break;
    }
    return 0;
}

static void ble_on_sync(void)
{
    /* 随机静态地址：Windows 会按地址缓存 GATT 表，换地址等于让它重新发现 */
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BT);
    memcpy(s_rnd_addr, mac, sizeof(mac));
    s_rnd_addr[0] ^= 0x5a;
    s_rnd_addr[5] |= 0xC0;  /* 静态随机地址：最高两位置 1 */
    ble_hs_id_set_rnd(s_rnd_addr);

    int rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "id infer rc=%d", rc);
        return;
    }
    s_synced = true;
    uint16_t svc_handle = 0;
    uint16_t chr_handle = 0;
    int frc = ble_gatts_find_svc(&s_svc_uuid.u, &svc_handle);
    uint16_t chr_val_handle = 0;
    int crc = ble_gatts_find_chr(&s_svc_uuid.u, &s_tx_uuid.u, &chr_handle, &chr_val_handle);
    ESP_LOGW(TAG, "GATT self-check: svc rc=%d h=%u | chr rc=%d def=%u val=%u",
             frc, (unsigned)svc_handle, crc, (unsigned)chr_handle, (unsigned)chr_val_handle);
    ble_advertise();
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset reason=%d", reason);
    s_synced = false;
}

static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ─────────────────────────── 生命周期 ─────────────────────────── */

bool ble_link_start(void)
{
    if (s_up) {
        return true;
    }

    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);

    size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_LOGW(TAG, "BLE start: internal free=%u largest=%u", (unsigned)free_int,
             (unsigned)largest);
    if (largest < 24 * 1024) {
        ESP_LOGE(TAG, "BLE skipped: no contiguous internal block (%u B)", (unsigned)largest);
        return false;
    }

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        return false;
    }

    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sync_cb = ble_on_sync;

    /* Just Works：不绑定、不要求 MITM，避免 Windows 一上来配对失败就断链 */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 0;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 0;
    ble_hs_cfg.sm_our_key_dist = 0;
    ble_hs_cfg.sm_their_key_dist = 0;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(DEVICE_NAME);

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    ESP_LOGI(TAG, "count_cfg rc=%d", rc);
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

    if (s_tx_lock == NULL) {
        s_tx_lock = xSemaphoreCreateMutex();
    }

    nimble_port_freertos_init(ble_host_task);
    s_connected = false;
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    s_mtu = 23;
    s_up = true;
    ESP_LOGW(TAG, "BLE up, internal free=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return true;
}

void ble_link_stop(void)
{
    if (!s_up) {
        return;
    }
    s_connected = false;
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    if (ble_hs_synced() && ble_gap_adv_active()) {
        ble_gap_adv_stop();
    }
    esp_err_t err = nimble_port_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nimble_port_stop: %s", esp_err_to_name(err));
    }
    nimble_port_deinit();
    s_synced = false;
    s_up = false;
    ESP_LOGW(TAG, "BLE down, internal free=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

bool ble_link_is_up(void)
{
    return s_up;
}

bool ble_link_is_connected(void)
{
    return s_connected;
}

uint16_t ble_link_mtu(void)
{
    return s_mtu;
}

void ble_link_set_rx_callback(ble_link_rx_cb_t cb)
{
    s_rx_cb = cb;
}

uint32_t ble_link_tx_frames(void)
{
    return s_tx_frames;
}

uint32_t ble_link_rx_frames(void)
{
    return s_rx_frames;
}

/* ─────────────────────────── 发送 ─────────────────────────── */

esp_err_t ble_link_send_frame(const uint8_t *data, uint16_t len)
{
    if (!s_connected || s_tx_handle == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    uint16_t limit = (s_mtu > 3) ? (uint16_t)(s_mtu - 3) : 20;
    if (len > limit) {
        ESP_LOGW(TAG, "frame %u > mtu payload %u", (unsigned)len, (unsigned)limit);
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_tx_lock != NULL && xSemaphoreTake(s_tx_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    esp_err_t out = ESP_OK;
    if (om == NULL) {
        out = ESP_ERR_NO_MEM;
    } else {
        int rc = ble_gatts_notify_custom(s_conn_handle, s_tx_handle, om);
        if (rc != 0) {
            out = ESP_FAIL;
        } else {
            s_tx_frames++;
        }
    }
    if (s_tx_lock != NULL) {
        xSemaphoreGive(s_tx_lock);
    }
    return out;
}

esp_err_t ble_link_send_audio(uint8_t type, uint8_t persona, uint16_t seq,
                              int16_t pred, int8_t index,
                              const uint8_t *adpcm, uint16_t len)
{
    uint8_t frame[BLE_FRAME_MAX];
    if (len > BLE_FRAME_MAX - BLE_AUDIO_HDR_LEN) {
        return ESP_ERR_INVALID_SIZE;
    }
    frame[0] = type;
    frame[1] = persona;
    frame[2] = (uint8_t)(seq & 0xFF);
    frame[3] = (uint8_t)(seq >> 8);
    frame[4] = (uint8_t)(pred & 0xFF);
    frame[5] = (uint8_t)((pred >> 8) & 0xFF);
    frame[6] = (uint8_t)index;
    frame[7] = 0;
    if (len > 0 && adpcm != NULL) {
        memcpy(frame + BLE_AUDIO_HDR_LEN, adpcm, len);
    }
    return ble_link_send_frame(frame, (uint16_t)(BLE_AUDIO_HDR_LEN + len));
}

esp_err_t ble_link_send_text(uint8_t type, const char *text)
{
    if (text == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t total = strlen(text);
    uint16_t limit = (s_mtu > 3) ? (uint16_t)(s_mtu - 3) : 20;
    size_t chunk = (size_t)(limit > 6 ? limit - 6 : 14);
    size_t offset = 0;
    esp_err_t out = ESP_OK;
    while (offset < total || (total == 0 && offset == 0)) {
        size_t n = total - offset;
        if (n > chunk) {
            n = chunk;
        }
        uint8_t frame[BLE_FRAME_MAX];
        frame[0] = type;
        frame[1] = (uint8_t)((offset + n >= total) ? 1 : 0); /* 末片标志 */
        frame[2] = (uint8_t)(offset & 0xFF);
        frame[3] = (uint8_t)((offset >> 8) & 0xFF);
        memcpy(frame + 4, text + offset, n);
        out = ble_link_send_frame(frame, (uint16_t)(4 + n));
        if (out != ESP_OK) {
            return out;
        }
        offset += n;
        if (total == 0) {
            break;
        }
    }
    return out;
}
