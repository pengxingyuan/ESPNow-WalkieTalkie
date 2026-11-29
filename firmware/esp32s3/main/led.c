/**
 * @file led.c
 * @brief On-board XL-5050RGBC-WS2812B on GPIO42 (5V LED, 3.3V data).
 *
 * Schematic: RGB_LED net -> IO42, LED VDD = +5V, part XL-5050RGBC-WS2812B.
 * We use the legacy RMT driver (already part of the `driver` component) to
 * generate 800 kHz WS2812 timing with GRB byte order.
 */
#include "led.h"

#include <math.h>

#include "driver/rmt.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"

static const char *TAG = "LED";

#define LED_GPIO          42
#define LED_RMT_CHANNEL   RMT_CHANNEL_0
#define LED_RMT_CLK_DIV   8 /* 80 MHz / 8 = 10 MHz -> 0.1 us per tick */
#define LED_PULSE_MS      450
#define LED_FRAME_MS      20

static bool s_ready;
static bool s_standby;

typedef enum {
    LED_MODE_OFF = 0,
    LED_MODE_PULSE,
    LED_MODE_HOLD,
    LED_MODE_STANDBY,
} led_mode_t;

static led_mode_t s_mode;
static uint32_t s_pulse_start;
static uint8_t s_pulse_r, s_pulse_g, s_pulse_b;
static uint8_t s_hold_r, s_hold_g, s_hold_b;
static uint32_t s_last_frame;
static uint32_t s_standby_start;

static void led_write_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_ready) return;

    /* WS2812B expects GRB byte order, MSB first. */
    uint8_t data[3] = {g, r, b};
    rmt_item32_t items[24];
    for (int i = 0; i < 24; i++) {
        int bit = (data[i / 8] >> (7 - (i % 8))) & 1;
        items[i].level0 = 1;
        items[i].duration0 = bit ? 8 : 4;  /* 0.8us / 0.4us */
        items[i].level1 = 0;
        items[i].duration1 = bit ? 5 : 9;  /* 0.5us / 0.9us */
    }
    if (rmt_write_items(LED_RMT_CHANNEL, items, 24, true) == ESP_OK) {
        esp_rom_delay_us(80); /* reset/latch low time */
    }
}

void led_init(void)
{
    rmt_config_t cfg = RMT_DEFAULT_CONFIG_TX((gpio_num_t)LED_GPIO, LED_RMT_CHANNEL);
    cfg.clk_div = LED_RMT_CLK_DIV;
    if (rmt_config(&cfg) != ESP_OK) {
        ESP_LOGE(TAG, "rmt_config failed");
        return;
    }
    if (rmt_driver_install(LED_RMT_CHANNEL, 0, 0) != ESP_OK) {
        ESP_LOGE(TAG, "rmt_driver_install failed");
        return;
    }

    s_ready = true;
    s_mode = LED_MODE_OFF;
    led_write_rgb(0, 0, 0);
    ESP_LOGI(TAG, "WS2812B on GPIO%d ready", LED_GPIO);
}

void led_notify_tx(void)
{
    if (!s_ready || s_standby) return;
    s_pulse_r = 255; /* red = TX */
    s_pulse_g = 0;
    s_pulse_b = 0;
    s_pulse_start = (uint32_t)(esp_timer_get_time() / 1000);
    s_mode = LED_MODE_PULSE;
}

void led_notify_rx(void)
{
    if (!s_ready || s_standby) return;
    s_pulse_r = 0; /* green = RX */
    s_pulse_g = 255;
    s_pulse_b = 0;
    s_pulse_start = (uint32_t)(esp_timer_get_time() / 1000);
    s_mode = LED_MODE_PULSE;
}

void led_set_voice(bool tx, bool rx)
{
    if (!s_ready || s_standby) return;
    if (tx) {
        s_hold_r = 255; s_hold_g = 0; s_hold_b = 0;
        s_mode = LED_MODE_HOLD;
    } else if (rx) {
        s_hold_r = 0; s_hold_g = 255; s_hold_b = 0;
        s_mode = LED_MODE_HOLD;
    } else if (s_mode == LED_MODE_HOLD) {
        s_mode = LED_MODE_OFF;
        led_write_rgb(0, 0, 0);
    }
}

void led_set_standby(bool on)
{
    if (!s_ready) return;
    s_standby = on;
    s_mode = on ? LED_MODE_STANDBY : LED_MODE_OFF;
    s_standby_start = (uint32_t)(esp_timer_get_time() / 1000);
    if (!on) led_write_rgb(0, 0, 0);
}

void led_process(void)
{
    if (!s_ready || s_mode == LED_MODE_OFF) return;

    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - s_last_frame < LED_FRAME_MS) return;
    s_last_frame = now;

    if (s_mode == LED_MODE_PULSE) {
        uint32_t elapsed = now - s_pulse_start;
        if (elapsed >= LED_PULSE_MS) {
            s_mode = LED_MODE_OFF;
            led_write_rgb(0, 0, 0);
            return;
        }
        float x = (float)elapsed / (float)LED_PULSE_MS;
        int level = (int)(sinf((float)M_PI * x) * 255.0f);
        led_write_rgb((uint8_t)((s_pulse_r * level) / 255),
                      (uint8_t)((s_pulse_g * level) / 255),
                      (uint8_t)((s_pulse_b * level) / 255));
        return;
    }

    if (s_mode == LED_MODE_HOLD) {
        /* keep a steady, slightly dimmed TX/RX colour while talking */
        led_write_rgb((uint8_t)((s_hold_r * 3) / 4),
                      (uint8_t)((s_hold_g * 3) / 4),
                      (uint8_t)((s_hold_b * 3) / 4));
        return;
    }

    if (s_mode == LED_MODE_STANDBY) {
        /* 9 s cycle: red breathe -> green breathe -> blue breathe. */
        uint32_t t = (now - s_standby_start) % 9000;
        int phase = (int)(t / 3000);
        float f = (float)(t % 3000) / 3000.0f;
        float env = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * f);
        int level = 2 + (int)(env * 46.0f); /* dim: 2..48 */
        uint8_t r = 0, g = 0, b = 0;
        if (phase == 0) r = (uint8_t)level;
        else if (phase == 1) g = (uint8_t)level;
        else b = (uint8_t)level;
        led_write_rgb(r, g, b);
    }
}
