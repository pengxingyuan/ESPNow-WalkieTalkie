# 路线图 / Roadmap

> 方向：把 ESP-NOW 对讲机做成一个**真正能带出门、能复现、能扩展**的开源通信设备。
> “比 ESP32-DIV 更强”指通信体验、可靠性、开源生态和可制造性，不是增加攻击功能。

## v1.1.x — 开源发布（当前）

- [x] 源码 + 双语文档
- [x] v1.1.0 S3 / 8266 固件、merged 镜像、SHA-256
- [x] 网页烧录页（ESP Web Tools）
- [x] Issue / PR 模板、贡献指南、安全说明
- [x] 渲染版 hero / OG 图
- [x] 3D 打印外壳 STEP / F3D 开源（`hardware/case/`）
- [ ] 真实照片、演示视频
- [ ] 主站 `/flash/` 上线
- [ ] GitHub Release 附件、仓库 topics / description
- [ ] 第一篇发布贴（B站 / Hackaday / Reddit / 小红书）

## v1.2 — 语音和组网

- [ ] 第三块 S3 做语音中继（VOICE relay，带限速和去重）
- [ ] 丢包补偿：PLC / 重复包合并 / 自适应重传
- [ ] 信道选择：SETTINGS 切换 1~13，节点自动跟随
- [ ] 可选 PSK：预共享密钥加密 payload（不追求军用级，只防误听）
- [ ] OTA：网页上传固件，保留 NVS
- [ ] 语音质量档位：16k / 12k / 8k，弱信号自动降档
- [ ] 通话计时、静音、免提、音量记忆

## v1.3 — 模块化 UI

- [ ] 主菜单改成模块网格：TALK / TEXT / DRAW / NODES / FIND / CLOCK / RF / SETTINGS
- [ ] 统一状态栏：电量、信道、节点数、时间、录音/静音
- [ ] 被动 BLE 扫描：设备名、MAC、RSSI、厂商（只收广播）
- [ ] Wi-Fi 频谱历史：信道占用曲线、最强 AP 变化
- [ ] SD 卡日志：消息、扫描、崩溃日志；可导出 CSV
- [ ] 中文 UI：嵌入精简中文字库，设置页切换中/英
- [ ] 主题：黑绿 / 黑橙 / 高对比
- [ ] 电池诊断：电压曲线、充电状态、剩余时间估算

## v2.0 — 硬件重做

- [ ] 自定义 PCB：S3 + ES8311 + PA + 麦克风 + 电池管理 + RGB + 天线座
- [x] 基础分件外壳：STEP / F3D 已开源（`hardware/case/`）
- [ ] 外壳迭代：可换面板、挂绳孔、实体 PTT、音量旋钮
- [ ] 外置天线：SMA / IPEX，改善人体遮挡
- [ ] 更大的麦克风开孔和更好的声学结构
- [ ] USB-C 一线烧录 / 充电
- [ ] 可选 LoRa 模块：长文本 / 位置 / 遥测（不是语音）
- [ ] 生产文件：BOM、Gerber、坐标；外壳 STEP 已有
- [ ] 小批量试产和 CE/FCC 预检（如对外销售）

## 社区和生态

- [ ] GitHub Actions：每次 tag 自动构建 S3 / 8266 固件并生成 release
- [ ] 网页烧录页支持多版本选择（latest / stable / dev）
- [ ] 文档站：GitHub Pages + 搜索
- [ ] 示例项目：天气站、遥控器、校园寻宝、赛事裁判
- [ ] 贡献者指南：代码风格、提交信息、硬件测试清单
- [ ] 每月一次 release notes；每季度一次路线图复盘

## 不做什么

以下功能不会进入路线图：

- Deauth / Disassoc 发送
- Beacon Flood / Evil Twin / 钓鱼门户
- WPA 握手抓包 / PMKID / PCAP 导出
- BLE 攻击 / Sub-GHz 干扰 / Wi-Fi 压制
- 任何“一键攻击/破解”流程

原因很简单：这个项目的价值是“让两个人随时能说上话”，不是“让别人的网络掉线”。

## 怎么参与

- 想要某个功能：开 Issue，写清使用场景，不要只写“加个 XX”。
- 想改代码：先读 [CONTRIBUTING.md](../CONTRIBUTING.md)，一次 PR 只做一件事。
- 想做硬件：先开 Issue 贴原理图/引脚，避免直接打板。
- 想拍视频：按 [PHOTOS.md](PHOTOS.md) 的清单来，先发缩略图确认。
