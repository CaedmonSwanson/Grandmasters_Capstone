#!/bin/bash
# Once per Pi, as root: get this Pi ready for the sensor control board's KitProg3 (USB).
#
#   sudo tools/board_setup.sh [USER]      (USER: who runs the show and the tools; default:
#                                          the user who called sudo)
#
# 1. A udev rule, /etc/udev/rules.d/61-ece453-kitprog3.rules, for every KitProg3/MiniProg4
#    product ID: ModemManager leaves its serial port alone (ENV{ID_MM_DEVICE_IGNORE}="1"; it
#    would otherwise probe the port with AT commands), its CMSIS-DAP interface belongs to
#    group plugdev, so OpenOCD (tools/board_flash.sh) runs without sudo, and its serial port
#    stays in group dialout. (Debian's 60-openocd.rules lists no 04b4:f155, and its generic
#    "*CMSIS-DAP*" rule hands the KitProg3's serial port to plugdev; this file runs after it.)
# 2. Checks that USER is in groups dialout (the serial port) and plugdev (the rule above),
#    and adds them if not (takes effect at USER's next login / service start).
# Run again any time: it only changes what differs. Undo: delete the rules file, run
# udevadm control --reload-rules, and replug the board.
set -euo pipefail
[ "$(id -u)" = 0 ] || { echo "board_setup: run with sudo" >&2; exit 1; }
USER_NAME="${1:-${SUDO_USER:-}}"
[ -n "$USER_NAME" ] && id "$USER_NAME" >/dev/null 2>&1 || { echo "board_setup: which user? sudo $0 USER" >&2; exit 1; }
RULES=/etc/udev/rules.d/61-ece453-kitprog3.rules
OLD_RULES=/etc/udev/rules.d/60-ece453-kitprog3.rules   # this script's first version (2026-11-17)
# Infineon's fw-loader device list: f154/f155 KitProg3 (HID/bulk), f166/f168/f169/f16a other
# KitProg3 modes, f151/f152 MiniProg4.
PIDS="f151 f152 f154 f155 f166 f168 f169 f16a"

TMP="$(mktemp)"
{
  echo "# ECE453 control board: its KitProg3 (Infineon/Cypress 04b4). Written by tools/board_setup.sh."
  echo "# ModemManager must not probe the USB-UART; OpenOCD may use the CMSIS-DAP interface"
  echo "# without root (group plugdev, as Debian's 60-openocd.rules does for other probes)."
  for pid in $PIDS; do
    echo "ATTRS{idVendor}==\"04b4\", ATTRS{idProduct}==\"$pid\", ENV{ID_MM_DEVICE_IGNORE}=\"1\""
    echo "SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04b4\", ATTR{idProduct}==\"$pid\", MODE=\"0660\", GROUP=\"plugdev\", TAG+=\"uaccess\""
    echo "SUBSYSTEM==\"tty\", ATTRS{idVendor}==\"04b4\", ATTRS{idProduct}==\"$pid\", MODE=\"0660\", GROUP=\"dialout\""
  done
} >"$TMP"
if cmp -s "$TMP" "$RULES" 2>/dev/null; then
  echo "board_setup: $RULES is up to date"
  rm -f "$TMP"
else
  install -m 644 "$TMP" "$RULES"
  rm -f "$TMP"
  echo "board_setup: wrote $RULES"
fi
if [ -f "$OLD_RULES" ]; then rm -f "$OLD_RULES"; echo "board_setup: removed the older $OLD_RULES"; fi
udevadm control --reload-rules
udevadm trigger --action=change --subsystem-match=usb --attr-match=idVendor=04b4
udevadm trigger --action=change --subsystem-match=tty
udevadm settle --timeout=10 || true

for group in dialout plugdev; do
  if id -nG "$USER_NAME" | tr ' ' '\n' | grep -qx "$group"; then
    echo "board_setup: $USER_NAME is in group $group"
  else
    usermod -aG "$group" "$USER_NAME"
    echo "board_setup: added $USER_NAME to group $group (effective at the next login / service start)"
  fi
done

# What the rules did, on the board that is plugged in now.
found=0
for d in /sys/bus/usb/devices/*; do
  [ -f "$d/idVendor" ] && [ "$(cat "$d/idVendor")" = 04b4 ] || continue
  case " $PIDS " in *" $(cat "$d/idProduct") "*) ;; *) continue;; esac
  found=1
  node="/dev/bus/usb/$(printf '%03d' "$(cat "$d/busnum")")/$(printf '%03d' "$(cat "$d/devnum")")"
  echo "board_setup: KitProg3 $(cat "$d/serial" 2>/dev/null || echo '?') (04b4:$(cat "$d/idProduct")): $(stat -c '%A %G' "$node") $node"
done
for tty in /dev/serial/by-id/*KitProg3*; do
  [ -e "$tty" ] || continue
  real="$(readlink -f "$tty")"
  ignore="$(udevadm info --query=property --name="$real" | sed -n 's/^ID_MM_DEVICE_IGNORE=//p')"
  echo "board_setup: $real ($(stat -c '%G %a' "$real")): ModemManager ignore=${ignore:-not set}"
  [ "$ignore" = 1 ] || { echo "board_setup: the ModemManager ignore flag did not apply to $real" >&2; exit 1; }
  [ "$(stat -c '%G' "$real")" = dialout ] || echo "board_setup: note: $real is in group $(stat -c '%G' "$real"), not dialout" >&2
done
[ "$found" = 1 ] || echo "board_setup: no KitProg3 plugged in now; the rule applies when one is."
echo "board_setup: done"
