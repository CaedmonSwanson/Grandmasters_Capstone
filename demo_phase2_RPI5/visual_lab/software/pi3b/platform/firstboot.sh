#!/bin/sh
# ECE453 phase 2 / Raspberry Pi 3B+ one-time installer.
# Staged on the boot partition by tools/stage_card.py and run once, as root,
# through systemd.run on a FRESH Raspberry Pi OS (bookworm, 64-bit, desktop).
# It needs no network. It creates the user, lets the development Mac in over
# SSH, selects the X11 desktop with autologin, installs the project and builds it.
#
# The Pi then starts in its DESKTOP, with the CRT's mode and colours applied and
# nothing covering it, so the user can join Wi-Fi. The show is a later, separate
# step: "make show-mode" in the project (a service, no desktop).
# Everything is logged to /boot/firmware/ece453-phase2-firstboot.log, and the
# main steps are written on the CRT's console while it runs.
set -u
BOOT=/boot/firmware
LOG=$BOOT/ece453-phase2-firstboot.log
STATUS=$BOOT/ece453-phase2-status.txt
USER_NAME=capstone
HOME_DIR=/home/$USER_NAME
DEST=$HOME_DIR/Desktop/demo_phase2_RPI3B
# Where this Pi lives. The image ships a UK keyboard and London time, and keeps
# Wi-Fi switched off until a country is set.
KEYBOARD=us
TIMEZONE=America/Chicago
WIFI_COUNTRY=US
mount -o remount,rw / 2>/dev/null
mount -o remount,rw $BOOT 2>/dev/null
exec >> "$LOG" 2>&1
echo "=== ECE453 phase 2 Pi 3B+ first boot $(date -Iseconds) ==="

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
# Progress for whoever watches the CRT: the boot splash would hide the console.
plymouth quit 2>/dev/null
say() { echo "--- $1"; echo "ECE453: $1" > /dev/tty1 2>/dev/null; }
say "setting up this Pi for the second CRT. About ten minutes; it restarts by itself."

if ! grep -aq 'Raspberry Pi 3' /proc/device-tree/model; then
    echo "This installer is for a Raspberry Pi 3; found: $(tr -d '\0' < /proc/device-tree/model)"
    echo "WRONG DEVICE $(date -Iseconds)" > "$STATUS"; sync; exit 0
fi

# --- user -------------------------------------------------------------------
HASH=""
[ -f $BOOT/ece453-user.txt ] && HASH=$(sed -n '1p' $BOOT/ece453-user.txt | tr -d '\r\n')
if id "$USER_NAME" >/dev/null 2>&1; then
    echo "User $USER_NAME already exists"
elif [ -n "$HASH" ] && [ -x /usr/lib/userconf-pi/userconf ]; then
    /usr/lib/userconf-pi/userconf "$USER_NAME" "$HASH" || note "userconf failed"
elif [ -n "$HASH" ]; then
    useradd -m -s /bin/bash -G sudo,video,audio,input,render,gpio,dialout,plugdev,netdev "$USER_NAME" && \
        echo "$USER_NAME:$HASH" | chpasswd -e || note "useradd failed"
else
    note "no password hash staged (ece453-user.txt); user not created"
fi
rm -f $BOOT/ece453-user.txt
id "$USER_NAME" >/dev/null 2>&1 || { echo "NO USER $(date -Iseconds)" > "$STATUS"; sync; exit 0; }
# sudo without a password, as the image gives its first user (the deploy tools rely on it).
if ! grep -qs "^$USER_NAME .*NOPASSWD" /etc/sudoers.d/*; then
    echo "$USER_NAME ALL=(ALL) NOPASSWD: ALL" > /etc/sudoers.d/010_ece453-nopasswd
    chmod 440 /etc/sudoers.d/010_ece453-nopasswd
    visudo -cf /etc/sudoers.d/010_ece453-nopasswd >/dev/null || { rm -f /etc/sudoers.d/010_ece453-nopasswd; note "sudoers entry rejected"; }
fi

# --- SSH: the development Mac's public key --------------------------------------
systemctl enable ssh >/dev/null 2>&1 || note "could not enable ssh"
if [ -s $BOOT/ece453-authorized_keys ]; then
    install -d -m 700 -o "$USER_NAME" -g "$USER_NAME" "$HOME_DIR/.ssh"
    touch "$HOME_DIR/.ssh/authorized_keys"
    while IFS= read -r key; do
        if [ -n "$key" ] && ! grep -qxF "$key" "$HOME_DIR/.ssh/authorized_keys"; then
            echo "$key" >> "$HOME_DIR/.ssh/authorized_keys"
        fi
    done < $BOOT/ece453-authorized_keys
    chmod 600 "$HOME_DIR/.ssh/authorized_keys"
    chown "$USER_NAME:$USER_NAME" "$HOME_DIR/.ssh/authorized_keys"
    echo "SSH: $(wc -l < "$HOME_DIR/.ssh/authorized_keys") key(s) accepted for $USER_NAME"
else
    note "no SSH key staged (ece453-authorized_keys)"
fi
echo ece453-pi3b > /etc/hostname
sed -i 's/^127\.0\.1\.1.*/127.0.1.1\tece453-pi3b/' /etc/hosts
grep -q '^127\.0\.1\.1' /etc/hosts || printf '127.0.1.1\tece453-pi3b\n' >> /etc/hosts

# --- keyboard, clock, Wi-Fi rules -------------------------------------------------
rm -f /etc/console-setup/cached_*
sed -i "s/^XKBLAYOUT=.*/XKBLAYOUT=\"$KEYBOARD\"/" /etc/default/keyboard || note "keyboard layout not set"
if [ -f "/usr/share/zoneinfo/$TIMEZONE" ]; then
    ln -sf "/usr/share/zoneinfo/$TIMEZONE" /etc/localtime && echo "$TIMEZONE" > /etc/timezone
else
    note "unknown time zone $TIMEZONE"
fi
# The image's own tool: the country goes on the kernel command line and the radio is unblocked.
raspi-config nonint do_wifi_country "$WIFI_COUNTRY" || note "could not set the Wi-Fi country"
rfkill unblock wifi 2>/dev/null

# --- desktop autologin ---------------------------------------------------------
# The image's own tool sets desktop autologin for this user. The session keys in
# lightdm.conf are left as shipped: on a Pi 3 its fallback test already selects
# the X11 session (LXDE-pi-x), which is what the CRT tooling was proven on.
cp -p /etc/lightdm/lightdm.conf /etc/lightdm/lightdm.conf.ece453-before-phase2 2>/dev/null
SUDO_USER="$USER_NAME" raspi-config nonint do_boot_behaviour B4 || note "raspi-config could not set desktop autologin"
grep -q "^autologin-user=$USER_NAME\$" /etc/lightdm/lightdm.conf || \
    sed -i "s/^#\\?autologin-user=.*/autologin-user=$USER_NAME/" /etc/lightdm/lightdm.conf
grep -q "^autologin-user=$USER_NAME\$" /etc/lightdm/lightdm.conf || note "lightdm autologin user not set"
systemctl set-default graphical.target >/dev/null 2>&1 || note "could not select the graphical target"
# Known VC4 quirk on this model: the hardware-cursor path crashed Xorg.
mkdir -p /etc/X11/xorg.conf.d
cat > /etc/X11/xorg.conf.d/98-ece453-swcursor.conf <<'CONF'
# Work around observed vc4_plane_atomic_async_update hardware-cursor crash.
Section "OutputClass"
  Identifier "ECE453 VC4 software cursor"
  MatchDriver "vc4"
  Option "SWcursor" "true"
EndSection
CONF

# --- direct Ethernet link to the Pi 5 master (10.45.3.5) ----------------------
mkdir -p /etc/NetworkManager/system-connections
cat > /etc/NetworkManager/system-connections/ece453-link.nmconnection <<'CONF'
[connection]
id=ece453-link
type=ethernet
interface-name=eth0
autoconnect=true
autoconnect-priority=10

[ipv4]
method=manual
address1=10.45.3.3/24
never-default=true

[ipv6]
method=link-local
CONF
chmod 600 /etc/NetworkManager/system-connections/ece453-link.nmconnection

# --- project ------------------------------------------------------------------
cd $BOOT
if ! sha256sum -c ece453-phase2-rpi3b.tar.gz.sha256; then
    note "project archive checksum mismatch"
elif [ -e "$DEST" ]; then
    note "$DEST already exists; left untouched"
else
    mkdir -p "$DEST" && tar -xzf ece453-phase2-rpi3b.tar.gz -C "$DEST" --no-same-owner || note "extracting the project failed"
fi
# This Pi's own display setting (which adapter board its CRT has), from the card it replaces.
if [ -f $BOOT/ece453-vga.conf ] && [ -d "$DEST/config" ] && [ ! -e "$DEST/config/vga.conf" ]; then
    cp $BOOT/ece453-vga.conf "$DEST/config/vga.conf"
fi

# --- the desktop: the CRT's mode and colours, and nothing in the way -----------
# The show's own desktop entry is parked (make show-mode runs the show as a
# service instead), so the desktop stays free for joining Wi-Fi.
mkdir -p "$HOME_DIR/.config/autostart" "$HOME_DIR/.config/autostart-paused-phase2"
cat > "$HOME_DIR/.config/autostart/ece453-crt-desktop.desktop" <<CONF
[Desktop Entry]
Type=Application
Name=ECE453 CRT mode and colours for the desktop
Exec=/usr/bin/python3 "$DEST/platform/crtctl.py" desktop
Terminal=false
CONF
cat > "$HOME_DIR/.config/autostart-paused-phase2/ece453-phase2.desktop" <<CONF
[Desktop Entry]
Type=Application
Name=ECE453 phase 2 secondary display
Exec=/usr/bin/python3 "$DEST/platform/phase2_launcher.py"
Terminal=false
CONF
printf '[Desktop Entry]\nType=Application\nName=Screen Locker\nHidden=true\n' > "$HOME_DIR/.config/autostart/light-locker.desktop"
cat > "$HOME_DIR/Desktop/ECE453-READ-ME.txt" <<'TXT'
ECE453 second display (Raspberry Pi 3B+): after the first start

1. Join Wi-Fi: the network icon at the top right of this desktop.

2. Optional: a login password. The account has none that anyone knows yet;
   this desktop, SSH keys and sudo all work without one. In a terminal:
       sudo passwd capstone

3. Optional: remote access from anywhere, as on the Pi 5 (Tailscale).
   In a terminal:
       curl -fsSL https://tailscale.com/install.sh | sh
       sudo tailscale up
   then open the address it prints. Without it the Mac still reaches this
   Pi through the Pi 5 and the Ethernet cable between the two.

4. The show. It is switched on over SSH, or by hand in a terminal:
       cd ~/Desktop/demo_phase2_RPI3B && make show-mode
   Back to this desktop:
       cd ~/Desktop/demo_phase2_RPI3B && make desktop-mode
TXT
chown -R "$USER_NAME:$USER_NAME" "$HOME_DIR/Desktop" "$HOME_DIR/.config"

# --- "crt": the live frame-rate monitor as a terminal command ------------------
if [ -f "$DEST/tools/crt.py" ]; then
    chmod +x "$DEST/tools/crt.py"
    ln -sf "$DEST/tools/crt.py" /usr/local/bin/crt
fi

# --- build (no network: headers are bundled, runtime libraries are on the image)
if [ -f "$DEST/Makefile" ]; then
    say "building the display program: about ten minutes on a Pi 3B+."
    echo "--- build started $(date -Iseconds) ---"
    if runuser -u "$USER_NAME" -- env HOME="$HOME_DIR" sh -c "cd '$DEST' && RAYLIB_BUILD_JOBS=1 make -j2 all" ; then
        echo "--- build finished $(date -Iseconds) ---"
        runuser -u "$USER_NAME" -- env HOME="$HOME_DIR" sh -c "cd '$DEST' && make check_link" || note "link self-test failed"
        ldd "$DEST/build/phase2_secondary" || true
    else
        note "build failed (see above)"
    fi
fi
free -m; df -h / | tail -1
if [ -x "$DEST/build/phase2_secondary" ] && [ -z "$problems" ]; then
    echo "READY $(date -Iseconds)" > "$STATUS"
elif [ -x "$DEST/build/phase2_secondary" ]; then
    echo "READY WITH NOTES $(date -Iseconds)$problems" > "$STATUS"
else
    echo "NOT BUILT $(date -Iseconds)$problems" > "$STATUS"
fi
sync
say "done: $(cat "$STATUS"). Restarting into the desktop."
echo "=== first boot finished $(date -Iseconds): $(cat "$STATUS") ==="
exit 0
