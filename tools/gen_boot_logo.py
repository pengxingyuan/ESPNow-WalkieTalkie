#!/usr/bin/env python3
"""Generate a 180x320 RGB565 LVGL image from ../logo.png."""
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "logo_pixel.png"
if not SRC.exists():
    SRC = ROOT / "logo.png"
OUT_C = ROOT / "firmware" / "esp32s3" / "main" / "boot_logo.c"
OUT_H = ROOT / "firmware" / "esp32s3" / "main" / "boot_logo.h"

W, H = 240, 320
im = Image.open(SRC).convert("RGB").resize((W, H), Image.Resampling.LANCZOS)
px = im.load()

# LV_COLOR_16_SWAP=y: store the high byte first.
data = bytearray(W * H * 2)
o = 0
for y in range(H):
    for x in range(W):
        r, g, b = px[x, y]
        c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        data[o] = (c >> 8) & 0xFF
        data[o + 1] = c & 0xFF
        o += 2

OUT_H.write_text(
    "#pragma once\n#include \"lvgl.h\"\n\n"
    "extern const lv_img_dsc_t boot_logo;\n",
    encoding="utf-8",
)

lines = [
    '#include "boot_logo.h"',
    "",
    "/* Generated from logo_pixel.png, 240x320 (3:4), RGB565 byte-swapped. */",
    f"static const uint8_t boot_logo_map[{len(data)}] = {{",
]
for i in range(0, len(data), 24):
    chunk = data[i:i + 24]
    lines.append("    " + ", ".join(f"0x{v:02x}" for v in chunk) + ",")
lines += [
    "};",
    "",
    "const lv_img_dsc_t boot_logo = {",
    "    .header.always_zero = 0,",
    "    .header.w = 240,",
    "    .header.h = 320,",
    "    .header.cf = LV_IMG_CF_TRUE_COLOR,",
    f"    .data_size = {len(data)},",
    "    .data = boot_logo_map,",
    "};",
    "",
]
OUT_C.write_text("\n".join(lines), encoding="utf-8")
print(f"wrote {OUT_C} ({OUT_C.stat().st_size} bytes), {len(data)} pixel bytes")
