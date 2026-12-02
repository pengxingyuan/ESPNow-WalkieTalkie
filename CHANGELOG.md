# 更新日志

## v1.4.0 (2026-12-02) — CAIBUDIAN 远程台

手台多了一个 **CAIBUDIAN** 模式：用 BLE 连上电脑里的本地大模型（悬浮球），
按住 PTT 说话，电脑转写、模型回答，语音和文字再回到手台屏幕。

### 新增

- **CAIBUDIAN 远程台**：启动器新增卡片；BLE 设备名 `CAIBUDIAN-AI`；
  进入前整块释放 Wi-Fi 驱动，把内部 RAM 让给 BLE。
- **Siri 风格界面**：240×320 状态球（待机 / 聆听 / 思考 / 播放），
  内置中文字库 `font_zh_16`，全中文界面。
- **四个按钮**：`BIG/SMALL` 切人格（人格字节随 BLE 帧同步给电脑）、
  `STAT` 查电脑状态、`CALL` 召唤电脑上的狗、`PAUSE` 暂停模型。
- **返回键**：左上角 `<` 回启动器，不拔电就能在远程台和对讲机之间切换。
- **语音/文字回传**：上行 ADPCM 走 BLE，下行文字/状态显示在屏幕上；
  电脑端 TTS 负责说话。

### 修复

- **切回对讲机后别的手台收不到**：离开 CAIBUDIAN 时原来没有调用
  `assist_exit()` / `ble_link_stop()`，语音通道还停在 BLE，ESP-NOW 也没重建。
  现在先切回 ESP-NOW、再释放 BLE，回到 WALKIE 正常重建链路。
- **人格切换真正生效**：`SMALL/BIG` 现在把人格字节一起发，电脑端不用再猜。
- 启动器卡片、返回键、状态球文字补齐。

### 烧录

完整镜像写入 `0x0`，会清空 NVS（节点名、时间、门户 SSID）。

## v1.3.1 (2026-12-02) — 蓝牙鼠标

用触摸屏当触控板，替代原来那个几乎没有效果的 BLE JAM。

### 新增：BLE MOUSE
- 菜单里 `BLE JAM` 换成 `BLE MOUSE`。jam 的页面和 `div_ble_jam_*` 实现保留，只是没有入口了。
- **横屏触摸板**：拖动发相对位移（×2 灵敏度），轻点（累计位移 ≤ 3px）发左键单击。
- 右侧按键：`LEFT` / `RIGHT` / `▲` / `▼`（滚轮）。
- 顶栏和键盘页一致：`DISC` = 断链 + **停广播** + 收起；`X` = 只收起，连接保持。
- 连上后自动弹一次触摸板；用户关掉后不再打扰，直到下次重连。
- 报告格式：3 个按键位 + 5 位填充，然后 X / Y / 滚轮三个相对 int8。

### 键盘与鼠标互斥
- 两者**共用同一套 HID 服务结构**，只有 Report Map 的内容不同，所以不需要两套服务定义。
- profile 必须在 NimBLE host sync **之前**定死（GATT 表在 sync 时锁定），因此跨
  `BLE DUCKY` / `BLE MOUSE` 两个页面时会把蓝牙栈拆掉重建（约 0.5 秒，主机侧会看到断开重连）。
  **页面内部操作不重启。**
- 设备名分开：键盘 `BT Keyboard`（外观 0x03C1）、鼠标 `BT Mouse`（外观 0x03C2）。
  名字必须区分，主机按名字缓存 HID 描述符。

### PORTAL 界面
- 捕获列表**去掉序号**，改成一行一个颜色的实色条（红 / 橙 / 琥珀 / 青 / 蓝），空行透明。
- 启用 Montserrat 14px 字体，捕获列表改用它，行宽 200 → 206。
- 不再把账号 / 密码预先截到 15 字符 —— 完整字符串交给行宽去省略，能显示多少显示多少。

### 其他
- 删除菜单下架后不再被引用的 `card_ble_jam_cb`，`toolbox.c` 恢复零警告。

## v1.3.0 (2026-12-02) — 界面重做 + 被动工具修正

这一版没有加新工具，只做两件事：**把界面重做成参考设计**，**修掉被动工具里"看起来能用、实际不工作"的问题**。

### 界面重做
- 工具箱菜单改为**整块实色横条 + 白色粗字**（原来是深灰卡片 + 彩色文字，和参考设计相反）。
  白字在黄、柠这类亮色上对比度不够，用两层错开的 label 模拟文字阴影（LVGL 8 没有文字阴影属性）。
- 被动页用**低饱和冷色**（灰蓝 / 墨绿 / 靛 / 紫），主动页用**高饱和暖色**（绯红 / 橙 / 琥珀 / 柠），
  BLE 主动功能用黄 / 青绿，与 Wi-Fi 主动功能区分。
- 标签页改成胶囊：选中 = 深色染底 + 2px 亮边 + 亮字，未选中 = 近黑底 + 灰边 + 灰字。
- 翻页条改成洋红胶囊（`NEXT` / `FIRST`）。
- 实色行按下时压暗一档（`lv_color_darken`），不换色，保持色彩体系。
- 顺序对齐参考设计：`CLONE / CSA / BEACON / PROBE / HIDDEN / KARMA` 一页，
  `PORTAL / BLE JAM / BLE SPOOF / BLE DUCKY / BACK` 一页。
- 删掉旧卡片布局残留的两个死函数（`tb_menu_row`、`tb_card`），编译零警告。

### 说明文字重写
- **去掉所有说明方框**：底部说明原来是「分隔线 + 灰字」，看着像卡片，现在直接铺在背景上。
- **去掉 5 个页面中间的说明框**：WPA CAP / BLE JAM / BLE SPOOF / BLE DUCKY 的框整块删除；
  BEACON/PROBE 的实时读数保留，只是不再套框。
- 每页说明拆成两段：**上半是大白话**（这东西干什么、怎么用、可能出什么问题），
  **下半是标着 `TECHNICAL` 的原版技术说明**。用 `LV_SIZE_CONTENT` 的 flex 容器排版，
  白话写多长都不会压到技术说明。
- 删掉协议黑话：`BSSID`/`SSID`→「network's ID/name」，`EAPOL`/`PMKID`→「the moment a phone joins」，
  `radiotap`/`RSSI`→「a file you can open on a PC」。
- 修正 SKIMMER 的定位错误：README 和固件帮助原来都写成「找隐藏摄像头」，
  实际代码找的是**银行卡侧录器**（BLE 串口模块）。

### 被动工具修正（20 项）
- **WPA CAP 完全无效**：`div_crack_start()` 只设了标志位，既不初始化 Wi-Fi、也不开混杂模式，
  按下 START 一个包都收不到。现在会真正开启监听并锁定信道。
- **CLIENTS 漏掉大部分数据帧**：原来要求 `addr3 == BSSID`，但 802.11 里 addr3 是远端地址，
  不是 AP 的 MAC。改为按 `addr1/addr2` 判断，ToDS 和 FromDS 两个方向都能覆盖。
- **CLIENTS 跨页依赖**：原来必须先去 CLONE 页选 AP。现在本页自带 `SCAN`。
- **CLIENTS 卡界面**：`vTaskDelay(3s)` 直接跑在 LVGL 任务里，3 秒内屏幕点不动。改到独立任务。
- **CLIENTS 列表**：按信号排序取最近 6 台（原来按发现顺序），随机 MAC 加 `*` 标记。
- **MONITOR pcap 时间戳全为 0**：导出后在 Wireshark 里所有帧都是 1970-01-01。
  现在按帧记录 `esp_timer_get_time()`，以最早帧为基准换算。
- **MONITOR 丢信道和信号**：链路类型是裸 802.11（DLT 105），跳频采集根本分不清帧来自哪个信道。
  改为 radiotap（DLT 127），每帧带 channel + RSSI。
- **MONITOR 把 FCS 当数据**：`sig_len` 含末尾 4 字节校验，原样写入会让 Wireshark 报 malformed。
- **MONITOR 计数误导**：`cap:` 显示总收到数，但环形缓冲只有 192 帧。改显示 `min(total,192)/192`。
- **MONITOR 状态残留**：离开页面不调 `div_mon_stop()`，`mon_run` 一直是 true。
- **BLE SCAN 列表凝固**：`div_ble_scan_results()` 永远从 `dev[0]` 拷，扫描几秒后前 6 个位置被占满，
  之后更强、更近的设备永远不显示。改为按 RSSI 排序后取前 N。
- **BLE SCAN 名字缺失**：被动扫描收不到 scan response，名字只在里面的设备全显示成 MAC。
  新增 `ACTIVE` 模式主动询问。
- **BLE SCAN 陈旧条目**：新增 `last_ms` 字段和 `dev_sweep()`，30 秒没再出现自动剔除。
- **BLE SCAN 容量**：`MAX_DEV` 24 → 64，表满时先清扫再丢弃。
- **SKIMMER 名单混入经典蓝牙**：`HC-05`/`HC-06` 和 `98:D3` OUI 是 BR/EDR 设备，
  BLE 扫描永远看不到，属于死条目。已移除，只保留真正的 BLE 模块。
- **HELP 文案**：BLE SCAN 补 `ACTIVE` 说明，WPA CAP 写明「不破解、要拿到 PC 上跑 hashcat」。

### BLE 键盘（DUCKY）
- **报告引用描述符读不出来**：`ble_gatt_access_ctxt` 里 `chr` 和 `dsc` 是 union 的同一块内存，
  读描述符时 `ctxt->chr` 指向的是描述符定义、uuid 非 NULL，
  原来「uuid == NULL 才是描述符」的判断永远不成立，导致 Windows 拿不到 (report id, 类型)，
  HID 描述符解析失败，报「此设备的驱动程序有问题」并在使用瞬间断开。改为按 `ctxt->op` 判断。
- **HID 服务注册时机**：原来等按下 START 才 `ble_gatts_add_svcs()`，那时 host 早已 sync，
  GATT 表锁定，服务根本进不去，`ble_gatts_find_chr()` 必然失败（「输入报告句柄找不到」）。
  改为在 `ble_time_start()` 里、`nimble_port_freertos_init()` 之前注册。
- **Windows 拒绝非绑定 HID**：`sm_bonding` 原来是 0，配对完成但拿不到 LTK/IRK，
  Windows 等几秒后主动断开并标记驱动异常。改为开启绑定 + LTK/IRK 交换 + LE Secure Connections，
  并打开 `CONFIG_BT_NIMBLE_NVS_PERSIST` 让密钥重启后仍然有效。
- **绑定状态不一致会死循环**：两端残留密钥对不上时，Windows 会不停「连接→加密失败→重连」。
  现在加密失败会自动删除该对端的旧密钥，下次走全新配对；已加密的重连不再重复发起配对；
  打开 `CONFIG_BT_NIMBLE_HANDLE_REPEAT_PAIRING_DELETION` 让重复配对自动顶掉旧绑定。
- **HID 报告描述符与特征不一致**：描述符里声明了 LED 输出报告，但没提供对应的 Output Report 特征，
  Windows 按描述符找不到特征就判驱动异常。已从描述符移除 LED 段（代价只是 Caps Lock 灯不亮）。
- **按下/释放之间没有间隔**：两条通知背靠背发（几十微秒），macOS 键盘状态机偶尔会漏字。中间加 3ms。
- **键盘界面**：不再自己搭一套，直接复用主界面的横屏键盘（`ui_app_open_hid_keys()`），
  外观、触摸校准、横屏切换和发消息时完全一致。
- **键盘入口**：新增 `KEYBOARD` 按钮，任何时候都能打开键盘屏（没连上也能先打开）；
  配对成功后自动弹出；断开时连续 3 次确认才收起，避免信号抖动导致横竖屏来回抽搐。
- **键盘上的 Ctrl**：左下角的「收起键盘」符号换成 `Ctrl`，一次性修饰（点一下预备，下一键带上
  Ctrl，然后自动解除），输入框边框变橙红表示已预备。
- **键盘上的断开**：`X` 左侧新增 `DISC` 按钮，断链 + 停止广播 + 回竖屏，避免 Windows 立刻自动重连。
- **新增 `FORGET`**：清空绑定密钥，处理「卡在正在连接」的情况，不影响 Wi-Fi 和门户设置。

### 蓝牙对时
- **`ESPNow-Clock` 从来没广播出去过**：`ble_gap_adv_set_fields()` 在本版 NimBLE 里有条 `ENOTSUP` 分支，
  失败时只打了个 `W` 级日志就 return，所以时间服务的广播一直是空的。
  改为手写 AD 结构 + `ble_gap_adv_set_data()`，与 HID 走同一条可靠路径。

### 文档 / 资源
- **新增 v1.3 功能介绍视频**：<https://www.bilibili.com/video/BV1f91rzjELf/>，
  README 顶部换成新视频，旧视频收进「往期视频」折叠区。
- README 顶部新增 **「v1.3 更新了什么」** 摘要表，把这一版的变化放在第一屏。
- README 增加三张**工具箱菜单实物照**（PASSIVE 1/1、ACTIVE 1/2、ACTIVE 2/2），
  压缩为 JPEG（单张约 100 KB）。
- README 工具箱章节重写：说明新配色含义、白话 + 技术双层说明、15 个工具的实测状态。
- 明确写出 WPA CAP **只取样不破解**，BLE JAM 在本硬件上受限于约 2.6% 占空比。
- **网页烧录页更新到 v1.3.0**：`docs/flash/` 换成新镜像（1,794,976 B），
  `manifest.json`、版本号、下载链接、SHA-256 同步更新。
- 新增 `release/v1.3.0/`（merged 镜像 + 8266 镜像 + `SHA256SUMS.txt` + 发布说明）。
- 新增 `docs/技术手册.md`：双系统架构、射频互斥设计、15 个功能详解、逐项测试清单。
- 修掉一个会导致克隆后**编译失败**的问题：`firmware/esp32s3/main/portal_index.html`
  一直被 `CMakeLists.txt` 的 `EMBED_FILES` 引用，但从未提交进版本库。

## v1.2.0 (2026-11-30) — 双系统与 RF 工具箱

### 双系统
- 开机动画后进入模式选择：`WALKIE`（对讲机）或 `RF TOOLKIT`（射频工具箱），10 秒不选自动进对讲机；
  进对讲机后仍可从 `设置 → TOOLS` 回到工具箱。
- 新增 `app_mode` 状态机与射频独占仲裁：切换模式时依次停语音、停注入、关监听、断 ESP-NOW。

### RF 工具箱（15 个工具）
- 菜单分 **PASSIVE（青色）/ ACTIVE（红色 Wi-Fi、橙色 BLE）** 两大模块，每页 6~7 项，
  每个工具页可下滑查看原理说明，设备内另置 `HELP` 速查页。
- 被动：MONITOR（PCAP 导出）、CLIENTS、BLE SCAN、SKIMMER、WPA CAP（hashcat 22000）。
- 主动：CLONE（BSSID 克隆）、BEACON、PROBE、HIDDEN、KARMA/MANA、PORTAL、CSA、
  BLE JAM、BLE SPOOF、BLE DUCKY。

### 内存与性能
- LVGL 对象池迁入 PSRAM（自定义分配器），内部 RAM 从 92 KB 提升到 157 KB。
- Wi-Fi 缓冲按 ESP-NOW 实际需要收紧（76 → 59 KB）。
- Wi-Fi 与 BLE 按页面互斥：进 BLE 页先释放 Wi-Fi 驱动，回菜单重建（约 0.3 秒）。
- 注入任务钉到核心 1、优先级 8；pps 上限 200 → 2000，最小间隔 5 ms → 1 ms，
  信道跳频 200 ms → 100 ms；CLONE/BEACON/PROBE 速率提升到 800 pps。

### 修复
- **语音发不出去**：改为音频优先初始化，`audio_init()` 失败会重试并打印错误，不再静默跳过 `voice_init()`。
- **BLE 二次进入必崩**（`vQueueDelete` LoadProhibited）：`ble_time_stop()` 移除
  `esp_bt_mem_release(ESP_BT_MODE_BLE)`——它会永久释放蓝牙静态内存池，导致再次初始化时清理野指针。
- **SAVE PCAP 卡约 30 秒**：首次挂载 SPIFFS 会整片格式化，改为后台挂载 + 单次打开批量写。
- **PORTAL 不自动弹窗**：为系统连通性探测端点返回 302 重定向。
- **CSA/CLONE 打不到目标**：锁定信道时只改变量未切换射频；`fixed_ch` 不复位导致后续攻击沿用旧信道。
- **netif 泄漏**：`esp_netif_create_default_wifi_ap()` 每次 init 都新建，加静态标志位。
- **PROBE 全部失败**：探测请求是客户端身份帧，必须走 `WIFI_IF_STA`（改后 46/46 成功）。
- **工具箱重启**：菜单对象撑爆 LVGL 池，改为分页 + 单标签行。
- **UI 溢出**：实测面板可用高度约 300 px（非 320），页脚与翻页条按 300 重排；
  `▼` 字形缺失改为 `LV_SYMBOL_DOWN`；启动器副标题由截断改为换行。
- **中文 SSID 显示为方块**：LVGL 无中文字形，属已知限制。

### 文档 / 网站
- 新增主介绍视频：<https://www.bilibili.com/video/BV1sH19zoEpb/>（原 v1.1 实测视频保留为早期记录）。
- 新增实物照片与概念图，README 中明确区分「真实照片 / AI 概念图」。
- 新增 `docs/工具箱手册.md`：15 个工具的原理、操作与实测结论。
- 项目边界说明更新：工具箱为主动功能，仅限授权测试；deauth 因驱动白名单不可用，改用 BSSID 克隆。
- 烧录页改成主站浅色风格，压缩为烧录、固件下载、3D 外壳、排错四块。
- 新增 3D 打印外壳源文件 `hardware/case/`：STEP、Fusion 360 F3D、分件渲染、板子尺寸图。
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
