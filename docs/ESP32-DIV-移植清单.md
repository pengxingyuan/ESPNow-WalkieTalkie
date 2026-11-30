# ESP32-DIV → ESP-NOW 对讲机 移植清单

> 源：`C:\Users\23965\Desktop\ESP32-DIV-1.7.2`（MIT，v1.7.2）
> 目标板：ES3C28P / ES3N28P（ESP32-S3，16MB Flash + 8MB OPI PSRAM，ILI9341 240×320，FT6x36 触摸，ES8311 + PA）
> 本清单按**攻击化**要求编写：攻击/压制/伪造类模块一并纳入范围。仅用于自有设备与已获授权的网络，干扰类功能在多数地区受无线电管理法规限制，上线前自行确认当地法规。

---

## 1. 硬件对照（决定移植边界）

| 项 | ESP32-DIV V2 | 你的板子 | 结论 |
|---|---|---|---|
| MCU | ESP32-S3 | ESP32-S3 | ✅ 同一颗，WiFi/BLE 能力完全一致 |
| 屏幕 | ILI9341 240×320，TFT_eSPI，pin 35/36/37 + CS17/DC16/RST0 | ILI9341 240×320，LVGL，pin 11/12/13 + CS10/DC46/RST18 | ⚠️ 同款屏，**不同引脚**；UI 必须在 LVGL 重画 |
| 触摸 | XPT2046 电阻屏（共享屏 SPI） | FT6x36 电容屏（I2C 0x38） | ⚠️ DIV 的 5 键触控导航条要改成卡片直点 |
| SD 卡 | 有（`/ir`、`/logs`、`/captures`、`/ducky`、`/config`） | **无** | ⚠️ 改 LittleFS（16MB Flash 划 4MB）+ PSRAM 缓冲 |
| 按键 | PCF8574 五键 | 无（纯触摸） | ⚠️ 删除或映射成屏幕按钮 |
| RGB | WS2812 | WS2812B（GPIO42） | ✅ 直接复用 |
| 蜂鸣器 | 可选（与电池分压共用 GPIO） | 无，但有 ES8311 + 喇叭 | ✅ 用喇叭发声替代 |
| 空闲 IO | 多 | **仅 GPIO2 / 3 / 14 / 21**（+43/44 为 UART0） | ❗ 外设最多挂 2～3 个 |
| 2.4G | 3× NRF24 | 无 | ⚠️ 见 §3.3（共屏 SPI 可行） |
| Sub-GHz | CC1101 | 无 | ⚠️ 同上 |
| IR | 收发一体 | 无 | ✅ 外接，占 2 个 IO |
| NFC | PN532（软件 SPI 位翻转） | 无 | ✅ 走现有 I2C，不占 IO |
| GPS | NEO-6M（UART2） | 无 | ✅ 外接 UART |

**关键约束**：屏幕占用 FSPI（10/11/12/13）且这些脚未引出，所以任何新 SPI 外设只能**共用屏幕那条 SPI 总线**（独立 CS + 总线互斥），或改用软件 SPI/I2C/UART 走 GPIO2/3/14/21。

---

## 2. A 档：零新增硬件，立刻能移植

DIV 的 Wi-Fi 收发包逻辑本来就是 IDF 原生（`esp_wifi_80211_tx` / `esp_wifi_set_promiscuous`），搬到 ESP-IDF 只需重写 UI；BLE 需要把 Arduino NimBLE 封装换成 IDF 的 `ble_gap_*`，但**广播报文常量可直接复用**。

| DIV 模块 | 说明 | 你的板子 | 复用度 | 工时 |
|---|---|---|---|---|
| Packet Monitor | 全信道报文瀑布图 + MGMT/CTRL/DATA 分类计数，可选 PCAP | 完全可行 | 逻辑 ~70% | 2–3 天 |
| WiFi Scanner | AP 列表、加密方式、RSSI、OUI 厂商、信道占用 | 完全可行（已有 RADAR 雏形） | 逻辑 ~80% | 1 天 |
| **WiFi Deauther** | 扫描 AP → 选目标 → 每客户端/广播发 deauth，循环压制 | 完全可行 | 帧构造 100% | 1.5 天 |
| **Beacon Spammer** | 伪造 SSID 列表或随机 SSID 洪泛 | 完全可行 | 100% | 1 天 |
| **Probe Request Flood** | 冒充客户端狂发 probe，压垮 AP 关联表 | 完全可行 | 100% | 1 天 |
| **Hidden SSID Revealer** | 发 deauth 逼客户端重连，抓明文 SSID（DIV 实现即如此） | 完全可行 | 90% | 1 天 |
| **Captive Portal** | SoftAP + DNS 劫持 + 网页克隆，强制弹认证页 | 可行（WebServer→`esp_http_server`） | 网页/流程 80% | 2–3 天 |
| **Karma Attack** | 监听 probe → 冒充该 SSID 建 AP 诱导自动连接 | 可行 | 90% | 2 天 |
| ARP Scanner | 接入网络后 ARP 扫描在线主机 | 可行（需密码） | lwip 直通 | 1 天 |
| Deauth Detector | 被动检测 deauth/disassoc 洪泛 | 已有，可细化 | 100% | 1 天 |
| WPS Scanner | 被动读扫描结果 `wps` 标志 | 完全可行 | 100% | 0.5 天 |
| BLE Scanner / Sniffer | 设备名、MAC、RSSI、包计数 | 完全可行 | API 重写 | 2 天 |
| AirTag Sniffer | 广播特征码识别 | 完全可行 | 常量 100% | 1 天 |
| Skimmer Detect | 刷卡器 BLE 指纹库 | 完全可行 | **特征表 100%** | 1–2 天 |
| **BLE Jammer** | 高频广播占满 37/38/39 信道 | 完全可行 | 85% | 1.5 天 |
| **BLE Spoofer / Sour Apple / AirTag Spoofer** | 伪造 Apple/AirTag 广播，弹窗骚扰 | 完全可行 | **载荷 100%** | 1–2 天 |
| **BLE Rubber Ducky** | NimBLE HID 键盘执行脚本 | 可行（脚本 LittleFS 存储） | 85% | 2 天 |
| Serial Monitor | 串口日志镜像到屏 | 可行 | 90% | 0.5 天 |
| SD File Manager | → LittleFS 文件管理器（浏览/删除） | 改存储层 | 70% | 1 天 |
| Update Firmware | → 从 LittleFS / 网页 OTA（对应 v1.2 计划） | 改存储层 | 70% | 1–2 天 |
| Settings / 主题 / NeoPixel | 亮度、深浅主题、灯效、后台自动扫描 | 部分已有 | 80% | 0.5 天 |
| 电池电压 / 片内温度 | `readBatteryVoltage` / `readInternalTemperature` | 直接搬 | 100% | 0.5 天 |

**小计：A 档全部落地约 3 周**，其中「WiFi 攻击四件套（Deauther / Beacon / Probe / Hidden SSID）」1 周内可用。

---

## 3. 需要外设的模块

### 3.1 IR 红外（推荐，成本最低）
- 接线：接收头 → **GPIO2**；发射 LED（38kHz 载波）→ **GPIO21**
- 功能：录制回放、保存 profile（`/ir/ir_*.bin` → LittleFS）、万能遥控
- 注意：DIV **没有内置码库**，万能遥控只读 SD 上的 `/ir_profiles.json`，码表要自己准备
- 实现：IRremoteESP8266 是 Arduino 库，IDF 下用 RMT 重写收发（原始时序，~300 行）；捕获格式、profile JSON 结构可复用
- 工时：3–4 天（+码表 1–2 天）

### 3.2 NFC / RFID（PN532）
- 接线：挂**现有 I2C**（SDA 16 / SCL 15），地址 0x24，与 FT6x36(0x38)、ES8311(0x18) 不冲突，**不占空闲 IO**
- 功能：读卡 / 全扇区 Dump（已知密钥）/ 解访问位 / 写卡克隆 / 擦除
- DIV 用的是位翻转软件 SPI（可任意 GPIO），改 I2C 后更快
- 攻击项：Jam Reader（干扰读卡器）、Tag Disrupt、Disrupt Emulate — 硬件无阻碍
- 工时：3 天 + 攻击项 1 天

### 3.3 NRF24 / CC1101（硬件可行的结论是：**要动 SPI 总线**）
- 现实条件：SPI 只在屏幕排针上，需飞线到 LCD 的 SCLK/MOSI/MISO，与 LVGL 共用总线（`spi_device_acquire_bus` 互斥 + 独立 CS）
- 空闲脚预算：NRF24 要 CSN+CE（2 脚）；CC1101 要 CSN+GDO0+GDO2（近 3 脚）；4 个空闲脚**只够二选一**
- 若放弃 UART0 控制台（改用 S3 原生 USB 烧写），可再挤出 GPIO43/44，两者并存
- 功能：NRF24（2.4G 频谱、ProtoKill、ESB 嗅探/回放、MouseJack）、CC1101（Sub-GHz 回放、干扰、De Bruijn 爆破、干扰检测）
- 工时：NRF24 4–5 天、CC1101 4–6 天（含总线仲裁与外壳开孔）

### 3.4 GPS
- 接线：UART1，TX→GPIO3、RX→GPIO14
- 功能：卫星视图、轨迹记录（原写 SD CSV → 改 LittleFS + USB 导出，格式可对齐 `wigle.example.txt`）
- 工时：2 天 + 记录 1 天

---

## 4. 不可移植 / 不建议

| 项 | 原因 |
|---|---|
| Touch Calibrate | 电容屏无需校准，FT6x36 直接可用 |
| PCF8574 五键导航 | 板子没有该芯片；导航改屏幕按钮 |
| DIV 的图标/主题位图 | 分辨率一致可复用 PNG→C 数组，但 TFT_eSPI 的位图调用要换成 LVGL image |
| ArduinoJson / Preferences / EEPROM | 换 `cJSON`（IDF 自带）/ `nvs_flash` |
| `WebServer` / `DNSServer` | 换 `esp_http_server` + 自写 DNS 应答（钓鱼门户需要） |

---

## 5. 落地顺序（建议）

1. **P0（1 周）**：`div_atk` 组件 — WiFi 扫描 + 客户端发现 + Deauther + Beacon Spam + Probe Flood，配 LVGL 页面
2. **P1（1 周）**：Hidden SSID Revealer、Captive Portal、Karma；Packet Monitor 瀑布图
3. **P2（1 周）**：BLE 全套（扫描/Jammer/Sour Apple/AirTag/Rubber Ducky）
4. **P3（1 周）**：IR 收发 + 万能遥控；PN532 读卡/克隆
5. **P4**：NRF24 → CC1101（需飞线与外壳改造）；GPS 轨迹

> 协议层注意：ESP-NOW 与 WiFi 攻击共用同一个射频，`esp_wifi_set_channel()` 会打断对讲机的信道 6 通讯；攻击模块运行时必须挂起 `net_link`，退出时恢复信道并重启 ESP-NOW。

---

## 6. 复用清单（可直接抄的非 UI 资产）

- Wi-Fi 帧模板：deauth/disassoc、beacon、probe request、RSN/HT 能力字段
- BLE 广播载荷：Sour Apple 各机型、AirTag、Find My、刷卡器指纹表
- 802.11 混杂模式解析：帧类型分类、BSSID/客户端表、RSSI 统计
- PCAP 写入器（global header + per-packet header）
- 信道跳频调度器、速率限制（每秒帧数上限）
- 设置存储 JSON 结构（`/config/settings.json`）
- LittleFS 目录约定：`/ir`、`/logs`、`/captures`、`/ducky`、`/config`
