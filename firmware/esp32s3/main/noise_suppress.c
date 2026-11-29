/**
 * @file noise_suppress.c
 * @brief Single-channel spectral-subtraction noise suppression for voice TX.
 */
#include "noise_suppress.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "NS";

#define NS_N        512
#define NS_HOP      320
#define NS_OVERLAP  192
#define NS_BINS     (NS_N / 2 + 1)
#define NS_PI       3.14159265358979323846f

static float s_window[NS_N];
static float s_norm[NS_HOP];
static float s_re[NS_N];
static float s_im[NS_N];
static float s_noise[NS_BINS];
static float s_gain[NS_BINS];
static float s_hist[NS_OVERLAP];
static float s_tail[NS_OVERLAP];
static float s_hp_buf[NS_HOP];
static float s_x[NS_N];
static float s_mag[NS_BINS];
static float s_hp_x1;
static float s_hp_y1;
static float s_agc = 1.0f;
static int s_frames;
static bool s_ready;

static void fft(float *re, float *im, bool inverse)
{
    for (int i = 1, j = 0; i < NS_N; i++) {
        int bit = NS_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }

    for (int len = 2; len <= NS_N; len <<= 1) {
        float ang = (inverse ? 2.0f : -2.0f) * NS_PI / (float)len;
        float wlen_r = cosf(ang);
        float wlen_i = sinf(ang);
        for (int i = 0; i < NS_N; i += len) {
            float wr = 1.0f;
            float wi = 0.0f;
            for (int j = 0; j < len / 2; j++) {
                int a = i + j;
                int b = a + len / 2;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }

    if (inverse) {
        for (int i = 0; i < NS_N; i++) {
            re[i] /= (float)NS_N;
            im[i] /= (float)NS_N;
        }
    }
}

static float highpass(float x)
{
    /* ~80 Hz DC/rumble blocker at 16 kHz. */
    float y = 0.968f * (s_hp_y1 + x - s_hp_x1);
    s_hp_x1 = x;
    s_hp_y1 = y;
    return y;
}

void noise_suppress_init(void)
{
    if (s_ready) return;

    for (int i = 0; i < NS_N; i++) {
        s_window[i] = 0.5f - 0.5f * cosf(2.0f * NS_PI * (float)i / (float)(NS_N - 1));
    }
    for (int i = 0; i < NS_HOP; i++) {
        float n = s_window[i];
        if (i < NS_OVERLAP) n += s_window[NS_HOP + i];
        if (n < 0.05f) n = 0.05f;
        s_norm[i] = n;
    }

    memset(s_hist, 0, sizeof(s_hist));
    memset(s_tail, 0, sizeof(s_tail));
    memset(s_noise, 0, sizeof(s_noise));
    for (int i = 0; i < NS_BINS; i++) s_gain[i] = 1.0f;
    s_hp_x1 = 0.0f;
    s_hp_y1 = 0.0f;
    s_agc = 1.0f;
    s_frames = 0;
    s_ready = true;
    ESP_LOGI(TAG, "spectral NS ready (512 FFT, 20 ms frames)");
}

void noise_suppress_process(int16_t *pcm, int samples)
{
    if (!s_ready) noise_suppress_init();
    if (pcm == NULL || samples != NS_HOP) return;

    for (int i = 0; i < NS_HOP; i++) {
        s_hp_buf[i] = highpass((float)pcm[i]);
    }

    /* 512-sample frame = previous 192 samples + 320 new samples. */
    memcpy(s_x, s_hist, sizeof(s_hist));
    memcpy(s_x + NS_OVERLAP, s_hp_buf, sizeof(s_hp_buf));
    for (int i = 0; i < NS_N; i++) {
        s_re[i] = s_x[i] * s_window[i];
        s_im[i] = 0.0f;
    }

    fft(s_re, s_im, false);

    float energy = 0.0f;
    float noise_energy = 0.0f;
    for (int k = 0; k < NS_BINS; k++) {
        float re = s_re[k];
        float im = s_im[k];
        float m = sqrtf(re * re + im * im);
        s_mag[k] = m;
        energy += m * m;
        noise_energy += s_noise[k] * s_noise[k];
    }

    bool speech = (s_frames > 5) && (energy > noise_energy * 2.5f);
    for (int k = 0; k < NS_BINS; k++) {
        if (!speech || s_frames < 5) {
            s_noise[k] = 0.97f * s_noise[k] + 0.03f * s_mag[k];
        }

        float sp = s_mag[k] * s_mag[k];
        float np = s_noise[k] * s_noise[k];
        float g = 1.0f - 1.35f * np / (sp + 1.0e-6f);
        if (g < 0.08f) g = 0.08f;
        if (g > 1.0f) g = 1.0f;
        s_gain[k] = 0.65f * s_gain[k] + 0.35f * g;

        /* Suppress only the lower 75% of the spectrum more gently; keep
         * consonant energy up to ~6 kHz for intelligibility. */
        float applied = s_gain[k];
        float hz = (float)k * 16000.0f / (float)NS_N;
        if (hz > 6000.0f) applied = 0.5f + 0.5f * applied;
        s_re[k] *= applied;
        s_im[k] *= applied;
        if (k > 0 && k < NS_BINS - 1) {
            s_re[NS_N - k] *= applied;
            s_im[NS_N - k] *= applied;
        }
    }

    fft(s_re, s_im, true);

    /* Overlap-add: current first 320 + previous tail (192). */
    for (int i = 0; i < NS_HOP; i++) {
        float v = s_re[i];
        if (i < NS_OVERLAP) v += s_tail[i];
        v /= s_norm[i];
        int32_t iv = (int32_t)(v + (v >= 0 ? 0.5f : -0.5f));
        if (iv > 32767) iv = 32767;
        if (iv < -32768) iv = -32768;
        pcm[i] = (int16_t)iv;
    }
    for (int i = 0; i < NS_OVERLAP; i++) {
        s_tail[i] = s_re[NS_HOP + i];
    }
    memcpy(s_hist, s_hp_buf + (NS_HOP - NS_OVERLAP), sizeof(s_hist));

    /* Slow AGC: lift quiet speech, avoid clipping loud speech. */
    int peak = 0;
    for (int i = 0; i < NS_HOP; i++) {
        int v = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (v > peak) peak = v;
    }
    float target = 7000.0f;
    float desired = target / (float)(peak + 1);
    if (peak < 120) desired = 1.0f; /* don't pump up residual silence */
    if (desired > 3.0f) desired = 3.0f;
    if (desired < 0.50f) desired = 0.50f;
    s_agc = 0.92f * s_agc + 0.08f * desired;
    for (int i = 0; i < NS_HOP; i++) {
        int32_t v = (int32_t)((float)pcm[i] * s_agc);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        pcm[i] = (int16_t)v;
    }

    s_frames++;
}
