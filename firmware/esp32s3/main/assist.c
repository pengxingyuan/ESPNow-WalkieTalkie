/**
 * @file assist.c
 * @brief 远程台音频会话实现。
 *
 * 上行不走这里：PTT 只切换 voice 的 sink，采集/编码/发帧都在 voice.c 里，
 * 这样对讲机模式的代码路径一个字都不用改。
 * 这里负责下行：收 BLE 帧 → ADPCM 解码 → I2S 播放，以及文本帧分片重组。
 */
#include "assist.h"

#include <string.h>

#include "adpcm.h"
#include "audio.h"
#include "ble_link.h"
#include "console_ui.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "voice.h"

static const char *TAG = "ASSIST";

#define RX_Q_LEN       32
#define PREBUF_FRAMES  6      /* 先攒 80ms 再开播，抗 BLE 抖动 */
#define ADPCM_FRAME    80
#define TEXT_MAX       600

typedef struct {
    uint8_t type;
    uint8_t persona;
    uint16_t seq;
    int16_t pred;
    int8_t index;
    uint16_t len;
    uint8_t data[ADPCM_FRAME];
} assist_frame_t;

static QueueHandle_t s_q;
static TaskHandle_t s_task;
static volatile assist_state_t s_state = ASSIST_IDLE;
static volatile uint8_t s_persona;
static volatile bool s_entered;
static volatile uint32_t s_played;
static volatile bool s_prebuf;
static uint32_t s_speak_until;
static uint32_t s_prebuf_at;
static volatile uint32_t s_rx_total;

static adpcm_state_t s_dec;
static int16_t s_pcm[160];

/* 文本分片重组 */
static char s_text[TEXT_MAX];
static size_t s_text_len;
static uint8_t s_text_type;

static void assist_on_frame(const uint8_t *frame, uint16_t len);
static void assist_task(void *arg);

void assist_init(void)
{
    if (s_q != NULL) {
        return;
    }
    s_q = xQueueCreate(RX_Q_LEN, sizeof(assist_frame_t));
    configASSERT(s_q != NULL);
    ble_link_set_rx_callback(assist_on_frame);
    xTaskCreate(assist_task, "assist", 4096, NULL, 6, &s_task);
    ESP_LOGI(TAG, "assist ready");
}

void assist_enter(void)
{
    s_entered = true;
    s_state = ASSIST_IDLE;
    s_text_len = 0;
    s_text_type = 0;
    adpcm_decoder_reset(&s_dec);
    voice_set_sink(VOICE_SINK_BLE, s_persona);
    ESP_LOGI(TAG, "assist enter (persona=%u)", (unsigned)s_persona);
}

void assist_exit(void)
{
    s_entered = false;
    if (voice_is_tx_active()) {
        voice_ptt_stop();
    }
    voice_set_sink(VOICE_SINK_ESPNOW, 0);
    s_state = ASSIST_IDLE;
    if (s_q != NULL) {
        xQueueReset(s_q);
    }
    ESP_LOGI(TAG, "assist exit");
}

void assist_ptt_start(void)
{
    if (!s_entered) {
        return;
    }
    voice_set_sink(VOICE_SINK_BLE, s_persona);
    voice_ptt_start();
    s_state = ASSIST_LISTENING;
    ESP_LOGI(TAG, "PTT start (persona=%u)", (unsigned)s_persona);
}

void assist_ptt_stop(void)
{
    if (!s_entered) {
        return;
    }
    voice_ptt_stop();
    s_state = ASSIST_WAITING;
    ESP_LOGI(TAG, "PTT stop, tx frames=%u", (unsigned)voice_get_tx_count());
}

assist_state_t assist_state(void)
{
    return s_state;
}

bool assist_tx_active(void)
{
    return voice_is_tx_active();
}

void assist_set_persona(uint8_t persona)
{
    s_persona = persona ? 1 : 0;
    voice_set_sink(s_entered ? VOICE_SINK_BLE : VOICE_SINK_ESPNOW, s_persona);
}

uint8_t assist_persona(void)
{
    return s_persona;
}

uint32_t assist_played_frames(void)
{
    return s_played;
}

uint32_t assist_rx_frames_total(void)
{
    return s_rx_total;
}

/* ─────────────────────────── 帧入口（NimBLE host 任务） ─────────────────────────── */

static void assist_on_frame(const uint8_t *frame, uint16_t len)
{
    if (len < 2 || frame == NULL) {
        return;
    }
    uint8_t type = frame[0];

    /* 文本类：在这里重组，直接送 UI（不占音频队列） */
    if (type == BLE_FRAME_ANSWER_TEXT || type == BLE_FRAME_STATUS) {
        if (len < 4) {
            return;
        }
        bool last = frame[1] != 0;
        size_t offset = (size_t)(frame[2] | (frame[3] << 8));
        size_t n = (size_t)len - 4;
        if (offset == 0 || type != s_text_type) {
            s_text_len = 0;
            s_text_type = type;
        }
        if (s_text_len + n < TEXT_MAX) {
            memcpy(s_text + s_text_len, frame + 4, n);
            s_text_len += n;
        }
        if (last) {
            s_text[s_text_len] = '\0';
            if (type == BLE_FRAME_ANSWER_TEXT) {
                console_ui_set_peer_text(s_text);
                /* 回答已经到了：手台不播音频，状态要自己回到空闲，否则一直 THINKING */
                s_state = ASSIST_PLAYING;
                {
                    size_t n = strlen(s_text);
                    uint32_t hold = (uint32_t)(3000 + 260 * n);
                    if (hold > 15000) hold = 15000;
                    s_speak_until = xTaskGetTickCount() + pdMS_TO_TICKS(hold);
                }
            } else {
                console_ui_set_remote_status(s_text);
            }
            s_text_len = 0;
        }
        return;
    }

    if (len < BLE_AUDIO_HDR_LEN) {
        return;
    }

    assist_frame_t f;
    memset(&f, 0, sizeof(f));
    f.type = type;
    f.persona = frame[1];
    f.seq = (uint16_t)(frame[2] | (frame[3] << 8));
    f.pred = (int16_t)(frame[4] | (frame[5] << 8));
    f.index = (int8_t)frame[6];
    uint16_t n = (uint16_t)(len - BLE_AUDIO_HDR_LEN);
    if (n > ADPCM_FRAME) {
        n = ADPCM_FRAME;
    }
    f.len = n;
    if (n > 0) {
        memcpy(f.data, frame + BLE_AUDIO_HDR_LEN, n);
    }
    if (xQueueSend(s_q, &f, 0) != pdTRUE) {
        ESP_LOGW(TAG, "rx queue full, drop type=%u seq=%u", type, f.seq);
    }
    s_rx_total++;
}

/* ─────────────────────────── 播放任务 ─────────────────────────── */

static void assist_task(void *arg)
{
    (void)arg;
    assist_frame_t f;
    while (1) {
        /* 抖动缓冲：START 之后先攒几帧再开播，避免 BLE 晚到导致断音 */
        if (s_prebuf) {
            uint32_t waited = (uint32_t)(xTaskGetTickCount() - s_prebuf_at) * portTICK_PERIOD_MS;
            if (uxQueueMessagesWaiting(s_q) >= PREBUF_FRAMES || waited > 200) {
                s_prebuf = false;
                ESP_LOGI(TAG, "prebuffer done (%u frames, %ums)",
                         (unsigned)uxQueueMessagesWaiting(s_q), (unsigned)waited);
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
        }
        if (xQueueReceive(s_q, &f, pdMS_TO_TICKS(200)) != pdTRUE) {
            if (s_state == ASSIST_PLAYING && s_entered &&
                (int32_t)(xTaskGetTickCount() - s_speak_until) > 0) {
                s_state = ASSIST_IDLE;
            }
            continue;
        }

        if (f.type == BLE_FRAME_AUDIO_START) {
            adpcm_decoder_reset(&s_dec);
            s_state = ASSIST_PLAYING;
            s_prebuf = true;
            s_prebuf_at = xTaskGetTickCount();
            continue;
        }
        if (f.type == BLE_FRAME_AUDIO_END) {
            s_state = ASSIST_IDLE;
            continue;
        }
        if (f.type != BLE_FRAME_AUDIO_DATA || f.len == 0) {
            continue;
        }

        /* 半双工：自己在说话时不放对方的（和对讲机一致） */
        if (voice_is_tx_active()) {
            continue;
        }

        /* 每包重同步 ADPCM 状态，丢一包只损失 20ms */
        int8_t index = f.index;
        if (index < 0 || index > 88) {
            index = 0;
        }
        s_dec.pred = f.pred;
        s_dec.index = index;

        int samples = f.len * 2;
        adpcm_decode(&s_dec, f.data, (int)f.len, s_pcm);
        if (audio_write_speaker(s_pcm, samples) == ESP_OK) {
            s_played++;
        }
        s_state = ASSIST_PLAYING;
    }
}
