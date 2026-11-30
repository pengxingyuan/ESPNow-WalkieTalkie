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

#ifdef __cplusplus
}
#endif

#endif /* VOICE_H */
