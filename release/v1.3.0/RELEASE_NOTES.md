# v1.3.0 — 界面重做 + 被动工具修正

发布日期：2026-12-02

## 一句话

界面照参考设计重做，被动工具里「看起来能用、实际不工作」的问题全部修掉。

## 界面

菜单改成**整块实色横条 + 白色粗字**。配色有含义：

```
PASSIVE   低饱和冷色（灰蓝 / 墨绿 / 靛 / 紫）  只收不发
ACTIVE    高饱和暖色（绯红 / 橙 / 琥珀 / 柠）  会发射
```

BLE 的主动功能用黄 / 青绿，和 Wi-Fi 的主动功能区分。标签页改成胶囊，
翻页条改成洋红胶囊，实色行按下时压暗一档。

## 说明文字

- 去掉所有说明方框，文字直接铺在背景上
- 每页拆成两段：**上半大白话**（干什么、怎么用、可能出什么问题），
  **下半 `TECHNICAL`**（协议细节和实测数据）
- 修正 SKIMMER 定位错误：找的是**银行卡侧录器**，不是隐藏摄像头

## 被动工具（20 项修正）

| 工具 | 修了什么 |
|---|---|
| **WPA CAP** | **原来完全无效**：`div_crack_start()` 只设了标志位，不开混杂模式，一个包都收不到 |
| CLIENTS | 原来按 `addr3` 过滤，那不是 AP 的 MAC；改为 `addr1/addr2`，两个方向都覆盖 |
| CLIENTS | 本页自带 `SCAN`，不再需要先去 CLONE 页选 AP |
| CLIENTS | 3 秒监听挪到独立任务，不再卡住界面 |
| CLIENTS | 按信号排序取最近 6 台，随机 MAC 加 `*` |
| MONITOR | pcap 时间戳原来是 0，现在按帧记录真实时间 |
| MONITOR | 加 radiotap 头，每帧带信道 + 信号强度 |
| MONITOR | 去掉混进帧尾的 4 字节 FCS |
| MONITOR | `cap:` 显示能存下来的帧数，不再骗人 |
| MONITOR | 离开页面会真正停止监听 |
| BLE SCAN | 列表按 RSSI 排序（原来永远是最早发现的 6 个） |
| BLE SCAN | 新增 `ACTIVE` 模式，能拿到只在 scan response 里的名字 |
| BLE SCAN | 30 秒没再出现自动剔除；容量 24 → 64 |
| SKIMMER | 名单去掉 HC-05 / HC-06（经典蓝牙，BLE 永远扫不到） |

## BLE 键盘

修好了「Windows 报驱动错误、连上几秒就掉」这一整串问题：

- 报告引用描述符读不出来（`chr`/`dsc` 是 union）
- HID 服务在 host sync 之后才注册，进不了 GATT 表
- 没开绑定，Windows 拒绝非绑定 HID
- 两端密钥不一致会陷入重连死循环，现在会自动清掉旧绑定

功能上：键盘界面直接复用主界面的横屏键盘，新增 `KEYBOARD` / `DISC` / `FORGET`
三个按钮，左下角是**一次性 Ctrl**。

## 蓝牙对时

`ESPNow-Clock` 之前**从来没广播出去过**（`ble_gap_adv_set_fields` 返回 `ENOTSUP`）。
改为手写 AD 结构，现在能被扫到。

## 烧录

完整镜像写入地址 `0x0`，会清空 NVS（节点名、时间、门户 SSID）。

```
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.3.0-merged.bin
```

网页烧录：<https://pengxingyuan.top/flash/>

## 校验

```
4a6863a592ec4cd9a07e3652e897b80c9bc65a287b5bee26c27ef7d91dff22a8  walkie-talkie-esp32s3-v1.3.0-merged.bin
03ed7762c94f0fdd69f190b1ff56dc1fb376b060142fa0acf2ce425d2b048009  esp8266-web_chat-v1.1.0.bin
```

## 说明

这一版**没有新增工具**，也不改变双系统结构。工具数量、页面布局、按钮位置都和
v1.2.0 一致，只有配色、说明文字和上面那些内部缺陷被修正。
