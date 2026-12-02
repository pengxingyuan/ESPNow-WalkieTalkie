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
#include "host/ble_store.h"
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

/* 标准 Boot Keyboard 报告描述符，**只声明一个输入报告，不带 Report ID**。
 *
 * 注意：不要为了加鼠标给这里塞 Report ID。HID 规范要求一个设备的所有报告
 * 要么全有 ID 要么全没有，所以改键盘就会改变主机看到的描述符，
 * 现有已配对的键盘可能失效。鼠标走独立的一套 profile（另一个服务定义），
 * 由 ble_hid_set_mode() 在 host sync 之前选，两者互斥。 */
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
    0x81, 0x02,        /*   Input (Data, Variable) - 8 个修饰键位 = 1 字节 */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x08,        /*   Report Size (8) */
    0x81, 0x01,        /*   Input (Constant) - 1 字节保留 */
    0x95, 0x06,        /*   Report Count (6) */
    0x75, 0x08,        /*   Report Size (8) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x65,        /*   Logical Maximum (101) */
    0x05, 0x07,        /*   Usage Page (Key Codes) */
    0x19, 0x00,        /*   Usage Minimum (0) */
    0x29, 0x65,        /*   Usage Maximum (101) */
    0x81, 0x00,        /*   Input (Data, Array) - 6 字节键码 */
    0xC0,              /* End Collection */
};

/* 鼠标 profile 的报告描述符：单个输入报告，4 字节，不带 Report ID。
 * 和键盘 profile 互斥，由 H.mode 在 host sync 之前选定。
 *   [0] 按键位   bit0 左键 / bit1 右键 / bit2 中键
 *   [1] X 相对位移  [2] Y 相对位移  [3] 滚轮
 */
static const uint8_t s_mouse_map[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x02,        /* Usage (Mouse) */
    0xA1, 0x01,        /* Collection (Application) */
    0x09, 0x01,        /*   Usage (Pointer) */
    0xA1, 0x00,        /*   Collection (Physical) */
    0x05, 0x09,        /*     Usage Page (Button) */
    0x19, 0x01,        /*     Usage Minimum (1) */
    0x29, 0x03,        /*     Usage Maximum (3) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x25, 0x01,        /*     Logical Maximum (1) */
    0x95, 0x03,        /*     Report Count (3) */
    0x75, 0x01,        /*     Report Size (1) */
    0x81, 0x02,        /*     Input (Data, Variable) - 三个按键位 */
    0x95, 0x01,        /*     Report Count (1) */
    0x75, 0x05,        /*     Report Size (5) */
    0x81, 0x03,        /*     Input (Constant) - 补足 1 字节 */
    0x05, 0x01,        /*     Usage Page (Generic Desktop) */
    0x09, 0x30,        /*     Usage (X) */
    0x09, 0x31,        /*     Usage (Y) */
    0x09, 0x38,        /*     Usage (Wheel) */
    0x15, 0x81,        /*     Logical Minimum (-127) */
    0x25, 0x7F,        /*     Logical Maximum (127) */
    0x75, 0x08,        /*     Report Size (8) */
    0x95, 0x03,        /*     Report Count (3) */
    0x81, 0x06,        /*     Input (Data, Variable, Relative) */
    0xC0,              /*   End Collection (Physical) */
    0xC0,              /* End Collection (Application) */
};

static const uint8_t s_hid_info[4] = {0x11, 0x01, 0x00, 0x02}; /* v1.11, no country, flags */

/* ───────────────────────── state ───────────────────────── */

static struct {
    bool started;
    uint16_t conn_handle;
    uint16_t report_handle;
    ble_hid_mode_t mode;       /* 当前 profile：键盘 / 鼠标，二者互斥 */
    bool secured;
    bool has_script;           /* /spiffs/ducky 里有脚本才自动执行 */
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

static int hid_access(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)arg;
    (void)attr_handle;

    /* 描述符访问必须用 op 判断，**不能**看 ctxt->chr 是否为 NULL。
     *
     * ble_gatt_access_ctxt 里 chr 和 dsc 是 union 的同一块内存：
     *     union { const struct ble_gatt_chr_def *chr;
     *             const struct ble_gatt_dsc_def *dsc; };
     * 读描述符时 ctxt->chr 指向的是**描述符定义**，uuid 非 NULL。
     * 原来那句 "uuid == NULL 就是描述符" 永远不成立，结果报告引用描述符
     * (0x2908) 读出来是个 ATT 错误 —— Windows 拿不到 (report id, 类型)，
     * HID 描述符解析失败，于是报"此设备的驱动程序有问题"，配对后立刻断开。 */
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
        uint8_t ref[2] = {0x00, 0x01};   /* report id = 0, report type = input */
        return os_mbuf_append(ctxt->om, ref, sizeof(ref)) == 0
                   ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    const ble_uuid_t *uuid = ctxt->chr ? ctxt->chr->uuid : NULL;
    if (uuid == NULL) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    if (ble_uuid_cmp(uuid, &uuid_chr_info.u) == 0) {
        return os_mbuf_append(ctxt->om, s_hid_info, sizeof(s_hid_info)) == 0
                   ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (ble_uuid_cmp(uuid, &uuid_chr_map.u) == 0) {
        /* 按当前 profile 决定回哪份报告描述符。服务结构两者相同，
         * 只有这一份数据不同，所以不需要两套服务定义。 */
        if (H.mode == BLE_HID_MODE_MOUSE) {
            return os_mbuf_append(ctxt->om, s_mouse_map, sizeof(s_mouse_map)) == 0
                       ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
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

    /* 按下和释放之间必须留一点时间。
     * 原来两条通知背靠背发（几十微秒），macOS 的键盘状态机偶尔会把它们
     * 合并成一次"按下又立刻松开"之外的状态，表现为漏字。 */
    H.keys_sent++;
    vTaskDelay(pdMS_TO_TICKS(3));

    memset(H.report, 0, sizeof(H.report));
    struct os_mbuf *om2 = ble_hs_mbuf_from_flat(H.report, sizeof(H.report));
    if (om2 != NULL) {
        ble_gatts_notify_custom(H.conn_handle, H.report_handle, om2);
    }
    vTaskDelay(pdMS_TO_TICKS(3));
    return true;
}

/* 把字符翻译成 (修饰键, HID usage)，不发送。
 * 返回 false 表示这个字符打不出来（非 ASCII、或者键码未知）。 */
static bool char_to_report(char c, uint8_t *mod, uint8_t *key)
{
    uint8_t m = 0;
    uint8_t k = ascii_to_key(c);

    if (c >= 'A' && c <= 'Z') m = 0x02;

    switch (c) {
    case '!': m = 0x02; k = 0x1E; break;
    case '@': m = 0x02; k = 0x1F; break;
    case '#': m = 0x02; k = 0x20; break;
    case '$': m = 0x02; k = 0x21; break;
    case '%': m = 0x02; k = 0x22; break;
    case '^': m = 0x02; k = 0x23; break;
    case '&': m = 0x02; k = 0x24; break;
    case '*': m = 0x02; k = 0x25; break;
    case '(': m = 0x02; k = 0x26; break;
    case ')': m = 0x02; k = 0x27; break;
    case '_': m = 0x02; k = 0x2D; break;
    case '+': m = 0x02; k = 0x2E; break;
    case ':': m = 0x02; k = 0x33; break;
    case '"': m = 0x02; k = 0x34; break;
    case '<': m = 0x02; k = 0x36; break;
    case '>': m = 0x02; k = 0x37; break;
    case '?': m = 0x02; k = 0x38; break;
    case '~': m = 0x02; k = 0x35; break;
    default: break;
    }

    *mod = m;
    *key = k;
    return k != 0;
}

bool ble_hid_type_char_mod(char c, uint8_t extra_mod)
{
    uint8_t mod = 0, key = 0;
    if (!char_to_report(c, &mod, &key)) return false;
    return send_report((uint8_t)(mod | extra_mod), key);
}

bool ble_hid_type_char(char c)
{
    return ble_hid_type_char_mod(c, 0);
}

bool ble_hid_send_key(uint8_t mod, uint8_t key)
{
    return send_report(mod, key);
}

/* ───────────────────────── 鼠标 ───────────────────────── */

static bool mouse_send(uint8_t buttons, int8_t dx, int8_t dy, int8_t dz)
{
    if (H.conn_handle == 0 || H.report_handle == 0) return false;
    if (H.mode != BLE_HID_MODE_MOUSE) return false;

    uint8_t m[4] = { buttons, (uint8_t)dx, (uint8_t)dy, (uint8_t)dz };
    struct os_mbuf *om = ble_hs_mbuf_from_flat(m, sizeof(m));
    if (om == NULL) return false;
    return ble_gatts_notify_custom(H.conn_handle, H.report_handle, om) == 0;
}

bool ble_hid_mouse_move(int8_t dx, int8_t dy)
{
    return mouse_send(0, dx, dy, 0);
}

bool ble_hid_mouse_buttons(uint8_t mask)
{
    return mouse_send((uint8_t)(mask & 0x07), 0, 0, 0);
}

bool ble_hid_mouse_click(uint8_t button, uint16_t hold_ms)
{
    uint8_t m = (button == 2) ? 0x02 : 0x01;
    if (!mouse_send(m, 0, 0, 0)) return false;
    vTaskDelay(pdMS_TO_TICKS(hold_ms ? hold_ms : 120));
    return mouse_send(0, 0, 0, 0);
}

bool ble_hid_mouse_wheel(int8_t dz)
{
    if (!mouse_send(0, 0, 0, dz)) return false;
    vTaskDelay(pdMS_TO_TICKS(20));
    return mouse_send(0, 0, 0, 0);
}

void ble_hid_set_mode(ble_hid_mode_t m)
{
    H.mode = m;
    ESP_LOGW(TAG, "HID profile -> %s", (m == BLE_HID_MODE_MOUSE) ? "mouse" : "keyboard");
}

ble_hid_mode_t ble_hid_mode(void)
{
    return H.mode;
}

static void type_char(char c)
{
    uint8_t mod = 0, key = 0;

    if (!char_to_report(c, &mod, &key)) return;

    if (send_report(mod, key)) {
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
            /* 已经加密的重连不要再发起一次 —— 和主机同时发起配对会让
             * 配对流程互相打断，表现成"连上又断"的循环。 */
            struct ble_gap_conn_desc cd;
            if (ble_gap_conn_find(H.conn_handle, &cd) == 0 && !cd.sec_state.encrypted) {
                ble_gap_security_initiate(H.conn_handle);
            }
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
            ESP_LOGI(TAG, "paired");
            /* 只有存在脚本文件时才自动执行。
             * 没有文件就纯当蓝牙键盘用 —— 配对成功不该往对方窗口里乱打一串字。 */
            if (H.has_script && H.task == NULL && H.report_handle != 0) {
                ESP_LOGW(TAG, "script found, running ducky");
                xTaskCreate(ducky_task, "ducky", 4096, NULL, 4, &H.task);
            }
        } else {
            /* 加密失败 —— 多半是两边残留的绑定对不上。
             * 不把这个对端的旧密钥删掉，Windows 就会不停地
             * "连接 → 加密失败 → 断开 → 重连"，表现成电脑上一直在配对。
             * 删掉之后下一次连接会走全新配对，自己恢复。 */
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0) {
                struct ble_store_key_sec key;
                memset(&key, 0, sizeof(key));
                key.peer_addr = desc.peer_id_addr;
                ble_store_delete_peer_sec(&key);
                ble_store_delete_our_sec(&key);
            }
            H.secured = false;
            ESP_LOGW(TAG, "encryption failed (status=%d), dropped stale bond",
                     event->enc_change.status);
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

bool ble_hid_register_svcs(void)
{
    if (ble_gatts_count_cfg(s_hid_svc) != 0) {
        ESP_LOGE(TAG, "HID count_cfg failed");
        return false;
    }
    if (ble_gatts_add_svcs(s_hid_svc) != 0) {
        ESP_LOGE(TAG, "HID add_svcs failed");
        return false;
    }
    ESP_LOGW(TAG, "HID service registered");
    return true;
}

bool ble_hid_start(void)
{
    if (H.started) return true;
    if (!ble_hs_synced()) {
        ESP_LOGE(TAG, "BLE host not running");
        return false;
    }

    ble_time_suspend();

    /* Windows 的 BLE HID 要求设备**绑定**（bonding）。
     *
     * 原来这里是 sm_bonding=0、密钥分发也是 0 —— 配对过程能走完，但双方
     * 都拿不到 LTK/IRK。Windows 连上之后发现对面不是绑定设备，等几秒就
     * 主动断开，并在设备列表里标成"驱动程序错误"。
     *
     * 改成：绑定 + 交换 LTK/IRK + 启用 LE Secure Connections。
     * 配合 sdkconfig 里的 CONFIG_BT_NIMBLE_NVS_PERSIST，密钥重启后还在，
     * 不用每次重新配对。 */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    /* 服务已经由 ble_time_start() 在 sync 之前注册好了。
     * 这里只查句柄 —— 原来在这里才 add_svcs，那时 GATT 表已锁定，
     * 服务压根没进去，所以一直报 "input report handle not found"。 */
    uint16_t val_handle = 0;
    if (ble_gatts_find_chr(&uuid_svc_hid.u, &uuid_chr_input.u, NULL, &val_handle) == 0) {
        H.report_handle = val_handle;
    } else {
        H.report_handle = 0;
        ESP_LOGE(TAG, "HID input report not found -- service missing");
    }

    bool is_mouse = (H.mode == BLE_HID_MODE_MOUSE);

    ble_svc_gap_device_appearance_set(is_mouse ? 0x03C2 : 0x03C1);
    ble_svc_gap_device_name_set(is_mouse ? "BT Mouse" : "BT Keyboard");

    /* 有脚本文件才启用自动执行；没有就纯键盘 */
    {
        const char *spath = H.script ? H.script : HID_DEFAULT_SCRIPT;
        FILE *sf = fopen(spath, "r");
        H.has_script = (sf != NULL);
        if (sf != NULL) fclose(sf);
        ESP_LOGW(TAG, "script %s: %s", spath, H.has_script ? "present" : "none");
    }

    H.started = true;
    H.conn_handle = 0;
    H.secured = false;

    /* 广播数据自己拼，不走 ble_gap_adv_set_fields()。
     *
     * 那个接口在 NimBLE 里有条 ENOTSUP 分支（BLE_EXT_ADV 开启时整个 legacy
     * 路径被编译掉，直接 return BLE_HS_ENOTSUP）。它失败时我们只打日志、
     * 照常去 adv_start —— 结果就是广播起来了但载荷是空的，对端只看到一个
     * MAC 地址、没有名字，自然搜不到 "BT Keyboard"。
     *
     * 手写 31 字节上限内的 AD 结构，用 ble_gap_adv_set_data() 更稳
     * （工具箱的 spoof 页走的就是这条，实测可用）。 */
    static const uint8_t s_hid_adv_kb[] = {
        0x02, 0x01, 0x06,                          /* Flags: 可发现 + 不支持 BR/EDR */
        0x03, 0x19, 0xC1, 0x03,                    /* Appearance: 0x03C1 HID 键盘 */
        0x0C, 0x09,                                /* 完整名字，长度 12 */
        'B', 'T', ' ', 'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd',
    };
    /* 鼠标用不同的名字和外观值（0x03C2 = HID 鼠标）。
     * 名字必须区分开：主机按名字缓存设备，同名会让它沿用旧的 HID 描述符。 */
    static const uint8_t s_hid_adv_mouse[] = {
        0x02, 0x01, 0x06,
        0x03, 0x19, 0xC2, 0x03,                    /* Appearance: 0x03C2 HID 鼠标 */
        0x09, 0x09,                                /* 完整名字，长度 9 */
        'B', 'T', ' ', 'M', 'o', 'u', 's', 'e',
    };

    const uint8_t *adv = is_mouse ? s_hid_adv_mouse : s_hid_adv_kb;
    size_t adv_len = is_mouse ? sizeof(s_hid_adv_mouse) : sizeof(s_hid_adv_kb);

    int arc = ble_gap_adv_set_data(adv, adv_len);
    if (arc != 0) {
        ESP_LOGE(TAG, "adv data rc=%d", arc);
        H.started = false;
        return false;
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

    ESP_LOGW(TAG, "HID %s advertising as '%s'",
             is_mouse ? "mouse" : "keyboard",
             is_mouse ? "BT Mouse" : "BT Keyboard");
    return true;
}

void ble_hid_stop(void)
{
    if (!H.started) return;
    H.started = false;

    /* 正在跑的脚本任务也要停掉，否则它会继续往一个已经断开的连接发通知 */
    if (H.task != NULL) {
        vTaskDelete(H.task);
        H.task = NULL;
    }
    H.typing = false;

    if (ble_gap_adv_active()) ble_gap_adv_stop();
    if (H.conn_handle) {
        ble_gap_terminate(H.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        H.conn_handle = 0;
    }
    H.secured = false;
    H.report_handle = 0;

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

void ble_hid_clear_bonds(void)
{
    int rc = ble_store_clear();
    ESP_LOGW(TAG, "bonds cleared rc=%d", rc);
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
