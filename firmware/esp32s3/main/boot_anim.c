/**
 * @file boot_anim.c
 * @brief Logo boot animation: fade + zoom + thin loading bar.
 */
#include "boot_anim.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "app_mode.h"
#include "app_ui.h"
#include "boot_logo.h"

static const char *TAG = "BOOT";

#define SCR_W 240
#define SCR_H 320
#define LOGO_W 240
#define LOGO_H 320

static void anim_opa_cb(void *var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)var, (lv_opa_t)v, 0);
}

static void anim_zoom_cb(void *var, int32_t v)
{
    lv_img_set_zoom((lv_obj_t *)var, (uint16_t)v);
}

static void anim_bar_cb(void *var, int32_t v)
{
    lv_bar_set_value((lv_obj_t *)var, v, LV_ANIM_OFF);
}

static void wait_ms(uint32_t ms)
{
    uint32_t start = lv_tick_get();
    while (lv_tick_get() - start < ms) {
        lv_timer_handler();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void boot_anim_run(const char *node_name)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_scr_load(scr);

    lv_obj_t *img = lv_img_create(scr);
    lv_img_set_src(img, &boot_logo);
    lv_obj_set_pos(img, 0, 0);
    lv_img_set_pivot(img, LOGO_W / 2, LOGO_H / 2);
    lv_obj_set_style_opa(img, LV_OPA_TRANSP, 0);
    lv_img_set_zoom(img, 170);

    /* Live node name where the static name used to be. */
    lv_obj_t *name = lv_label_create(scr);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(name, lv_color_hex(0xFFBE46), 0);
    lv_obj_set_width(name, SCR_W);
    lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(name, 0, 208);
    lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
    lv_label_set_text(name, (node_name != NULL && node_name[0] != '\0') ? node_name : "PENGXY");
    lv_obj_set_style_opa(name, LV_OPA_TRANSP, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_time(&a, 700);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_start(&a);

    lv_anim_init(&a);
    lv_anim_set_var(&a, name);
    lv_anim_set_values(&a, 0, 255);
    lv_anim_set_time(&a, 700);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_start(&a);

    lv_anim_init(&a);
    lv_anim_set_var(&a, img);
    lv_anim_set_values(&a, 170, 256);
    lv_anim_set_time(&a, 700);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_zoom_cb);
    lv_anim_start(&a);

    /* Thin loading line at the very bottom; does not cover the artwork. */
    lv_obj_t *bar = lv_bar_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, (SCR_W - 200) / 2, 314);
    lv_obj_set_size(bar, 200, 4);
    lv_obj_set_style_bg_opa(bar, LV_OPA_40, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x000000), 0);
    lv_obj_set_style_radius(bar, 2, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_40, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0xFFA500), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 2, LV_PART_INDICATOR);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);

    lv_anim_init(&a);
    lv_anim_set_var(&a, bar);
    lv_anim_set_values(&a, 0, 100);
    lv_anim_set_time(&a, 1800);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, anim_bar_cb);
    lv_anim_start(&a);

    wait_ms(2300);

    lv_anim_init(&a);
    lv_anim_set_var(&a, scr);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_time(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_opa_cb);
    lv_anim_start(&a);
    wait_ms(320);

    /* Hand over to the launcher: the user (or the 10 s timeout) picks the mode. */
    app_mode_switch_to_launcher();
    lv_obj_del(scr);
    lv_timer_handler();
    ESP_LOGI(TAG, "boot animation done");
}
