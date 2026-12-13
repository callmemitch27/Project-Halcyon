#!/usr/bin/env python3
"""Halcyon boot intro, "Halcyon dawn": drawn in code and encoded straight to
main/intro_video_data.c (the CMIN v2 format read by main/intro_video.c).

A halcyon is a kingfisher, and halcyon days are calm seas. Night over a still
sea: the stars go out as the sun comes up, a kingfisher swoops in and dives,
the splash sends ripples across the water, HALCYON rises letter by letter and
a glint of sunlight runs across it.

No video, font file or image library: every frame is drawn here from a
timeline with a fixed random seed, so the intro is original artwork and
rebuilds byte for byte.

Usage: make_intro.py OUT.c [PREVIEW.gif]
Prints the frame count, size and the CRC-32 of the last decoded frame
(tests/host/intro_video_test.c checks it).
"""
import math, random, struct, sys, zlib
from pathlib import Path

W, H, FPS, FRAMES = 160, 144, 30, 96

PALETTE = [
    (0x06, 0x15, 0x1a),  # 0  night (the Kingfisher theme's background)
    (0x0b, 0x26, 0x30),  # 1  sky
    (0x15, 0x3a, 0x48),  # 2  sky, lighter
    (0x4b, 0x3c, 0x4e),  # 3  dawn violet
    (0x9c, 0x55, 0x48),  # 4  dawn rose
    (0xe2, 0x81, 0x45),  # 5  glow
    (0xff, 0xc4, 0x6b),  # 6  sun
    (0xff, 0xec, 0xbd),  # 7  sun core, glint
    (0x05, 0x1c, 0x24),  # 8  deep water
    (0x0b, 0x30, 0x3c),  # 9  water
    (0x1f, 0x65, 0x70),  # 10 water light, far ripples
    (0x35, 0xb6, 0xc4),  # 11 teal (theme accent)
    (0xff, 0xa3, 0x4d),  # 12 orange (theme accent)
    (0xf4, 0xf1, 0xe8),  # 13 ink
    (0x2b, 0xa8, 0xe0),  # 14 kingfisher blue
    (0x14, 0x59, 0x8a),  # 15 kingfisher dark blue
    (0xf0, 0x8a, 0x3a),  # 16 kingfisher orange
    (0x1a, 0x1a, 0x1a),  # 17 bill
    (0x02, 0x08, 0x0b),  # 18 letter shadow
]
(NIGHT, SKY1, SKY2, VIOLET, ROSE, GLOW, SUN, CORE, DEEP, WATER, WLIGHT,
 TEAL, ORANGE, INK, KBLUE, KDARK, KORANGE, BILL, SHADOW) = range(len(PALETTE))
SKY_RAMP = [NIGHT, SKY1, SKY2, VIOLET, ROSE, GLOW, SUN]
WATER_RAMP = [DEEP, WATER, WLIGHT]

HORIZON = 84                     # last sky row; the sea starts below it
SUN_X, SUN_R = 80, 11
DIVE_X, DIVE_Y = 50, 108         # where the kingfisher enters the water
DIVE0, IMPACT = 20, 42           # dive start, splash
RIPPLES = (0, 5, 10, 15)         # ring starts, frames after IMPACT
TITLE, TITLE_Y, TITLE0 = 'HALCYON', 18, 49
GLINT0 = 72

# Title letters, 7x9, two-pixel strokes, drawn at 2x.
BOLD = {
    'H': ['##...##', '##...##', '##...##', '#######', '#######', '##...##', '##...##', '##...##', '##...##'],
    'A': ['.#####.', '#######', '##...##', '##...##', '#######', '#######', '##...##', '##...##', '##...##'],
    'L': ['##.....', '##.....', '##.....', '##.....', '##.....', '##.....', '##.....', '#######', '#######'],
    'C': ['.######', '#######', '##.....', '##.....', '##.....', '##.....', '##.....', '#######', '.######'],
    'Y': ['##...##', '##...##', '##...##', '###.###', '.#####.', '..###..', '..###..', '..###..', '..###..'],
    'O': ['.#####.', '#######', '##...##', '##...##', '##...##', '##...##', '##...##', '#######', '.#####.'],
    'N': ['##...##', '###..##', '####.##', '#######', '##.####', '##..###', '##...##', '##...##', '##...##'],
}
# The kingfisher, wings folded for the dive, facing +x (bill on the right).
BIRD = [
    '....bbbbb.....',
    'dddbbbbbbkw...',
    'ddbbbbbbbbwkkk',
    '..ooooooooo...',
    '....oooooo....',
]
BIRD_INK = {'b': KBLUE, 'd': KDARK, 'o': KORANGE, 'w': INK, 'k': BILL}
BIRD_SCALE = 3

rng = random.Random(1832)        # fixed: the intro rebuilds byte for byte
STARS = [(rng.randrange(4, 156), rng.randrange(3, 52), rng.randrange(12, 26)) for _ in range(22)]
GLINTS = []
while len(GLINTS) < 34:
    x, y = rng.randrange(4, 152), rng.randrange(HORIZON + 4, H - 16)
    if abs(x - SUN_X) > 18:
        GLINTS.append((x, y, rng.randrange(2, 6), rng.uniform(0, 6.3)))
DROPS = [(rng.uniform(-2.4, 2.4), rng.uniform(-5.0, -2.0)) for _ in range(28)]


def ease(t):
    t = max(0.0, min(1.0, t))
    return 1 - (1 - t) ** 3


def ramp(v, x, y, colours):
    """Solid bands with one checkerboard step between them, like hand-made pixel art."""
    q = max(0.0, round(v * 3) / 3)
    i = int(q + 1e-9)
    if q - i > 0.5 and (x + y) & 1:
        i += 1
    elif 0.2 < q - i < 0.5 and (x + y) & 1 and y & 1:
        i += 1
    return colours[min(i, len(colours) - 1)]


class Canvas:
    def __init__(self):
        self.px = bytearray([NIGHT]) * (W * H)

    def get(self, x, y):
        return self.px[y * W + x]

    def set(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            self.px[y * W + x] = c

    def hline(self, x0, x1, y, c):
        for x in range(max(0, x0), min(W - 1, x1) + 1):
            self.set(x, y, c)


def dawn(f):
    return ease(f / 46)


def sun_y(f):
    return HORIZON + SUN_R + 2 - (SUN_R + 10) * ease(f / 50)


def sky(cv, f):
    s, sy = dawn(f), sun_y(f)
    for y in range(HORIZON + 1):
        vert = (0.15 + 2.9 * (y / HORIZON) ** 1.7) * (0.45 + 0.55 * s)
        for x in range(W):
            d = math.hypot((x - SUN_X) * 0.75, y - sy)
            rad = s * 5.6 * max(0.0, 1 - d / 62) ** 1.6
            cv.px[y * W + x] = ramp(max(vert, rad), x, y, SKY_RAMP)
    for i, (x, y, out) in enumerate(STARS):      # stars go out as the sky lightens
        if f < out and cv.get(x, y) in (NIGHT, SKY1):
            cv.set(x, y, INK if (f + i) % 9 else SKY2)
    for y in range(int(sy) - SUN_R - 1, HORIZON + 1):
        for x in range(SUN_X - SUN_R - 1, SUN_X + SUN_R + 2):
            d = math.hypot(x - SUN_X, y - sy)
            if d <= SUN_R - 3.5:
                cv.set(x, y, CORE)
            elif d <= SUN_R:
                cv.set(x, y, SUN)


def sea(cv, f):
    s, sy = dawn(f), sun_y(f)
    for y in range(HORIZON + 1, H):
        depth = (y - HORIZON) / (H - HORIZON)
        v = (2.1 - 2.2 * depth ** 0.8) * (0.55 + 0.45 * s)
        for x in range(W):
            cv.px[y * W + x] = ramp(v, x, y, WATER_RAMP)
    glow = 34 * s
    for x in range(W):                           # the horizon catches the light
        cv.set(x, HORIZON + 1, GLOW if abs(x - SUN_X) < glow * 0.55 else ROSE if abs(x - SUN_X) < glow else WLIGHT)
    up = max(0.0, min(1.0, (HORIZON - (sy - SUN_R)) / (2 * SUN_R)))  # how much sun is up
    for y in range(HORIZON + 3, HORIZON + 44, 2):  # its path across the water
        k = (y - HORIZON) / 44
        hw = round(SUN_R * 1.25 * (1 - k) * up * (0.6 + 0.4 * math.sin(f * 0.33 + y * 0.9)))
        if hw > 0:
            cx = SUN_X + round(1.4 * math.sin(f * 0.21 + y * 0.5))
            cv.hline(cx - hw, cx + hw, y, CORE if k < 0.18 else SUN if k < 0.4 else GLOW if k < 0.7 else ROSE)
    for x, y, n, ph in GLINTS:                   # small waves catching light
        if math.sin(f * 0.23 + ph) > 0.35 * (2 - s):
            dx = round(math.sin(f * 0.09 + ph))
            cv.hline(x + dx, x + dx + n - 1, y, WLIGHT)


def bezier(t):
    p0, p1, p2 = (196, 8), (78, -4), (DIVE_X, DIVE_Y)
    u = 1 - t
    pos = (u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0], u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1])
    tan = (2 * u * (p1[0] - p0[0]) + 2 * t * (p2[0] - p1[0]), 2 * u * (p1[1] - p0[1]) + 2 * t * (p2[1] - p1[1]))
    return pos, math.atan2(tan[1], tan[0])


def kingfisher(cv, f):
    if not DIVE0 <= f < IMPACT:
        return
    t = ((f - DIVE0) / (IMPACT - DIVE0)) ** 1.7  # gathers speed into the dive
    for k in range(1, 18):                       # speed streak
        tk = t - 0.016 * k
        if tk > 0 and k % 2:
            (x, y), _ = bezier(tk)
            cv.set(round(x), round(y), TEAL if k < 8 else WLIGHT)
    (cx, cy), a = bezier(t)
    ca, sa = math.cos(a), math.sin(a)
    bw, bh = len(BIRD[0]), len(BIRD)
    for y in range(round(cy) - 24, round(cy) + 25):
        for x in range(round(cx) - 24, round(cx) + 25):
            dx, dy = x - cx, y - cy
            u, v = ca * dx + sa * dy, -sa * dx + ca * dy
            if ca < 0:                           # heading left: keep the belly underneath
                v = -v
            sx, sy = math.floor(u / BIRD_SCALE + bw / 2), math.floor(v / BIRD_SCALE + bh / 2)
            if 0 <= sx < bw and 0 <= sy < bh and BIRD[sy][sx] != '.':
                cv.set(x, y, BIRD_INK[BIRD[sy][sx]])


def splash(cv, f):
    a = f - IMPACT
    if a < 0:
        return
    for start in RIPPLES:                        # rings spread across the water
        r = a - start
        if r < 0:
            continue
        rx = 3 + 2.1 * r ** 0.9
        if rx > 54:
            continue
        ry = rx * 0.27
        c = INK if r < 2 else TEAL if rx < 26 else WLIGHT
        dotted = rx >= 40
        steps = max(24, int(rx * 7))
        seen = set()
        for i in range(steps):
            th = 2 * math.pi * i / steps
            x, y = round(DIVE_X + rx * math.cos(th)), round(DIVE_Y + ry * math.sin(th))
            if y > HORIZON + 2 and (x, y) not in seen and not (dotted and (x + y) & 1):
                seen.add((x, y))
                cv.set(x, y, c)
    if a < 9:                                    # the column of water, with a crown on top
        h = round(22 * math.sin(math.pi * (a + 1) / 10))
        for y in range(DIVE_Y - h, DIVE_Y + 1):
            for dx in (-1, 0, 1):
                cv.set(DIVE_X + dx, y, INK if dx == 0 or y < DIVE_Y - h + 3 else TEAL)
            if y > DIVE_Y - 4:
                for dx in (-3, -2, 2, 3):
                    cv.set(DIVE_X + dx, y, TEAL)
        top = DIVE_Y - h
        for dx in (-3, -2, 2, 3):
            cv.set(DIVE_X + dx, top + 1 + abs(dx) // 2, INK)
    for vx, vy in DROPS:                         # spray
        x, y = DIVE_X + vx * a, DIVE_Y + vy * a + 0.2 * a * a
        if y <= DIVE_Y:
            c = INK if a < 8 else TEAL
            cv.set(round(x), round(y), c)
            if a < 6:
                cv.set(round(x) + 1, round(y), c)
                cv.set(round(x), round(y) + 1, TEAL)


def title(cv, f):
    adv = 7 * 2 + 3
    x0 = (W - (len(TITLE) * adv - 3)) // 2
    lit = []
    for i, ch in enumerate(TITLE):
        age = f - (TITLE0 + 2 * i)
        if age < 0:
            continue
        dy = round(12 * (1 - ease(age / 7)))
        colour = TEAL if age < 2 else INK
        for row, bits in enumerate(BOLD[ch]):
            for col, b in enumerate(bits):
                if b == '#':
                    lit.append((x0 + i * adv + col * 2, TITLE_Y + dy + row * 2, colour))
    for depth, c in ((3, SHADOW), (2, KDARK), (1, TEAL)):  # extruded edge, so letters stand out
        for x, y, _ in lit:
            for ox, oy in ((0, 0), (1, 0), (0, 1), (1, 1)):
                cv.set(x + ox + depth, y + oy + depth, c)
    g = -24 + (W + 48) * ease((f - GLINT0) / 13) if f >= GLINT0 else None
    for x, y, colour in lit:
        for ox, oy in ((0, 0), (1, 0), (0, 1), (1, 1)):
            px, py = x + ox, y + oy
            c = colour
            if g is not None:
                d = abs(px + 0.6 * (py - TITLE_Y) - g)
                c = CORE if d < 2.5 else SUN if d < 5 else colour
            cv.set(px, py, c)


def frame(f):
    cv = Canvas()
    sky(cv, f)
    sea(cv, f)
    splash(cv, f)
    kingfisher(cv, f)
    title(cv, f)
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
    bits0 = 5                                    # 32-entry colour table
    assert len(PALETTE) <= 1 << bits0
    w, h = W * scale, H * scale
    pal = b''.join(bytes(c) for c in PALETTE) + bytes(3 * ((1 << bits0) - len(PALETTE)))
    out = bytearray(b'GIF89a' + struct.pack('<HHBBB', w, h, 0xF0 | (bits0 - 1), 0, 0) + pal)
    out += b'!\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00'
    clear, stop = 1 << bits0, (1 << bits0) + 1
    for n, fr in enumerate(frames):
        delay = 150 if n == len(frames) - 1 else round(100 / FPS)
        out += b'!\xf9\x04\x04' + struct.pack('<H', delay) + b'\x00\x00'
        out += b',' + struct.pack('<HHHHB', 0, 0, w, h, 0) + bytes((bits0,))
        bits = bits0 + 1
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
                if since == (1 << bits) - stop - 3:  # clear before the code size grows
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
    lines = [','.join(f'0x{b:02x}' for b in data[i:i + 24]) for i in range(0, len(data), 24)]
    Path(sys.argv[1]).write_text(
        '/* Generated by tools/intro/make_intro.py. Do not edit. */\n'
        '#include "intro_video.h"\nconst uint8_t IntroVideoData[] = {\n    '
        + ',\n    '.join(lines) + '\n};\nconst size_t IntroVideoSize = sizeof(IntroVideoData);\n')
    print(f'frames={FRAMES} fps={FPS} colors={len(PALETTE)} bytes={len(data)} last_crc=0x{decode_last(data):08x}')
    if len(sys.argv) > 2:
        gif(frames, sys.argv[2])


if __name__ == '__main__':
    main()
