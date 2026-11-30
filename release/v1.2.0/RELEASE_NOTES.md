# v1.2.0 — 双系统 + RF 工具箱

发布日期：2026-11-30

## 一句话

开机可以选「对讲机」还是「RF 工具箱」，两套系统互不干扰。

## 新增：双系统启动

开机动画结束后进入模式选择，10 秒不选自动进对讲机：

```
WALKIE      ESP-NOW 语音 + 文字 + 画板
RF TOOLKIT  15 个射频工具
```

进对讲机后仍可从 **设置 → TOOLS** 回到工具箱。

## 新增：RF 工具箱

菜单分 **PASSIVE**（青色，只收不发）和 **ACTIVE**（红色 Wi-Fi / 橙色 BLE）
两个模块。每个工具页都能向下滑动查看原理说明，设备内还内置 `HELP` 速查页。

| 模块 | 工具 | 说明 | 实测 |
|---|---|---|---|
| 被动 | MONITOR | 抓所有 2.4G 帧，导出 PCAP | ✅ 45 秒 550 帧 |
| 被动 | CLIENTS | 列出某 AP 下的客户端 | ✅ |
| 被动 | BLE SCAN | 蓝牙设备扫描 | ✅ dev:6 |
| 被动 | SKIMMER | 按广播特征找隐藏摄像头 | ✅ |
| 被动 | WPA CAP | 抓 PMKID / 握手，导出 hashcat 22000 | ✅ |
| 主动 | CLONE | 克隆 AP 身份断连客户端 | ✅ 实测可断 |
| 主动 | BEACON | 8 个诱饵 SSID 信标洪泛 | ✅ 60 秒 6335 帧 |
| 主动 | PROBE | 伪造客户端探测请求 | ✅ 46/46 |
| 主动 | HIDDEN | 爆破隐藏 SSID | ⚠️ 需客户端配合 |
| 主动 | KARMA | 记录探测 + MANA 主动应答 | ✅ |
| 主动 | PORTAL | 钓鱼门户（DNS 劫持 + 自动弹窗） | ✅ clients:1 hits:2 |
| 主动 | CSA | 信道切换通告 | ❌ PMF 设备忽略 |
| 主动 | BLE JAM | 蓝牙广播轰炸 | 待测 |
| 主动 | BLE SPOOF | 伪造 Apple / AirTag 广播 | 待测 |
| 主动 | BLE DUCKY | HID 键盘注入 | ⚠️ 需配对 |

## 内存与性能

- **LVGL 对象池迁入 PSRAM**：内部 RAM 从 92 KB 提升到 **157 KB**，UI 不再有 64 KB 上限
- **Wi-Fi 缓冲按 ESP-NOW 收紧**：76 → 59 KB
- **Wi-Fi / BLE 按页面互斥**：进 BLE 页先释放 Wi-Fi 驱动，回菜单重建（约 0.3 秒）
- 注入任务钉到核心 1、优先级 8；pps 上限 200 → **2000**，最小间隔 5 ms → **1 ms**，
  信道跳频 200 → 100 ms；CLONE/BEACON/PROBE 提升到 **800 pps**

## 重要修复

- **语音发不出去**：改为音频优先初始化，`audio_init()` 失败会重试并报错，
  不再静默跳过 `voice_init()`
- **BLE 二次进入必崩**（`vQueueDelete` LoadProhibited）：`ble_time_stop()` 移除
  `esp_bt_mem_release(ESP_BT_MODE_BLE)`——它会永久释放蓝牙静态内存池
- **SAVE PCAP 卡约 30 秒**：首次挂载 SPIFFS 会整片格式化，改为后台挂载 + 批量写
- **PORTAL 不自动弹窗**：为系统连通性探测端点返回 302 重定向
- **CLONE/CSA 打不到目标**：锁定信道时只改变量未切射频；`fixed_ch` 不复位导致沿用旧信道
- **netif 泄漏**：`esp_netif_create_default_wifi_ap()` 每次 init 都新建，加静态标志位
- **PROBE 全部失败**：探测请求必须走 `WIFI_IF_STA`（改后 46/46）
- **工具箱重启**：菜单对象撑爆 LVGL 池，改为分页 + 单标签行
- **UI 溢出**：实测面板可用高度约 300 px，页脚与翻页条按 300 重排

## 技术边界（不是没做，是做不到）

- ❌ **不能发 deauth**：ESP-IDF 5.5 的 `esp_wifi_80211_tx()` 白名单只放行
  beacon / probe req / probe resp / action / 非 QoS 数据，deauth(0x0c0) 被驱动拒绝。
  用 **BSSID 克隆** 实现等效断连。
- ❌ **BLE 与 Wi-Fi 不能同时工作**：S3 内部 RAM 装不下两者，按页面互斥。
- ❌ **不做 Sub-GHz**：板子没有对应射频硬件。
- ⚠️ **中文 SSID 显示为方块**：LVGL 无中文字形，加字库需数百 KB。

## 烧录

- 网页一键烧录：<https://pengxingyuan.top/flash/>
- 本目录 merged 镜像：`walkie-talkie-esp32s3-v1.2.0-merged.bin`（写入 `0x0`）

```bash
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.2.0-merged.bin
```

SHA-256 见 `SHA256SUMS.txt`。

## 注意事项

- **分区表有变更**（新增 4 MB SPIFFS `storage` 分区），从 v1.1.0 升级请刷完整 merged 镜像，
  不要只刷 app 分区。
- 首次进工具箱保存文件会触发 SPIFFS 格式化，需等几十秒（已改为后台执行）。
  **刚烧录完的第一次开机可能整体偏卡**，就是格式化在与 UI 抢 Flash 带宽，等半分钟即恢复，之后不再出现。

## 视频

- 主介绍：<https://www.bilibili.com/video/BV1sH19zoEpb/>
- 早期实测：<https://www.bilibili.com/video/BV1da1LzvEGJ/>

## 合法使用

工具箱为主动射频功能，**仅用于你自己拥有或已获书面授权的设备与网络**。
未经授权对他人网络发射管理帧、干扰通信、伪造广播，在多数国家和地区属于违法行为。
