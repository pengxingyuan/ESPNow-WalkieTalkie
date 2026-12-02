# 部署：烧录页是怎么上线的

## 结论先说

```
本仓库 docs/flash/          ← 源（改这里）
        │  python tools/sync_flasher.py
        ▼
pengxingyuan-blog/flash/    ← 主站仓库（自动部署）
        ▼
https://pengxingyuan.top/flash/     ← 线上，约 20 秒生效
```

**改 `docs/flash/`，跑一条命令，主站就更新了。** 不需要 FTP，不需要改 DNS。

## 为什么是这个结构

主站 `pengxingyuan.top` 是**另一个 GitHub 仓库** `pengxingyuan-blog` 自动部署的
（Cloudflare 后面有真实的源站，`cfOrigin` 有响应时间）。它的 `flash/` 目录就是
线上烧录页，所以只要能往那个仓库推文件，主站就会自动更新。

之前设想过「给烧录页开一个子域名指到 GitHub Pages」，**已经取消**：
那样会多出一个 `flash.pengxingyuan.top` 域名，URL 还得变，
而现在这个方案 URL 一个字都不用改。

## 发版流程

```bash
# 1. 构建
ninja -C firmware/esp32s3/build all

# 2. 生成 merged 镜像
python -m esptool --chip esp32s3 merge_bin \
  -o firmware/esp32s3/build/merged-binary.bin \
  --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0     firmware/esp32s3/build/bootloader/bootloader.bin \
  0x8000  firmware/esp32s3/build/partition_table/partition-table.bin \
  0x10000 firmware/esp32s3/build/2.8inch_ESP32-S3_LVGL.bin

# 3. 放进烧录页目录（文件名带版本号）
cp firmware/esp32s3/build/merged-binary.bin \
   docs/flash/firmware/walkie-talkie-esp32s3-v1.4.0-merged.bin

# 4. 改三个地方
#    docs/flash/manifest.json   version / path
#    docs/flash/index.html      版本号、文件大小、下载链接、SHA-256
#    release/vX.Y.Z/            镜像 + SHA256SUMS.txt + RELEASE_NOTES.md

# 5. 推本仓库
git add -A && git commit -m "chore(release): publish vX.Y.Z image" && git push

# 6. 同步到主站（需要 GH_TOKEN，要有 pengxingyuan-blog 写权限）
python tools/sync_flasher.py
```

第 5 步让 GitHub 的 Release 和 `github.io` 备份更新，第 6 步让主站更新。

## 校验

```bash
# 清单版本
curl -s https://pengxingyuan.top/flash/manifest.json | grep version

# 镜像大小
curl -sI https://pengxingyuan.top/flash/firmware/walkie-talkie-esp32s3-vX.Y.Z-merged.bin \
  | grep -i content-length
```

## 已知的坑

| 现象 | 原因 |
|---|---|
| 页面打开但点烧录没反应 | 必须是 HTTPS；Web Serial 只在安全上下文可用 |
| 改了 `docs/flash/` 但线上没变 | 忘了跑 `tools/sync_flasher.py`，主站读的是 blog 仓库 |
| 线上还是旧版本号 | Cloudflare 边缘缓存，带 `?t=时间戳` 再试，通常 20 秒内 |
| GitHub Pages 地址和主站不一致 | 正常的：Pages 读本仓库，主站读 blog 仓库，两边都要推 |
| bin 下载下来打不开 | 检查是不是被当成文本传输了，`Content-Type` 应为 `application/octet-stream` |
