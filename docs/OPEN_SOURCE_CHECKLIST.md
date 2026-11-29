# 开源前还要补什么

这份清单是“代码已经能开源，但要让项目看起来可信、好玩、能被转发”还缺的东西。
标 **必须** 的是发布前最好补齐的；标 **加分** 的可以后面慢慢加。

## 一、只有你能提供的

| 项目 | 说明 | 优先级 |
|---|---|---|
| **主站地址和上传方式** | 已部署：`https://pengxingyuan.top/flash/`（Cloudflare Pages，`pengxingyuan-blog` 仓库） | 完成 |
| **真实照片 3~6 张** | 按 [PHOTOS.md](PHOTOS.md) 拍：正面、背面、手持、场外测试、网页端 | 必须 |
| **演示视频** | 已有 B 站 21 分钟实测：`https://www.bilibili.com/video/BV1da1LzvEGJ/`；再剪 30~60 秒预告更好 | 已有 |
| **硬件购买链接/价格** | 板子、8266、电池、外壳从哪买；没有链接就写“淘宝/立创”，不要编 | 加分 |
| **项目一句话介绍** | 用来填 GitHub Description，例如“Open-source ESP-NOW handheld walkie-talkie with voice, text, mesh and a phone web bridge.” | 必须 |
| **仓库 topics** | 建议：`esp32-s3` `esp-now` `walkie-talkie` `lvgl` `mesh-network` `espressif` `open-source-hardware` `ptt` | 必须 |
| **联系方式** | 公开邮箱/QQ群/Discord；至少保留 GitHub Issues | 加分 |
| **是否接受赞助** | 爱发电/GitHub Sponsors/Ko-fi；没有就不加 | 加分 |
| **3D 外壳/PCB 文件** | 外壳 STEP / F3D 已放在 `hardware/case/`；PCB 仍在规划中 | 完成 |

## 二、我已经准备好的

- [x] 中英文 README
- [x] `LICENSE`（MIT）
- [x] `CONTRIBUTING.md` / `SECURITY.md` / `CODE_OF_CONDUCT.md`
- [x] `CHANGELOG.md` / `docs/ROADMAP.md` / `docs/PHOTOS.md`
- [x] `docs/FLASHING.md` 和 `docs/flash/` 网页烧录页
- [x] v1.1.0 S3 / 8266 固件、merged 镜像、SHA-256
- [x] 3D 打印外壳 STEP / F3D / 分件渲染 / 板子尺寸图（`hardware/case/`）
- [x] GitHub Issue / PR 模板
- [x] hero / OG 渲染图（可先顶着用，实拍后替换）

## 三、发布动作清单

- [x] 把源码和固件推到 `pengxingyuan/ESPNow-WalkieTalkie`
- [x] GitHub 仓库 Description 填一句话
- [x] Topics 填 8 个左右
- [x] 创建 `v1.1.0` Release，上传两个 bin 和 `RELEASE_NOTES.md`
- [x] 主站上传 `docs/flash/` 到 `/flash/`，`https://pengxingyuan.top/flash/` 已可访问
- [ ] README 顶部换成真实 hero 照片
- [x] 实测视频：`https://www.bilibili.com/video/BV1da1LzvEGJ/`
- [ ] 再剪 30~60 秒预告，发 B站/YouTube
- [ ] 发第一贴：B站专栏/视频、Hackaday.io、Reddit r/esp32、小红书
- [ ] 找 3 个朋友各烧一块，收集“第一次烧录卡在哪”
- [ ] 根据反馈修文档，再发 v1.1.1

## 四、不要做的

- 不要为了“看起来厉害”加 deauth/beacon/钓鱼/抓包功能；这会改变项目性质，也会带来平台和法律责任。
- 不要把别人的实物照片当自己的发；要么自己拍，要么明确标注来源和许可。
- 不要在 README 写未验证的“实测 1 km”“续航 30 天”；写条件，或者写“待实测”。
- 不要把 8266 说成能转发语音；它不能。

## 五、建议的 GitHub Description

中文：

> 基于 ESP32-S3 + ESP-NOW 的开源手持对讲机：PTT 语音、文字、Mesh 中继、手机网页、时钟、被动射频扫描；支持网页一键烧录。

English：

> Open-source ESP32-S3 ESP-NOW handheld walkie-talkie: PTT voice, text, mesh relay, phone web bridge, clock and passive RF scan. One-click web flashing.
