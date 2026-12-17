#!/bin/bash
# Build fbtest.bin (rv32im bare metal, linked at main_ram base). Output dir: $1 (default ~/build/de10lite_doom/fbtest)
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
export PATH="$HOME/tools/xpack-riscv-none-elf-gcc-15.2.0-1/bin:$PATH"
OUT="${1:-$HOME/build/de10lite_doom/fbtest}"; mkdir -p "$OUT"
python3 "$ROOT/tools/gen_memmap.py" >/dev/null
riscv-none-elf-gcc -march=rv32im -mabi=ilp32 -O2 -ffreestanding -nostdlib -I"$ROOT/sw/include" \
  -T "$HERE/link.ld" -o "$OUT/fbtest.elf" "$HERE/start.S" "$HERE/fbtest.c" || exit 1
riscv-none-elf-objcopy -O binary "$OUT/fbtest.elf" "$OUT/fbtest.bin"
ls -l "$OUT/fbtest.bin"
