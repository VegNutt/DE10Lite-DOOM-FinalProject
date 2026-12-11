#!/bin/bash
# Build + run the LiteX Verilator model of the DE10-Lite DOOM SoC (hw/soc.py --sim).
#
# Usage: sim/litex/run_sim.sh [--ram-init <bin>] [--timeout <sec>] [--until <regex>] [--grace <sec>]
#                             [--log <file>] [--fb-dump <file>] [--fb-every <n>] [--clean] [-- extra soc.py args]
#   --ram-init  firmware .bin loaded into SDRAM at main_ram base (BIOS jumps to it, SDRAM test skipped)
#   --timeout   wall-clock limit in seconds (default 1200)
#   --until     stop (after --grace seconds) when the console log matches this regex (default 'litex.{0,12}>' (ANSI-safe))
#   --log       console log copy (default <root>/build/l3/bios.log)
#   --l3        launch via sim/litex/soc_l3.py: adds '[L3 START|FRAME|EXIT|STOP]' event lines (ctrl_scratch frame
#               events, cycle counts) and stops the sim L3_STOP_AFTER cycles after frame L3_STOP_FRAME (see soc_l3.py)
#   --png       with --fb-dump: convert the last dumped frame to this PNG after the run
#   --fb-dump   latest VGA frame dump (raw RGBA with header; convert with capture_fb.py)
# Build dir: ~/build/de10lite_doom/litex_sim   Cores: Verilator -j4, --threads 1.
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
export PATH="$HOME/.local/bin:$HOME/tools/xpack-riscv-none-elf-gcc-15.2.0-1/bin:$PATH"
source "$HOME/tools/litex-venv/bin/activate"

BUILD="$HOME/build/de10lite_doom/litex_sim"
TIMEOUT=1200; UNTIL='litex.{0,12}>'; GRACE=2; RAMINIT=""; CLEAN=0
L3=0; LOG="$ROOT/build/l3/bios.log"; FBDUMP=""; PNG=""; FBEVERY=1; EXTRA=()
while [ $# -gt 0 ]; do
  case "$1" in
    --ram-init) RAMINIT="$2"; shift 2;;
    --timeout)  TIMEOUT="$2"; shift 2;;
    --until)    UNTIL="$2"; shift 2;;
    --grace)    GRACE="$2"; shift 2;;
    --log)      LOG="$2"; shift 2;;
    --fb-dump)  FBDUMP="$2"; shift 2;;
    --png)      PNG="$2"; shift 2;;
    --fb-every) FBEVERY="$2"; shift 2;;
    --clean)    CLEAN=1; shift;;
    --l3)       L3=1; shift;;
    --) shift; EXTRA=("$@"); break;;
    *) echo "unknown option $1" >&2; exit 2;;
  esac
done
[ "$CLEAN" = 1 ] && rm -rf "$BUILD"
mkdir -p "$BUILD" "$(dirname "$LOG")"
WLOG="$HOME/build/de10lite_doom/run_sim.console.log"
: > "$WLOG"

# headless capture shim
SHIM="$BUILD/libsdldump.so"
if [ ! -f "$SHIM" ] || [ "$HERE/sdl_dump.c" -nt "$SHIM" ]; then
  gcc -shared -fPIC -O2 -o "$SHIM" "$HERE/sdl_dump.c" -ldl || exit 3
fi
export SDL_VIDEODRIVER=dummy
export LD_PRELOAD="$SHIM"
[ -n "$FBDUMP" ] && { export FB_DUMP_PATH="$FBDUMP"; export FB_DUMP_EVERY="$FBEVERY"; }

ARGS=(--sim --output-dir "$BUILD" --non-interactive --jobs 4 --threads 1 --opt-level O2)
[ -n "$RAMINIT" ] && ARGS+=(--ram-init "$RAMINIT")
ARGS+=("${EXTRA[@]}")

T0=$(date +%s)
SOCPY="$ROOT/hw/soc.py"; [ "$L3" = 1 ] && SOCPY="$HERE/soc_l3.py"
setsid python3 "$SOCPY" "${ARGS[@]}" < /dev/null > "$WLOG" 2>&1 &
PID=$!
RC=timeout
while kill -0 $PID 2>/dev/null; do
  if grep -aqE "$UNTIL" "$WLOG" 2>/dev/null; then RC=matched; sleep "$GRACE"; break; fi
  if [ $(( $(date +%s) - T0 )) -ge "$TIMEOUT" ]; then RC=timeout; break; fi
  sleep 2
done
kill -0 $PID 2>/dev/null || { [ "$RC" = timeout ] && RC=exited; }
# stop the whole process group (python + verilator sim)
kill -TERM -- -$PID 2>/dev/null; sleep 1; kill -KILL -- -$PID 2>/dev/null
cp "$WLOG" "$LOG"
if [ -n "$PNG" ] && [ -n "$FBDUMP" ] && [ -f "$FBDUMP" ]; then
  python3 "$HERE/capture_fb.py" "$FBDUMP" "$PNG"
fi
echo "[run_sim] result=$RC elapsed=$(( $(date +%s) - T0 ))s log=$LOG"
[ "$RC" = matched ] && exit 0
[ "$RC" = exited ] && exit 0
exit 1
