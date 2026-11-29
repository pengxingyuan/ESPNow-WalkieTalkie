# 贡献指南 / Contributing

感谢你愿意一起把这个对讲机做得更好。这个项目优先接受**通信、稳定性、可用性、文档和硬件可复现性**相关的贡献。

Thanks for helping. This project prioritises **communication, reliability, usability, documentation and reproducible hardware**.

## 先开 Issue，再写代码

- Bug：附固件版本、板子型号、串口日志、复现步骤；能拍视频更好。
- 功能：写清“谁在什么场景下需要它”，不要只写“加一个 XX”。
- 硬件改动：先贴引脚/原理图/照片，确认不会和现有 I2S、I2C、SPI 冲突。
- 安全相关：只接受**被动检测/告警**，不接受攻击帧发送、钓鱼门户、握手抓包、干扰功能。

## Pull Request

1. 从 `main` 开分支，名字用 `feat/xxx`、`fix/xxx`、`docs/xxx`。
2. 一次 PR 只做一件事；不要顺手格式化整个仓库。
3. 代码风格：C 代码 4 空格、LF、UTF-8；函数/变量用 `snake_case`；新增文件加简短文件头注释。
4. 改协议必须同时改 `docs/PROTOCOL.md`，并说明兼容性。
5. 改 UI 请附 240×320 截图或手机拍的屏幕照片。
6. 改硬件请附引脚表和实物照片。
7. 提交前跑：

```bash
cd firmware/esp32s3
idf.py build
```

8266：

```bash
arduino-cli compile --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
```

8. 在 PR 描述里写：改了什么、为什么、怎么验证、有没有破坏兼容。

## 文档和翻译

- 中文文档在 `docs/`，英文入口是 `README_EN.md`。
- 术语统一：`node`（节点）、`mesh`（Mesh）、`PTT`、`ADPCM`、`NVS`。
- 不要机翻整段；宁可短，也要准确。
- 用户手册里的截图请用真实固件画面，不要用旧版 UI。

## 照片 / 视频

按 [docs/PHOTOS.md](docs/PHOTOS.md) 的文件名和构图来。提交前检查：

- 没有 Wi-Fi 密码、门牌号、车牌、真名、聊天隐私；
- 出镜者同意公开；
- 图片压缩到 500 KB 以内（hero 可以 1 MB）。

## 提交信息

```
feat: add voice relay on third S3
fix: keep ADPCM state after packet loss
docs: add English flashing guide
hardware: add v2 pin map
```

不要用“update”“fix bug”“111”这种无法检索的信息。

## 安全边界

以下 PR 会被直接关闭：

- deauth / disassoc 发送
- beacon flood / evil twin / 钓鱼门户
- WPA 握手抓包 / PMKID / PCAP 导出
- BLE 攻击 / Sub-GHz 干扰 / Wi-Fi 压制
- 任何“一键攻击/破解”流程

如果你不确定某个功能是否越界，先开 Issue 问，不要直接写代码。

## 许可证

提交即表示你同意以 **MIT License** 授权你的贡献。不要提交来源不明、GPL/AGPL 不兼容的代码或图片。
