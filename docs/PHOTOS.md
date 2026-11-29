# 实物照片 / 视频拍摄清单

> 目标：让仓库首页、烧录页和发布贴看起来像“能买到的产品”，而不是只有代码。
> 目前仓库里的 `docs/images/hero.png`、`docs/images/ui-main.png` 是**渲染图/界面示意**，不是实拍。
> 已经有一条 B 站实测视频：<https://www.bilibili.com/video/BV1da1LzvEGJ/>（21 分钟），
> 可以先当作 demo；下面这些照片和 30~60 秒预告片仍然需要补拍。

## 1. 必拍：6 张主图

| 文件名 | 放哪里 | 构图 | 尺寸建议 |
|---|---|---|---|
| `docs/images/hero-photo.jpg` | README 顶部、烧录页 hero | 设备 3/4 角度立在深色桌面，屏幕亮着开机 logo 或主界面；背景有键盘/电池/天线，留出左侧文字空间 | 3200×1800（16:9） |
| `docs/images/device-front.jpg` | README 功能段 | 正对镜头，屏幕显示主界面（有聊天气泡），能看清边框、扬声器开孔、触摸区 | 2400×1800（4:3） |
| `docs/images/device-back.jpg` | README 硬件段 | 背面 45°，展示 RGB 灯、电池仓/外壳、挂绳孔；灯要是亮着的 | 2400×1800（4:3） |
| `docs/images/device-hand.jpg` | README 使用段 | 手持设备，拇指按在 `HOLD TALK` 上；背景虚化，能看出 2.8" 屏幕实际大小 | 2400×1800（4:3） |
| `docs/images/field-test.jpg` | README / 发布贴 | 操场或空地，两台设备 + 8266 节点，人物在远处；不要拍到车牌/门牌 | 3200×1800（16:9） |
| `docs/images/web-chat.jpg` | README 网页段 | 手机屏幕显示 `ESP-NOW-CHAT` 页面，旁边是 8266 和 S3；手机画面要清晰 | 2400×1800（4:3） |

## 2. 屏幕特写：6 张

统一 1:1 或 3:4，尽量让屏幕占画面 70% 以上，避免摩尔纹：

| 文件名 | 画面 |
|---|---|
| `docs/images/screen-boot.jpg` | 开机像素 logo + 节点名 + 橙色进度线 |
| `docs/images/screen-chat.jpg` | 主界面，有 3~4 条中/英文气泡，顶部时间/电量清楚 |
| `docs/images/screen-nodes.jpg` | NODES 页，至少 3 个在线节点 |
| `docs/images/screen-find.jpg` | FIND 页，信号条 + `~X m` + 目标名 |
| `docs/images/screen-rf.jpg` | RF SCAN 页，信道柱状图 + AP 列表 + `PASSIVE / OK` |
| `docs/images/screen-clock.jpg` | CLOCK 页，时间、日期、`SYNCED` |

拍摄技巧：

- 手机/相机固定，关掉 HDR 和闪光灯；屏幕亮度 70% 左右。
- 镜头稍微偏 5~10°，不要正对，能减少摩尔纹。
- 室内用窗边自然光 + 一张白纸补光；不要用彩色台灯。
- 背景用深色鼠标垫/黑卡纸，和 UI 的黑绿风格一致。
- 对焦在屏幕文字上，不要对焦在边框。

## 3. 视频 / GIF

| 文件名 | 内容 | 时长 |
|---|---|---|
| `docs/video/demo.mp4` | 开机 → 两块 S3 发现 → 文字 → PTT 语音 → 手机网页 → FIND | 30~60 s |
| `docs/video/boot.gif` | 只拍开机动画，循环播放 | 5~8 s |
| `docs/video/web-chat.mp4` | 手机连 AP、自动弹网页、发消息、画板 | 15~25 s |

视频要求：

- 1080p / 30fps 以上，横屏 16:9；不要手持晃动，最好用三脚架。
- 录到真实声音：PTT 发送端和接收端各一段，能听出底噪和清晰度。
- 不要加速到看不清；关键动作可以慢放。
- 发布前把视频里的 Wi-Fi 列表、通知、聊天对象名字处理掉。

## 4. 发布到 README 时怎么换

1. 把 `docs/images/hero.png` 换成 `docs/images/hero-photo.jpg`：
   - `README.md` 和 `README_EN.md` 顶部图片路径改成 `docs/images/hero-photo.jpg`。
   - `docs/flash/assets/hero.png` 换成压缩后的 `hero-photo.jpg`（建议宽度 1280，文件 < 300 KB）。
2. 在“功能”表格下面加一行：

```markdown
![Device](docs/images/device-front.jpg)
```

3. 在“硬件”段加：

```markdown
![Back](docs/images/device-back.jpg)
```

4. 在“怎么用”段加：

```markdown
![Holding](docs/images/device-hand.jpg)
```

5. 发布贴/社交媒体用 `docs/images/og.png` 或 `hero-photo.jpg`，比例 1200×630。

## 5. 还缺的“产品化”素材

这些不是必须，但会让项目更像一个成熟产品：

- 3D 外壳 STL / STEP 文件（放 `hardware/case/`）
- 主板正反面高清图（放 `docs/images/board-front.jpg`、`board-back.jpg`）
- 物料清单 BOM（放 `hardware/BOM.md`）
- 电池续航实测表（亮度/音量/时长）
- 包装盒/配件摆拍（`docs/images/kit.jpg`）
- 二维码：仓库地址 + 烧录页地址（放发布贴/包装）

## 6. 隐私检查

上传前逐张检查：

- 背景里的 Wi-Fi 名称、密码纸条、快递单
- 手机通知、聊天对象真名
- 门牌号、车牌、学校/公司标识
- 串口日志里的 MAC 地址（可以保留，但不要带位置）

确认后把照片放到 `docs/images/`，在 PR 里说明“已获得出镜者同意”。
