/**
 * @file voice.h
 * @brief Push-to-talk voice over ESP-NOW (16 kHz IMA ADPCM, 20 ms frames)
 */
#ifndef VOICE_H
#define VOICE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 语音发往哪里：对讲机走 ESP-NOW，远程台走 BLE。 */
typedef enum {
    VOICE_SINK_ESPNOW = 0,
    VOICE_SINK_BLE,
} voice_sink_t;

/** Create RX queue + TX/RX tasks (call after audio_init and net_link_init) */
void voice_init(void);

/** PTT pressed: start capturing + transmitting */
void voice_ptt_start(void);

/** PTT released: stop and send end packet */
void voice_ptt_stop(void);

/** Feed a received MSG_VOICE payload (called from net_link_process) */
void voice_rx_push(const uint8_t *data, uint16_t len);

/** UI helpers: current TX/RX state and a 0..100 input level. */
bool voice_is_tx_active(void);
bool voice_is_rx_active(void);
uint8_t voice_get_level(void);

/** Diagnostics: is the engine actually running, and TX counters. */
bool voice_is_ready(void);
uint32_t voice_get_tx_count(void);
uint32_t voice_get_mic_errors(void);

/** 切换发送通道；persona 随 BLE 帧带给电脑（0=小不点 1=小菜菜）。 */
void voice_set_sink(voice_sink_t sink, uint8_t persona);

#ifdef __cplusplus
}
#endif

#endif /* VOICE_H */
