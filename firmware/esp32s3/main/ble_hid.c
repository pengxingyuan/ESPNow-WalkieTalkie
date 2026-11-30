/**
 * @file ble_hid.c
 * @brief BLE Rubber Ducky: minimal HID keyboard over GATT (NimBLE) + script engine.
 *
 * Script format (default /spiffs/ducky/default.txt):
 *   DELAY 500
 *   STRING hello world
 *   ENTER
 *   GUI r
 *   CTRL ALT t
 *
 * The host must pair once; after encryption the script runs automatically.
 */
#include "ble_hid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_time.h"
#include "div_store.h"

static const char *TAG = "BLE_HID";

#define HID_DEFAULT_SCRIPT "/spiffs/ducky/default.txt"
#define KEY_DELAY_MS 14

/* ───────────────────────── UUIDs ───────────────────────── */

static const ble_uuid16_t uuid_svc_hid   = BLE_UUID16_INIT(0x1812);
static const ble_uuid16_t uuid_chr_info  = BLE_UUID16_INIT(0x2A4A);
static const ble_uuid16_t uuid_chr_map   = BLE_UUID16_INIT(0x2A4B);
static const ble_uuid16_t uuid_chr_ctrl  = BLE_UUID16_INIT(0x2A4C);
static const ble_uuid16_t uuid_chr_proto = BLE_UUID16_INIT(0x2A4E);
static const ble_uuid16_t uuid_chr_input = BLE_UUID16_INIT(0x2A4D);
static const ble_uuid16_t uuid_dsc_ref   = BLE_UUID16_INIT(0x2908);

/* ───────────────────────── report map ───────────────────────── */

static const uint8_t s_report_map[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x06,        /* Usage (Keyboard) */
    0xA1, 0x01,        /* Collection (Application) */
    0x05, 0x07,        /*   Usage Page (Key Codes) */
    0x19, 0xE0,        /*   Usage Minimum (224) */
    0x29, 0xE7,        /*   Usage Maximum (231) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1) */
    0x95, 0x08,        /*   Report Count (8) */
    0x81, 0x02,        /*   Input (Data, Variable, Absolute) - modifiers */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x08,        /*   Report Size (8) */
    0x81, 0x01,        /*   Input (Constant) - reserved byte */
    0x95, 0x05,        /*   Report Count (5) */
    0x75, 0x01,        /*   Report Size (1) */
    0x05, 0x08,        /*   Usage Page (LEDs) */
    0x19, 0x01,        /*   Usage Minimum (1) */
    0x29, 0x05,        /*   Usage Maximum (5) */
    0x91, 0x02,        /*   Output (Data, Variable, Absolute) - LEDs */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x03,        /*   Report Size (3) */
    0x91, 0x01,        /*   Output (Constant) - padding */
    0x95, 0x06,        /*   Report Count (6) */
    0x75, 0x08,        /*   Report Size (8) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x65,        /*   Logical Maximum (101) */
    0x05, 0x07,        /*   Usage Page (Key Codes) */
    0x19, 0x00,        /*   Usage Minimum (0) */
    0x29, 0x65,        /*   Usage Maximum (101) */
    0x81, 0x00,        /*   Input (Data, Array) - key array */
    0xC0,              /* End Collection */
};

static const uint8_t s_hid_info[4] = {0x11, 0x01, 0x00, 0x02}; /* v1.11, no country, flags */

/* ───────────────────────── state ───────────────────────── */

static struct {
    bool started;
    uint16_t conn_handle;
    uint16_t report_handle;
    bool secured;
    const char *script;
    uint8_t report[8];
    volatile bool typing;
    volatile int keys_sent;
    TaskHandle_t task;
} H;

static int hid_access(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg);

static struct ble_gatt_chr_def s_hid_chrs[] = {
    {
        .uuid = &uuid_chr_info.u,
        .access_cb = hid_access,
        .flags = BLE_GATT_CHR_F_READ,
    },
    {
        .uuid = &uuid_chr_map.u,
        .access_cb = hid_access,
        .flags = BLE_GATT_CHR_F_READ,
    },
    {
        .uuid = &uuid_chr_ctrl.u,
        .access_cb = hid_access,
        .flags = BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid = &uuid_chr_proto.u,
        .access_cb = hid_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP,
    },
    {
        .uuid = &uuid_chr_input.u,
        .access_cb = hid_access,
        .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
        .descriptors = (struct ble_gatt_dsc_def[]) {
            {
                .uuid = &uuid_dsc_ref.u,
                .att_flags = BLE_ATT_F_READ,
                .access_cb = hid_access,
            },
            {0},
        },
    },
    {0},
};

static const struct ble_gatt_svc_def s_hid_svc[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &uuid_svc_hid.u,
        .characteristics = s_hid_chrs,
    },
    {0},
};

/* Services may only be registered once per boot. */
static bool s_svcs_registered;

static int hid_access(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)arg;
    const ble_uuid_t *uuid = ctxt->chr ? ctxt->chr->uuid : NULL;

    if (uuid == NULL) {
        /* descriptor access */
        if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
            uint8_t ref[2] = {0x00, 0x01};   /* report id 0, type input */
            return os_mbuf_append(ctxt->om, ref, sizeof(ref)) == 0
                       ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return BLE_ATT_ERR_UNLIKELY;
    }

    if (ble_uuid_cmp(uuid, &uuid_chr_info.u) == 0) {
        return os_mbuf_append(ctxt->om, s_hid_info, sizeof(s_hid_info)) == 0
                   ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(uuid, &uuid_chr_map.u) == 0) {
        return os_mbuf_append(ctxt->om, s_report_map, sizeof(s_report_map)) == 0
                   ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(uuid, &uuid_chr_proto.u) == 0) {
        uint8_t mode = 0x01;   /* report protocol */
        return os_mbuf_append(ctxt->om, &mode, 1) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(uuid, &uuid_chr_input.u) == 0) {
        if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
            return os_mbuf_append(ctxt->om, H.report, sizeof(H.report)) == 0
                       ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        return 0;
    }
    if (ble_uuid_cmp(uuid, &uuid_chr_ctrl.u) == 0) {
        return 0;   /* control point writes ignored */
    }
    (void)attr_handle;
    return BLE_ATT_ERR_UNLIKELY;
}

/* ───────────────────────── HID keycodes ───────────────────────── */

static uint8_t ascii_to_key(char c)
{
    if (c >= 'a' && c <= 'z') return (uint8_t)(0x04 + (c - 'a'));
    if (c >= 'A' && c <= 'Z') return (uint8_t)(0x04 + (c - 'A'));
    if (c >= '1' && c <= '9') return (uint8_t)(0x1E + (c - '1'));
    if (c == '0') return 0x27;
    switch (c) {
    case '\n': return 0x28;   /* enter */
    case '\t': return 0x2B;
    case ' ':  return 0x2C;
    case '-':  return 0x2D;
    case '=':  return 0x2E;
    case '[':  return 0x2F;
    case ']':  return 0x30;
    case '\\': return 0x31;
    case ';':  return 0x33;
    case '\'': return 0x34;
    case '`':  return 0x35;
    case ',':  return 0x36;
    case '.':  return 0x37;
    case '/':  return 0x38;
    default:   return 0x00;
    }
}

static const struct {
    const char *name;
    uint8_t mod;
    uint8_t key;
} s_special[] = {
    {"ENTER", 0, 0x28}, {"RETURN", 0, 0x28}, {"TAB", 0, 0x2B},
    {"ESC", 0, 0x29},   {"ESCAPE", 0, 0x29}, {"SPACE", 0, 0x2C},
    {"BACKSPACE", 0, 0x2A}, {"DELETE", 0, 0x4C}, {"UP", 0, 0x52},
    {"DOWN", 0, 0x51},  {"LEFT", 0, 0x50},   {"RIGHT", 0, 0x4F},
    {"HOME", 0, 0x4A},  {"END", 0, 0x4D},    {"GUI", 0x08, 0},  /* win key alone */
    {"WINDOWS", 0x08, 0},
};

/* Modifier bits: CTRL 0x01, SHIFT 0x02, ALT 0x04, GUI 0x08 */
static uint8_t parse_modifier(const char *tok)
{
    if (strcasecmp(tok, "CTRL") == 0 || strcasecmp(tok, "CONTROL") == 0) return 0x01;
    if (strcasecmp(tok, "SHIFT") == 0) return 0x02;
    if (strcasecmp(tok, "ALT") == 0) return 0x04;
    if (strcasecmp(tok, "GUI") == 0 || strcasecmp(tok, "WIN") == 0) return 0x08;
    return 0;
}

static bool send_report(uint8_t mod, uint8_t key)
{
    if (H.conn_handle == 0 || H.report_handle == 0) return false;

    H.report[0] = mod;
    H.report[2] = key;

    struct os_mbuf *om = ble_hs_mbuf_from_flat(H.report, sizeof(H.report));
    if (om == NULL) return false;
    ble_gatts_notify_custom(H.conn_handle, H.report_handle, om);

    /* release */
    memset(H.report, 0, sizeof(H.report));
    struct os_mbuf *om2 = ble_hs_mbuf_from_flat(H.report, sizeof(H.report));
    if (om2 != NULL) {
        ble_gatts_notify_custom(H.conn_handle, H.report_handle, om2);
    }
    H.keys_sent++;
    return true;
}

static void type_char(char c)
{
    uint8_t mod = 0;
    uint8_t key = ascii_to_key(c);

    /* shift for symbols and uppercase */
    if (c >= 'A' && c <= 'Z') mod = 0x02;
    switch (c) {
    case '!': mod = 0x02; key = 0x1E; break;
    case '@': mod = 0x02; key = 0x1F; break;
    case '#': mod = 0x02; key = 0x20; break;
    case '$': mod = 0x02; key = 0x21; break;
    case '%': mod = 0x02; key = 0x22; break;
    case '^': mod = 0x02; key = 0x23; break;
    case '&': mod = 0x02; key = 0x24; break;
    case '*': mod = 0x02; key = 0x25; break;
    case '(': mod = 0x02; key = 0x26; break;
    case ')': mod = 0x02; key = 0x27; break;
    case '_': mod = 0x02; key = 0x2D; break;
    case '+': mod = 0x02; key = 0x2E; break;
    case ':': mod = 0x02; key = 0x33; break;
    case '"': mod = 0x02; key = 0x34; break;
    case '<': mod = 0x02; key = 0x36; break;
    case '>': mod = 0x02; key = 0x37; break;
    case '?': mod = 0x02; key = 0x38; break;
    case '~': mod = 0x02; key = 0x35; break;
    default: break;
    }

    if (key != 0) {
        send_report(mod, key);
        vTaskDelay(pdMS_TO_TICKS(KEY_DELAY_MS));
    }
}

/* ───────────────────────── script engine ───────────────────────── */

static const char *default_script_body =
    "DELAY 800\n"
    "STRING ESP-NOW walkie-talkie BLE keyboard\n"
    "ENTER\n"
    "DELAY 300\n"
    "STRING hello from the toolkit\n"
    "ENTER\n";

static void ducky_task(void *arg)
{
    (void)arg;
    H.typing = true;
    H.keys_sent = 0;

    const char *path = H.script ? H.script : HID_DEFAULT_SCRIPT;
    FILE *f = fopen(path, "r");

    ESP_LOGW(TAG, "ducky start: %s", path);
    vTaskDelay(pdMS_TO_TICKS(600));   /* let the host settle after pairing */

    if (f == NULL) {
        ESP_LOGW(TAG, "no script file, typing built-in demo");
        for (const char *p = default_script_body; *p; p++) {
            type_char(*p);
        }
    } else {
        char line[128];
        while (fgets(line, sizeof(line), f) != NULL) {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
            if (n == 0) continue;

            if (strncasecmp(line, "DELAY ", 6) == 0) {
                int ms = atoi(line + 6);
                if (ms > 0 && ms <= 20000) vTaskDelay(pdMS_TO_TICKS(ms));
                continue;
            }
            if (strncasecmp(line, "STRING ", 7) == 0) {
                for (const char *p = line + 7; *p; p++) type_char(*p);
                continue;
            }
            if (strncasecmp(line, "REM ", 4) == 0 || line[0] == '#') {
                continue;
            }

            /* token sequence: [MODIFIERS...] KEY */
            uint8_t mod = 0;
            uint8_t key = 0;
            char buf[96];
            snprintf(buf, sizeof(buf), "%s", line);

            char *save = NULL;
            for (char *tok = strtok_r(buf, " +", &save); tok;
                 tok = strtok_r(NULL, " +", &save)) {
                uint8_t m = parse_modifier(tok);
                if (m) {
                    mod |= m;
                    continue;
                }
                bool found = false;
                for (size_t i = 0; i < sizeof(s_special) / sizeof(s_special[0]); i++) {
                    if (strcasecmp(tok, s_special[i].name) == 0) {
                        key = s_special[i].key;
                        mod |= s_special[i].mod;
                        found = true;
                        break;
                    }
                }
                if (!found && strlen(tok) == 1) {
                    key = ascii_to_key(tok[0]);
                    if (tok[0] >= 'A' && tok[0] <= 'Z') mod |= 0x02;
                }
                if (key) break;
            }
            if (key == 0 && mod == 0x08) key = 0x00;   /* bare GUI press */
            if (key != 0 || mod != 0) {
                send_report(mod, key);
                vTaskDelay(pdMS_TO_TICKS(KEY_DELAY_MS * 2));
            }
        }
        fclose(f);
    }

    H.typing = false;
    H.task = NULL;
    ESP_LOGW(TAG, "ducky done: %d keys", H.keys_sent);
    vTaskDelete(NULL);
}

/* ───────────────────────── GAP ───────────────────────── */

static int hid_gap_cb(struct ble_gap_event *event, void *arg);

static void start_advertising_cb(void)
{
    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = 0x20;
    p.itvl_max = 0x30;

    uint8_t own = 0;
    if (ble_hs_id_infer_auto(0, &own) != 0) return;
    ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &p, hid_gap_cb, NULL);
}

static int hid_gap_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            H.conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "host connected");
            ble_gap_security_initiate(H.conn_handle);
        } else {
            start_advertising_cb();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "host disconnected");
        H.conn_handle = 0;
        H.secured = false;
        if (H.started) start_advertising_cb();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0) {
            H.secured = true;
            ESP_LOGI(TAG, "paired, running script");
            if (H.task == NULL && H.report_handle != 0) {
                xTaskCreate(ducky_task, "ducky", 4096, NULL, 4, &H.task);
            }
        }
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (H.started) start_advertising_cb();
        break;
    default:
        break;
    }
    return 0;
}

/* ───────────────────────── public API ───────────────────────── */

bool ble_hid_start(void)
{
    if (H.started) return true;
    if (!ble_hs_synced()) {
        ESP_LOGE(TAG, "BLE host not running");
        return false;
    }

    ble_time_suspend();

    /* Just Works pairing: enough for Windows/Linux, no PIN entry. */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 0;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 0;
    ble_hs_cfg.sm_our_key_dist = 0;
    ble_hs_cfg.sm_their_key_dist = 0;

    if (!s_svcs_registered) {
        if (ble_gatts_count_cfg(s_hid_svc) != 0) {
            ESP_LOGE(TAG, "count_cfg failed");
            return false;
        }
        if (ble_gatts_add_svcs(s_hid_svc) != 0) {
            ESP_LOGE(TAG, "add_svcs failed");
            return false;
        }
        s_svcs_registered = true;
    }

    uint16_t val_handle = 0;
    if (ble_gatts_find_chr(&uuid_svc_hid.u, &uuid_chr_input.u, NULL, &val_handle) == 0) {
        H.report_handle = val_handle;
    } else {
        ESP_LOGW(TAG, "input report handle not found, notify disabled");
    }

    ble_svc_gap_device_appearance_set(0x03C1);
    ble_svc_gap_device_name_set("BT Keyboard");

    H.started = true;
    H.conn_handle = 0;
    H.secured = false;

    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.appearance = 0x03C1;
    fields.appearance_is_present = 1;
    const char *name = "BT Keyboard";
    fields.name = (uint8_t *)name;
    fields.name_len = (uint8_t)strlen(name);
    fields.name_is_complete = 1;
    if (ble_gap_adv_set_fields(&fields) != 0) {
        ESP_LOGE(TAG, "adv fields failed");
    }

    struct ble_gap_adv_params p = {0};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    p.itvl_min = 0x20;
    p.itvl_max = 0x30;

    uint8_t own = 0;
    if (ble_hs_id_infer_auto(0, &own) != 0) {
        H.started = false;
        return false;
    }
    if (ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &p, hid_gap_cb, NULL) != 0) {
        ESP_LOGE(TAG, "adv start failed");
        H.started = false;
        return false;
    }

    ESP_LOGW(TAG, "HID keyboard advertising as 'BT Keyboard'");
    return true;
}

void ble_hid_stop(void)
{
    if (!H.started) return;
    H.started = false;
    if (ble_gap_adv_active()) ble_gap_adv_stop();
    if (H.conn_handle) {
        ble_gap_terminate(H.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        H.conn_handle = 0;
    }
    H.secured = false;
    ble_time_resume();
}

bool ble_hid_running(void) { return H.started; }
bool ble_hid_connected(void) { return H.conn_handle != 0; }

const char *ble_hid_status(void)
{
    if (!H.started) return "IDLE";
    if (H.typing) return "TYPING";
    if (H.conn_handle) return H.secured ? "PAIRED" : "PAIRING";
    return "ADVERTISING";
}

int ble_hid_script_count(void)
{
    if (!div_store_init()) return 0;
    return div_store_count("/spiffs/ducky");
}

void ble_hid_set_script(const char *path)
{
    H.script = path;
}
