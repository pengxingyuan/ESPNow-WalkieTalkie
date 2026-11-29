# 通信协议

ESP32-S3 与 ESP8266 使用完全相同的 ESP-NOW 帧格式，Wi-Fi 信道固定 **6**，全部为广播
（`FF:FF:FF:FF:FF:FF`），不加密。

## 帧格式

```
offset  size  field
0       2     magic = 0xE5A5 (little-endian)
2       1     ver = 1
3       1     type (1=HELLO, 2=TEXT, 3=PTT, 4=VOICE, 5=DRAW, 6=FIND, 7=TIME, 8=TIME_REQ)
4       1     flags
5       2     seq (little-endian, 每帧递增)
7       6     src MAC
13      6     dst MAC (广播)
19      2     payload len (little-endian)
21      N     payload
21+N    2     CRC16-CCITT (poly 0x1021, init 0xFFFF, little-endian)
```

单帧 payload 最大 200 字节。

## flags 位定义

| 位 | 含义 |
|---|---|
| bit0 | VOICE start（仅 type=4） |
| bit1 | VOICE end（仅 type=4） |
| bit2-5 | TTL：剩余可中继跳数（0~15） |
| bit6-7 | 保留，发送置 0，接收忽略 |

- HELLO / TEXT 发送时 `TTL = 3`
- VOICE / PTT 发送时 `TTL = 0`（不参与中继）
- 中继转发时只把 TTL 减 1，并重算 CRC；`src` 保持原发送者，`seq` 不变

## 消息类型

### 1. HELLO
- payload：节点名（UTF-8 + NUL），如 `NODE-2EC0` / `8266-1`
- 每 **3 秒**广播一次
- 收到后更新节点表（MAC、名字、RSSI）；**10 秒**无 HELLO 视为离线
- 改名后立即发一次 HELLO

### 2. TEXT
- payload：UTF-8 文本 + NUL（≤200B）
- 收到后显示：接收方按 `src MAC` 查节点名，气泡显示 `名字: 内容`
- 参与多跳中继（见 MESH.md）

### 3. PTT
- payload：简短事件文本（调试用），不参与中继

### 4. VOICE
- payload：`seq(2 LE) + flags(1) + pred(2 LE) + index(1) + ADPCM 数据`
- flags bit0=START、bit1=END
- `pred/index` 是这一帧编码前的 IMA ADPCM 状态，接收端每包重新同步；丢一包只损失 20ms
- IMA ADPCM 4-bit、单声道、16kHz、每帧 320 samples（20ms）→ 160B；加 6B 头共 166B
- 每个语音帧发送两次（同一 seq），接收端按 seq 去重，用来抗 100m 随机丢包
- 仅 ESP32-S3 之间使用；ESP8266 无音频硬件，忽略该类型
- 当前 **不中继**（单跳）

### 5. DRAW
- payload：`flags(1) + color(1) + count(1) + count*(x,y)`
- color：1=红、2=绿、3=蓝；x/y 归一化到 0~255
- flags bit0=笔画开始、bit1=结束、bit2=清空
- 不参与去重（重复画同一像素无影响），会中继

### 6. FIND
- payload：`subtype(1)`：`0x01`=PING、`0x02`=PONG
- S3 的 FIND 页每 250ms 广播 PING；收到 PING 的所有节点立即广播 PONG
- TTL=0，**不中继、不去重、不打日志**；S3 用 PONG 的 RSSI 显示信号强度
- 旧固件忽略 type=6；新 S3 对旧节点退回用 HELLO 的 RSSI（3 秒一次）

### 7. TIME
- payload：`epoch(4 bytes, little-endian)`，Unix 秒
- 一台 S3 通过 BLE 或手动 SET 对时后广播；其他 S3 收到后 `settimeofday`
- 8266 只中继；TTL=3，参与去重/中继；主设备每 15 秒重播一次，新上线节点也能很快收到
- 不包含时区；固件统一按 CST-8 显示

### 8. TIME_REQ
- payload：空
- S3 开机时如果还没有有效时间：立即发一次，之后每 60 秒发一次
- 任何已经有有效时间的 S3 收到后回一个 `TIME`；8266 中继请求
- TTL=3，参与去重/中继

## 去重

- 去重键：`(src MAC, seq)`
- 窗口 **30 秒**，容量 32 项（环形覆盖）
- 命中后丢弃：不显示、不转发
- VOICE / DRAW / FIND 不参与去重；TIME 参与去重

## 中继

- 只中继 HELLO / TEXT / DRAW / TIME / TIME_REQ
- FIND / VOICE 不中继
- 收到 TTL>0 的帧 → 限速 20 帧/秒、随机 5~25ms 抖动后广播 TTL-1
- 细节见 [MESH.md](MESH.md)

## 节点名

- ESP32-S3：`NODE-xxxx`（MAC 后 2 字节），存 NVS，可在 NODES 页编辑
- ESP8266：`WEB-xxxx`（chip id），存 EEPROM，可在网页 `SET NAME` 编辑
- 最长 23 字符

## 兼容性

- 旧固件（flags=0、无 TTL）仍能接收并显示中继帧（忽略高位），但自身不转发、不去重
- 建议所有节点使用 v1.0.0 及以上固件
