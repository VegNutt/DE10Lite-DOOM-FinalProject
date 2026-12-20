#!/usr/bin/env python3
"""mkimage.py - build the flat main_ram image shared by the L2 ISA simulator and litex_sim (C).

Layout (offsets from main_ram base): fw.bin at fw_base, [u32 little-endian WAD length][WAD bytes] at wad_base.
The output file is zero-filled between them and ends with the WAD.  Addresses come from config/memmap.json.
"""
import argparse, json, struct, sys


def num(x):
    return int(x, 0) if isinstance(x, str) else int(x)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--fw", required=True)
    ap.add_argument("--wad", required=True)
    ap.add_argument("--memmap", default="config/memmap.json")
    ap.add_argument("-o", "--output", required=True)
    args = ap.parse_args()

    memmap = json.load(open(args.memmap, encoding="utf-8"))
    ram_base, ram_size = num(memmap["main_ram"]["base"]), num(memmap["main_ram"]["size"])
    firmware_offset, wad_offset = num(memmap["fw_base"]) - ram_base, num(memmap["wad_base"]) - ram_base
    wad_max, heap_base = num(memmap["wad_max"]), num(memmap["heap_base"]) - ram_base
    fw = open(args.fw, "rb").read()
    wad = open(args.wad, "rb").read()
    if firmware_offset < 0 or firmware_offset + len(fw) > heap_base:
        sys.exit("mkimage: firmware (%d bytes) does not fit between fw_base and heap_base" % len(fw))
    if len(wad) > wad_max - 4:
        sys.exit("mkimage: WAD (%d bytes) exceeds wad_max" % len(wad))
    end = wad_offset + 4 + len(wad)
    if end > ram_size:
        sys.exit("mkimage: image exceeds main_ram")
    image = bytearray(end)
    image[firmware_offset:firmware_offset + len(fw)] = fw
    image[wad_offset:wad_offset + 4] = struct.pack("<I", len(wad))
    image[wad_offset + 4:end] = wad
    open(args.output, "wb").write(image)
    print("mkimage: %s  fw=%d B @+0x%x  wad=%d B @+0x%x  total=%d B" % (args.output, len(fw), firmware_offset, len(wad), wad_offset, len(image)))


if __name__ == "__main__":
    main()
