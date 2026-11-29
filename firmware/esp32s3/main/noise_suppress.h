/**
 * @file noise_suppress.h
 * @brief Lightweight single-channel noise suppression for 16 kHz voice TX.
 *
 * Uses a 512-point FFT, adaptive noise-floor estimate, spectral subtraction
 * and a slow AGC. Designed for 20 ms / 320-sample frames on ESP32-S3.
 */
#ifndef NOISE_SUPPRESS_H
#define NOISE_SUPPRESS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void noise_suppress_init(void);

/** Process exactly 320 mono 16-bit samples in place. */
void noise_suppress_process(int16_t *pcm, int samples);

#ifdef __cplusplus
}
#endif

#endif /* NOISE_SUPPRESS_H */
