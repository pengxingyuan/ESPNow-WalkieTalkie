#!/usr/bin/env python3
"""Make a full-screen 240x320 pixel-art boot logo for ESPNow-WalkieTalkie."""
from pathlib import Path
import random
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "logo_pixel.png"
W, H = 240, 320
FONT_BOLD = r"C:\Windows\Fonts\consolab.ttf"
FONT_REG = r"C:\Windows\Fonts\consola.ttf"
FONT_CN = r"C:\Windows\Fonts\simhei.ttf"

random.seed(11)
img = Image.new("RGB", (W, H))
px = img.load()

# dark navy vertical gradient
for y in range(H):
    t = y / (H - 1)
    r = int(5 + 8 * t)
    g = int(15 + 22 * t)
    b = int(28 + 34 * t)
    for x in range(W):
        px[x, y] = (r, g, b)

d = ImageDraw.Draw(img)
for y in range(0, H, 4):
    d.line((0, y, W, y), fill=(4, 11, 20))
for x in range(0, W, 8):
    d.line((x, 0, x, H), fill=(7, 17, 29))
for _ in range(700):
    x, y = random.randrange(W), random.randrange(H)
    r, g, b = px[x, y]
    px[x, y] = (min(255, r + 6), min(255, g + 8), min(255, b + 10))

def draw_pixel_text(text, size, scale, color, y, font_path=FONT_BOLD, threshold=128, align="center"):
    font = ImageFont.truetype(font_path, size)
    tmp = ImageDraw.Draw(Image.new("RGB", (10, 10)))
    bbox = tmp.textbbox((0, 0), text, font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    mask = Image.new("L", (max(1, tw), max(1, th)), 0)
    md = ImageDraw.Draw(mask)
    md.text((-bbox[0], -bbox[1]), text, font=font, fill=255)
    mask = mask.point(lambda v: 255 if v >= threshold else 0)
    big = mask.resize((mask.width * scale, mask.height * scale), Image.Resampling.NEAREST)
    if align == "right":
        x = W - big.width - 10
    elif align == "left":
        x = 10
    else:
        x = (W - big.width) // 2
    shadow = Image.new("RGB", big.size, (0, 0, 0))
    img.paste(shadow, (x + 2, y + 2), big.point(lambda v: 90 if v else 0))
    img.paste(color, (x, y), big)

CYAN = (104, 236, 255)
WHITE = (232, 246, 255)
MUTED = (95, 145, 170)
MAGENTA = (255, 62, 142)
ORANGE = (255, 190, 70)

# top label
draw_pixel_text("ESP32-S3", 9, 2, MUTED, 22)
draw_pixel_text("2.8in", 8, 2, MUTED, 42, font_path=FONT_REG)

d.rectangle((22, 60, W - 22, 61), fill=CYAN)
d.rectangle((22, 63, W - 22, 63), fill=(24, 70, 90))

# title
draw_pixel_text("ESP-NOW", 12, 4, WHITE, 78)
draw_pixel_text("WALKIE", 12, 4, CYAN, 122)
draw_pixel_text("TALKIE", 12, 4, WHITE, 166)

for yy, xx1, xx2, col in [
    (108, 8, 68, MAGENTA),
    (152, 174, 232, (60, 160, 190)),
    (204, 6, 44, (70, 200, 230)),
    (210, 196, 234, MAGENTA),
]:
    d.rectangle((xx1, yy, xx2, yy + 1), fill=col)

d.rectangle((22, 206, W - 22, 207), fill=(36, 95, 115))

# name (small, bottom-right); center is intentionally empty for the live node name
draw_pixel_text("彭星源", 12, 2, ORANGE, 286, font_path=FONT_CN, threshold=110, align="right")

img.save(OUT)
print("wrote", OUT, img.size)
