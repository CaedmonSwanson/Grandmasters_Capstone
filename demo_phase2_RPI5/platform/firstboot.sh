#!/bin/sh
# ECE453 phase 2 / Raspberry Pi 5 one-time installer.
# Staged on the boot partition by tools/stage_card.py and run once, as root,
# through systemd.run on the EXISTING Pi 5 system (the same mechanism that
# installed the earlier CRT demo). It installs the project next to the old
# demo, builds it, points desktop autostart at it and sets the Ethernet link
# address. The old demo, its display tools and the desktop colour encoder are
# left in place; only the old demo's autostart entry is set aside.
# Everything is logged to /boot/firmware/ece453-phase2-firstboot.log.
set -u
BOOT=/boot/firmware
LOG=$BOOT/ece453-phase2-firstboot.log
STATUS=$BOOT/ece453-phase2-status.txt
USER_NAME=capstone
HOME_DIR=/home/$USER_NAME
DEST=$HOME_DIR/Desktop/demo_phase2_RPI5
OLD=$HOME_DIR/Desktop/ece453_demo_pi5/chess_engine
mount -o remount,rw / 2>/dev/null
mount -o remount,rw $BOOT 2>/dev/null
exec >> "$LOG" 2>&1
echo "=== ECE453 phase 2 Pi 5 first boot $(date -Iseconds) ==="

# Disarm first so a failure can never become a reboot loop.
python3 - <<'PY'
from pathlib import Path
path = Path('/boot/firmware/cmdline.txt')
tokens = [w for w in path.read_text().split()
          if not w.startswith(('systemd.run=', 'systemd.run_success_action=', 'systemd.run_failure_action='))
          and w != 'systemd.unit=kernel-command-line.target']
path.write_text(' '.join(tokens) + '\n')
PY
sync
echo "INSTALLING $(date -Iseconds)" > "$STATUS"
problems=""
note() { echo "PROBLEM: $1"; problems="$problems; $1"; }

if ! grep -aq 'Raspberry Pi 5' /proc/device-tree/model; then
    echo "This installer is for a Raspberry Pi 5; found: $(tr -d '\0' < /proc/device-tree/model)"
    echo "WRONG DEVICE $(date -Iseconds)" > "$STATUS"; sync; exit 0
fi
id "$USER_NAME" >/dev/null 2>&1 || { echo "NO USER $USER_NAME $(date -Iseconds)" > "$STATUS"; sync; exit 0; }

# --- project ------------------------------------------------------------------
cd $BOOT
if ! sha256sum -c ece453-phase2-rpi5.tar.gz.sha256; then
    note "project archive checksum mismatch"
else
    if [ -e "$DEST" ]; then
        # A re-install keeps the previous copy rather than overwriting anything.
        mv "$DEST" "$DEST.before-$(date +%Y%m%d-%H%M%S)" || note "could not set the previous copy aside"
    fi
    mkdir -p "$DEST" && tar -xzf ece453-phase2-rpi5.tar.gz -C "$DEST" --no-same-owner || note "extracting the project failed"
fi
# Stockfish 17.1 (ARM64) is already on this Pi from the earlier demo.
if [ -x "$OLD/opponents/vendor/stockfish-17.1/stockfish" ] && [ ! -e "$DEST/opponents/vendor/stockfish-17.1/stockfish" ]; then
    mkdir -p "$DEST/opponents/vendor/stockfish-17.1"
    ln -s "$OLD/opponents/vendor/stockfish-17.1/stockfish" "$DEST/opponents/vendor/stockfish-17.1/stockfish"
fi
[ -x "$DEST/opponents/vendor/stockfish-17.1/stockfish" ] || note "no Stockfish found at the earlier demo's path"

# --- desktop autostart: phase 2 instead of the earlier demo (reversible) ------
AUTO=$HOME_DIR/.config/autostart
mkdir -p "$AUTO"
if [ -f "$AUTO/ece453-demo.desktop" ]; then
    mv "$AUTO/ece453-demo.desktop" "$AUTO/ece453-demo.desktop.set-aside-by-phase2"
fi
cat > "$AUTO/ece453-phase2.desktop" <<CONF
[Desktop Entry]
Type=Application
Name=ECE453 phase 2 primary display
Exec=/usr/bin/python3 "$DEST/platform/phase2_launcher.py"
Terminal=false
CONF
chown -R "$USER_NAME:$USER_NAME" "$HOME_DIR/Desktop/demo_phase2_RPI5" "$AUTO"

# --- direct Ethernet link to the Pi 3B+ secondary (10.45.3.3) -----------------
# Wi-Fi stays the default route; this profile only names the cable's subnet.
if [ ! -f /etc/NetworkManager/system-connections/ece453-link.nmconnection ]; then
cat > /etc/NetworkManager/system-connections/ece453-link.nmconnection <<'CONF'
[connection]
id=ece453-link
type=ethernet
interface-name=eth0
autoconnect=true
autoconnect-priority=10

[ipv4]
method=manual
address1=10.45.3.5/24
never-default=true

[ipv6]
method=link-local
CONF
chmod 600 /etc/NetworkManager/system-connections/ece453-link.nmconnection
fi

# --- "crt": the live frame-rate monitor as a terminal command ------------------
if [ -f "$DEST/tools/crt.py" ]; then
    chmod +x "$DEST/tools/crt.py"
    ln -sf "$DEST/tools/crt.py" /usr/local/bin/crt
fi

# --- build --------------------------------------------------------------------
if [ -f "$DEST/Makefile" ]; then
    echo "--- build started $(date -Iseconds) ---"
    if runuser -u "$USER_NAME" -- env HOME="$HOME_DIR" sh -c "cd '$DEST' && make -j4 all" ; then
        echo "--- build finished $(date -Iseconds) ---"
        runuser -u "$USER_NAME" -- env HOME="$HOME_DIR" sh -c "cd '$DEST' && make check_link" || note "link self-test failed"
        ldd "$DEST/build/phase2_primary" || true
        printf 'uci\nquit\n' | "$DEST/opponents/vendor/stockfish-17.1/stockfish" | head -3 || note "Stockfish did not answer"
    else
        note "build failed (see above)"
    fi
fi
free -m; df -h / | tail -1
if [ -x "$DEST/build/phase2_primary" ] && [ -x "$DEST/build/live_game_worker" ] && [ -z "$problems" ]; then
    echo "READY $(date -Iseconds)" > "$STATUS"
elif [ -x "$DEST/build/phase2_primary" ]; then
    echo "READY WITH NOTES $(date -Iseconds)$problems" > "$STATUS"
else
    echo "NOT BUILT $(date -Iseconds)$problems" > "$STATUS"
    # Without a working build, give the CRT back to the earlier demo.
    rm -f "$AUTO/ece453-phase2.desktop"
    [ -f "$AUTO/ece453-demo.desktop.set-aside-by-phase2" ] && mv "$AUTO/ece453-demo.desktop.set-aside-by-phase2" "$AUTO/ece453-demo.desktop"
fi
sync
echo "=== first boot finished $(date -Iseconds): $(cat "$STATUS") ==="
exit 0
