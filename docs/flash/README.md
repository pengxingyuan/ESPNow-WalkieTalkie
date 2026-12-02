# Web Flasher

这个目录是一个**完全静态**的 ESP32-S3 网页烧录页，使用
[ESP Web Tools](https://esphome.github.io/esp-web-tools/)。

## 文件

```
flash/
  index.html      页面
  manifest.json   ESP Web Tools 清单
  assets/         屏幕图、外壳渲染图、hero 图
  firmware/       merged 镜像 + 8266 镜像
  hardware/       外壳 STEP / F3D / 板子尺寸图
```

外壳源文件同时在仓库的 [`hardware/case/`](../../hardware/case/)，页面下载用 `flash/hardware/` 里的副本，避免依赖 GitHub Raw。

## 部署

```
本仓库 docs/flash/  --tools/sync_flasher.py-->  pengxingyuan-blog/flash/  --自动-->  pengxingyuan.top/flash/
```

| 地址 | 数据来源 | 更新方式 |
|---|---|---|
| `https://pengxingyuan.top/flash/` | `pengxingyuan-blog` 仓库 | `python tools/sync_flasher.py` |
| `https://pengxingyuan.github.io/ESPNow-WalkieTalkie/flash/` | 本仓库 `docs/` | `git push` |

详细流程见 [../DEPLOY.md](../DEPLOY.md)。

要求：

- HTTPS（Web Serial 的安全上下文要求；`localhost` 也可以）
- `manifest.json`、`assets/`、`firmware/` 保持相对路径
- bin 不要设置 `Content-Disposition: attachment`

### Nginx 示例（旧方案，仅作参考）

```nginx
location /flash/ {
    alias /var/www/site/flash/;
    index index.html;
    add_header Cache-Control "no-cache";
}
```

### GitHub Pages

如果仓库从 `docs/` 发布 Pages，这个页面会自动出现在：

```
https://pengxingyuan.github.io/ESPNow-WalkieTalkie/flash/
```

需要在仓库 `Settings → Pages` 里把 Source 设为 `Deploy from a branch`，分支 `main`，目录 `/docs`。

## 更新固件

1. 构建新的 merged 镜像。
2. 改 `manifest.json` 里的 `version` 和 `path`。
3. 把新 bin 放到 `firmware/`，旧版本可以保留。
4. 同步更新 `index.html` 里的版本号、SHA-256 和下载链接。

## 本地预览

Web Serial 在 `file://` 下不可用，起一个本地 HTTP 服务：

```bash
python -m http.server 8000 -d docs
# 打开 http://localhost:8000/flash/
```

## 兼容性

- Chrome / Edge 桌面版（Windows、macOS、Linux）
- Android Chrome 部分支持，但不作为主要目标
- Safari / Firefox 不支持 Web Serial
- 需要 USB 数据线；纯充电线不会出现串口

## 安全

页面只写入 `firmware/` 下的本地镜像，不会上传数据。烧录会清空 NVS 设置（节点名、时间）。
