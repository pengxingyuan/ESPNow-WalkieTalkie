# ESP8266 网页聊天节点

Wemos D1 mini + `web_chat.ino`，作为 ESP-NOW 网络中的平级节点：

- SoftAP：`ESP-NOW-CHAT` / `12345678`，AP 地址 `192.168.4.1`
- 网页收发文字，显示发送者名字，可在页面 `SET NAME` 修改节点名（存 EEPROM）
- 每 3 秒广播 HELLO；与 ESP32-S3 使用相同的 21 字节帧 + CRC16 协议
- 支持 HELLO / TEXT 的多跳中继（与 ESP32 同参数：TTL=3、去重 30s、限速 20 帧/秒）
- **画板同步**：网页新增画板（红/绿/蓝三原色），手机画的线条经 ESP-NOW 同步到其他手机和
  S3 的 `DRAW` 页；S3 画的也会出现在网页上（坐标归一化 0~255，支持清空）。8266 不再参与语音。
- **强制门户**：`DNSServer` 把所有域名解析到 192.168.4.1，未知 HTTP 请求 302 到主页，
  手机连上 AP 后会自动弹出登录页。
- **找设备**：S3 发 `FIND` PING 时，8266 立即回 PONG（不中继/不打日志），
  S3 用 PONG 的 RSSI 做信号强度找设备；8266 自己不测 RSSI。
- 网页 HTML/JS 放在 `page.h`（避免 Arduino 的自动原型生成把 JavaScript 当 C++ 解析）。

## 编译 / 烧录

```bash
arduino-cli compile --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
arduino-cli upload -p COM14 --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
```

或使用 `tools/flash_esp8266.bat COM14`。

要求：ESP8266 Arduino core 3.1.1（无外部库依赖）。
