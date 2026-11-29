# 更新日志

## 未发布

### 文档 / 网站
- 烧录页改成主站浅色风格，压缩为烧录、固件下载、3D 外壳、排错四块。
- 新增 3D 打印外壳源文件 `hardware/case/`：STEP、Fusion 360 F3D、分件渲染、板子尺寸图。
- 烧录页新增外壳区块，可直接下载 STEP / F3D / 尺寸图。
- README、硬件说明、烧录文档和开源清单同步外壳与部署说明。

## v1.1.0 (2026-11-29) — Open Source Edition

### 开源发布
- 新增英文 `README_EN.md`，中英文文档、贡献指南、安全说明、行为准则、路线图、拍摄清单。
- 新增 `docs/flash/` 网页烧录页（ESP Web Tools）和 `manifest.json`，支持 Chrome / Edge 一键烧录。
- 新增 v1.1.0 S3 merged 镜像与 8266 镜像、SHA-256、发布说明。
- 新增 GitHub Issue / PR 模板、`docs/OPEN_SOURCE_CHECKLIST.md`。
- 新增 hero / OG 渲染图和可复现生成脚本 `tools/make_github_assets.py`；实拍清单见 `docs/PHOTOS.md`。
- 新增 B 站实测视频链接和视频封面；主站烧录页 `https://pengxingyuan.top/flash/` 上线。
- 明确项目边界：只做通信和被动射频观察，不含 deauth / beacon flood / 钓鱼 / 抓包 / BLE 攻击。

### 新增
- 画板同步：手机网页和 S3 新增画板，线条经 ESP-NOW 互传（坐标归一化，支持清空；手机↔S3、手机↔手机）。
- 画板三原色：红/绿/蓝可选，线条颜色随包同步（网页用更具体的 CSS 选择器，颜色圆点不再被按钮样式覆盖）。
- 8266 强制门户：DNS 把所有域名解析到 192.168.4.1，未知 HTTP 请求 302 到主页，手机连上 AP 后自动弹出登录页。
- S3：主页面右下角 `COMING` 换成 `DRAW`，直接进画板；设置页也保留 `DRAW` 入口。
- S3：语音发送/接收指示，右上角显示 `TALK`+电平条（发送）或 `RX`（接收）。
- S3：状态栏电池图标左移，避免与电量百分比重叠。
- S3 找设备（FIND）：NODES 页新增 `FIND` 入口，点节点可锁定目标；FIND 页显示 dBm、5 格信号条、约 X 米，蜂鸣随距离变快；目标离线显示 `NO SIGNAL`。
- 协议新增 `MSG_FIND`（PING/PONG，TTL=0 不中继）：S3 每 250ms 发 PING，S3/8266 回 PONG，S3 用 PONG 的 RSSI 更新；旧固件退回 HELLO RSSI 兜底。
- FIND 页润色：全部改为英文 ASCII（修复中文字体缺失显示方框），很近时显示 `~0.3 m` 而不是 `0 m`；新增“越近越快/无方向”英文提示。
- 软件待机：SETTINGS 新增 `POWER → STANDBY`，关闭背光/静音，点触摸屏任意位置唤醒；无实体按键，但 ESP/WiFi 仍在运行，不是真断电。
- 自动待机与省电：60 秒无触摸/消息/语音自动进入待机；待机时 Wi-Fi 切到 `WIFI_PS_MAX_MODEM` 省电，唤醒恢复 `WIFI_PS_NONE`；FIND 页不自动待机。
- RGB 指示灯：背面 WS2812B（GPIO42，XL-5050RGBC-WS2812B）；发送红色呼吸、接收绿色呼吸、待机红/绿/蓝缓慢呼吸。
- 时钟页：`SETTINGS → CLOCK` 显示 `HH:MM:SS` + 日期；新增 NimBLE 外设 `ESPNow-Clock`（NUS 服务），手机写 `T<epoch>` 对时；内部 RTC，断电丢失需重新对时；时钟页不自动待机。
- 主界面顶部新增橙色时间行（在 `CH 6 | READY` 上方），BLE 对时后每秒更新。
- 时钟手动设置页：CLOCK → `SET`，点 YEAR/MONTH/DAY/HOUR/MINUTE，用 `-/+` 调整，SAVE 后广播；无需蓝牙即可对时，其他 S3 自动同步。
- 时间广播同步：新增 `MSG_TIME`（4 字节 epoch，TTL=3、去重/中继）；一台 S3 对时后广播，其他 S3 自动 `settimeofday`，8266 只中继；主设备每 15 秒重播，新上线节点也能同步。
- 时间查询：新增 `MSG_TIME_REQ`（TTL=3、去重/中继）；没有时间的 S3 上电立即查询、之后每 60 秒问一次，任何已有时间的 S3 都会回 TIME。
- SETTINGS 改成 2×2 网格（NODES/DRAW/CLOCK/POWER），不再六行挤在一起，顶栏可见。
- 新增侧滑返回手势：SETTINGS/NODES/FIND/CLOCK/RF SCAN 横向滑动回上一页；DRAW/键盘/主界面不启用。
- 开机动画：新增 `boot_anim.c`、`boot_logo.c/.h`；全屏 240×320 像素风画面（ESP-NOW / WALKIE / TALKIE），中间动态显示本机名称（NVS），右下角小号“彭星源”；淡入 + 缩放 + 橙色进度线，约 2.3 秒后进入主界面。
- 语音抗丢包：每包增加 pred/index ADPCM 状态，丢包只损失单帧；每帧重复发送一次，接收端按 seq 去重；100m 有丢包时不再整段机器人声。
- 熄屏收语音自动亮屏；待机时 Wi-Fi 改为 `WIFI_PS_NONE`，避免 modem sleep 丢语音。
- S3 和 8266 设置最大发射功率；8266 仍不转发语音，只中继文字/时间/画板/HELLO。
- 语音接收修复：START 包丢失时，收到第一个有效语音包自动启动解码，不再整段静音；END 包处理顺序调整。
- S3 首页：右下角 `HI` 换成 `FIND`，直接进找设备；NODES 页的 `FIND` 和节点行入口保留。
- S3 触控适配 3D 打印外壳：启用 Montserrat 18 字体（比 16 大、比 20 不挤），齿轮、返回、刷新、FIND、CLR、颜色点等加大并扩大边缘点击范围；NODES 标题左移避免和 FIND 重叠。

### 修复
- 聊天气泡宽度固定为 130px（LVGL 容器的默认宽度），导致短消息后面空一大截、长消息在气泡右边缘被截断。现在气泡按文字自适应宽度，过长自动换行（`app_ui.c` 的 `ui_app_add_message`）。

## v1.0.0 (2026-11-26)

首个发布版本。

### 功能
- ESP32-S3 对讲机固件（LVGL 240×320，纯黑 + 荧光绿）
  - 文字聊天气泡、发送者名字、节点列表
  - 多跳 Mesh 中继（TTL + 去重 + 限速 + 抖动），支持 HELLO / TEXT
  - PTT 语音（IMA ADPCM，单跳）
  - 节点改名（NVS 持久化）
  - 设置页：音量 / 亮度调节，音量调节带提示音
  - 大号方键键盘 + 横屏 QWERTY 输入（运行时旋转）
  - 电池电量、背光 PWM
- ESP8266 网页聊天节点（Wemos D1 mini）
  - SoftAP `ESP-NOW-CHAT`，网页收发文字
  - 节点改名（EEPROM 持久化）、发送者名字显示
  - 与 ESP32-S3 使用同一套帧协议，支持多跳中继
- 文档：协议、Mesh、硬件说明；零基础用户手册（操作/原理/排障/AI 提示词，含 HTML 版）
- 工具：串口抓取、构建/烧录脚本
