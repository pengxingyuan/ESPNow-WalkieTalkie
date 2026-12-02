# v1.3.1 — 蓝牙鼠标

发布日期：2026-12-02

## 一句话

触摸屏变成触控板，这块板子现在既能当蓝牙键盘，也能当蓝牙鼠标。
替代掉原来那个几乎没有效果的 `BLE JAM`。

## 新增：BLE MOUSE

菜单里 `BLE JAM` 的位置换成了 **`BLE MOUSE`**。

- 横屏触摸板：**拖动**移动光标，**轻点**（位移 ≤ 3px）左键单击
- 右侧按键：`LEFT` / `RIGHT` / `▲` / `▼`（滚轮）
- 顶栏和键盘页一致：`DISC` 断链并停止广播，`X` 只收起界面（连接保持）
- 连上后自动弹一次触摸板；关掉之后不再打扰，直到下次重连

报告格式：3 个按键位 + 5 位填充，然后 X / Y / 滚轮三个相对 int8。

## 键盘与鼠标互斥

两者共用同一套 HID 服务结构，只有 Report Map 的内容不同。

profile 必须在 NimBLE host sync **之前**定死，所以跨 `BLE DUCKY` / `BLE MOUSE`
两个页面时会把蓝牙栈拆掉重建（约 0.5 秒，主机侧会看到断开重连）。
**在同一个页面里操作不会重启。**

设备名分开：键盘 `BT Keyboard`、鼠标 `BT Mouse`。名字必须区分，
主机按名字缓存 HID 描述符。

## PORTAL 界面

- 捕获列表去掉序号，改成**一行一个颜色的实色条**（红 / 橙 / 琥珀 / 青 / 蓝）
- 启用 14px 字体，能显示更多字符
- 不再把账号 / 密码预截到 15 字符，完整字符串交给行宽去省略

## 烧录

完整镜像写入地址 `0x0`，会清空 NVS（节点名、时间、门户 SSID）。

```
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.3.1-merged.bin
```

网页烧录：<https://pengxingyuan.top/flash/>

## 校验

```
9b184a2375f8f2f50c509321949f8e772e63d6e2c9bbe6a54bc03eb5b95ed5a3  walkie-talkie-esp32s3-v1.3.1-merged.bin
03ed7762c94f0fdd69f190b1ff56dc1fb376b060142fa0acf2ce425d2b048009  esp8266-web_chat-v1.1.0.bin
```

## 已知问题

- 触摸板点击时界面会卡约 120ms（`ble_hid_mouse_click` 内部同步等待），下版改成非阻塞
- PORTAL 的 DHCP option 114 设置顺序有问题（先启动 DHCP 再设选项，被拒），
  所以「连上就自动弹窗」目前只能靠系统探测请求兜着，下版修
