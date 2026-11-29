# ESP-NOW 对讲机

**简体中文** · [English](README_EN.md)

[![License: MIT](https://img.shields.io/badge/license-MIT-39ff14.svg)](LICENSE)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5.x-ffa500.svg)](https://docs.espressif.com/projects/esp-idf/)
[![Hardware](https://img.shields.io/badge/hardware-ESP32--S3-39ff14.svg)](docs/HARDWARE.md)
[![Version](https://img.shields.io/badge/version-1.1.0-ffa500.svg)](CHANGELOG.md)

![ESP-NOW Walkie-Talkie](docs/images/hero.png)

> 一台不用基站、不用路由器、开机就能说话的手持对讲机。
>
> 语音、文字、画板、找设备、时钟、网页桥接，全部跑在 **ESP-NOW** 上。

> 上图是渲染图，不是实物照片。真实照片的拍摄清单见 [docs/PHOTOS.md](docs/PHOTOS.md)。

## 实测视频

[![ESP-NOW 对讲机第一版实测](docs/images/video-cover.jpg)](https://www.bilibili.com/video/BV1da1LzvEGJ/)

B 站：**第一版测试**（21 分钟，双机、语音、网页、FIND 实测）

<https://www.bilibili.com/video/BV1da1LzvEGJ/>

---

## 这是什么

一句话：**基于 ESP32-S3 + ESP-NOW 的离线手持对讲机**。

它不依赖 Wi-Fi 路由器、不依赖云服务器、不需要手机 App。两块 S3 上电后在同一信道自动发现，
按住 `HOLD TALK` 就能语音；文字和画板可以经过多跳 Mesh 中继跑得更远；可选的 ESP8266
节点会开一个网页，让手机连上就能发消息、画画、同步时间。

它**不是** ESP32-DIV 的克隆，也**不包含** deauth、beacon flood、钓鱼门户、握手抓包、
BLE 攻击、Sub-GHz 干扰等攻击功能。这个项目的方向是：

> 做一个比“安全多工具”更好用的 **开源通信设备**：开机更快、语音更稳、组网更简单、
> 网页烧录更友好、文档和硬件全部开放。

## 功能

| 模块 | 现在能做什么 |
|---|---|
| **PTT 语音** | S3 按住说话，16kHz / IMA ADPCM / 20ms 帧；每包带 ADPCM 状态并重复发送，丢包不再整段机器人声；接收自动亮屏 |
| **文字聊天** | S3 气泡对话，显示发送者名字；8266 网页同步收发 |
| **多跳 Mesh** | HELLO / TEXT / DRAW / TIME 最多 3 跳中继；TTL + 去重 + 限速，无需中心节点 |
| **手机网页** | 8266 开 `ESP-NOW-CHAT` AP，强制门户自动弹网页；手机可聊天、画画、改名 |
| **画板同步** | 手机和 S3 都能画，红/绿/蓝三色，坐标归一化后经 ESP-NOW 同步 |
| **找设备 FIND** | 用 ESP-NOW RSSI 显示信号条、`~X m` 估算、蜂鸣快慢；只判断远近，不指方向 |
| **时钟** | 手动 `SET`，或手机 BLE 写 `T<epoch>`；一台对时后通过 TIME / TIME_REQ 自动同步其他 S3 |
| **RF SCAN** | 2.4GHz AP 扫描、1~13 信道占用、RSSI 排行、Deauth/Beacon **被动**检测告警；只收不发 |
| **待机 / RGB** | 60 秒无操作自动关屏待机，点屏或收到语音唤醒；背面 WS2812B 呼吸灯 |
| **开机动画** | 240×320 全屏像素风 logo，淡入 + 缩放 + 橙色进度线，中间显示本机节点名 |

## 硬件

| 设备 | 说明 |
|---|---|
| **ESP32-S3 手持机** | ES3C28P / ES3N28P 2.8" 板：16MB Flash、8MB PSRAM、ILI9341 240×320、FT6x36 触摸、ES8311 codec + PA + 麦克风 |
| **ESP8266 ×1~2（可选）** | Wemos D1 mini 4MB；USB 供电即可，负责网页聊天 / 画板 / 时间中继 |
| **电池（可选）** | 3.7V 锂电（必须带保护板）+ TP4054 充电，默认约 300mA |
| **外壳（可选）** | 3D 打印；[STEP / F3D 源文件](hardware/case/) 已开源，当前 UI 已按外壳加大触控热区 |

完整引脚、电源和音频说明：[docs/HARDWARE.md](docs/HARDWARE.md)。

### 外壳

3D 打印源文件在 [hardware/case/](hardware/case/)：STEP、Fusion 360 F3D、分件渲染和板子尺寸图。页面预览：<https://pengxingyuan.top/flash/#case>。

## 快速开始

### 方式 A：网页一键烧录（推荐）

用 **Chrome / Edge 桌面版** 打开烧录页，USB 连上 S3，点 **连接设备并烧录**：

- 主站烧录页（推荐）：**<https://pengxingyuan.top/flash/>**
- GitHub Pages 备份：**<https://pengxingyuan.github.io/ESPNow-WalkieTalkie/flash/>**
- 仓库内页面：[docs/flash/index.html](docs/flash/index.html)
- 部署说明：[docs/FLASHING.md](docs/FLASHING.md)

> Web Serial 需要 HTTPS 或 localhost；`file://` 直接打开通常没有串口权限。

### 方式 B：下载现成固件

| 文件 | 适用 | 大小 | 写入地址 |
|---|---|---|---|
| [walkie-talkie-esp32s3-v1.1.0-merged.bin](release/v1.1.0/walkie-talkie-esp32s3-v1.1.0-merged.bin) | ESP32-S3（完整镜像） | 1,652,128 B | `0x0` |
| [esp8266-web_chat-v1.1.0.bin](release/v1.1.0/esp8266-web_chat-v1.1.0.bin) | ESP8266 Wemos D1 mini | 330,160 B | `0x0` |

```bash
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.1.0-merged.bin

esptool.py --chip esp8266 --port COMx --baud 460800 \
  write_flash 0x0 esp8266-web_chat-v1.1.0.bin
```

校验值、常见报错和部署细节：[docs/FLASHING.md](docs/FLASHING.md)。

### 方式 C：从源码构建

**ESP32-S3**：ESP-IDF 5.5.x（5.5.4 验证），纯 ASCII 路径。

```bash
cd firmware/esp32s3
idf.py build
idf.py -p COMx flash
```

**ESP8266**：arduino-cli + ESP8266 core 3.1.1。

```bash
arduino-cli compile --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
arduino-cli upload -p COMx --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
```

## 怎么用

1. 两块 S3 上电，等开机动画结束。
2. 确认顶部显示 `CH 6`，并且 `NODES` 页能看到对方。
3. 按住 `HOLD TALK` 说话，松开结束；对方右上角出现 `RX`。
4. `TEXT` 输入文字；`DRAW` 进画板；`FIND` 找设备；`SETTINGS → CLOCK` 对时。
5. 手机连 `ESP-NOW-CHAT` / `12345678`，打开 `http://192.168.4.1` 使用网页端。

零基础操作、原理和排错：[docs/用户手册.md](docs/用户手册.md)（同目录的 `用户手册.html` 可直接双击阅读）。

## 架构

```
        ESP-NOW  /  2.4GHz  /  channel 6  /  broadcast
 ┌──────────────┐      ┌──────────────┐      ┌──────────────┐
 │ ESP32-S3     │◄────►│ ESP8266      │◄────►│ ESP8266      │
 │ NODE-xxxx    │      │ WEB-xxxx     │      │ WEB-xxxx     │
 │ voice + UI   │      │ web chat     │      │ web chat     │
 └──────────────┘      └──────────────┘      └──────────────┘
```

- 帧：magic `0xE5A5` + version 1 + type + flags/TTL + seq + src MAC + len + payload + CRC16
- 消息：`HELLO`、`TEXT`、`PTT`、`VOICE`、`DRAW`、`FIND`、`TIME`、`TIME_REQ`
- 语音：S3 ↔ S3，当前**单跳**；8266 不做语音
- 中继：HELLO / TEXT / DRAW / TIME，最多 3 跳
- 安全：广播、不加密；同一信道的人都能收到，不要传敏感内容

协议细节：[docs/PROTOCOL.md](docs/PROTOCOL.md) · Mesh 细节：[docs/MESH.md](docs/MESH.md)。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/用户手册.md](docs/用户手册.md) | 零基础教程：操作、原理、代码地图、排错、AI 提示词 |
| [docs/FLASHING.md](docs/FLASHING.md) | 网页烧录 / 命令行 / 从源码构建 / 主站部署 |
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | 帧格式、flags/TTL、消息类型、语音编码 |
| [docs/MESH.md](docs/MESH.md) | 多跳中继、去重、限速 |
| [docs/HARDWARE.md](docs/HARDWARE.md) | 板卡、引脚、音频、电源 |
| [docs/PHOTOS.md](docs/PHOTOS.md) | 实物照片 / 视频拍摄清单 |
| [docs/ROADMAP.md](docs/ROADMAP.md) | v1.2 / v2.0 计划 |
| [docs/OPEN_SOURCE_CHECKLIST.md](docs/OPEN_SOURCE_CHECKLIST.md) | 开源发布还缺什么（主站、照片、视频） |
| [CHANGELOG.md](CHANGELOG.md) | 版本记录 |

## 路线图

- **v1.1.x（当前）**：开源整理、双语文档、网页烧录、发布包、真实照片替换
- **v1.2**：语音中继（第三块 S3）、丢包补偿、信道切换、可选 PSK 加密、OTA
- **v1.3**：模块化主菜单、被动 BLE 扫描、Wi-Fi 频谱历史、SD 日志、中文 UI
- **v2.0**：自定义 PCB + 3D 外壳 + 外置天线 + 更好的麦克风/功放；可选 LoRa 长文本链路
- **社区**：Issue 模板、贡献指南、每月 release、演示视频、Hackaday / B站 / Reddit 发布

> “比 ESP32-DIV 更强”指的是通信体验、可靠性、可复现性和开源生态，不是增加攻击模块。

## 已知限制

- 语音 **单跳**，且只在 S3 之间；8266 不转发语音
- 画板不保存，重启/刷新清空
- FIND 只是 RSSI，不能指方向、不能显示地图
- 固定信道 6；ESP-NOW 广播无加密
- 无实体 PTT 键，当前用触摸屏；长时间通话手感一般
- 功耗和续航是实测估算，不同电池/亮度差异很大
- 目前只有英文 UI（代码 UTF-8，中文字库需要额外字模）

## 安全与边界

这个项目只做**通信**和**被动射频观察**：

- ✅ 2.4GHz AP 扫描、信道占用、RSSI、管理帧统计
- ✅ 对 Deauth / Beacon 做被动检测和告警
- ❌ 不发送 deauth / disassoc
- ❌ 不做 beacon flood / evil twin / 钓鱼门户
- ❌ 不做 WPA 握手抓包、PMKID、PCAP 导出
- ❌ 不做 BLE 攻击、Sub-GHz 干扰、Wi-Fi 压制

如果你要的是“无线安全测试仪”，这个仓库不适合；如果你要的是“能真正拿出去用的开源对讲机”，
欢迎一起把它做好。

## 贡献

欢迎 Issue、PR、硬件改装、文档翻译、实测视频。先读 [CONTRIBUTING.md](CONTRIBUTING.md)。

如果你要提交照片/视频，请按 [docs/PHOTOS.md](docs/PHOTOS.md) 的清单命名，并确认没有拍到别人的
Wi-Fi 密码、门牌号、车牌等隐私信息。

## 许可证

代码采用 **MIT License**，见 [LICENSE](LICENSE)。

第三方组件：

- [LVGL](https://github.com/lvgl/lvgl) 8.4 — MIT
- `lvgl_esp32_drivers`（Espressif / LVGL 社区）— MIT
- ES8311 驱动来自 Espressif BSP 示例 — Apache-2.0

完整第三方声明：[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

---

**如果这个项目对你有用，点一个 Star；想让它变得更好，开一个 Issue。**
