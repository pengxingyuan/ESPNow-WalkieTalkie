# ESP-NOW Walkie-Talkie

[简体中文](README.md) · **English**

[![License: MIT](https://img.shields.io/badge/license-MIT-39ff14.svg)](LICENSE)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.5.x-ffa500.svg)](https://docs.espressif.com/projects/esp-idf/)
[![Hardware](https://img.shields.io/badge/hardware-ESP32--S3-39ff14.svg)](docs/HARDWARE.md)
[![Version](https://img.shields.io/badge/version-1.4.0-ffa500.svg)](CHANGELOG.md)

![ESP-NOW Walkie-Talkie](docs/images/hero.png)

> A handheld, off-grid walkie-talkie that boots straight into voice.
>
> Voice, text, drawing, device finding, clock sync and a phone web bridge — all over **ESP-NOW**.

> The image above is a render, not a product photo. See [docs/PHOTOS.md](docs/PHOTOS.md) for the real-photo shot list.

## What's new in v1.4: the CAIBUDIAN remote console

> The handset can now act as a remote console for the local model on your PC:
> connect over BLE, hold PTT to talk, and the PC transcribes, answers, and sends
> voice/text back to the screen. It still works as a normal walkie-talkie
> without the PC.

<img src="docs/images/v1.4.0.jpg" width="420" alt="CAIBUDIAN remote console">

| Change | Detail |
|---|---|
| **CAIBUDIAN mode** | New launcher entry; BLE name `CAIBUDIAN-AI`; the Wi-Fi driver is released before BLE starts |
| **Siri-style UI** | Status orb + CJK font; READY / listening / thinking / playing |
| **Four buttons** | `BIG/SMALL` persona (synced to the PC), `STAT`, `CALL`, `PAUSE` |
| **Back key** | `<` returns to the launcher without unplugging |
| **Walkie restored** | Leaving the remote console switches voice back to ESP-NOW and releases BLE, so other handsets receive again |

Full list: [CHANGELOG.md](CHANGELOG.md) · Release: [v1.4.0](https://github.com/pengxingyuan/ESPNow-WalkieTalkie/releases/tag/v1.4.0)

## Demo video

**v1.3 feature walkthrough (toolkit / walkie-talkie)**

[![ESP-NOW walkie-talkie v1.3](docs/images/real-toolkit-passive.jpg)](https://www.bilibili.com/video/BV1f91rzjELf/)

Bilibili: **<https://www.bilibili.com/video/BV1f91rzjELf/>**

<details>
<summary>Earlier videos</summary>

- **v1.2** dual-boot + RF toolkit intro: <https://www.bilibili.com/video/BV1sH19zoEpb/>
- **v1.1** field test (21 minutes; two boards, voice, web bridge, FIND): <https://www.bilibili.com/video/BV1da1LzvEGJ/>

</details>

## What changed in v1.3

> No new tools in this release, only two things: a rebuilt interface, and every
> "looks fine, actually dead" problem in the passive tools fixed.

**Added in v1.3.1**: a **Bluetooth mouse** - the touchscreen becomes a touchpad
(drag to move, tap to click, side buttons for clicks and scroll), replacing the
`BLE JAM` entry that barely did anything. Mouse and keyboard are mutually
exclusive; switching between them reconnects the link once.

| Change | Detail |
|---|---|
| **New interface** | Solid colour bars; **cool tones on the passive tab, warm tones on the active tab**, so it is obvious which buttons transmit |
| **Rewritten docs** | Every page has a plain-language section, then a `TECHNICAL` one; all description boxes removed |
| **WPA CAP actually works** | It used to capture nothing (promiscuous mode was never enabled). It captures now |
| **CLIENTS fixed** | The address check was wrong and dropped most data frames. It finds far more clients and no longer freezes the UI for 3 s |
| **MONITOR capture upgraded** | The pcap now carries **real timestamps, channel and RSSI**, so Wireshark can analyse it |
| **BLE keyboard fixed** | No more Windows "driver error" / drop-after-a-few-seconds. Pair it and type on the touchscreen, Ctrl included |
| **Bluetooth clock fixed** | `ESPNow-Clock` had never advertised at all; it shows up in scans now |

Full list: [CHANGELOG.md](CHANGELOG.md) · Release: [v1.3.1](https://github.com/pengxingyuan/ESPNow-WalkieTalkie/releases/tag/v1.3.1)

## Real hardware vs concept art

**Real photos** (actual firmware on the bench)

| | |
|---|---|
| ![Two units](docs/images/real-duo.jpg) | ![MONITOR capture](docs/images/real-monitor.jpg) |
| Left: walkie UI · Right: boot animation | MONITOR live capture and frame counters |

**Concept art** (AI-generated, illustrative only)

| | |
|---|---|
| ![Concept](docs/images/concept-p2p.jpg) | ![Concept](docs/images/concept-chat.jpg) |
| P2P link, no router | Text + voice both ways |

> Concept images are AI-generated (watermarked) and only express design intent; the real photos above
> are what the device actually looks like.

---

## What is it?

**A pocket-sized ESP32-S3 + ESP-NOW communication device.** No router, no cloud, no phone app required.
Two S3 boards discover each other on the same channel; hold `HOLD TALK` to speak. Text and drawing
can travel up to three mesh hops. An optional ESP8266 node opens a Wi-Fi page so a phone can chat,
draw and sync time.

It is **not** a clone of ESP32-DIV: the comms side is fully custom, and the dual-boot design,
memory layout and radio arbitration are this project's own work.

From v1.2 there is a second system, the **RF Toolkit**, selectable at boot. It ships 15 radio
tools: 7 purely passive, 8 that transmit. The rule is simple:

> **Look before you transmit.** Passive tools come first, every page explains its principle
> and limits, and tools that are known not to work (CSA) are labelled as such.

## RF Toolkit

The menu is split into two tabs, **PASSIVE** (receive-only) and **ACTIVE** (transmits),
six entries per page with a pager at the bottom.

The colours carry meaning: **the passive page uses desaturated cool tones, the active page uses
saturated warm tones** - one glance tells you which buttons put a signal in the air.

Every tool page scrolls to two layers of explanation: first a **plain-language** section
(what it does, how to use it, what can go wrong), then a `TECHNICAL` section with the protocol
details and measured numbers. Stop at `TECHNICAL` if you do not need the details. There is also a
built-in `HELP` page on the device.

| Kind | Tool | What it does | Status |
|---|---|---|---|
| Passive | MONITOR | Capture all 2.4 GHz frames, export PCAP (radiotap, so Wireshark shows channel + RSSI) | ✅ |
| Passive | CLIENTS | List clients behind one AP (sorted by signal, `*` marks a randomised MAC) | ✅ |
| Passive | BLE SCAN | Bluetooth device scan, sorted by signal; `ACTIVE` asks devices for their name | ✅ |
| Passive | SKIMMER | Find **card skimmers** by BLE heuristics (HM-10 / JDY / CC2541 serial modules) | ✅ |
| Passive | WPA CAP | Grab PMKID / handshake, export hashcat 22000 (samples only, never cracks) | ✅ |
| Active | **CLONE** | Clone an AP identity to drop its clients (**strongest tool**) | ✅ |
| Active | BEACON | 8 decoy SSIDs, beacon flood | ✅ |
| Active | PROBE | Fake client probe flood | ✅ |
| Active | HIDDEN | Lure reconnects to unmask a hidden SSID | ⚠️ needs clients |
| Active | KARMA | Learn probes, answer them (MANA) | ✅ |
| Active | PORTAL | Captive portal with DNS hijack | ✅ |
| Active | CSA | Channel switch announcement | ❌ PMF clients ignore it |
| Active | BLE JAM | Bluetooth advertising flood | ⚠️ capped near 2.6% duty cycle on this hardware |
| Active | BLE SPOOF | Fake Apple / AirTag / Fast Pair adverts | ✅ popups confirmed on iOS |
| Active | BLE DUCKY | Bluetooth keyboard (type on the touchscreen, Ctrl supported) | ✅ works once paired |
| Active | **BLE MOUSE** | **Bluetooth mouse** (landscape touchpad: drag, tap, wheel) | ✅ exclusive with the keyboard |

Details: [docs/工具箱手册.md](docs/工具箱手册.md) (Chinese).

The goal is simple:

> Build an open-source communication device that is **better to use** than a security multi-tool:
> faster boot, more reliable voice, simpler networking, one-click web flashing, open hardware and docs.

## Features

| Module | What it does |
|---|---|
| **PTT voice** | Hold to talk; 16 kHz IMA ADPCM, 20 ms frames; every packet carries ADPCM state and is sent twice, so packet loss no longer turns the whole stream into robot noise; RX wakes the screen |
| **Text chat** | S3 chat bubbles with sender names; ESP8266 web page sends/receives the same messages |
| **Multi-hop mesh** | HELLO / TEXT / DRAW / TIME relay up to 3 hops; TTL + dedup + rate limit; no central node |
| **Phone web bridge** | ESP8266 opens `ESP-NOW-CHAT`; captive portal pops the chat page; phone can chat, draw, rename |
| **Shared canvas** | Phone and S3 can draw; red/green/blue; normalized coordinates over ESP-NOW |
| **FIND** | RSSI bars, `~X m` estimate and beeper rate; distance only, no direction/map |
| **Clock** | Manual `SET`, or BLE `T<epoch>`; one synced S3 broadcasts TIME / answers TIME_REQ |
| **RF SCAN** | Passive 2.4 GHz AP scan, channel 1–13 occupancy, RSSI ranking, Deauth/Beacon **detection only**; never transmits attack frames |
| **Standby / RGB** | 60 s idle → screen off; tap or incoming voice wakes; WS2812B breathing LED on the back |
| **Boot animation** | Full-screen 240×320 pixel-art logo, fade + zoom + orange progress line, live node name |

## Hardware

| Part | Notes |
|---|---|
| **ESP32-S3 handheld** | ES3C28P / ES3N28P 2.8" board: 16 MB flash, 8 MB PSRAM, ILI9341 240×320, FT6x36 touch, ES8311 codec + PA + mic |
| **ESP8266 ×1–2 (optional)** | Wemos D1 mini, 4 MB; USB powered; web chat / drawing / time relay |
| **Battery (optional)** | 3.7 V Li-ion with protection board + TP4054 charger, ~300 mA default |
| **Case (optional)** | 3D printed; [STEP / F3D sources](hardware/case/) are open; current UI already uses larger touch targets for a case |

Full pinout, power and audio details: [docs/HARDWARE.md](docs/HARDWARE.md).

### Case

3D-printable sources live in [hardware/case/](hardware/case/): STEP, Fusion 360 F3D, exploded render and board dimensions. Preview: <https://pengxingyuan.top/flash/#case>.

## Quick start

### A. One-click web flash (recommended)

Open the flasher in **desktop Chrome or Edge**, connect the S3 over USB, click **Connect & install**:

- Main site flasher (recommended): **<https://pengxingyuan.top/flash/>**
- GitHub Pages mirror: **<https://pengxingyuan.github.io/ESPNow-WalkieTalkie/flash/>**
- In-repo page: [docs/flash/index.html](docs/flash/index.html)
- Deployment guide: [docs/FLASHING.md](docs/FLASHING.md)

> Web Serial requires HTTPS or localhost. Opening the page via `file://` usually has no serial permission.

### B. Download a prebuilt image

| File | Target | Size | Offset |
|---|---|---|---|
| [walkie-talkie-esp32s3-v1.1.0-merged.bin](release/v1.1.0/walkie-talkie-esp32s3-v1.1.0-merged.bin) | ESP32-S3 (full image) | 1,652,128 B | `0x0` |
| [esp8266-web_chat-v1.1.0.bin](release/v1.1.0/esp8266-web_chat-v1.1.0.bin) | ESP8266 Wemos D1 mini | 330,160 B | `0x0` |

```bash
esptool.py --chip esp32s3 --port COMx --baud 460800 \
  write_flash 0x0 walkie-talkie-esp32s3-v1.1.0-merged.bin

esptool.py --chip esp8266 --port COMx --baud 460800 \
  write_flash 0x0 esp8266-web_chat-v1.1.0.bin
```

Checksums, troubleshooting and deployment: [docs/FLASHING.md](docs/FLASHING.md).

### C. Build from source

**ESP32-S3**: ESP-IDF 5.5.x (5.5.4 tested), ASCII-only path.

```bash
cd firmware/esp32s3
idf.py build
idf.py -p COMx flash
```

**ESP8266**: arduino-cli + ESP8266 core 3.1.1.

```bash
arduino-cli compile --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
arduino-cli upload -p COMx --fqbn esp8266:esp8266:d1_mini firmware/esp8266/web_chat
```

## How to use

1. Power on two S3 boards and wait for the boot animation.
2. Confirm `CH 6` at the top and that the other node appears under `NODES`.
3. Hold `HOLD TALK` to speak; release to stop. The receiver shows `RX`.
4. `TEXT` to type, `DRAW` for the canvas, `FIND` to locate, `SETTINGS → CLOCK` to set time.
5. Phone: join `ESP-NOW-CHAT` / `12345678`, open `http://192.168.4.1`.

Beginner guide, theory and troubleshooting: [docs/用户手册.md](docs/用户手册.md) (Chinese, with a standalone HTML version).

## Architecture

```
        ESP-NOW  /  2.4 GHz  /  channel 6  /  broadcast
 ┌──────────────┐      ┌──────────────┐      ┌──────────────┐
 │ ESP32-S3     │◄────►│ ESP8266      │◄────►│ ESP8266      │
 │ NODE-xxxx    │      │ WEB-xxxx     │      │ WEB-xxxx     │
 │ voice + UI   │      │ web chat     │      │ web chat     │
 └──────────────┘      └──────────────┘      └──────────────┘
```

- Frame: magic `0xE5A5` + version 1 + type + flags/TTL + seq + src MAC + len + payload + CRC16
- Types: `HELLO`, `TEXT`, `PTT`, `VOICE`, `DRAW`, `FIND`, `TIME`, `TIME_REQ`
- Voice: S3 ↔ S3, currently **single-hop**; ESP8266 has no audio path
- Relay: HELLO / TEXT / DRAW / TIME, up to 3 hops
- Security: broadcast, unencrypted; anyone on the channel can receive. Do not send secrets.

Protocol: [docs/PROTOCOL.md](docs/PROTOCOL.md) · Mesh: [docs/MESH.md](docs/MESH.md).

## Documentation

| Doc | Contents |
|---|---|
| [docs/用户手册.md](docs/用户手册.md) | Chinese beginner guide: operation, theory, code map, troubleshooting, AI prompts |
| [docs/FLASHING.md](docs/FLASHING.md) | Web flash / CLI / source build / site deployment |
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | Frame format, flags/TTL, message types, voice codec |
| [docs/MESH.md](docs/MESH.md) | Relaying, dedup, rate limiting |
| [docs/HARDWARE.md](docs/HARDWARE.md) | Board, pins, audio, power |
| [docs/工具箱手册.md](docs/工具箱手册.md) | RF toolkit: principle, usage and measured results for all 15 tools (Chinese) |
| [docs/PHOTOS.md](docs/PHOTOS.md) | Real-photo / video shot list |
| [docs/ROADMAP.md](docs/ROADMAP.md) | v1.2 / v2.0 plan |
| [docs/OPEN_SOURCE_CHECKLIST.md](docs/OPEN_SOURCE_CHECKLIST.md) | What is still needed before launch (site, photos, video) |
| [CHANGELOG.md](CHANGELOG.md) | Release history |

## Roadmap

- **v1.1.x (current)**: open-source packaging, bilingual docs, web flasher, release artifacts, real photos
- **v1.2**: voice relay via a third S3, packet-loss concealment, channel selection, optional PSK, OTA
- **v1.3**: modular main menu, passive BLE scan, Wi-Fi spectrum history, SD logging, Chinese UI
- **v2.0**: custom PCB + 3D case + external antenna + better mic/PA; optional LoRa text link
- **Community**: issue templates, contribution guide, monthly releases, demo video, Hackaday / Bilibili / Reddit

> “Better than ESP32-DIV” means better communication UX, reliability, reproducibility and open ecosystem —
> not adding attack modules.

## Known limitations

- Voice is **single-hop** and S3-only; ESP8266 does not relay voice
- Canvas is not persisted; reboot/refresh clears it
- FIND is RSSI-only: no direction, no map
- Fixed channel 6; ESP-NOW broadcast is unencrypted
- No physical PTT key yet; touch PTT is usable but not ideal for long calls
- Battery life is an estimate and varies with cell, brightness and usage
- UI is English-only for now; Chinese needs an extra font asset

## Safety and scope

This project is for **communication** and **passive RF observation**:

- ✅ 2.4 GHz AP scan, channel occupancy, RSSI, management-frame statistics
- ✅ Passive detection/alert for Deauth / Beacon activity
- ❌ No deauth / disassoc transmission (**the driver blocks it**, see below)

### RF Toolkit: active tools, authorized testing only

Since v1.2 the toolkit contains 15 tools, 8 of which transmit frames.
**Use them only on hardware and networks you own or have written permission to test.**

Hard technical limits (not omissions):

- ❌ **No deauth**: ESP-IDF 5.5 only allows beacon / probe req / probe resp / action / non-QoS
  data through `esp_wifi_80211_tx()`. Deauth (0x0c0) is rejected by the driver, so **BSSID
  cloning** is used to achieve the same disconnect effect.
- ❌ **BLE and Wi-Fi cannot run together**: the S3 has no internal RAM for both, so the toolkit
  releases one radio before starting the other (~0.3 s pause).
- ❌ **No Sub-GHz jamming**: the board has no matching radio hardware.

If you want a wireless security testing tool, this repo is not it. If you want an open-source
walkie-talkie that people can actually use outdoors, contributions are welcome.

## Contributing

Issues, PRs, hardware mods, translations and field-test videos are welcome. Start with
[CONTRIBUTING.md](CONTRIBUTING.md).

For photos/videos, follow [docs/PHOTOS.md](docs/PHOTOS.md) and remove private information
(Wi-Fi passwords, house numbers, license plates) before committing.

## License

Code is **MIT**; see [LICENSE](LICENSE).

Third-party:

- [LVGL](https://github.com/lvgl/lvgl) 8.4 — MIT
- `lvgl_esp32_drivers` (Espressif / LVGL community) — MIT
- ES8311 driver from Espressif BSP examples — Apache-2.0

Full notices: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

---

**If this helps you, give it a star. If you want it to be better, open an issue.**
