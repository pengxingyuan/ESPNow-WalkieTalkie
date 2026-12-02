# 部署：让烧录页跟着 `git push` 自动更新

## 为什么要改

现在 `pengxingyuan.top` 是 **Cloudflare + 自建源站**，`/flash/` 目录靠手动上传。
每次发版都要重复「构建 → 复制 3 个文件 → FTP 覆盖」，容易漏、容易忘。

目标：**烧录页由 GitHub Pages 提供，`git push` 就等于上线。**

根域名 `pengxingyuan.top` 上的个人主页**完全不动** —— 我们只用一个新的子域名。

## 最终形态

| 地址 | 由谁提供 | 更新方式 |
|---|---|---|
| `https://pengxingyuan.top/` | 你的源站（不变） | 不变 |
| `https://flash.pengxingyuan.top/flash/` | GitHub Pages | `git push` 自动 |
| `https://pengxingyuan.top/flash/` | Cloudflare 跳转（可选） | 自动跳到上面那个 |

---

## 步骤 1：加 DNS 记录（你来做）

Cloudflare → 你的域名 → **DNS → Records → Add record**：

| 字段 | 值 |
|---|---|
| Type | `CNAME` |
| Name | `flash` |
| Target | `pengxingyuan.github.io` |
| Proxy status | **DNS only（灰云）** |
| TTL | Auto |

> ⚠️ **必须是灰云。** 橙云（代理）会让 GitHub 无法签发证书，页面会报
> `ERR_TOO_MANY_REDIRECTS` 或证书错误。

## 步骤 2：告诉仓库这个域名（我来做）

我会新增 `docs/CNAME`，内容一行：

```
flash.pengxingyuan.top
```

提交并推送。

## 步骤 3：绑定并签发证书（你来做）

GitHub 仓库 → **Settings → Pages**：

1. **Custom domain** 填 `flash.pengxingyuan.top`，点 Save
2. 等 DNS check 变成 ✅（通常 1~10 分钟）
3. 勾上 **Enforce HTTPS**，等证书签发（最多 24 小时，一般几分钟）

## 步骤 4：保留旧地址可用（你来做，可选）

不想让已经发出去的 `pengxingyuan.top/flash/` 链接失效，就加一条跳转：

Cloudflare → **Rules → Redirect Rules → Create rule**：

```
When incoming requests match:
    Hostname  equals  pengxingyuan.top
    AND URI Path  starts with  /flash

Then:
    Type       Static
    URL        https://flash.pengxingyuan.top/flash/
    Status     302
```

因为页面内部的 `manifest.json`、`firmware/*.bin` 都是**相对路径**，
用户跳到新域名后所有资源都会在新域名下解析，所以只需要跳这一个入口。

---

## 以后发版怎么做

```bash
# 1. 构建
ninja -C build all

# 2. 生成 merged 镜像
python -m esptool --chip esp32s3 merge_bin -o build/merged-binary.bin \
  --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 build/bootloader/bootloader.bin \
  0x8000 build/partition_table/partition-table.bin \
  0x10000 build/2.8inch_ESP32-S3_LVGL.bin

# 3. 放进发布目录（改文件名里的版本号）
cp build/merged-binary.bin docs/flash/firmware/walkie-talkie-esp32s3-vX.Y.Z-merged.bin

# 4. 改 manifest.json 的 version 和 path、改 index.html 的版本/大小/SHA-256

# 5. 推送 —— 结束，Pages 几十秒内自动更新
git add -A && git commit -m "chore(release): publish vX.Y.Z image" && git push
```

**不再需要 FTP。**

---

## 验证清单

```bash
# 清单版本
curl -s https://flash.pengxingyuan.top/flash/manifest.json | grep version

# 镜像是否可下载、大小对不对
curl -sI https://flash.pengxingyuan.top/flash/firmware/walkie-talkie-esp32s3-vX.Y.Z-merged.bin \
  | grep -i content-length
```

## 常见问题

| 现象 | 原因 |
|---|---|
| `DNS check unsuccessful` | CNAME 还没生效，或加成了橙云 |
| 证书一直 Pending | 橙云代理没关；关掉后重新 Save 一次 |
| 打开是 404 | `docs/index.html` 没提交，或 Pages 的 Source 不是 `main` / `/docs` |
| 页面打开但无法烧录 | 必须是 HTTPS；Web Serial 只在安全上下文可用 |
| 旧地址跳转死循环 | 跳转规则把自己也匹配了，检查 hostname 条件 |
