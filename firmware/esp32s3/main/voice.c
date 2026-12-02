/**
 * @file voice.c
 * @brief Push-to-talk voice over ESP-NOW.
 *
 * TX: I2S mic 16 kHz -> mono -> IMA ADPCM (4 bit) -> 20 ms frames -> ESP-NOW broadcast.
 *     Packet payload: seq(2 LE) + flags(1) + pred(2 LE) + index(1) + adpcm bytes.
 *     The ADPCM state is sent before every frame so one lost packet cannot
 *     permanently desynchronise the decoder (main cause of "robot voice" at range).
 *     flags: bit0 = start of talk burst, bit1 = end of talk burst.
 * RX: packets -> queue -> decode -> speaker. Half duplex: no playback while TX.
 */
#include "voice.h"

#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "adpcm.h"
#include "audio.h"
#include "ble_link.h"
#include "net_link.h"
#include "noise_suppress.h"

static const char *TAG = "VOICE";

/* 发送通道：默认 ESP-NOW（对讲机），远程台模式切到 BLE。 */
static voice_sink_t s_sink = VOICE_SINK_ESPNOW;
static uint8_t s_persona;

#define FRAME_SAMPLES   320 /* 20 ms @ 16 kHz */
#define FRAME_BYTES     (FRAME_SAMPLES / 2)
#define VOICE_HDR_LEN   6   /* seq(2) + flags(1) + pred(2) + index(1) */
#define VOICE_FLAG_START 0x01
#define VOICE_FLAG_END   0x02
#define MAX_PAYLOAD     200
#define RX_QUEUE_LEN    16
#define RX_SEEN_LEN     12

typedef struct {
    uint16_t len;
    uint8_t data[MAX_PAYLOAD];
} voice_pkt_t;

static QueueHandle_t s_rx_q;
static TaskHandle_t s_tx_task;
static TaskHandle_t s_rx_task;
static bool s_inited;

static volatile bool s_tx_active;
static volatile bool s_tx_stop_req;
static volatile bool s_tx_start_pending;
static volatile bool s_rx_active;
static volatile uint8_t s_level;

static uint8_t peak_level(const int16_t *s, int n)
{
    int peak = 0;
    for (int i = 0; i < n; i++) {
        int v = s[i];
        if (v < 0) v = -v;
        if (v > peak) peak = v;
    }
    if (peak > 32767) peak = 32767;
    return (uint8_t)(peak * 100 / 32768);
}

static uint16_t s_tx_seq;
static adpcm_state_t s_enc;
static adpcm_state_t s_dec;

/* TX diagnostics (printed every 25 frames while PTT is held) */
static uint32_t s_tx_count;
static uint32_t s_mic_err;

static int16_t s_pcm[FRAME_SAMPLES];
static int16_t s_pcm_out[FRAME_SAMPLES];
static uint8_t s_enc_buf[FRAME_BYTES];
static uint8_t s_payload[VOICE_HDR_LEN + FRAME_BYTES];
static uint16_t s_rx_seen[RX_SEEN_LEN];
static int s_rx_seen_pos;

static bool voice_seq_seen(uint16_t seq)
{
    for (int i = 0; i < RX_SEEN_LEN; i++) {
        if (s_rx_seen[i] == seq) return true;
    }
    s_rx_seen[s_rx_seen_pos] = seq;
    s_rx_seen_pos = (s_rx_seen_pos + 1) % RX_SEEN_LEN;
    return false;
}

static void voice_seq_reset(void)
{
    memset(s_rx_seen, 0xFF, sizeof(s_rx_seen));
    s_rx_seen_pos = 0;
}

static esp_err_t send_voice_pkt(uint8_t flags, const adpcm_state_t *state,
                                const uint8_t *data, uint16_t len)
{
    if (len > FRAME_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_sink == VOICE_SINK_BLE) {
        uint8_t type = BLE_FRAME_AUDIO_DATA;
        if (flags & VOICE_FLAG_START) {
            type = BLE_FRAME_AUDIO_START;
        } else if (flags & VOICE_FLAG_END) {
            type = BLE_FRAME_AUDIO_END;
        }
        int16_t pred = state ? state->pred : 0;
        int8_t index = state ? (int8_t)state->index : 0;
        uint16_t seq = s_tx_seq++;
        return ble_link_send_audio(type, s_persona, seq, pred, index, data, len);
    }
    s_payload[0] = (uint8_t)(s_tx_seq & 0xFF);
    s_payload[1] = (uint8_t)(s_tx_seq >> 8);
    s_payload[2] = flags;
    int16_t pred = state ? state->pred : 0;
    int8_t index = state ? state->index : 0;
    s_payload[3] = (uint8_t)(pred & 0xFF);
    s_payload[4] = (uint8_t)((pred >> 8) & 0xFF);
    s_payload[5] = (uint8_t)index;
    if (len > 0 && data != NULL) {
        memcpy(&s_payload[VOICE_HDR_LEN], data, len);
    }
    /* Duplicate the frame: broadcast has no ACK, and at 100 m a single lost
     * 20 ms packet is very audible. The receiver drops the duplicate by seq. */
    esp_err_t err = net_link_send_voice(s_payload, (uint16_t)(VOICE_HDR_LEN + len));
    if (len > 0) {
        net_link_send_voice(s_payload, (uint16_t)(VOICE_HDR_LEN + len));
    }
    s_tx_seq++;
    return err;
}

static void voice_tx_task(void *arg)
{
    (void)arg;
    while (1) {
        if (!s_tx_active) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (s_tx_start_pending) {
            adpcm_encoder_reset(&s_enc);
            s_tx_seq = 0;
            send_voice_pkt(VOICE_FLAG_START, NULL, NULL, 0);
            s_tx_start_pending = false;
            ESP_LOGI(TAG, "TX start");
        }

        if (audio_read_mic(s_pcm, FRAME_SAMPLES) == ESP_OK) {
            noise_suppress_process(s_pcm, FRAME_SAMPLES);
            s_level = (uint8_t)((s_level * 3 + peak_level(s_pcm, FRAME_SAMPLES)) / 4);
            adpcm_state_t before = s_enc;
            adpcm_encode(&s_enc, s_pcm, FRAME_SAMPLES, s_enc_buf);
            esp_err_t err = send_voice_pkt(0, &before, s_enc_buf, FRAME_BYTES);
            s_tx_count++;
            if (s_tx_count % 25 == 0) {
                ESP_LOGW(TAG, "tx %u frames, last err=%s, level=%u",
                         (unsigned)s_tx_count, esp_err_to_name(err), (unsigned)s_level);
            }
        } else {
            s_mic_err++;
            if (s_mic_err % 25 == 0) {
                ESP_LOGE(TAG, "audio_read_mic failed x%u", (unsigned)s_mic_err);
            }
        }

        if (s_tx_stop_req) {
            send_voice_pkt(VOICE_FLAG_END, NULL, NULL, 0);
            s_tx_stop_req = false;
            s_tx_active = false;
            ESP_LOGI(TAG, "TX stop");
        }
    }
}

static void voice_rx_task(void *arg)
{
    (void)arg;
    voice_pkt_t pkt;
    while (1) {
        if (xQueueReceive(s_rx_q, &pkt, pdMS_TO_TICKS(300)) != pdTRUE) {
            if (s_rx_active) {
                s_rx_active = false;
                ESP_LOGI(TAG, "RX timeout");
            }
            continue;
        }

        if (s_tx_active || pkt.len < VOICE_HDR_LEN) {
            continue; /* half duplex: drop while talking */
        }

        uint16_t seq = (uint16_t)(pkt.data[0] | (pkt.data[1] << 8));
        if (voice_seq_seen(seq)) {
            continue; /* duplicate of the same frame (we send every frame twice) */
        }

        uint8_t flags = pkt.data[2];
        const uint8_t *adp = &pkt.data[VOICE_HDR_LEN];
        int adp_len = (int)pkt.len - VOICE_HDR_LEN;

        if (flags & VOICE_FLAG_END) {
            if (s_rx_active) {
                s_rx_active = false;
                ESP_LOGI(TAG, "RX stop");
            }
            continue;
        }

        /* If the START packet was lost, auto-start on the first real
         * payload packet instead of dropping the whole talk burst. */
        if ((flags & VOICE_FLAG_START) || !s_rx_active) {
            adpcm_decoder_reset(&s_dec);
            voice_seq_reset();
            voice_seq_seen(seq);
            if (!s_rx_active) {
                ESP_LOGI(TAG, "RX auto-start (missing START)");
            } else {
                ESP_LOGI(TAG, "RX start");
            }
            s_rx_active = true;
        }

        if (adp_len > 0 && adp_len <= FRAME_BYTES) {
            /* Resynchronise the ADPCM predictor every packet; a lost packet
             * then costs one 20 ms frame instead of corrupting the rest. */
            int16_t pred = (int16_t)(pkt.data[3] | (pkt.data[4] << 8));
            int8_t index = (int8_t)pkt.data[5];
            if (index < 0 || index > 88) index = 0;
            s_dec.pred = pred;
            s_dec.index = index;

            int samples = adp_len * 2;
            adpcm_decode(&s_dec, adp, adp_len, s_pcm_out);
            s_level = (uint8_t)((s_level * 3 + peak_level(s_pcm_out, samples)) / 4);
            audio_write_speaker(s_pcm_out, samples);
        }
    }
}

void voice_init(void)
{
    if (s_inited) {
        return;
    }
    s_rx_q = xQueueCreate(RX_QUEUE_LEN, sizeof(voice_pkt_t));
    configASSERT(s_rx_q != NULL);
    voice_seq_reset();
    noise_suppress_init();

    xTaskCreate(voice_tx_task, "voice_tx", 4096, NULL, 6, &s_tx_task);
    xTaskCreate(voice_rx_task, "voice_rx", 4096, NULL, 6, &s_rx_task);

    s_inited = true;
    ESP_LOGI(TAG, "voice engine ready (16 kHz IMA ADPCM, 20 ms frames)");
}

void voice_ptt_start(void)
{
    if (!s_inited) {
        /* 不要静默失败：语音引擎没起来时 PTT 必须留下痕迹，否则看起来
         * 像“按键没反应”，而文字消息却一切正常，极难定位。 */
        ESP_LOGE(TAG, "voice_ptt_start ignored: engine NOT initialized "
                      "(audio_init failed?)");
        return;
    }
    if (s_tx_active) {
        return;
    }
    s_rx_active = false; /* switch to TX immediately */
    s_tx_start_pending = true;
    s_tx_stop_req = false;
    s_tx_active = true;
}

void voice_ptt_stop(void)
{
    if (!s_inited || !s_tx_active) {
        return;
    }
    s_tx_stop_req = true;
}

void voice_rx_push(const uint8_t *data, uint16_t len)
{
    if (!s_inited || s_rx_q == NULL || data == NULL || len < 3) {
        return;
    }
    voice_pkt_t pkt;
    pkt.len = (len > MAX_PAYLOAD) ? MAX_PAYLOAD : len;
    memcpy(pkt.data, data, pkt.len);
    xQueueSend(s_rx_q, &pkt, 0);
}

void voice_set_sink(voice_sink_t sink, uint8_t persona)
{
    s_sink = sink;
    s_persona = persona ? 1 : 0;
}

bool voice_is_tx_active(void)
{
    return s_tx_active;
}

bool voice_is_rx_active(void)
{
    return s_rx_active;
}

uint8_t voice_get_level(void)
{
    return s_level;
}

bool voice_is_ready(void)
{
    return s_inited;
}

uint32_t voice_get_tx_count(void)
{
    return s_tx_count;
}

uint32_t voice_get_mic_errors(void)
{
    return s_mic_err;
}
