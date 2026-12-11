#!/usr/bin/env python3
"""Convert a litex_sim VGA frame dump (written by sdl_dump.c via run_sim.sh --fb-dump) to PNG.

  capture_fb.py [--fix-sim-video] [--expand-replicate] <frame.raw> <out.png>

  --fix-sim-video      undo the litex_sim video-module line offset: litex/build/sim/core/modules/video/video.c sets the
                       row pointer *before* incrementing y at the end of each active line, so active line k+1 is stored
                       in row k (line 0 is overwritten by line 1) and the last row is never written.  The fix moves every
                       row down by one and makes row 0 black; true line 0 is not recoverable (it must be black/letterbox
                       to compare against a reference).
  --expand-replicate   expand the 5/6/5-bit pad values to 8 bit by bit replication (v | v>>5 for R,B; v | v>>6 for G),
                       the same way as the PC reference (L1) writes RGB565 to PNG.  The pads carry v<<3 / v<<2 because
                       LiteX VideoFrameBuffer (litex/soc/cores/video.py, depth 16) pads the low bits with zeros; this
                       is gateware and is identical on the board.
"""
import struct
import sys
import zlib


def read_raw(path):
    with open(path, "rb") as f:
        hdr = f.readline().split()
        if len(hdr) < 3 or hdr[0] != b"FB1":
            raise SystemExit("bad header in %s" % path)
        w, h = int(hdr[1]), int(hdr[2])
        frame = int(hdr[3]) if len(hdr) > 3 else 0
        data = f.read(w * h * 4)
    if len(data) != w * h * 4:
        raise SystemExit("short frame data")
    return w, h, frame, data


def write_png(path, w, h, rgba):
    rows = []
    for y in range(h):
        row = rgba[y * w * 4:(y + 1) * w * 4]
        rgb = bytearray(w * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = row[0::4], row[1::4], row[2::4]
        rows.append(b"\x00" + bytes(rgb))
    raw = b"".join(rows)

    def chunk(tag, body):
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def fix_rows(w, h, data):
    row = w * 4
    return bytes(row) + data[:(h - 1) * row]   # row 0 black, rows 1..h-1 = captured rows 0..h-2


def expand_replicate(data):
    out = bytearray(data)
    for i in range(0, len(out), 4):
        r, g, b = out[i], out[i + 1], out[i + 2]
        out[i], out[i + 1], out[i + 2] = r | (r >> 5), g | (g >> 6), b | (b >> 5)
    return bytes(out)


def main(argv):
    argv = list(argv)
    fix = "--fix-sim-video" in argv
    rep = "--expand-replicate" in argv
    argv = [a for a in argv if not a.startswith("--")]
    if len(argv) != 3:
        print(__doc__)
        return 2
    w, h, frame, data = read_raw(argv[1])
    if fix:
        data = fix_rows(w, h, data)
    if rep:
        data = expand_replicate(data)
    write_png(argv[2], w, h, data)
    px = [data[i:i + 3] for i in range(0, len(data), 4)]
    uniq = len(set(px))
    nonblack = sum(1 for p in px if p != b"\x00\x00\x00")
    print("%s: %dx%d frame#%d colours=%d nonblack=%d" % (argv[2], w, h, frame, uniq, nonblack))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
