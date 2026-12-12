ECE453 PHASE 2 / RASPBERRY PI 3B+ SECONDARY DISPLAY
Secondary CRT, 1024x768 at 60 Hz. Written 2026-11-15.

WHAT THIS IS

A stripped renderer for the second CRT. It has no chess engine, no Stockfish,
no search tree and none of the primary 3D scenes. It connects to the Pi 5
master over Ethernet, receives presentation state (boards, moves, counters,
timing, acquisition state, sampled scope scanlines, the RFID field section)
and draws the companion views itself: the 2D board and search statistics, the
RFID slice and instruments, the system dashboards, the VGA scope, and the PCB
and schematic explorer. Nothing is a video stream.

  build/phase2_secondary   the only program

Shared sources here are byte-identical copies from ../demo_phase2_RPI5 (that
project's tools/sync_rpi3b.py copies and checks them). Edit them there. This
project owns only Makefile, README.txt, config/link.conf, platform/display.ini
and platform/firstboot.sh.

STATUS, HONESTLY (2026-11-15, after the first run on both Pis)

Working on the real device: it builds from this source on the Pi 3B+ (OpenGL
2.1, renderer "VC4 V3D 2.1"), starts at boot and with "make start", finds the
Pi 5 over the Ethernet cable in under a second, and draws its views from the
state it receives, including the RFID field section computed on the Pi 5.
Memory: 74 MiB.
Not good enough yet: frame rate. See FRAME RATE below. Nothing has been
changed to address it.
On the Mac, built against OpenGL 2.1 as here, every view is byte-identical to
the laptop version at 16 paused times, except the RFID slice, which differs by
at most 1/255 on about 1 % of its pixels.

ON THE PI

The card is a fresh Raspberry Pi OS (bookworm, 64-bit, desktop, 2024-07-04:
the release this Pi ran before). Making one, on the Mac, in the Pi 5 project:
  python3 tools/flash_card.py IMAGE.img.xz        writes and verifies the image
  python3 tools/stage_card.py rpi3b [--vga-conf FILE]
                                  this project, platform/firstboot.sh, the login,
                                  the Mac's public SSH key, the Pi's own vga.conf
The first boot grows the file system. On the second boot the installer, with
no network (about ten minutes, its steps shown on the CRT's console):
  creates user caedmon (sudo without a password), names the Pi ece453-pi3b
  enables SSH and accepts the staged public key
  sets a US keyboard, Chicago time and the Wi-Fi country (Wi-Fi stays blocked
  on a fresh image until a country is set)
  sets desktop autologin (a Pi 3 uses the X11 session automatically)
  installs the VC4 software-cursor workaround this Pi needed before
  gives eth0 the address 10.45.3.3/24 for the cable to the Pi 5
  unpacks to ~/Desktop/demo_phase2_RPI3B and builds
  adds a desktop autostart entry for "platform/crtctl.py desktop": the CRT's
  mode and colour table, nothing else. The show's own entry is parked in
  ~/.config/autostart-paused-phase2, so the desktop stays free for joining
  Wi-Fi; "make show-mode" then runs the show as a service without the desktop
  leaves ECE453-READ-ME.txt on the desktop (Wi-Fi, password, remote access)
Log and status: /boot/firmware/ece453-phase2-firstboot.log and
ece453-phase2-status.txt.

  make                     build
  make start               build if needed, then start fullscreen on the CRT
  make stop                stop it              make restart   both
  make status              is it running?       make log       end of its log
  crt                      live frame-rate monitor, in any terminal
                           (tools/crt.py; "make install-crt" installs the name)
  python3 platform/phase2_launcher.py --preview   ordinary window
  platform/generated/launcher.log                 everything the program prints
It also starts by itself when the desktop comes up. The make commands work
from the Pi's own terminal and over SSH.

THE DISPLAY AND THE REVERSED-RESISTOR ADAPTER
platform/display.ini carries the settings this CRT used before: 1024x768,
65 MHz, negative sync, native packed RGB666 on BCM 4-21, written to the boot
partition as ece453-crt.txt. This adapter has the six resistor weights
reversed in every channel. The correction is an X11 output lookup table that
reverses each channel's six bits for the whole desktop (platform/dac_gamma.py,
applied by the launcher), so this program renders ordinary RGB. For a corrected
board set reverse_dac_bits = no; no rebuild or reboot is needed.

The PCB and its pins are the same as the Pi 5's adapter. The difference between
the two Pis is how each one's display hardware maps pixels onto those pins,
which is why the Pi 5 needs a different correction path.

BUILDING WITHOUT NETWORK
The stock image has a compiler, the X11/OpenGL libraries and some headers, but
not the Xrandr, Xinerama, XInput2 and Xcursor headers raylib's window layer
needs. vendor/linux_headers holds unmodified Debian bookworm headers that the
Makefile searches after the system's own (see its SOURCES.txt). raylib 5.5 is
built from vendor/raylib/src for OpenGL 2.1 with one compiler job.

THE RFID VIEW
Computing the field section is the costly part (it was estimated at 20 to
60 ms per frame on this CPU). The Pi 5 now computes it and sends the samples,
about 12.6 kB per update; this Pi only uploads and colours them. If none arrive
for half a second it computes the section itself, at a third of the original
cost because only the centre plane is evaluated (the two outer planes were
mirror images).

FRAME RATE
Measured here, frames a second of a possible 60: the search-phase view 22-30,
the RFID view 12-20, the idle link screen 41. The RFID view depends on the
Pi 5: the field section arrives once per frame the Pi 5 draws, and when the
Pi 5 falls below two frames a second this Pi computes the section itself,
which is what costs the most here. The program uses 30-75 % of one core, and the X
server another 36-82 % at the same time, so part of the cost is in how
finished frames reach the screen rather than in drawing them. Hiding the mouse
pointer made no difference. Not investigated further yet. "crt" shows the
live rate; on the Pi 5 it shows this display's rate as well.

THE LINK
visual_lab/link/LINK_PROTOCOL.txt. config/link.conf: "master = auto" finds the
Pi 5 by its UDP beacon; set an address to skip discovery. Before any state
arrives the screen shows the link status. If the link drops, the last state
stays up under a "LINK LOST" banner and the display rejoins by itself.

Space, Tab, arrows and R act on the master. PCB VIEWER pauses the show and
opens the board and schematic explorer; RESUME closes it.

THE SHOW'S TITLE CARD AND VIDEO
When the master (--show) plays its interlude between loops, this display
shows the same title card and plays its own copy of the video at the
master's time: ~/Desktop/phase2_media/capstone_1024x768.mp4, decoded by the
Pi 3B+'s hardware decoder through ffmpeg (show_video, show_decoder in
config/link.conf; show_decoder = software uses three cores and has little
headroom). If it joins in the middle of the video it starts 2 s ahead.
platform/interlude.py is retired: ~/.config/autostart/ece453-show.desktop
(its "agent") must not exist.

MEMORY
Measured on the device: 73 to 75 MiB while showing the search and RFID views,
with about 540 MiB still available. The board explorer adds to that (about
110 MiB in total on the Mac with a board open). The program reports its memory
to the master once a second.

DIRECT TO DISPLAY (no desktop) - added 2026-11-15
  display.ini [phase2] backend = drm runs the presentation without X: the program
  owns the CRT's display controller (build/phase2_*_drm) and applies the adapter
  board's colour encoding itself. Then make start / stop / restart / status / log
  control the systemd service ece453-phase2 (installed on first use).
  make show-mode       boot straight into the show from now on (no desktop), start it
  make desktop-mode    THE WAY BACK: boot to the desktop again and show it now
  backend = x11        the old route in the X desktop (make start as before)
  Details, measurements and the plan: optlog/platform_p2.txt (Pi 5 project).
