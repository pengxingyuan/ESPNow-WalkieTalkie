/**
 * @file led.h
 * @brief On-board WS2812B RGB LED (single-wire, GPIO42)
 */
#ifndef LED_H
#define LED_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void led_init(void);
void led_process(void);

/** Short pulse for outgoing/incoming traffic. */
void led_notify_tx(void);
void led_notify_rx(void);

/** Solid LED while voice TX/RX is active (tx/rx false = off). */
void led_set_voice(bool tx, bool rx);

/** Standby: slow R/G/B breathing; off: LED dark. */
void led_set_standby(bool on);

#ifdef __cplusplus
}
#endif

#endif /* LED_H */
