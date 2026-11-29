# 第三方组件 / Third-party notices

本项目代码以 MIT 发布，但包含/链接以下第三方组件。发布二进制或再分发时请保留对应许可证。

| Component | Version | License | Source |
|---|---|---|---|
| LVGL | 8.4 | MIT | https://github.com/lvgl/lvgl |
| lvgl_esp32_drivers | vendored | MIT | https://github.com/lvgl/lvgl_esp32_drivers |
| ES8311 driver | from Espressif BSP examples | Apache-2.0 | https://github.com/espressif/esp-bsp |
| ESP-IDF | 5.5.x | Apache-2.0 | https://github.com/espressif/esp-idf |
| ESP8266 Arduino core | 3.1.1 | LGPL-2.1 | https://github.com/esp8266/Arduino |
| ESP Web Tools | 10.x (CDN) | Apache-2.0 | https://github.com/esphome/esp-web-tools |

## 字体 / Fonts

固件中的 LVGL Montserrat 字体来自 LVGL，按其 MIT 许可证使用。
网页使用系统字体（Segoe UI / Microsoft YaHei / monospace），不随仓库分发字体文件。

## 图片 / Images

`docs/images/hero.png`、`docs/images/ui-main.png`、`docs/images/og.png` 和
`docs/flash/assets/` 下的图片由 `tools/make_github_assets.py` 生成，随本项目以 MIT 发布。
它们是渲染图/界面示意，不是实物照片。

`docs/boot_logo_preview.png` 和 `logo_pixel.png` 是本项目自制像素画。

## 声明

ESP32、ESP8266、ESP-IDF 是 Espressif Systems 的商标。本项目与 Espressif 无隶属关系。
