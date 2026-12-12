#!/bin/bash
# Program the sensor control board's PSoC 6 (U300) from this Pi, through the board's
# own KitProg3 (U305) on USB, with OpenOCD (upstream 0.12, apt): write, verify, reset.
#
#   tools/board_flash.sh               flash board_fw/ece453-ctl.hex (this project's copy of
#                                      control_board_fw/release/ece453-ctl.hex)
#   tools/board_flash.sh FILE.hex      flash another image (main flash only)
#   tools/board_flash.sh --check       only ask whether the PSoC answers; nothing is written
#
# The KitProg3 runs from USB; the PSoC, the expanders and the displays need the board's
# own supply (V3P3). Unpowered, the KitProg3 still enumerates but SWD cannot reach the
# PSoC ("cannot read IDR"): this script then says "board not powered?".
# Once per Pi: sudo tools/board_setup.sh (USB access without sudo, ModemManager kept away).
# The serial port is separate: flashing works while the show reads the board.
# With more than one KitProg3/MiniProg4 plugged in, BOARD_PROBE_SERIAL=<serial> must say
# which is the input board's (2026-12-02: 1C1C13F002152400); otherwise nothing is written.
# Never use this for the chessboard control board: stock openocd cannot program its PSoC 62
# (see software/chessboard_play/release/FLASHING.txt).
# Exit: 0 done, 2 no KitProg3 / no access, 3 the PSoC does not answer, 4 programming or
# verification failed, 1 anything else. Full OpenOCD output: /tmp/board_flash.log
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(dirname "$HERE")"
LOG=/tmp/board_flash.log
SWD_KHZ="${BOARD_SWD_KHZ:-1000}"
# KitProg3 / MiniProg4 product IDs (Infineon fw-loader device list): CMSIS-DAP HID and bulk modes.
VIDPIDS="0x04b4 0xf155 0x04b4 0xf154 0x04b4 0xf166 0x04b4 0xf169 0x04b4 0xf16a 0x04b4 0xf168 0x04b4 0xf151 0x04b4 0xf152"

MODE=flash
HEX="$ROOT/board_fw/ece453-ctl.hex"
case "${1:-}" in
  --check) MODE=check;;
  -h|--help) sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'; exit 0;;
  -*) echo "board_flash: unknown option $1 (--check, --help, or a .hex file)" >&2; exit 1;;
  "") ;;
  *) HEX="$1";;
esac

die() { echo "board_flash: $2" >&2; exit "$1"; }

command -v openocd >/dev/null || die 1 "openocd is not installed (sudo apt install openocd)"
if pgrep -x openocd >/dev/null; then
  die 1 "another openocd is running (pid $(pgrep -x openocd | tr '\n' ' ')): it holds the KitProg3"
fi
# Which probe: with one KitProg3/MiniProg4 on USB, that one. With several (a teammate's
# programmer for the chessboard, say) BOARD_PROBE_SERIAL=<serial> must name the input
# board's own KitProg3: never guess, a wrong guess writes this image into another chip.
KP3_USB=""; FOUND=""; COUNT=0
for d in /sys/bus/usb/devices/*; do
  [ -f "$d/idVendor" ] || continue
  [ "$(cat "$d/idVendor")" = 04b4 ] || continue
  case "$(cat "$d/idProduct")" in
    f151|f152|f154|f155|f166|f168|f169|f16a)
      SERIAL_HERE="$(cat "$d/serial" 2>/dev/null || true)"
      COUNT=$((COUNT + 1)); FOUND="$FOUND $SERIAL_HERE($(cat "$d/product" 2>/dev/null | tr ' ' '_'))"
      if [ -z "${BOARD_PROBE_SERIAL:-}" ] || [ "$SERIAL_HERE" = "${BOARD_PROBE_SERIAL:-}" ]; then KP3_USB="$d"; fi;;
  esac
done
[ "$COUNT" -gt 0 ] || die 2 "no KitProg3 on USB: is the control board's USB cable plugged into this Pi?"
if [ -n "${BOARD_PROBE_SERIAL:-}" ] && [ -z "$KP3_USB" ]; then die 2 "no probe with serial $BOARD_PROBE_SERIAL; found:$FOUND"; fi
if [ "$COUNT" -gt 1 ] && [ -z "${BOARD_PROBE_SERIAL:-}" ]; then
  die 2 "$COUNT probes on USB:$FOUND. Name the input board's KitProg3: BOARD_PROBE_SERIAL=<serial> $0 ${1:-}"
fi
KP3_SERIAL="$(cat "$KP3_USB/serial" 2>/dev/null || true)"
DEVNODE="/dev/bus/usb/$(printf '%03d' "$(cat "$KP3_USB/busnum")")/$(printf '%03d' "$(cat "$KP3_USB/devnum")")"
if [ "$(id -u)" != 0 ] && [ ! -w "$DEVNODE" ]; then
  die 2 "no access to the KitProg3 ($DEVNODE): run once  sudo $HERE/board_setup.sh  (or run this with sudo)"
fi

if [ "$MODE" = flash ]; then
  [ -r "$HEX" ] || die 1 "no firmware image at $HEX"
  # Only main flash (0x10000000-0x100FFFFF) may be written: an image that also carries
  # supervisory-flash (0x16...) or metadata (0x90...) records is refused here.
  python3 -I - "$HEX" <<'PY' || exit 1
import sys
lo = hi = None; base = 0; data = 0
for n, line in enumerate(open(sys.argv[1]), 1):
    line = line.strip()
    if not line:
        continue
    if line[0] != ':' or len(line) < 11:
        sys.exit(f"board_flash: {sys.argv[1]} line {n} is not Intel HEX")
    raw = bytes.fromhex(line[1:])
    if sum(raw) & 0xFF:
        sys.exit(f"board_flash: {sys.argv[1]} line {n}: bad checksum")
    count, addr, kind = raw[0], int.from_bytes(raw[1:3], 'big'), raw[3]
    if kind == 4:
        base = int.from_bytes(raw[4:6], 'big') << 16
    elif kind == 2:
        base = int.from_bytes(raw[4:6], 'big') << 4
    elif kind == 0 and count:
        a = base + addr
        if a < 0x10000000 or a + count > 0x10100000:
            sys.exit(f"board_flash: {sys.argv[1]} writes {a:08X}, outside the PSoC's main flash: refused")
        lo = a if lo is None else min(lo, a); hi = max(hi or 0, a + count); data += count
if not data:
    sys.exit(f"board_flash: {sys.argv[1]} holds no data")
print(f"image {sys.argv[1]}: {data} bytes in {lo:08X}-{hi - 1:08X}")
PY
  echo "sha256 $(sha256sum "$HEX" | cut -c1-16)...  KitProg3 ${KP3_SERIAL:-?} ($(cat "$KP3_USB/idProduct"))"
  ACTION="program {$HEX} verify reset exit"
else
  ACTION="init; targets; shutdown"
fi

echo "openocd: $( [ "$MODE" = flash ] && echo "writing, verifying, resetting (about half a minute)" || echo "asking the PSoC 6" )..."
START=$(date +%s)
SERIAL_SELECT="${KP3_SERIAL:+adapter serial $KP3_SERIAL}"
timeout 180 openocd -f interface/cmsis-dap.cfg -c "cmsis-dap vid_pid $VIDPIDS" ${SERIAL_SELECT:+-c "$SERIAL_SELECT"} -c "transport select swd" \
  -f target/psoc6.cfg -c "adapter speed $SWD_KHZ" -c "$ACTION" >"$LOG" 2>&1
STATUS=$?
SECONDS_TAKEN=$(( $(date +%s) - START ))

if grep -q "unable to find a matching CMSIS-DAP device" "$LOG"; then
  die 2 "OpenOCD could not open the KitProg3 (access? run once: sudo $HERE/board_setup.sh). Log: $LOG"
fi
if grep -q -E "cannot read IDR|Error connecting DP|Failed to connect|DAP init failed" "$LOG"; then
  die 3 "the KitProg3 answers but the PSoC 6 does not: board not powered? (the board needs its own supply; USB powers only the KitProg3). Log: $LOG"
fi
if [ "$MODE" = check ]; then
  if [ "$STATUS" = 0 ]; then
    echo "the PSoC 6 answers:"
    grep -E "^ *[0-9]\*? +psoc6\.cpu" "$LOG" | sed 's/^/  /'
    exit 0
  fi
  die 1 "openocd failed (exit $STATUS). Log: $LOG"
fi
if [ "$STATUS" = 0 ] && grep -q "Verified OK" "$LOG"; then
  echo "flashed and verified in ${SECONDS_TAKEN} s; the board restarted with $(basename "$HEX")"
  echo "see its lines:  python3 $HERE/board_console.py --selftest"
  exit 0
fi
[ "$STATUS" = 124 ] && die 4 "openocd took longer than 180 s and was stopped. Log: $LOG"
tail -n 8 "$LOG" >&2
die 4 "programming or verification failed (openocd exit $STATUS). Log: $LOG"
