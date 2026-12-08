#!/usr/bin/env python3
"""Draws img_halcyon_emblem.c, the Status screen's firmware emblem, from code.

A reticle with crosshair ticks, a gold core and corner brackets over the HALCYON wordmark,
in the stock menu colours. Writes the LVGL TRUE_COLOR_CHROMA_KEYED format the firmware
already uses; magenta is the OSD's transparent key. No image library needed.

Usage: generate_halcyon_emblem.py [PREVIEW_DIR]
"""
import struct, sys, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IMAGES = ROOT / 'components/images'

KEY = (0xFF, 0x00, 0xFF)          # OSD transparent key
BG = (0x00, 0x00, 0x00)
RING = (0xFF, 0x33, 0x99)    # System tab accent
MID = (0x66, 0x66, 0x66)
GOLD = (0xFF, 0xCD, 0x48)    # selection yellow
INK = (0xFF, 0xFF, 0xFF)


def write_png(path, w, h, px, scale=1):
    raw = bytearray()
    for y in range(h * scale):
        raw.append(0)
        for x in range(w * scale):
            raw += bytes(px[(y // scale) * w + x // scale])
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w * scale, h * scale, 8, 2, 0, 0, 0))
                           + chunk(b'IDAT', zlib.compress(bytes(raw), 9)) + chunk(b'IEND', b''))


def write_lvgl(path, name, w, h, px, note):
    def rgb565(c): return ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3)
    branches = {
        'LV_COLOR_DEPTH == 1 || LV_COLOR_DEPTH == 8': lambda c: [(c[0] & 0xE0) | ((c[1] >> 3) & 0x1C) | (c[2] >> 6)],
        'LV_COLOR_DEPTH == 16 && LV_COLOR_16_SWAP == 0': lambda c: [rgb565(c) & 0xFF, rgb565(c) >> 8],
        'LV_COLOR_DEPTH == 16 && LV_COLOR_16_SWAP != 0': lambda c: [rgb565(c) >> 8, rgb565(c) & 0xFF],
        'LV_COLOR_DEPTH == 32': lambda c: [c[2], c[1], c[0], 0xFF],
    }
    attr = f'LV_ATTRIBUTE_IMG_{name.upper()}'
    out = [f'/* {note} */',
           '#ifdef __has_include\n    #if __has_include("lvgl.h")\n        #ifndef LV_LVGL_H_INCLUDE_SIMPLE\n'
           '            #define LV_LVGL_H_INCLUDE_SIMPLE\n        #endif\n    #endif\n#endif\n',
           '#if defined(LV_LVGL_H_INCLUDE_SIMPLE)\n    #include "lvgl.h"\n#else\n    #include "lvgl/lvgl.h"\n#endif\n',
           '#ifndef LV_ATTRIBUTE_MEM_ALIGN\n#define LV_ATTRIBUTE_MEM_ALIGN\n#endif\n',
           f'#ifndef {attr}\n#define {attr}\n#endif\n',
           f'const LV_ATTRIBUTE_MEM_ALIGN LV_ATTRIBUTE_LARGE_CONST {attr} uint8_t {name}_map[] = {{']
    for cond, enc in branches.items():
        out.append(f'#if {cond}')
        for y in range(h):
            out.append('  ' + ''.join(f'0x{b:02x}, ' for x in range(w) for b in enc(px[y * w + x])))
        out.append('#endif')
    out += ['};\n', f'const lv_img_dsc_t {name} = {{', '  .header.cf = LV_IMG_CF_TRUE_COLOR_CHROMA_KEYED,',
            '  .header.always_zero = 0,', '  .header.reserved = 0,', f'  .header.w = {w},', f'  .header.h = {h},',
            f'  .data_size = {w * h} * LV_COLOR_SIZE / 8,', f'  .data = {name}_map,', '};', '']
    Path(path).write_text('\n'.join(out))


FONT = {  # 3x5
    'H': ['1.1', '1.1', '111', '1.1', '1.1'], 'A': ['.1.', '1.1', '111', '1.1', '1.1'],
    'L': ['1..', '1..', '1..', '1..', '111'], 'C': ['.11', '1..', '1..', '1..', '.11'],
    'Y': ['1.1', '1.1', '.1.', '.1.', '.1.'], 'O': ['.1.', '1.1', '1.1', '1.1', '.1.'],
    'N': ['11.', '1.1', '1.1', '1.1', '1.1'],
}


def emblem():
    import math
    w, h = 44, 44
    px = [KEY] * (w * h)
    def put(x, y, c):
        if 0 <= x < w and 0 <= y < h: px[y * w + x] = c
    cx, cy, r = 21.5, 17.5, 12
    # dark disc behind the reticle so it reads over the page
    for y in range(h):
        for x in range(w):
            d = math.hypot(x - cx, y - cy)
            if d <= r + 1.5: put(x, y, BG)
            if abs(d - r) <= 0.6: put(x, y, RING)
            if abs(d - (r - 4)) <= 0.5 and (int(math.degrees(math.atan2(y - cy, x - cx)) + 360) // 30) % 2 == 0: put(x, y, MID)
    for i in range(4):  # crosshair ticks
        for k in (0, 1):
            put(21 + k, 1 + i, RING); put(21 + k, 31 + i, RING)
            put(5 + i, 17 + k, RING); put(35 + i, 17 + k, RING)
    for dy, xs in ((-2, (21, 22)), (-1, range(20, 24)), (0, range(19, 25)), (1, range(19, 25)), (2, range(20, 24)), (3, (21, 22))):
        for x in xs:
            put(x, 17 + dy, GOLD)  # core diamond
    put(21, 17, INK); put(22, 17, INK)
    for (x0, y0, dx, dy) in ((0, 0, 1, 1), (43, 0, -1, 1), (0, 35, 1, -1), (43, 35, -1, -1)):
        for t in range(5):
            put(x0 + dx * t, y0, GOLD); put(x0, y0 + dy * t, GOLD)
    x = (w - (7 * 4 - 1)) // 2
    for ch in 'HALCYON':
        for row, bits in enumerate(FONT[ch]):
            for col, b in enumerate(bits):
                if b == '1': put(x + col, 39 + row, INK)
        x += 4
    return w, h, px


def main():
    preview = Path(sys.argv[1]) if len(sys.argv) > 1 else None
    w, h, px = emblem()
    write_lvgl(IMAGES / 'img_halcyon_emblem.c', 'img_halcyon_emblem', w, h, px,
               'Generated by tools/generate_halcyon_emblem.py. Original Halcyon art.')
    if preview: write_png(preview / 'img_halcyon_emblem.png', w, h, px, 6)

if __name__ == '__main__':
    main()
