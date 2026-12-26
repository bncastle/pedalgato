#!/usr/bin/env python3
"""Generates the pedalgato icon set (tray + executable) with no dependencies.

Every icon is a rounded-square badge:
  normal : blue, three white pedal bars (left / center / right)
  paused : slate, two white pause bars
  error  : red, white exclamation mark

Images are anti-aliased by 4x4 supersampling and packed as PNG-compressed
entries in a multi-resolution .ico file.
"""
import os
import struct
import zlib

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
SS = 4

PALETTES = {
    "normal": ((0x3B, 0x82, 0xF6), (0x1D, 0x4E, 0xD8)),
    "paused": ((0x64, 0x74, 0x8B), (0x33, 0x41, 0x55)),
    "error": ((0xEF, 0x44, 0x44), (0xB9, 0x1C, 0x1C)),
}


def in_round_rect(x, y, x0, y0, x1, y1, r):
    if x < x0 or x > x1 or y < y0 or y > y1:
        return False
    cx = min(max(x, x0 + r), x1 - r)
    cy = min(max(y, y0 + r), y1 - r)
    dx, dy = x - cx, y - cy
    return dx * dx + dy * dy <= r * r


def in_circle(x, y, cx, cy, r):
    dx, dy = x - cx, y - cy
    return dx * dx + dy * dy <= r * r


def in_foreground(kind, x, y):
    if kind == "normal":
        for cx in (0.285, 0.5, 0.715):
            if in_round_rect(x, y, cx - 0.07, 0.29, cx + 0.07, 0.71, 0.07):
                return True
        return False
    if kind == "paused":
        for cx in (0.365, 0.635):
            if in_round_rect(x, y, cx - 0.08, 0.28, cx + 0.08, 0.72, 0.045):
                return True
        return False
    # error: exclamation mark
    if in_round_rect(x, y, 0.42, 0.23, 0.58, 0.60, 0.08):
        return True
    return in_circle(x, y, 0.5, 0.775, 0.085)


def lerp(a, b, t):
    return a + (b - a) * t


def render(kind, size):
    """Returns RGBA bytes, top-down, non-premultiplied."""
    c1, c2 = PALETTES[kind]
    samples = SS * SS
    bg_margin = 0.035
    rows = []
    for py in range(size):
        row = bytearray()
        for px in range(size):
            acc_r = acc_g = acc_b = acc_a = 0.0
            for sy in range(SS):
                y = (py + (sy + 0.5) / SS) / size
                for sx in range(SS):
                    x = (px + (sx + 0.5) / SS) / size
                    if not in_round_rect(x, y, bg_margin, bg_margin, 1 - bg_margin,
                                         1 - bg_margin, 0.22):
                        continue
                    if in_foreground(kind, x, y):
                        r = g = b = 255.0
                    else:
                        t = (x + y) * 0.5
                        r, g, b = lerp(c1[0], c2[0], t), lerp(c1[1], c2[1], t), lerp(c1[2], c2[2], t)
                    acc_r += r
                    acc_g += g
                    acc_b += b
                    acc_a += 1.0
            if acc_a > 0:
                row += bytes((round(acc_r / acc_a), round(acc_g / acc_a),
                              round(acc_b / acc_a), round(255.0 * acc_a / samples)))
            else:
                row += b"\x00\x00\x00\x00"
        rows.append(bytes(row))
    return rows


def png_chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def encode_png(rows, size):
    raw = b"".join(b"\x00" + row for row in rows)
    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", ihdr) +
            png_chunk(b"IDAT", zlib.compress(raw, 9)) + png_chunk(b"IEND", b""))


def encode_ico(kind):
    images = [(s, encode_png(render(kind, s), s)) for s in SIZES]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = b""
    for size, blob in images:
        dim = 0 if size >= 256 else size
        entries += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(blob), offset)
        offset += len(blob)
    return header + entries + b"".join(blob for _, blob in images)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_dir = os.path.join(root, "src", "icons")
    os.makedirs(out_dir, exist_ok=True)
    for kind in ("normal", "paused", "error"):
        name = "pedalgato.ico" if kind == "normal" else f"pedalgato-{kind}.ico"
        path = os.path.join(out_dir, name)
        with open(path, "wb") as f:
            f.write(encode_ico(kind))
        print(f"wrote {os.path.relpath(path, root)} ({len(SIZES)} sizes)")


if __name__ == "__main__":
    main()
