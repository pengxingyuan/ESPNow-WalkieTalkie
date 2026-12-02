# v1.4.0 — CAIBUDIAN 远程台

发布日期：2026-12-02

![CAIBUDIAN 远程台](https://raw.githubusercontent.com/pengxingyuan/ESPNow-WalkieTalkie/v1.4.0/docs/images/v1.4.0.jpg)

## 一句话

手台多了一个 **CAIBUDIAN** 模式：BLE 连上电脑里的本地大模型（悬浮球），
按住 PTT 说话，电脑转写、模型回答，语音和文字再回到手台屏幕。
不装电脑端时，它还是一台普通对讲机。

## 新增

- **CAIBUDIAN 远程台**：启动器新增卡片；BLE 设备名 `CAIBUDIAN-AI`；
  进入前整块释放 Wi-Fi 驱动，把内部 RAM 让给 BLE。
- **Siri 风格界面**：240×320 状态球（待机 / 聆听 / 思考 / 播放），
  内置中文字库 `font_zh_16`，全中文界面。
- **四个按钮**：`BIG/SMALL` 切人格（人格字节随 BLE 帧同步给电脑）、
  `STAT` 查电脑状态、`CALL` 召唤电脑上的狗、`PAUSE` 暂停模型。
- **返回键**：左上角 `<` 回启动器，不拔电就能在远程台和对讲机之间切换。
- **语音/文字回传**：上行 ADPCM 走 BLE，下行文字/状态显示在屏幕上；
  电脑端 TTS 负责说话。

## 修复

- **切回对讲机后别的手台收不到**：离开 CAIBUDIAN 时原来没有调用
  `assist_exit()` / `ble_link_stop()`，语音通道还停在 BLE，ESP-NOW 也没重建。
  现在先切回 ESP-NOW、再释放 BLE，回到 WALKIE 正常重建链路。
- **人格切换真正生效**：`SMALL/BIG` 现在把人格字节一起发，电脑端不用再猜。
- 启动器卡片、返回键、状态球文字补齐。

## 配套 PC 端

CAIBUDIAN 模式需要电脑上运行配套的悬浮球助手（本仓库不包含）。
它负责录音转写、模型推理和 TTS；手台只负责听、说和显示。
没有 PC 端时，手台仍可正常当对讲机用。

## 烧录

完整镜像写入 `0x0`，会清空 NVS（节点名、时间、门户 SSID）。
网页烧录：<https://pengxingyuan.top/flash/>

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `walkie-talkie-esp32s3-v1.4.0-merged.bin` | 2,364,080 B | `ee4652233f832944cf8d3d4a248ac8838c5c0773b9bd98b9cab0f8941a89dcfb` |
| `esp8266-web_chat-v1.1.0.bin` | 330,160 B | `03ed7762c94f0fdd69f190b1ff56dc1fb376b060142fa0acf2ce425d2b048009` |

## 兼容性

- 硬件不变：16MB Flash 的 ESP32-S3。
- 从 v1.3.x 升级会清空 NVS（节点名、时间、门户 SSID），烧录后重新设置即可。
