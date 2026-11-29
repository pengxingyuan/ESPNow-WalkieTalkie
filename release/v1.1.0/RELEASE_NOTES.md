# v1.1.0 — Open Source Edition

发布日期：2026-11-29

这是 ESP-NOW Walkie-Talkie 的第一个**完整开源发布**：源码、双语文档、预编译固件、网页烧录页和
GitHub 模板一起放出。

## 固件

| 文件 | 适用 | 大小 | SHA-256 |
|---|---|---|---|
| `walkie-talkie-esp32s3-v1.1.0-merged.bin` | ESP32-S3 16MB（完整镜像，写 `0x0`） | 1,652,128 B | `F905136652F4F03E2D39BD63325BC9EC77CB43081E4E8984E4D94AFFE803B7D6` |
| `esp8266-web_chat-v1.1.0.bin` | ESP8266 Wemos D1 mini（写 `0x0`） | 330,160 B | `03ED7762C94F0FDD69F190B1FF56DC1FB376B060142FA0ACF2CE425D2B048009` |

## 亮点

- **语音抗丢包**：每个语音包携带 ADPCM 状态（pred/index），每帧重复发送一次，接收端按 seq 去重；
  100 m 有丢包时不再整段机器人声。
- **待机唤醒**：熄屏收到语音自动亮屏；待机时 Wi-Fi 保持 `WIFI_PS_NONE`，避免 modem sleep 丢语音。
- **手动 / BLE / Mesh 对时**：任意一台 S3 对时后广播 TIME；新节点上电自动 TIME_REQ。
- **FIND**：RSSI 信号条、距离估算、蜂鸣；只判断远近。
- **RF SCAN（安全版）**：2.4GHz AP 扫描、信道占用、RSSI 排行、Deauth/Beacon 被动检测。
- **开机动画**：240×320 全屏像素风，动态节点名。
- **网页烧录**：Chrome / Edge 一键写 merged 镜像。

## 升级注意

- 烧录 merged 镜像会清空 NVS：节点名、时间设置需要重新配置。
- 8266 与 S3 使用同一套帧协议；建议同时升级到 v1.1.0。
- 语音仍然只在 S3 之间、单跳；8266 不转发语音。

## 校验

```powershell
Get-FileHash .\walkie-talkie-esp32s3-v1.1.0-merged.bin -Algorithm SHA256
Get-FileHash .\esp8266-web_chat-v1.1.0.bin -Algorithm SHA256
```

## 已知限制

- 语音单跳；画板不保存；FIND 无方向；固定信道 6；广播不加密。
- 真实照片和演示视频尚未替换，仓库里的 hero 是渲染图。

## 下一步

见 [docs/ROADMAP.md](https://github.com/pengxingyuan/ESPNow-WalkieTalkie/blob/main/docs/ROADMAP.md)：语音中继、信道切换、可选 PSK、模块化 UI、v2.0 硬件。
