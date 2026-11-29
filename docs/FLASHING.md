# 烧录 / Flashing

> 版本 / Version: **v1.1.0**
>
> 适用 / Compatible: ESP32-S3 16MB Flash（ES3C28P / ES3N28P）· ESP8266 Wemos D1 mini（可选）

## 1. 网页一键烧录（推荐）

### 中文

1. 用 **Chrome 或 Edge 桌面版** 打开烧录页。
2. 用 **USB 数据线** 连接 ESP32-S3。
3. 点 **连接设备并烧录**，在串口列表里选择新出现的端口。
4. 等待进度到 100%，板子自动重启，出现像素风开机画面。

烧录页位置：

- 主站（推荐）：**<https://pengxingyuan.top/flash/>**
- GitHub Pages 备份：**<https://pengxingyuan.github.io/ESPNow-WalkieTalkie/flash/>**
- 仓库内：`docs/flash/index.html`
- 主站部署目录：网站根目录的 `/flash/`
- 3D 外壳：`hardware/case/`（STEP / F3D / 尺寸图）

> Web Serial 需要 **HTTPS**（或 `localhost`）。直接双击 `index.html` 用 `file://` 打开，浏览器通常不会给串口权限。

### English

1. Open the flasher page in **desktop Chrome or Edge**.
2. Connect the ESP32-S3 with a **USB data cable**.
3. Click **Connect & install** and pick the newly listed serial port.
4. Wait for 100%; the board reboots into the pixel-art boot screen.

The page lives at `docs/flash/index.html`. Once deployed, use `https://<your-domain>/flash/`.
Web Serial requires **HTTPS** (or `localhost`). Opening the file with `file://` usually blocks serial access.

## 2. 命令行烧录

### 2.1 ESP32-S3（完整镜像）

```bash
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.1.0-merged.bin
```

镜像已包含：

| Offset | 内容 |
|---|---|
| `0x0` | bootloader |
| `0x8000` | partition table |
| `0x10000` | application |

### 2.2 ESP8266（可选网页节点）

```bash
esptool.py --chip esp8266 --port COMx --baud 460800 \
  write_flash 0x0 esp8266-web_chat-v1.1.0.bin
```

8266 只负责网页聊天、画板、时间中继，**不参与语音**。

## 3. 从源码构建

### ESP32-S3

要求 ESP-IDF **5.5.x**（5.5.4 验证）、Python 3.11、纯 ASCII 路径。

```bash
cd firmware/esp32s3
idf.py build
idf.py -p COMx flash
```

生成单文件镜像：

```bash
esptool.py --chip esp32s3 merge_bin \
  -o walkie-talkie-esp32s3-v1.1.0-merged.bin \
  --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 build/bootloader/bootloader.bin \
  0x8000 build/partition_table/partition-table.bin \
  0x10000 build/2.8inch_ESP32-S3_LVGL.bin
```

### ESP8266

要求 arduino-cli + ESP8266 core 3.1.1。

```bash
arduino-cli compile --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
arduino-cli upload -p COMx --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
```

Windows 也可以直接运行 `tools/flash_esp8266.bat COMx`。

## 4. 校验值

| SHA-256 | 文件 |
|---|---|
| `F905136652F4F03E2D39BD63325BC9EC77CB43081E4E8984E4D94AFFE803B7D6` | `walkie-talkie-esp32s3-v1.1.0-merged.bin` |
| `03ED7762C94F0FDD69F190B1FF56DC1FB376B060142FA0ACF2CE425D2B048009` | `esp8266-web_chat-v1.1.0.bin` |

Windows 校验：

```powershell
Get-FileHash .\walkie-talkie-esp32s3-v1.1.0-merged.bin -Algorithm SHA256
```

## 5. 烧录后

1. S3 自动进入主界面；顶部应出现橙色时间行。
2. 8266 串口会打印 `AP: ESP-NOW-CHAT  IP: 192.168.4.1`。
3. 手机连 `ESP-NOW-CHAT` / `12345678`，打开 `http://192.168.4.1`。
4. 两台 S3 同一信道 6，按住 `HOLD TALK` 即可语音。

## 6. 常见问题

| 现象 | 处理 |
|---|---|
| 浏览器没有串口 | 换数据线 / USB 口；装 CH340 或 CP210x 驱动；按住 BOOT 再点 RESET |
| 卡在 Connecting | 关闭 Arduino IDE、串口助手、PlatformIO；降低波特率到 115200 |
| 烧完黑屏/重启 | 确认是 16MB Flash 的 ESP32-S3；重新烧 merged 镜像并勾选 Erase |
| 8266 不出现 AP | 确认 4MB D1 mini；重新烧 0x0；看串口日志 |
| 手机连上不弹网页 | 手动打开 `http://192.168.4.1`；关闭移动数据再试 |

## 7. 部署烧录页到你自己的主站

把整个 `docs/flash/` 目录上传到网站根目录的 `/flash/`，保持相对结构：

```
/flash/
  index.html
  manifest.json
  assets/
  firmware/
    walkie-talkie-esp32s3-v1.1.0-merged.bin
    esp8266-web_chat-v1.1.0.bin
  hardware/
    walkie-talkie-case.step
    walkie-talkie-case.f3d
    board-dimensions.png
```

要求：

- 必须能通过 **HTTPS** 访问；
- `manifest.json` 和 bin 必须是同域相对路径；
- 不要给 bin 加 `Content-Disposition: attachment`；
- 如果主站是 WordPress，建议用 FTP/文件管理器上传到 `public_html/flash/`，不要再套一层目录。

部署后打开 `https://<你的主站>/flash/`，确认页面能显示、下载链接可用，再测试烧录。
