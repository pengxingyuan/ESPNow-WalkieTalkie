#!/usr/bin/env python3
"""Generate reproducible GitHub / website artwork.

Outputs:
  docs/images/ui-main.png    240x320 UI mockup (clearly a design mock, not a photo)
  docs/images/hero.png       1280x640 repository hero / social card
  docs/images/og.png         1200x630 Open Graph card
  docs/flash/assets/hero.png copy used by the standalone flasher page

The device illustration is synthetic. Replace it with a real photo when available;
see docs/PHOTOS.md for the shot list.
"""
from __future__ import annotations

import math
import os
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[1]
IMG = ROOT / "docs" / "images"
FLASH_ASSETS = ROOT / "docs" / "flash" / "assets"
IMG.mkdir(parents=True, exist_ok=True)
FLASH_ASSETS.mkdir(parents=True, exist_ok=True)

BG = (3, 6, 5)
PANEL = (14, 18, 18)
PANEL_2 = (20, 25, 24)
LINE = (42, 52, 47)
TEXT = (238, 244, 239)
MUTED = (140, 158, 146)
GREEN = (57, 255, 20)
GREEN_SOFT = (126, 255, 106)
ORANGE = (255, 165, 0)
ORANGE_SOFT = (255, 190, 70)
CYAN = (66, 232, 255)

FONT_DIR = Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts"


def font(name: str, size: int) -> ImageFont.FreeTypeFont:
    path = FONT_DIR / name
    if path.exists():
        return ImageFont.truetype(str(path), size)
    # Fallback that works on most systems.
    return ImageFont.truetype("DejaVuSans.ttf", size)


MONO_B = lambda s: font("consolab.ttf", s)
MONO = lambda s: font("consola.ttf", s)
SANS = lambda s: font("segoeui.ttf", s)
SANS_B = lambda s: font("segoeuib.ttf", s)
CN = lambda s: font("simhei.ttf", s)


def text(draw: ImageDraw.ImageDraw, xy, s, f, fill, anchor=None, spacing=4):
    draw.multiline_text(xy, s, font=f, fill=fill, anchor=anchor, spacing=spacing)


def rounded(draw, box, radius, fill=None, outline=None, width=1):
    draw.rounded_rectangle(box, radius=radius, fill=fill, outline=outline, width=width)


def glow_layer(size, draw_fn, blur=24):
    layer = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    draw_fn(d)
    return layer.filter(ImageFilter.GaussianBlur(blur))


def build_ui_mock() -> Image.Image:
    w, h = 240, 320
    im = Image.new("RGB", (w, h), (0, 0, 0))
    d = ImageDraw.Draw(im)
    mono9 = MONO(9)
    mono10 = MONO(10)
    mono11 = MONO(11)
    mono12 = MONO(12)
    mono14 = MONO(14)
    mono18 = MONO_B(18)

    # status bar
    d.rectangle((0, 0, w, 34), fill=(8, 8, 8))
    d.line((0, 0, w, 0), fill=GREEN, width=1)
    # gear
    for yy in (9, 14, 19):
        d.rectangle((9, yy, 19, yy + 1), fill=(170, 180, 174))
    d.ellipse((11, 11, 17, 17), outline=(170, 180, 174), width=1)
    d.ellipse((32, 14, 38, 20), fill=GREEN)
    text(d, (43, 11), "NODE-2EC0", mono10, TEXT)
    # battery
    text(d, (161, 11), "85%", mono10, TEXT)
    d.rounded_rectangle((198, 11, 224, 24), radius=3, outline=(190, 200, 193), width=1)
    d.rectangle((225, 15, 228, 20), fill=(190, 200, 193))
    d.rectangle((201, 14, 219, 21), fill=GREEN)

    # time + channel
    text(d, (86, 39), "14:32", mono18, ORANGE)
    text(d, (12, 62), "CH 6", mono10, GREEN)
    text(d, (49, 62), "|", mono10, (70, 85, 76))
    text(d, (61, 62), "READY", mono10, MUTED)
    text(d, (188, 62), "3 NODES", mono9, MUTED)

    # chat
    # incoming 1
    rounded(d, (8, 84, 166, 127), 13, fill=(20, 20, 20), outline=(46, 46, 46), width=1)
    text(d, (18, 91), "ALEX", mono9, GREEN)
    text(d, (18, 105), "Where are you?", mono12, TEXT)
    # outgoing
    rounded(d, (84, 137, 232, 183), 13, fill=GREEN)
    text(d, (95, 145), "On my way, 2 min.", mono12, (4, 12, 4))
    # incoming 2
    rounded(d, (8, 193, 138, 233), 13, fill=(20, 20, 20), outline=(46, 46, 46), width=1)
    text(d, (18, 200), "MAYA", mono9, GREEN)
    text(d, (18, 214), "Copy that.", mono12, TEXT)

    # bottom bar
    d.rectangle((0, 250, w, 320), fill=(8, 8, 8))
    d.line((0, 250, w, 250), fill=(36, 36, 36), width=1)
    rounded(d, (8, 258, 76, 312), 16, fill=(6, 16, 8), outline=GREEN, width=1)
    text(d, (42, 271), "HOLD", mono9, MUTED, anchor="mm")
    text(d, (42, 289), "TALK", mono14, GREEN, anchor="mm")
    # chips
    rounded(d, (86, 258, 152, 282), 7, fill=(14, 18, 14), outline=(54, 70, 56), width=1)
    text(d, (119, 270), "FIND", mono10, GREEN_SOFT, anchor="mm")
    rounded(d, (160, 258, 232, 282), 7, fill=(14, 18, 14), outline=(54, 70, 56), width=1)
    text(d, (196, 270), "DRAW", mono10, GREEN_SOFT, anchor="mm")
    rounded(d, (86, 288, 232, 312), 7, fill=(14, 18, 14), outline=(54, 70, 56), width=1)
    text(d, (159, 300), "TEXT MESSAGE", mono10, TEXT, anchor="mm")

    return im


def build_hero() -> Image.Image:
    w, h = 1280, 640
    base = Image.new("RGB", (w, h), BG)
    d = ImageDraw.Draw(base)

    # radial ambient
    ambient = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ad = ImageDraw.Draw(ambient)
    for r, alpha in ((460, 50), (360, 40), (260, 30), (170, 24)):
        ad.ellipse((930 - r, 300 - r, 930 + r, 300 + r), fill=(20, 120, 55, alpha))
    ad.ellipse((-180, -220, 420, 380), fill=(120, 65, 0, 28))
    base = Image.alpha_composite(base.convert("RGBA"), ambient.filter(ImageFilter.GaussianBlur(80))).convert("RGB")
    d = ImageDraw.Draw(base)

    # grid
    for x in range(0, w, 40):
        d.line((x, 0, x, h), fill=(12, 24, 17), width=1)
    for y in range(0, h, 40):
        d.line((0, y, w, y), fill=(12, 24, 17), width=1)

    # top rule + badge
    d.line((72, 70, 1208, 70), fill=(30, 46, 36), width=1)
    d.ellipse((74, 92, 84, 102), fill=ORANGE)
    text(d, (96, 86), "OPEN SOURCE  /  ESP32-S3  /  ESP-NOW", MONO(18), GREEN_SOFT)

    # headline
    text(d, (70, 132), "ESP-NOW", MONO_B(92), TEXT)
    text(d, (70, 224), "WALKIE", MONO_B(92), GREEN)
    text(d, (70, 316), "TALKIE", MONO_B(92), TEXT)

    # accent strokes
    d.line((72, 420, 212, 420), fill=ORANGE, width=3)
    d.line((220, 420, 302, 420), fill=(255, 80, 130), width=3)

    text(d, (72, 438), "不用基站，开机即通", CN(34), (225, 255, 218))
    text(d, (72, 488), "Pocket-sized off-grid voice, text and mesh relay.", SANS(21), MUTED)

    # chips
    chips = [("PTT VOICE", GREEN_SOFT), ("MESH RELAY", TEXT), ("WEB CHAT", TEXT), ("RF SCAN", TEXT)]
    x = 72
    for label, col in chips:
        tw = d.textlength(label, font=MONO(13))
        rounded(d, (x, 538, x + tw + 28, 574), 6, fill=(9, 16, 12), outline=(40, 66, 47), width=1)
        text(d, (x + 14, 548), label, MONO(13), col)
        x += int(tw) + 40

    text(d, (72, 600), "github.com/pengxingyuan/ESPNow-WalkieTalkie", MONO(15), (94, 120, 102))

    # ---------- device illustration ----------
    ui = build_ui_mock().resize((300, 400), Image.LANCZOS)
    bx, by = 846, 52
    bw, bh = 374, 536
    shadow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    sd.rounded_rectangle((bx - 18, by + 20, bx + bw + 18, by + bh + 26), radius=40, fill=(0, 0, 0, 180))
    base = Image.alpha_composite(base.convert("RGBA"), shadow.filter(ImageFilter.GaussianBlur(26))).convert("RGB")
    d = ImageDraw.Draw(base)

    # green rim glow behind device
    rim = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    rd = ImageDraw.Draw(rim)
    rd.rounded_rectangle((bx - 6, by - 6, bx + bw + 6, by + bh + 6), radius=34, outline=(57, 255, 20, 110), width=6)
    base = Image.alpha_composite(base.convert("RGBA"), rim.filter(ImageFilter.GaussianBlur(20))).convert("RGB")
    d = ImageDraw.Draw(base)

    # body depth
    rounded(d, (bx + 6, by + 10, bx + bw + 6, by + bh + 10), 30, fill=(4, 7, 6))
    rounded(d, (bx, by, bx + bw, by + bh), 30, fill=(19, 23, 22), outline=(59, 67, 62), width=2)
    # top and bottom highlights
    d.line((bx + 24, by + 2, bx + bw - 24, by + 2), fill=(89, 102, 94), width=1)
    d.line((bx + 24, by + bh - 2, bx + bw - 24, by + bh - 2), fill=(50, 58, 53), width=1)

    # speaker slot
    rounded(d, (bx + 143, by + 20, bx + 231, by + 27), 3, fill=(5, 7, 6), outline=(38, 44, 40))
    for i in range(7):
        d.ellipse((bx + 150 + i * 11, by + 22, bx + 154 + i * 11, by + 25), fill=(28, 33, 29))

    # screen bezel
    sx, sy = bx + 37, by + 48
    rounded(d, (sx - 8, sy - 8, sx + 308, sy + 408), 10, fill=(2, 3, 3), outline=(65, 73, 68), width=1)
    # screen glow
    scr_glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(scr_glow)
    gd.rectangle((sx, sy, sx + 300, sy + 400), fill=(40, 180, 80, 70))
    base = Image.alpha_composite(base.convert("RGBA"), scr_glow.filter(ImageFilter.GaussianBlur(18))).convert("RGB")
    d = ImageDraw.Draw(base)
    base.paste(ui, (sx, sy))

    # side keys
    rounded(d, (bx - 9, by + 152, bx + 1, by + 206), 5, fill=(255, 165, 0))
    rounded(d, (bx - 7, by + 222, bx + 1, by + 262), 4, fill=(48, 55, 50))
    # bottom grille
    for i in range(5):
        d.ellipse((bx + 120 + i * 18, by + 493, bx + 127 + i * 18, by + 500), fill=(7, 9, 8), outline=(53, 61, 56))
    text(d, (bx + bw // 2, by + 513), "ESP-NOW  /  CH 6", MONO(12), (113, 132, 118), anchor="mm")

    # small floating card: "no router required"
    card = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    cd = ImageDraw.Draw(card)
    cx, cy = 620, 424
    rounded(cd, (cx, cy, cx + 220, cy + 92), 12, fill=(8, 14, 10, 238), outline=(47, 80, 55, 255), width=1)
    cd.ellipse((cx + 18, cy + 20, cx + 28, cy + 30), fill=GREEN + (255,))
    text(cd, (cx + 38, cy + 16), "NO ROUTER", MONO(13), GREEN_SOFT + (255,))
    text(cd, (cx + 18, cy + 43), "2.4 GHz  ·  channel 6", MONO(12), (178, 198, 184, 255))
    text(cd, (cx + 18, cy + 64), "voice + text + mesh", MONO(12), (178, 198, 184, 255))
    base = Image.alpha_composite(base.convert("RGBA"), card).convert("RGB")

    return base


def build_og(hero: Image.Image) -> Image.Image:
    # 1200x630 crop keeps the important composition.
    canvas = Image.new("RGB", (1200, 630), BG)
    scaled = hero.resize((1260, 630), Image.LANCZOS).crop((0, 0, 1200, 630))
    canvas.paste(scaled, (0, 0))
    return canvas


def main() -> None:
    ui = build_ui_mock()
    ui.save(IMG / "ui-main.png", optimize=True)

    hero = build_hero()
    hero.save(IMG / "hero.png", optimize=True)
    hero.save(FLASH_ASSETS / "hero.png", optimize=True)

    og = build_og(hero)
    og.save(IMG / "og.png", optimize=True)

    # Also keep a small screen image for the web flasher page.
    ui.resize((240, 320), Image.LANCZOS).save(FLASH_ASSETS / "screen-main.png", optimize=True)

    print("wrote", IMG / "ui-main.png")
    print("wrote", IMG / "hero.png")
    print("wrote", IMG / "og.png")
    print("wrote", FLASH_ASSETS / "hero.png")


if __name__ == "__main__":
    main()
