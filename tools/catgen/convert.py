#!/usr/bin/env python3
"""Convert ragdoll cat PNG frames into a compressed C sprite sheet.

Pipeline: decode PNG (stdlib only) -> mask the corner watermark -> crop to the
cat -> box-resize into a fixed cell (bottom-centre anchored) -> 128-colour
global palette (median cut) -> byte RLE -> cat_frames.c/.h.

The firmware redraws its whole frame each time, so palette index 0 is pure
white and white runs are skipped at draw time; the cell only needs the cat.
"""

import os
import struct
import sys
import zlib

# Cell sized for the 320x240 panel: 208 px wide leaves ~96 px of walking
# room, 184 px tall sits between the 22 px title bar and the 18 px hint bar.
CELL_W, CELL_H = 208, 184
FLOOR_PAD = 8          # white pixels kept below the cat's paws
PALETTE_SIZE = 128     # index 0 reserved for pure white

FRAMES = [
    ("idle", "idle.png"),
    ("blink", "blink.png"),
    ("walk_l", "walk.png"),
    ("walk_r", "walk_r.png"),
    ("sleep", "sleep.png"),
    ("talk", "talk.png"),
]


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos = 8
    width = height = bitdepth = color = None
    idat = bytearray()
    while pos < len(data):
        length, ctype = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bitdepth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if bitdepth != 8 or color not in (2, 6) or interlace != 0:
                raise ValueError(f"{path}: unsupported PNG (depth {bitdepth}, color {color}, interlace {interlace})")
        elif ctype == b"IDAT":
            idat += body
        elif ctype == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    bpp = 3 if color == 2 else 4
    stride = width * bpp
    out = bytearray(width * height * 3)
    prev = bytearray(stride)
    src = 0
    for y in range(height):
        ftype = raw[src]
        src += 1
        line = bytearray(raw[src:src + stride])
        src += stride
        if ftype == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 0xFF
        elif ftype == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif ftype == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif ftype == 4:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                upleft = prev[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + paeth(left, prev[i], upleft)) & 0xFF
        dst = y * width * 3
        if bpp == 3:
            out[dst:dst + width * 3] = line
        else:
            for x in range(width):
                out[dst + x * 3:dst + x * 3 + 3] = line[x * 4:x * 4 + 3]
        prev = line
    return width, height, out


def whiten_corner(w, h, rgb):
    """The generator sometimes stamps a watermark bottom-right: erase it."""
    x0, y0 = int(w * 0.84), int(h * 0.90)
    for y in range(y0, h):
        off = (y * w + x0) * 3
        for _ in range(x0, w):
            rgb[off:off + 3] = b"\xff\xff\xff"
            off += 3


def key_background(w, h, rgb):
    """Flood-fill the near-white studio backdrop from the image border and
    paint it pure white so it compresses away. A pixel is passable only when
    it and its whole 5x5 neighbourhood are bright (>=236) and fully
    desaturated (<=5): the soft contact shadow and the cat's cream fur stop
    the fill, and the opening step keeps it from worming through thin white
    corridors between fur tufts."""
    sat_max = 5
    bright_min = 236
    seen = bytearray(w * h)

    elig = bytearray(w * h)
    for y in range(h):
        base = y * w * 3
        for x in range(w):
            o = base + x * 3
            r, g, b = rgb[o], rgb[o + 1], rgb[o + 2]
            if max(r, g, b) - min(r, g, b) <= sat_max and min(r, g, b) >= bright_min:
                elig[y * w + x] = 1

    # 5x5 opening test via a summed-area table.
    sw = w + 1
    tbl = [0] * (sw * (h + 1))
    for y in range(h):
        row = 0
        for x in range(w):
            row += elig[y * w + x]
            tbl[(y + 1) * sw + x + 1] = tbl[y * sw + x + 1] + row

    def open5(x, y):
        x0, y0 = max(0, x - 2), max(0, y - 2)
        x1, y1 = min(w - 1, x + 2), min(h - 1, y + 2)
        s = (tbl[(y1 + 1) * sw + x1 + 1] - tbl[y0 * sw + x1 + 1]
             - tbl[(y1 + 1) * sw + x0] + tbl[y0 * sw + x0])
        return s == (x1 - x0 + 1) * (y1 - y0 + 1)

    stack = []
    for x in range(w):
        stack.append(x)
        stack.append((h - 1) * w + x)
    for y in range(h):
        stack.append(y * w)
        stack.append(y * w + w - 1)
    while stack:
        p = stack.pop()
        if seen[p]:
            continue
        seen[p] = 1
        if not elig[p]:
            continue
        x, y = p % w, p // w
        if not open5(x, y):
            continue
        o = p * 3
        rgb[o] = rgb[o + 1] = rgb[o + 2] = 255
        if x > 0:
            stack.append(p - 1)
        if x < w - 1:
            stack.append(p + 1)
        if y > 0:
            stack.append(p - w)
        if y < h - 1:
            stack.append(p + w)


def content_bbox(w, h, rgb):
    """Bounding box of the cat. The studio floor/wall is neutral grey, the
    ragdoll's cream and blue fur carries enough saturation to separate."""
    x0, y0, x1, y1 = w, h, -1, -1
    for y in range(h):
        base = y * w * 3
        for x in range(w):
            o = base + x * 3
            r, g, b = rgb[o], rgb[o + 1], rgb[o + 2]
            if max(r, g, b) - min(r, g, b) > 12:
                if x < x0:
                    x0 = x
                if x > x1:
                    x1 = x
                if y < y0:
                    y0 = y
                y1 = y
    if x1 < 0:
        raise ValueError("empty frame")
    # Pad a little so the soft contact shadow below the paws is kept; the
    # shadow is what makes the cat look grounded on the white screen.
    px = max(3, (x1 - x0) // 20)
    pt = max(1, (y1 - y0) // 100)
    pb = max(6, (y1 - y0) * 8 // 100)
    return (max(0, x0 - px), max(0, y0 - pt),
            min(w - 1, x1 + px), min(h - 1, y1 + pb))


def sample_box(w, h, rgb, bx0, by0, bx1, by1, scale):
    """Box-resample the bbox into a CELL_W-wide white cell, bottom anchored."""
    bw, bh = bx1 - bx0 + 1, by1 - by0 + 1
    tw = max(1, int(round(bw * scale)))
    th = max(1, int(round(bh * scale)))
    cell = bytearray(b"\xff" * (CELL_W * CELL_H * 3))
    ox = (CELL_W - tw) // 2
    oy = CELL_H - FLOOR_PAD - th
    sx = bw / tw
    sy = bh / th
    for ty in range(th):
        sy0 = by0 + int(ty * sy)
        sy1 = max(sy0 + 1, by0 + int((ty + 1) * sy))
        for tx in range(tw):
            sx0 = bx0 + int(tx * sx)
            sx1 = max(sx0 + 1, bx0 + int((tx + 1) * sx))
            r = g = b = n = 0
            for yy in range(sy0, sy1):
                base = (yy * w + sx0) * 3
                for xx in range(sx0, sx1):
                    o = base + (xx - sx0) * 3
                    r += rgb[o]
                    g += rgb[o + 1]
                    b += rgb[o + 2]
                    n += 1
            o = ((oy + ty) * CELL_W + ox + tx) * 3
            cell[o] = r // n
            cell[o + 1] = g // n
            cell[o + 2] = b // n
    return cell


def build_palette(cells):
    samples = []
    for cell in cells:
        for i in range(0, len(cell), 3):
            r, g, b = cell[i], cell[i + 1], cell[i + 2]
            if min(r, g, b) < 244:
                samples.append((r, g, b))
    if not samples:
        raise ValueError("no cat pixels found")
    boxes = [samples]
    while len(boxes) < PALETTE_SIZE - 1:
        best = max(boxes, key=len)
        if len(best) < 2:
            break
        boxes.remove(best)
        ranges = [(max(p[i] for p in best) - min(p[i] for p in best), i) for i in range(3)]
        _, axis = max(ranges)
        best.sort(key=lambda p: p[axis])
        mid = len(best) // 2
        boxes.append(best[:mid])
        boxes.append(best[mid:])
    palette = [(255, 255, 255)]
    for box in boxes:
        n = len(box)
        palette.append((sum(p[0] for p in box) // n,
                        sum(p[1] for p in box) // n,
                        sum(p[2] for p in box) // n))
    while len(palette) < PALETTE_SIZE:
        palette.append((0, 0, 0))
    return palette


def nearest_lut(palette):
    lut = bytearray(32768)
    for r5 in range(32):
        for g5 in range(32):
            for b5 in range(32):
                r, g, b = r5 * 255 // 31, g5 * 255 // 31, b5 * 255 // 31
                best, bd = 0, 1 << 30
                for i, (pr, pg, pb) in enumerate(palette):
                    d = (r - pr) ** 2 + (g - pg) ** 2 + (b - pb) ** 2
                    if d < bd:
                        best, bd = i, d
                lut[(r5 << 10) | (g5 << 5) | b5] = best
    return lut


def quantize(cell, lut):
    idx = bytearray(len(cell) // 3)
    for i in range(len(idx)):
        o = i * 3
        r, g, b = cell[o], cell[o + 1], cell[o + 2]
        if min(r, g, b) >= 244:
            idx[i] = 0
        else:
            idx[i] = lut[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)]
    return idx


def rle(idx):
    out = bytearray()
    i, n = 0, len(idx)
    while i < n:
        v = idx[i]
        run = 1
        while i + run < n and idx[i + run] == v and run < 255:
            run += 1
        out += bytes((run, v))
        i += run
    return bytes(out)


def write_png(path, w, h, rgb):
    def chunk(tag, body):
        return (struct.pack(">I", len(body)) + tag + body
                + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF))
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    data = (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(data)


def write_preview(path, palette, idxs, scale=2):
    """Grid of decoded cells at 2x so the quantised look can be checked."""
    cols, rows, pad = 3, 2, 4
    cw, ch = CELL_W * scale, CELL_H * scale
    W = cols * cw + (cols + 1) * pad
    H = rows * ch + (rows + 1) * pad
    img = bytearray(b"\xe8\xe8\xe8" * (W * H))
    for k, idx in enumerate(idxs):
        cx = pad + (k % cols) * (cw + pad)
        cy = pad + (k // cols) * (ch + pad)
        for y in range(CELL_H):
            for x in range(CELL_W):
                r, g, b = palette[idx[y * CELL_W + x]]
                for dy in range(scale):
                    o = ((cy + y * scale + dy) * W + cx + x * scale) * 3
                    for dx in range(scale):
                        img[o + dx * 3:o + dx * 3 + 3] = bytes((r, g, b))
    write_png(path, W, H, img)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else "app/assets/cat"
    out_c = sys.argv[2] if len(sys.argv) > 2 else "app/src/apps/cat_frames.c"
    out_h = sys.argv[3] if len(sys.argv) > 3 else "app/src/apps/cat_frames.h"

    frames = []
    for name, fname in FRAMES:
        path = os.path.join(src, fname)
        w, h, rgb = read_png(path)
        whiten_corner(w, h, rgb)
        key_background(w, h, rgb)
        bx0, by0, bx1, by1 = content_bbox(w, h, rgb)
        frames.append((name, w, h, rgb, bx0, by0, bx1, by1))

    # One scale for every pose so the cat keeps its size as the animation
    # switches between sitting, walking and lying frames.
    scale = min(min((CELL_W - 8) / (f[6] - f[4] + 1),
                    (CELL_H - FLOOR_PAD - 4) / (f[7] - f[5] + 1))
                for f in frames)
    cells = []
    for name, w, h, rgb, bx0, by0, bx1, by1 in frames:
        cells.append(sample_box(w, h, rgb, bx0, by0, bx1, by1, scale))
        print(f"{name:8s} bbox {bx1 - bx0 + 1}x{by1 - by0 + 1} -> scale {scale:.3f}")

    palette = build_palette(cells)
    lut = nearest_lut(palette)
    blobs = []
    idxs = []
    total = 0
    for (name, _), cell in zip(FRAMES, cells):
        idx = quantize(cell, lut)
        idxs.append(idx)
        data = rle(idx)
        blobs.append((name, data))
        total += len(data)
        white = 100.0 * idx.count(0) / len(idx)
        print(f"{name:8s} rle {len(data) / 1024:.1f} KiB  white {white:.0f}%")
    print(f"total {total / 1024:.1f} KiB, palette {len(palette)}")

    preview = os.path.join(os.path.dirname(out_h), "cat_preview.png")
    write_preview(preview, palette, idxs)
    print(f"preview {preview}")

    with open(out_h, "w") as f:
        f.write("/* Generated by tools/catgen/convert.py - do not edit. */\n")
        f.write("#ifndef MA_CAT_FRAMES_H\n#define MA_CAT_FRAMES_H\n\n")
        f.write("#include <stdint.h>\n\n")
        f.write(f"#define CAT_SPRITE_W {CELL_W}\n#define CAT_SPRITE_H {CELL_H}\n")
        f.write("#define CAT_SPRITE_PALETTE 128\n\n")
        f.write("typedef struct {\n    uint16_t w;\n    uint16_t h;\n    uint16_t runs;\n    uint32_t off;\n} cat_frame_t;\n\n")
        f.write("extern const uint16_t cat_sprite_palette[CAT_SPRITE_PALETTE];\n")
        f.write("extern const uint8_t  cat_sprite_rle[];\n")
        f.write("extern const cat_frame_t cat_sprite_frames[];\n")
        f.write(f"#define CAT_SPRITE_COUNT {len(blobs)}\n\n")
        f.write("enum {\n")
        for i, (name, _) in enumerate(blobs):
            f.write(f"    CAT_FRAME_{name.upper()} = {i},\n")
        f.write("};\n\n#endif /* MA_CAT_FRAMES_H */\n")

    with open(out_c, "w") as f:
        f.write("/* Generated by tools/catgen/convert.py - do not edit. */\n")
        f.write('#include "cat_frames.h"\n\n')
        f.write("const uint16_t cat_sprite_palette[CAT_SPRITE_PALETTE] = {\n")
        for i in range(0, len(palette), 8):
            row = ", ".join(f"0x{((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3):04X}"
                            for p in palette[i:i + 8])
            f.write("    " + row + ",\n")
        f.write("};\n\n")
        f.write("const uint8_t cat_sprite_rle[] = {\n")
        for name, data in blobs:
            f.write(f"    /* {name} */\n")
            for i in range(0, len(data), 16):
                f.write("    " + ", ".join(f"0x{b:02X}" for b in data[i:i + 16]) + ",\n")
        f.write("};\n\n")
        f.write("const cat_frame_t cat_sprite_frames[CAT_SPRITE_COUNT] = {\n")
        off = 0
        for name, data in blobs:
            f.write(f"    [{ 'CAT_FRAME_' + name.upper() }] = {{ {CELL_W}, {CELL_H}, {len(data) // 2}, {off} }},\n")
            off += len(data)
        f.write("};\n")

    print(f"wrote {out_h} and {out_c}")


if __name__ == "__main__":
    main()
