# ESP-NOW 对讲机

**简体中文** · [English](README_EN.md)

[![License: MIT](https://img.shields.io/badge/license-MIT-39ff14.svg)](LICENSE)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5.x-ffa500.svg)](https://docs.espressif.com/projects/esp-idf/)
[![Hardware](https://img.shields.io/badge/hardware-ESP32--S3-39ff14.svg)](docs/HARDWARE.md)
[![Version](https://img.shields.io/badge/version-1.4.0-ffa500.svg)](CHANGELOG.md)

![ESP-NOW Walkie-Talkie](docs/images/hero.png)

> 一台不用基站、不用路由器、开机就能说话的手持对讲机。
>
> 语音、文字、画板、找设备、时钟、网页桥接，全部跑在 **ESP-NOW** 上。

> 上图是渲染图，不是实物照片。真实照片的拍摄清单见 [docs/PHOTOS.md](docs/PHOTOS.md)。

## v1.4 更新了什么：CAIBUDIAN 远程台

> 手台现在能当电脑上本地大模型的「远程台」：BLE 连上悬浮球，按住 PTT 说话，
> 电脑转写、模型回答，语音和文字再回到手台屏幕。不装电脑端也能当普通对讲机。

<img src="docs/images/v1.4.0.jpg" width="420" alt="CAIBUDIAN 远程台实物">

| 变化 | 说明 |
|---|---|
| **CAIBUDIAN 模式** | 启动器新增入口；BLE 设备名 `CAIBUDIAN-AI`；进模式前释放 Wi-Fi，把内部 RAM 让给 BLE |
| **Siri 风格界面** | 状态球 + 中文字库；READY / 正在聆听 / 正在思考 / 播放 |
| **四个按钮** | `BIG/SMALL` 切人格（同步给电脑）、`STAT` 状态、`CALL` 召唤、`PAUSE` 暂停模型 |
| **返回键** | 左上 `<` 回启动器，不拔电就能切回对讲机 |
| **修掉切回没声** | 离开远程台时语音切回 ESP-NOW、释放 BLE，别的手台能收到 |

完整清单：[CHANGELOG.md](CHANGELOG.md) · 发布页：[v1.4.0](https://github.com/pengxingyuan/ESPNow-WalkieTalkie/releases/tag/v1.4.0)

## 演示视频

**v1.3 功能介绍（工具箱 / 对讲机）**

[![ESP-NOW 对讲机 v1.3 功能介绍](docs/images/real-toolkit-passive.jpg)](https://www.bilibili.com/video/BV1f91rzjELf/)

B 站：**<https://www.bilibili.com/video/BV1f91rzjELf/>**

<details>
<summary>往期视频</summary>

- **v1.2** 双系统 + RF 工具箱介绍：<https://www.bilibili.com/video/BV1sH19zoEpb/>
- **v1.1** 实测（21 分钟，双机语音 / 网页 / FIND）：<https://www.bilibili.com/video/BV1da1LzvEGJ/>

</details>

## v1.3 更新了什么

> 这一版**没有加新工具**，只做了两件事：把界面重做，把被动工具里
> 「看着能用、实际不工作」的问题全部修掉。

**v1.3.1 追加**：新增 **蓝牙鼠标** —— 触摸屏当触控板，拖动移动、轻点单击、侧边滚轮，
替换掉原来那个几乎没有效果的 `BLE JAM`。鼠标和键盘互斥，切换时会重连一次蓝牙。

| 变化 | 说明 |
|---|---|
| **界面重做** | 菜单改成整块实色横条；**被动页冷色 / 主动页暖色**，扫一眼就知道哪些按钮会发信号 |
| **说明重写** | 每页拆成「大白话 + `TECHNICAL`」两段，不再甩一屏协议黑话；取消所有说明方框 |
| **WPA CAP 真正能用** | 原来按下 `START` 一个包都收不到（根本没开混杂模式），现在真的在抓 |
| **CLIENTS 修好** | 地址判断写错，漏掉绝大部分数据帧；现在找到的客户端明显变多，也不再卡住界面 3 秒 |
| **MONITOR 抓包升级** | pcap 带**真实时间戳 + 信道 + 信号强度**，Wireshark 打开直接能分析 |
| **BLE 键盘修好** | 修掉 Windows 报「驱动程序有问题」、连上几秒就掉的问题；配对后直接在触摸屏上打字，支持 Ctrl |
| **蓝牙对时修好** | `ESPNow-Clock` 之前**从来没广播出去过**，现在能被扫到 |

完整清单：[CHANGELOG.md](CHANGELOG.md) · 发布页：[v1.3.1](https://github.com/pengxingyuan/ESPNow-WalkieTalkie/releases/tag/v1.3.1)

## 实物与概念图

**实物照片**（真实固件运行截图）

| | |
|---|---|
| ![两台实物](docs/images/real-duo.jpg) | ![MONITOR 抓包](docs/images/real-monitor.jpg) |
| 左：对讲机主界面 · 右：开机动画 | MONITOR 实时抓包，cap 计数与帧分类 |

**概念图**（AI 生成，仅用于示意，非实物）

| | |
|---|---|
| ![概念图](docs/images/concept-p2p.jpg) | ![概念图](docs/images/concept-chat.jpg) |
| P2P 直连，无需路由器 | 文字 + 语音双向通信 |

> 概念图由 AI 生成（含水印），只用来表达设计意图；功能与外观请以上面的实物照片为准。

**RF 工具箱菜单**（实物拍摄，v1.3 新界面）

| | | |
|---|---|---|
| ![被动页](docs/images/real-toolkit-passive.jpg) | ![主动页 1](docs/images/real-toolkit-active1.jpg) | ![主动页 2](docs/images/real-toolkit-active2.jpg) |
| PASSIVE 1/1 | ACTIVE 1/2 | ACTIVE 2/2 |

被动页用低饱和冷色（灰蓝 / 墨绿 / 靛），主动页用高饱和暖色（红 / 橙 / 琥珀），
**一眼能看出哪些按钮会发信号**。底部洋红色胶囊是翻页条。


---

## 这是什么

一句话：**基于 ESP32-S3 + ESP-NOW 的离线手持对讲机**。

它不依赖 Wi-Fi 路由器、不依赖云服务器、不需要手机 App。两块 S3 上电后在同一信道自动发现，
按住 `HOLD TALK` 就能语音；文字和画板可以经过多跳 Mesh 中继跑得更远；可选的 ESP8266
节点会开一个网页，让手机连上就能发消息、画画、同步时间。

它**不是** ESP32-DIV 的克隆：通信部分完全自研，双系统架构、内存调度、射频互斥
都是这个项目自己的实现。

从 v1.2 起增加第二套系统 **RF 工具箱**（开机可选，两套系统互不干扰），共 15 个
射频工具，其中 7 个纯被动、8 个主动发射。设计原则：

> **能只看就不发** —— 被动工具优先，必须发射时每个页面都写清楚原理和限制；
> 已知无效的功能（比如 CSA）也如实标注，不吹。

## 双系统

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
| **RF 工具箱** | 开机可选进入的第二系统，15 个射频工具，详见下方「工具箱」章节 |

## 工具箱

菜单分 **PASSIVE（只收不发）** 和 **ACTIVE（会发射）** 两个标签页，每页 6 项，底部翻页。

配色是有含义的：**被动页低饱和冷色，主动页高饱和暖色** —— 扫一眼就知道哪些按钮会发信号。

每个工具页向下滑动，先是一段**大白话说明**（这东西是干什么的、怎么用、可能出什么问题），
再往下是标着 `TECHNICAL` 的原版技术说明（协议细节、实测数据）。不想看细节的人滑到
`TECHNICAL` 就可以停下。设备内另有一份 `HELP` 速查页。

| 模块 | 工具 | 说明 | 状态 |
|---|---|---|---|
| 被动 | MONITOR | 抓所有 2.4G 帧并导出 PCAP（带 radiotap，Wireshark 显示信道和信号） | ✅ |
| 被动 | CLIENTS | 列出某 AP 下的客户端 MAC（按信号排序，`*` 标出随机 MAC） | ✅ |
| 被动 | BLE SCAN | 蓝牙设备扫描，可按信号排序；`ACTIVE` 主动询问设备名 | ✅ |
| 被动 | SKIMMER | 按广播特征找**银行卡侧录器**（HM-10 / JDY / CC2541 等 BLE 串口模块） | ✅ |
| 被动 | WPA CAP | 抓 PMKID / 握手，导出 hashcat 22000（只取样，不破解） | ✅ |
| 主动 | **CLONE** | 克隆 AP 身份断连客户端（**最有效的工具**） | ✅ |
| 主动 | BEACON | 8 个诱饵 SSID 信标洪泛 | ✅ |
| 主动 | PROBE | 伪造客户端探测请求 | ✅ |
| 主动 | HIDDEN | 诱导重连，爆破隐藏 SSID | ⚠️ 需环境配合 |
| 主动 | KARMA | 记录探测 + MANA 主动应答 | ✅ |
| 主动 | PORTAL | 钓鱼门户（DNS 劫持 + 自动弹窗） | ✅ |
| 主动 | CSA | 信道切换通告 | ❌ 现代设备因 PMF 忽略 |
| 主动 | BLE JAM | 蓝牙广播轰炸 | ⚠️ 本硬件受限于约 2.6% 占空比 |
| 主动 | BLE SPOOF | 伪造 Apple / AirTag / Fast Pair 广播 | ✅ 实测 iOS 弹窗 |
| 主动 | BLE DUCKY | 蓝牙键盘（触摸屏直接打字，支持 Ctrl） | ✅ 已配对可打字 |
| 主动 | **BLE MOUSE** | **蓝牙鼠标**（横屏触控板，拖动移动 / 轻点单击 / 滚轮） | ✅ 与键盘互斥 |

原理、操作和实测数据：[docs/工具箱手册.md](docs/工具箱手册.md)。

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
| [walkie-talkie-esp32s3-v1.2.0-merged.bin](release/v1.2.0/walkie-talkie-esp32s3-v1.2.0-merged.bin) | ESP32-S3（完整镜像） | 1,763,424 B | `0x0` |
| [esp8266-web_chat-v1.1.0.bin](release/v1.2.0/esp8266-web_chat-v1.1.0.bin) | ESP8266 Wemos D1 mini | 330,160 B | `0x0` |

```bash
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.2.0-merged.bin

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
| [docs/工具箱手册.md](docs/工具箱手册.md) | RF 工具箱 15 个工具的原理、操作、实测结论（博客版） |
| [docs/技术手册.md](docs/技术手册.md) | 双系统架构、射频互斥设计、15 个功能详解、逐项测试清单 |
| [docs/FLASHING.md](docs/FLASHING.md) | 网页烧录 / 命令行 / 从源码构建 / 主站部署 |
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | 帧格式、flags/TTL、消息类型、语音编码 |
| [docs/MESH.md](docs/MESH.md) | 多跳中继、去重、限速 |
| [docs/HARDWARE.md](docs/HARDWARE.md) | 板卡、引脚、音频、电源 |
| [docs/PHOTOS.md](docs/PHOTOS.md) | 实物照片 / 视频拍摄清单 |
| [docs/ROADMAP.md](docs/ROADMAP.md) | v1.2 / v2.0 计划 |
| [docs/OPEN_SOURCE_CHECKLIST.md](docs/OPEN_SOURCE_CHECKLIST.md) | 开源发布还缺什么（主站、照片、视频） |
| [CHANGELOG.md](CHANGELOG.md) | 版本记录 |

## 路线图

- **v1.1.x**：开源整理、双语文档、网页烧录、发布包、真实照片 ✓
- **v1.2（当前）**：双系统启动器、RF 工具箱（15 工具）、LVGL 池迁 PSRAM（内部 RAM 92→157 KB）、
  Wi-Fi/BLE 按页互斥、工具页内置说明、设备内 HELP 速查页
- **v1.3**：工具箱 UI 细化、BLE JAM/SPOOF 实测完善、PCAP 导出到网页、
  中文 UI（需外挂字库）、抓包文件管理页
- **v2.0**：自定义 PCB + 3D 外壳 + 外置天线 + 更好的麦克风/功放；可选 LoRa 长文本链路
- **社区**：Issue 模板、贡献指南、每月 release、演示视频、Hackaday / B站 / Reddit 发布

> 工具箱的目标不是把 ESP32-DIV 搬过来，而是在同一块板子上把「通信」和「射频观察」
> 两件事都做扎实：被动优先、限制写清、无效功能如实标注。

## 已知限制

- 语音 **单跳**，且只在 S3 之间；8266 不转发语音
- 画板不保存，重启/刷新清空
- FIND 只是 RSSI，不能指方向、不能显示地图
- 固定信道 6；ESP-NOW 广播无加密
- 无实体 PTT 键，当前用触摸屏；长时间通话手感一般
- 功耗和续航是实测估算，不同电池/亮度差异很大
- 目前只有英文 UI（代码 UTF-8，中文字库需要额外字模）
- **刚烧录完第一次会略卡**：存储分区（4 MB SPIFFS）是空的，首次进工具箱时后台会格式化，
  期间与界面抢 Flash 带宽，约 30~60 秒后恢复；之后不再出现

## 安全与边界

这个项目分两套系统，边界写清楚：

### 对讲机系统：只做通信和被动观察

- ✅ 2.4GHz AP 扫描、信道占用、RSSI、管理帧统计
- ✅ 对 Deauth / Beacon 做被动检测和告警
- ❌ 不发送 deauth / disassoc（**驱动层也不允许**，见下）

### RF 工具箱：主动功能，仅限授权测试

v1.2 起工具箱内置 15 个工具，其中 8 个会主动发射帧。
**这些功能只用于你自己拥有或已获书面授权的设备与网络。**
未经授权对他人网络发射管理帧、干扰通信、伪造广播，在多数国家和地区违法。

技术边界（不是没做，是硬件/驱动做不到）：

- ❌ **不能发 deauth**：ESP-IDF 5.5 的 `esp_wifi_80211_tx()` 白名单只放行
  beacon / probe req / probe resp / action / 非 QoS 数据，deauth(0x0c0) 被驱动拒绝。
  用 **BSSID 克隆** 实现等效的断连效果。
- ❌ **BLE 与 Wi-Fi 不能同时工作**：ESP32-S3 内部 RAM 装不下两者，
  工具箱内按页面互斥切换（约 0.3 秒）。
- ❌ **不做 Sub-GHz 干扰**：板子没有对应射频硬件，需要外接模块。

如果你要的是“无线安全测试仪”，可以进工具箱；如果你要的是“能真正拿出去用的
开源对讲机”，两套系统都在，互不干扰。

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
