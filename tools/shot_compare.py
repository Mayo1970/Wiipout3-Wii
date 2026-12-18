#!/usr/bin/env python3
"""Compares wiipout3-replay shots (REF_DIR/NAME.ppm) with raw Dolphin XFB dumps (DUMP_DIR/NAME.png).
The dump must be 4:3 at 480 lines, placed as src/wii/video.c does; OUT_DIR/NAME.png shows ref, Wii, diff."""
import argparse
import struct
import sys
import zlib
from pathlib import Path


def read_ppm(path):
    data = path.read_bytes()
    fields, pos = [], 0
    while len(fields) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    if fields[0] != b"P6" or fields[3] != b"255":
        raise ValueError(f"{path}: not an 8-bit P6 file")
    w, h = int(fields[1]), int(fields[2])
    pixels = data[pos + 1:pos + 1 + w * h * 3]
    if len(pixels) != w * h * 3:
        raise ValueError(f"{path}: short file")
    return w, h, pixels


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def read_png(path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG file")
    pos, idat, header = 8, b"", None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat += body
        pos += 12 + length
    w, h, depth, colour, _, _, interlace = header
    if depth != 8 or colour not in (2, 6) or interlace:
        raise ValueError(f"{path}: only 8-bit, non-interlaced RGB or RGBA is read")
    bpp = 3 if colour == 2 else 4
    raw, stride = zlib.decompress(idat), w * bpp
    out, prev = bytearray(), bytearray(stride)
    for y in range(h):
        kind, row = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            row[i] = (row[i] + (0, a, b, (a + b) >> 1, paeth(a, b, c))[kind]) & 255
        out += row if bpp == 3 else bytes(v for i, v in enumerate(row) if i % 4 != 3)
        prev = row
    return w, h, bytes(out)


def write_png(path, w, h, rgb):
    rows = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def rgb565(v):
    """The Wii shows the picture as an RGB565 texture; Dolphin widens it by bit copy."""
    r, g, b = v[0] >> 3, v[1] >> 2, v[2] >> 3
    return (r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2)


def compare(ref_path, dump_path, out_path, threshold):
    w, h, ref = read_ppm(ref_path)
    dw, dh, dump = read_png(dump_path)
    if max(ref) - min(ref) <= threshold:
        raise ValueError(f"{ref_path}: blank reference, choose a frame with a picture")
    sheet = bytearray(w * 3 * h * 3)
    off = exact = worst = 0
    # As draw_picture: a picture's field lines map 1:1 to the mode's, else it fills the height.
    field_lines = h // 2 if h > 288 else h
    ph = min(dh, 2 * field_lines)
    y0 = (dh - ph) / 2
    for y in range(h):
        sy = int(y0 + (y + 0.5) * ph / h)
        for x in range(w):
            sx = (2 * x + 1) * dw // (2 * w)
            want = rgb565(ref[(y * w + x) * 3:(y * w + x) * 3 + 3])
            got = tuple(dump[(sy * dw + sx) * 3:(sy * dw + sx) * 3 + 3])
            diff = max(abs(a - b) for a, b in zip(want, got))
            worst = max(worst, diff)
            exact += diff == 0
            off += diff > threshold
            mark = (255, 0, 255) if diff > threshold else (96, 96, 96) if diff else (0, 0, 0)
            row = y * w * 3 * 3
            for n, colour in enumerate((want, got, mark)):
                at = row + (n * w + x) * 3
                sheet[at:at + 3] = bytes(colour)
    write_png(out_path, w * 3, h, bytes(sheet))
    return w, h, dw, dh, 100.0 * off / (w * h), 100.0 * exact / (w * h), worst


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("ref_dir", type=Path)
    parser.add_argument("dump_dir", type=Path)
    parser.add_argument("out_dir", type=Path)
    parser.add_argument("names", nargs="+")
    parser.add_argument("--threshold", type=int, default=24, help="channel difference that counts as off")
    parser.add_argument("--limit", type=float, default=2.0, help="percent of pixels off that fails a shot")
    args = parser.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)
    bad = 0
    print(f"{'shot':<10} {'picture':>9} {'dump':>9} {'off':>7} {'exact':>7} {'max':>4}")
    for name in args.names:
        ref, dump = args.ref_dir / f"{name}.ppm", args.dump_dir / f"{name}.png"
        if not ref.is_file() or not dump.is_file():
            print(f"{name:<10} missing {ref if not ref.is_file() else dump}")
            bad += 1
            continue
        w, h, dw, dh, off, exact, worst = compare(ref, dump, args.out_dir / f"{name}.png", args.threshold)
        fail = off > args.limit
        bad += fail
        print(f"{name:<10} {w:>4}x{h:<4} {dw:>4}x{dh:<4} {off:>6.2f}% {exact:>6.2f}% {worst:>4}{'  FAIL' if fail else ''}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
