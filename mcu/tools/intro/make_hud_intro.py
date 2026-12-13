#!/usr/bin/env python3
"""Halcyon boot intro: the visor HUD, drawn in code and encoded straight to
main/intro_video_data.c (the CMIN v2 format read by main/intro_video.c).

No video, font file or image library: every frame is drawn here from a
timeline, so the intro is original artwork and rebuilds byte for byte.

Usage: make_hud_intro.py OUT.c [PREVIEW.gif]
Prints the frame count, size and the CRC-32 of the last decoded frame
(tests/host/intro_video_test.c checks it).
"""
import math, struct, sys, zlib
from pathlib import Path

W, H, FPS, FRAMES = 160, 144, 30, 76

# Palette: Reprint Paper's dark tones on a near-black visor.
PALETTE = [
    (0x0a, 0x0f, 0x0c),  # 0 background
    (0x4f, 0xb3, 0xa3),  # 1 accent teal
    (0xe0, 0xa5, 0x4a),  # 2 flag amber
    (0xef, 0xe9, 0xdd),  # 3 ink
    (0x9c, 0xc5, 0x9a),  # 4 up green
    (0x16, 0x33, 0x2e),  # 5 teal, dim (scan line)
    (0x2a, 0x6b, 0x61),  # 6 teal, mid (arc trail)
]
BG, TEAL, AMBER, INK, GREEN, DIM, MID = range(7)

# 5x7 glyphs, rows top to bottom, '#' lit.
FONT = {
    'H': ['#...#', '#...#', '#...#', '#####', '#...#', '#...#', '#...#'],
    'A': ['.###.', '#...#', '#...#', '#####', '#...#', '#...#', '#...#'],
    'L': ['#....', '#....', '#....', '#....', '#....', '#....', '#####'],
    'C': ['.###.', '#...#', '#....', '#....', '#....', '#...#', '.###.'],
    'Y': ['#...#', '#...#', '.#.#.', '..#..', '..#..', '..#..', '..#..'],
    'O': ['.###.', '#...#', '#...#', '#...#', '#...#', '#...#', '.###.'],
    'N': ['#...#', '##..#', '#.#.#', '#..##', '#...#', '#...#', '#...#'],
    'S': ['.####', '#....', '#....', '.###.', '....#', '....#', '####.'],
    'T': ['#####', '..#..', '..#..', '..#..', '..#..', '..#..', '..#..'],
    'E': ['#####', '#....', '#....', '####.', '#....', '#....', '#####'],
    'M': ['#...#', '##.##', '#.#.#', '#.#.#', '#...#', '#...#', '#...#'],
    'I': ['#####', '..#..', '..#..', '..#..', '..#..', '..#..', '#####'],
    ' ': ['.....'] * 7,
}

CX, CY, R = 80, 52, 18          # reticle
TITLE, TITLE_Y, SCALE, GAP = 'HALCYON', 86, 2, 4
BAR_X0, BAR_X1, BAR_Y0, BAR_Y1 = 40, 119, 108, 113
STATUS, STATUS_Y = 'SYSTEMS ONLINE', 122


def ease(t):
    t = max(0.0, min(1.0, t))
    return 1 - (1 - t) ** 3


class Canvas:
    def __init__(self):
        self.px = bytearray([BG]) * (W * H)

    def set(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.px[y * W + x] = c

    def rect(self, x0, y0, x1, y1, c):  # inclusive
        for y in range(max(0, y0), min(H - 1, y1) + 1):
            for x in range(max(0, x0), min(W - 1, x1) + 1):
                self.px[y * W + x] = c

    def text(self, s, x, y, c, scale=1, gap=1, upto=None):
        for i, ch in enumerate(s if upto is None else s[:upto]):
            for row, bits in enumerate(FONT[ch]):
                for col, b in enumerate(bits):
                    if b == '#':
                        self.rect(x + col * scale, y + row * scale,
                                  x + col * scale + scale - 1, y + row * scale + scale - 1, c)
            x += 5 * scale + gap
        return x


def text_width(s, scale, gap):
    return len(s) * 5 * scale + (len(s) - 1) * gap


def corners(cv, f):
    off = round(12 * (1 - ease(f / 10)))
    a, b, L = 10, 149, 14
    for (x, y, dx, dy) in ((a, a, 1, 1), (b, a, -1, 1), (a, 133, 1, -1), (b, 133, -1, -1)):
        x -= dx * off; y -= dy * off
        for t in range(2):  # 2 px stroke
            cv.rect(min(x, x + dx * L), y + dy * t, max(x, x + dx * L), y + dy * t, AMBER)
            cv.rect(x + dx * t, min(y, y + dy * L), x + dx * t, max(y, y + dy * L), AMBER)


def reticle(cv, f):
    sweep = ease((f - 6) / 18) * 360
    if sweep > 0:
        head = None
        for y in range(CY - R - 2, CY + R + 3):
            for x in range(CX - R - 2, CX + R + 3):
                d = math.hypot(x - CX, y - CY)
                if abs(d - R) > 0.55:
                    continue
                ang = (math.degrees(math.atan2(x - CX, -(y - CY))) + 360) % 360  # 0 at top, clockwise
                if ang <= sweep:
                    trail = sweep < 360 and sweep - ang < 40
                    cv.set(x, y, MID if trail else TEAL)
        if sweep < 360:
            a = math.radians(sweep)
            hx, hy = CX + R * math.sin(a), CY - R * math.cos(a)
            cv.rect(round(hx) - 1, round(hy) - 1, round(hx) + 1, round(hy) + 1, INK)
    ticks = ease((f - 20) / 7)
    if ticks > 0:
        n = max(1, round(8 * ticks))
        for i in range(n):
            for (x, y) in ((CX, CY - R - 4 - i), (CX, CY + R + 4 + i), (CX - R - 4 - i, CY), (CX + R + 4 + i, CY)):
                cv.set(x, y, TEAL)
    if f >= 24:
        r = 2 if f >= 26 else 3  # pops, then settles
        for y in range(-r, r + 1):
            for x in range(-r, r + 1):
                if x * x + y * y <= r * r:
                    cv.set(CX + x, CY + y, INK if f in (24, 25) else TEAL)


def title(cv, f):
    shown = max(0, min(len(TITLE), (f - 26) // 3 + 1)) if f >= 26 else 0
    if not shown:
        return
    x0 = (W - text_width(TITLE, SCALE, GAP)) // 2
    end = cv.text(TITLE, x0, TITLE_Y, INK, SCALE, GAP, upto=shown)
    fresh = (f - 26) % 3 == 0 and (f - 26) // 3 < len(TITLE)
    if fresh:  # newest letter lands teal for one frame
        lx = x0 + (shown - 1) * (5 * SCALE + GAP)
        cv.text(TITLE[shown - 1], lx, TITLE_Y, TEAL, SCALE, GAP)
    if shown < len(TITLE) or f < 50:  # typing cursor
        if (f // 4) % 2 == 0:
            cx = end
            cv.rect(cx, TITLE_Y, cx + 5, TITLE_Y + 13, AMBER)


def bar(cv, f):
    if f < 44:
        return
    cv.rect(BAR_X0, BAR_Y0, BAR_X1, BAR_Y0, TEAL); cv.rect(BAR_X0, BAR_Y1, BAR_X1, BAR_Y1, TEAL)
    cv.rect(BAR_X0, BAR_Y0, BAR_X0, BAR_Y1, TEAL); cv.rect(BAR_X1, BAR_Y0, BAR_X1, BAR_Y1, TEAL)
    fill = ease((f - 46) / 16)
    x1 = BAR_X0 + 1 + round((BAR_X1 - BAR_X0 - 2) * fill) - 1
    if x1 >= BAR_X0 + 2:
        cv.rect(BAR_X0 + 2, BAR_Y0 + 2, x1, BAR_Y1 - 2, TEAL)


def status(cv, f):
    if f < 62 or f in (64, 65, 68):
        return
    x0 = (W - text_width(STATUS, 1, 1)) // 2
    cv.text(STATUS, x0, STATUS_Y, GREEN)


def scan(cv, f):
    if f > 22:
        return
    y = round(H * f / 22)
    cv.rect(0, y, W - 1, y, DIM)
    cv.rect(0, y - 1, W - 1, y - 1, DIM)


def frame(f):
    cv = Canvas()
    scan(cv, f)
    corners(cv, f)
    reticle(cv, f)
    title(cv, f)
    bar(cv, f)
    status(cv, f)
    return bytes(cv.px)


def rgb565(c):
    r, g, b = c
    v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
    assert v != 0xF81F
    return v


def encode(frames):
    data = bytearray(b'CMIN' + struct.pack('<BBHB3x', 2, FPS, len(frames), len(PALETTE)))
    for c in PALETTE:
        data += struct.pack('<H', rgb565(c))
    prev = None
    for fr in frames:
        i = 0
        while i < W * H:
            if prev is not None and fr[i] == prev[i]:
                j = i
                while j < W * H and j - i < 256 and fr[j] == prev[j]:
                    j += 1
                data += bytes((0xFF, j - i - 1))
            else:
                c, j = fr[i], i
                while j < W * H and j - i < 256 and fr[j] == c:
                    j += 1
                data += bytes((c, j - i - 1))
            i = j
        prev = fr
    return bytes(data)


def gif(frames, path, scale=2):
    """Minimal animated GIF (uncompressed LZW: a clear code before the table grows)."""
    w, h = W * scale, H * scale
    pal = b''.join(bytes(c) for c in PALETTE) + bytes(3 * (8 - len(PALETTE)))
    out = bytearray(b'GIF89a' + struct.pack('<HHBBB', w, h, 0xF2, 0, 0) + pal)
    out += b'!\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00'
    for n, fr in enumerate(frames):
        delay = 100 if n == len(frames) - 1 else round(100 / FPS)
        out += b'!\xf9\x04\x04' + struct.pack('<H', delay) + b'\x00\x00'
        out += b',' + struct.pack('<HHHHB', 0, 0, w, h, 0) + b'\x03'  # min code size 3
        clear, stop, bits = 8, 9, 4
        acc = nacc = 0; stream = bytearray(); since = 0
        def put(code):
            nonlocal acc, nacc
            acc |= code << nacc; nacc += bits
            while nacc >= 8:
                stream.append(acc & 0xFF); acc >>= 8; nacc -= 8
        put(clear)
        for y in range(h):
            row = fr[(y // scale) * W:(y // scale + 1) * W]
            for x in range(w):
                put(row[x // scale]); since += 1
                if since == 6:  # keep the table below 16 entries: codes stay 4 bits
                    put(clear); since = 0
        put(stop)
        if nacc:
            stream.append(acc & 0xFF)
        for k in range(0, len(stream), 255):
            chunk = stream[k:k + 255]
            out += bytes((len(chunk),)) + chunk
        out += b'\x00'
    out += b';'
    Path(path).write_bytes(out)


def decode_last(data):
    """Independent decode, for the host test's CRC (RGB565, little-endian)."""
    colors = data[8]
    pal = [struct.unpack_from('<H', data, 12 + 2 * i)[0] for i in range(colors)]
    cur = 12 + 2 * colors
    px = [0] * (W * H)
    for _ in range(data[6] | data[7] << 8):
        p = 0
        while p < W * H:
            op, run = data[cur], data[cur + 1] + 1; cur += 2
            if op != 0xFF:
                px[p:p + run] = [pal[op]] * run
            p += run
    assert cur == len(data)
    return zlib.crc32(struct.pack(f'<{W * H}H', *px))


def main():
    frames = [frame(f) for f in range(FRAMES)]
    data = encode(frames)
    lines = [',' .join(f'0x{b:02x}' for b in data[i:i + 24]) for i in range(0, len(data), 24)]
    Path(sys.argv[1]).write_text(
        '/* Generated by tools/intro/make_hud_intro.py. Do not edit. */\n'
        '#include "intro_video.h"\nconst uint8_t IntroVideoData[] = {\n    '
        + ',\n    '.join(lines) + '\n};\nconst size_t IntroVideoSize = sizeof(IntroVideoData);\n')
    print(f'frames={FRAMES} fps={FPS} colors={len(PALETTE)} bytes={len(data)} last_crc=0x{decode_last(data):08x}')
    if len(sys.argv) > 2:
        gif(frames, sys.argv[2])


if __name__ == '__main__':
    main()
