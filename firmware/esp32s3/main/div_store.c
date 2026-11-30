/**
 * @file div_store.c
 * @brief SPIFFS mount + tiny file helpers for the toolkit.
 */
#include "div_store.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_spiffs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DIV_STORE";
static bool s_mounted;
static bool s_init_started;

bool div_store_init(void)
{
    if (s_mounted) return true;

    const esp_vfs_spiffs_conf_t conf = {
        .base_path = DIV_STORE_ROOT,
        .partition_label = "storage",
        .max_files = 8,
        .format_if_mount_failed = true,
    };

    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mount failed: %s", esp_err_to_name(err));
        return false;
    }

    size_t total = 0, used = 0;
    esp_spiffs_info("storage", &total, &used);
    ESP_LOGI(TAG, "mounted: %u/%u KB used", (unsigned)(used / 1024),
             (unsigned)(total / 1024));

    mkdir(DIV_STORE_ROOT "/captures", 0777);
    mkdir(DIV_STORE_ROOT "/ir", 0777);
    mkdir(DIV_STORE_ROOT "/ducky", 0777);
    mkdir(DIV_STORE_ROOT "/logs", 0777);

    s_mounted = true;
    return true;
}

bool div_store_mounted(void)
{
    return s_mounted;
}

static void store_init_task(void *arg)
{
    (void)arg;
    div_store_init();
    vTaskDelete(NULL);
}

void div_store_init_async(void)
{
    if (s_mounted || s_init_started) return;
    s_init_started = true;
    if (xTaskCreate(store_init_task, "store_init", 4096, NULL, 3, NULL) != pdPASS) {
        s_init_started = false;
        ESP_LOGE(TAG, "init task create failed");
    }
}

void *div_store_open(const char *path, const char *mode)
{
    if (!s_mounted || path == NULL || mode == NULL) return NULL;
    return (void *)fopen(path, mode);
}

bool div_store_put(void *fh, const void *data, size_t len)
{
    if (fh == NULL) return false;
    return fwrite(data, 1, len, (FILE *)fh) == len;
}

void div_store_close(void *fh)
{
    if (fh != NULL) fclose((FILE *)fh);
}

size_t div_store_total(void)
{
    size_t total = 0, used = 0;
    if (!s_mounted) return 0;
    if (esp_spiffs_info("storage", &total, &used) != ESP_OK) return 0;
    return total;
}

size_t div_store_free(void)
{
    size_t total = 0, used = 0;
    if (!s_mounted) return 0;
    if (esp_spiffs_info("storage", &total, &used) != ESP_OK) return 0;
    return total > used ? total - used : 0;
}

bool div_store_write(const char *path, const void *data, size_t len, bool append)
{
    if (!s_mounted || path == NULL) return false;
    FILE *f = fopen(path, append ? "ab" : "wb");
    if (f == NULL) {
        ESP_LOGW(TAG, "open %s failed", path);
        return false;
    }
    size_t n = fwrite(data, 1, len, f);
    fclose(f);
    return n == len;
}

int div_store_count(const char *dir)
{
    if (!s_mounted) return 0;
    const char *p = (dir == NULL || dir[0] == '\0') ? DIV_STORE_ROOT : dir;
    DIR *d = opendir(p);
    if (d == NULL) return 0;

    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        n++;
    }
    closedir(d);
    return n;
}
