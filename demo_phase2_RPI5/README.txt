ECE453 PHASE 2 / RASPBERRY PI 5 MASTER
Primary CRT, 1600x1200 at 70 Hz. Written 2026-11-15.

WHAT THIS IS

The laptop presentation (software/chess_engine/visual_lab/tree3d) split for two
Pis. This project is the master: the real chess engine, the Stockfish opponent,
the game and turn state, the authoritative timeline and the primary 3D display.
The other project, ../demo_phase2_RPI3B, is the stripped secondary display. The
laptop version in ../chess_engine is untouched and remains the reference.

  build/phase2_primary     the display program
  build/live_game_worker   engine search + Stockfish, no graphics
  (build/phase2_secondary  the secondary program, built here only for testing
                           both ends on one machine: make secondary)

STATUS, HONESTLY (2026-11-15, after the first run on both Pis)

Working on the real devices:
  * Builds on the Pi 5 from this source; starts at boot and with "make start".
  * The OpenGL override described below works: Mesa reports "3.3 (Core
    Profile)" and every shader compiles.
  * The link over the Ethernet cable: 1000 Mb/s, the Pi 3B+ finds this Pi by
    its beacon in under a second, the handshake and state stream run, and the
    RFID field section computed here is drawn correctly there.
  * The real engine and Stockfish play; the search has its own core.
Not good enough yet:
  * FRAME RATE on this Pi. Only the tree phase is usable. See PERFORMANCE.
    Nothing has been changed to address it.
Not yet tried on hardware: the shared pointer (one mouse across both CRTs).
Verified on the development Mac: make check_link (112,110 assertions); with
the recorded fixture the secondary's frame is byte-identical to the laptop
version's at 16 paused times and the primary's is identical except for the
"SECONDARY DISPLAY OFFLINE" footer note.

ON THE PI

Installed by tools/stage_card.py (run on the Mac with the card inserted): the
project archive and platform/firstboot.sh go on the boot partition, and the Pi
unpacks to ~/Desktop/demo_phase2_RPI5, builds, and switches desktop autostart
to platform/phase2_launcher.py on its next boot. Log and one-line status:
/boot/firmware/ece453-phase2-firstboot.log and ece453-phase2-status.txt.

  make                     build (first build also builds raylib, ~2 minutes)
  make start               build if needed, then start fullscreen on the CRT
  make stop                stop it              make restart   both
  make swap_vga            switch this CRT to the other VGA adapter board (corrected <->
                           reversed resistors), live; with the cable link up the other Pi
                           switches at the same moment. Saved in config/vga.conf. Again = back.
                           On the Pi 5 it also sets reverse_dac_bits for the earlier demo's
                           colour tests (make color ... in ~/Desktop/ece453_demo_pi5/chess_engine).
  make vga_board           which board this Pi (and the other one) is set for
  CURVES (header button, or the video bar's)  a window over the right half of the screen:
                           CURVES page: output curves (master/R/G/B, in/out modes per point)
                           for either CRT; saved in config/curves.conf (delete it for straight
                           curves). Points drag anywhere, past each other and the ends too;
                           right-click or Delete removes one. VGA row: SWAP BOARDS = make swap_vga.
                           COLOR TESTS page: the earlier demo's make color tests on BOTH CRTs:
                           COLOR RAMP (make color_ramp), DAC SWEEP (make color_sweep), COLOR
                           BARS (make color_bars), and SOLID COLOR R,G,B 0-63 (make color R,G,B).
                           CHANNEL: cycle R/G/B/all every 5 s, or hold one. A test fills both
                           CRTs with exact DAC levels (no curves, no window, no pointer) until
                           Esc (or a right-click; or Esc on the Pi 3B+), then the show goes on.
  DETAIL (the tree's header) the TREE DETAIL panel at the left of the search tree: the tree's
                           level-of-detail sliders (which ones: the renderer, tree_detail.h),
                           live while paused or playing: drag a knob, click a track, the wheel
                           nudges, Shift drags finely, double-click = that slider's default,
                           RESET ALL. Below them what the last tree frame drew (edges, deepest
                           ply, detail used, ms, fps). Saved in config/tree.conf a second after
                           a change (delete it for the defaults); the tree phase only.
  Animation footer         COLOR TEST 1 / COLOR TEST 2: that part of the video now
  Video interlude          time bar at the bottom: click/drag to seek, COLOR TEST 1 / 2 (the
                           other part now, or this one again), CURVES, PAUSE, BACK TO ANIMATION
                           (also Esc, B, Backspace; arrows +-10 s)
  Esc                      ends a colour test; lets go of a COLOR TESTS number box; closes the
                           CURVES window, then the DETAIL panel; in the video: back to the animation;
                           in the animation: press twice (within 4 s) to quit. The show then
                           stays off until make start (or a reboot).
  Keyboard, mouse          plugged in at any time (also with none at start): used within a
                           second. tools/fake_input.c tests input without hands (sudo, on a Pi).
                           touch /dev/shm/ece453-input-trace: button changes and Esc go to the log.
  make status              is it running?       make log       end of its log
  crt                      live frame-rate monitor, in any terminal
                           (tools/crt.py; "make install-crt" installs the name)
  python3 platform/phase2_launcher.py --preview  ordinary window
  platform/generated/launcher.log                everything the program prints
It also starts by itself when the desktop comes up. The make commands work
from the Pi's own terminal and over SSH.

The launcher reuses the display tooling already working on this Pi
(platform/crtctl.py and dac_gamma.py are copies of the ones in the earlier CRT
demo): it sets the 1600x1200@70 mode on DPI-1, resets the output gamma, makes
sure the desktop colour encoder from the earlier demo is running, and starts
the program borderless on the CRT. The program renders ordinary RGB; the
encoder packs it for the PCB. Settings: platform/display.ini (the [phase2]
section is new; the rest is the existing display configuration, unchanged).

OPENGL
This Pi's driver offers OpenGL 3.1 (Mesa 24.2.8, V3D 7.1). The presentation's
shaders are GLSL 3.30 and were not rewritten. raylib is built for OpenGL 3.3
and the launcher sets MESA_GL_VERSION_OVERRIDE=3.3 and
MESA_GLSL_VERSION_OVERRIDE=330 (display.ini, mesa_gl_version). This works on
the device. If the window ever cannot be created the launcher gives up after
five tries and starts the earlier demo instead (display.ini, fallback).

CPU CORES
display.ini: render_cpus = 0-2, worker_cpus = 3. The display program is pinned
to three cores and the engine search plus Stockfish to the fourth, so the
search keeps a steady depth while the scenes render. Empty values disable it.

PERFORMANCE
Measured on this Pi at 1600x1200, frames a second of a possible 70:
  tree 16-24      RFID 2-4      scan 8.7      system 1.7
The show also runs in slow motion in those phases: a frame never advances the
show by more than 50 ms, so at 2 frames a second it moves at a tenth of real
speed. The Pi 3B+ follows this Pi's clock and receives the RFID field section
once per frame drawn here, so a slow frame rate here degrades its view too.
Memory 345-400 MiB of 8 GB, 62 C, never throttled. While this happens the
program's own thread uses only 6-35 % of one core and spends about 90 % of
each frame inside drawing calls. The GPU's own counters confirm where the time
goes: its pixel-drawing stage is 93 % busy and its geometry stage under 1 %.
So the limit is the amount of per-pixel work at 1600x1200, not the CPU, the
engine or the amount of geometry, and core pinning cannot help it.
Nothing has been cut or changed to speed it up. A change that alters the
picture is to be built as a switch that defaults to the original look and
judged on the CRT before it is kept.
"crt" shows the live rate, the refreshes that repeated an old frame and a
one-minute graph, for this display and for the Pi 3B+. The program also
prints a PROFILE line per phase when it exits.

ENGINE START-UP
Stockfish needs 6.7 s to start cold from the SD card (0.5 s once cached). The
laptop's 5 s handshake limit therefore failed three times in a row at boot,
each time recovered by --auto-restart. The limit is now 30 s (bot_fight/uci.c)
and the launcher starts reading the executable into memory before the program
needs it. If the worker ever does fail, the end of its log is now copied into
launcher.log before the session folder is removed.

DIRECT TO DISPLAY (no desktop) - added 2026-11-15
  display.ini [phase2] backend = drm runs the presentation without X: the program
  owns the CRT's display controller (build/phase2_*_drm) and applies the adapter
  board's colour encoding itself. Then make start / stop / restart / status / log
  control the systemd service ece453-phase2 (installed on first use).
  make show-mode       boot straight into the show from now on (no desktop), start it
  make desktop-mode    THE WAY BACK: boot to the desktop again and show it now
  backend = x11        the old route in the X desktop (make start as before)
  Details, measurements and the plan: optlog/platform_p2.txt (Pi 5 project).

ROLLBACK
  mv ~/.config/autostart/ece453-demo.desktop.set-aside-by-phase2 \
     ~/.config/autostart/ece453-demo.desktop
  rm ~/.config/autostart/ece453-phase2.desktop
Nothing of the earlier demo was changed. The installer added only this folder,
that autostart entry and the NetworkManager profile "ece453-link".

THE LINK
visual_lab/link/LINK_PROTOCOL.txt. Settings in config/link.conf. The master
listens on TCP 45353 and announces itself by UDP beacon; the installers give
the cable 10.45.3.5 (this Pi) and 10.45.3.3 (the Pi 3B+). The master does not
wait for the secondary and the secondary may join, leave and rejoin at will.

Search recordings are about 22 MB per turn. The launcher keeps them in RAM
(LAB_LIVE_DIR=/dev/shm) and removes finished turns (LAB_LIVE_CLEANUP=1).
--auto-restart 12 (display.ini, arguments) starts a new game if the engine
worker stays failed for 12 seconds, so an unattended demo does not freeze.

THE SHOW: TITLE CARD AND VIDEO BETWEEN LOOPS
With --show (platform/display.ini, arguments) the program runs the show's
outer loop itself: after every 2 presentation loops (2 chess turns) both CRTs
go black for 1 s, show "Color Test 1/2" (or 2/2) with its two lines for 8 s,
then play part 1 of the video (0:00 to 4:20) or part 2 (4:20 to the end), and
the presentation cuts straight into the next chess turn's search tree: the
same game, next turn. Part 1 and part 2 alternate. Each Pi decodes its own
copy of the video with ffmpeg and draws title and video into its own frame
(so the colour encoding for the adapter board applies, on X and direct to
display alike); both follow the master's clock through the link. While the
interlude is up the presentation is not drawn. Space pauses it, Tab skips to
the next stage, on either display. "touch /tmp/ece453-video-now" starts one
at once. The statistics ("crt") show the phase as "title" or "video".
Settings (config/link.conf, defaults in brackets): show_video
[~/Desktop/phase2_media/capstone_1600x1200.mp4], show_loops [2],
show_black_seconds [1], show_title_seconds [8], show_cut_seconds [260 = 4:20,
frame 7800], show_prefetch_seconds [6]. The Pi 3B+ has its own show_video
[capstone_1024x768.mp4] and show_decoder [v4l2m2m]. Measurement runs
(--recorded, --start/--at, --seconds/--frames, captures, --once) ignore
--show, so tools/bench.sh measures exactly what it did before. Testing:
--show-now [--show-part 2] [--show-at SECONDS], --show-force --show-loops 1,
LAB_SHOW_CAPTURE=PREFIX (one PNG of the title and of the video) and
LAB_SHOW_FRAME_LOG=FILE (master clock and frame at every frame change).
tools/show_test.sh plays these scenarios on both CRTs at once (direct to
display, both locks held) and reports frame rates, video statistics and how
closely the two CRTs show each video frame.
platform/interlude.py (VLC, SIGSTOP of both programs) is retired; its
desktop autostart entry ~/.config/autostart/ece453-show.desktop must not
exist on either Pi (the installers never created it).

THE CUT INTO A NEW TURN
The next turn's search starts 6 s before each cut into it (the end of SYSTEM,
or the end of the video), its startup depth is imported and laid out (edge
blocks included) on the loader thread and uploaded to the GPU 2 MB a frame
into buffers made at start-up, and it is
swapped in at the cut, so the new tree moves from its first frame. Deeper
depths during the tree are laid out and uploaded the same way (no more
100-250 ms frame per depth). The log has one "CUT into turn N" line per cut
with the frame times around it (LAB_CUT_DETAIL=1: every frame).

ON THIS MAC: THE SAME SHOW IN TWO WINDOWS (added 2026-11-16)
On the development Mac "make start" builds both programs (make all secondary)
and starts the show the two Pis run, in two windows side by side: the
secondary (1024x768 canvas) on the left, the primary (1600x1200) on the right,
linked over this Mac's loopback interface only (127.0.0.1, port 45363, no
beacons: nothing reaches a network or a development run on 45353). The primary
gets display.ini [phase2] arguments (--auto-restart 12 --show), so there is the
live game (build/live_game_worker and this Mac's Stockfish, found in a
chess_engine folder next to or above the project), the loop with the title
card and the video, and the CURVES window with its COLOR TESTS page. Keys and
mouse act as on each Pi (Esc closes the CURVES window, backs out of the
interlude, twice quits; on macOS the first click on an inactive window only
brings it to the front).
  make start [ARGS="--show-now"]   start it (in the background)
  make stop / restart / status     stop it, restart it, is it running (fps, link)
  make log                         last lines of both logs:
                                   platform/generated/launcher.log (primary) and
                                   platform/generated/secondary.log
  make capture                     both windows as they are now, as PNGs in
                                   platform/generated/mac/
The launcher is platform/mac_show.py (on each Pi platform/phase2_launcher.py
starts one program). As on the Pis, a program that crashes or presents no frame
for 20 s is started again; Esc twice in the primary, or closing its window,
ends the show; closing the secondary's window leaves it closed (make restart).
The display stays awake while the show runs (caffeinate).
  The video: a Mac has no ffmpeg, so video.c decodes with the Mac's own
  AVFoundation (VideoToolbox, in hardware; visual_lab/video_avf.m) and hands on
  the same frames: frames 0 and 3704 are bit-identical to ffmpeg's on the Pi 5.
  The files are where the Pis keep them: ~/Desktop/phase2_media/
  capstone_1600x1200.mp4 (primary) and capstone_1024x768.mp4 (secondary).
  Seeking and the time bar work as on the Pi 5 (a seek shows its frame in
  20-90 ms here).
  The curves: the window's last pass (its copy of the canvas) applies the
  curves through a table, the curves alone (an ordinary monitor has no adapter
  board, so no bit order), only while a curve is not straight; the CURVES
  window itself is shown without them, as on the Pi 5. The secondary gets its
  curves from the primary over the link, as the Pi 3B+ does. A colour test
  shows its levels L (drawn as L<<2) as L*255/63, so level 63 is full white as
  on the CRT. SWAP BOARDS trades the boards in the Mac's own files only.
  Each window keeps its board and curves in platform/generated/mac/primary and
  .../secondary (as config/vga.conf and config/curves.conf on a Pi). They never
  leave the Mac: tools/deploy.sh does not send platform/generated/, nor a
  project's config/vga.conf, curves.conf or curves_peer.conf, so a Pi's own
  curves are never replaced from here. To try a Pi's curves on the Mac, copy its
  config/curves.conf to platform/generated/mac/primary/curves.conf (and its
  curves_peer.conf next to it).
  The secondary uses ../demo_phase2_RPI3B/config/quality.conf (as the Pi 3B+)
  and that project's config/link.conf (show settings) with the Mac's changes.
  Known difference: macOS's OpenGL draws lines 1 px wide only, so the tree's
  edges (tree.edge_px = 2 on the Pi 5) are thinner here.

REAL RFID / UART DATA LATER
Nothing here reads hardware yet; RFID responses and inter-board traffic are
modelled, as in the laptop version. The seams are unchanged and now cross the
link: the acquisition snapshot travels in STATE and is used untouched when it
comes from a recording, and a recording file given with LAB_ACQUISITION_REPLAY
(or a rail trace with LAB_POWER_TRACE) is sent to the secondary as a BLOB.

WHAT CHANGED RELATIVE TO THE LAPTOP SOURCES
Paths are the same as under chess_engine/, so "diff -r" shows the port.
  visual_lab/link/           new: protocol, transport, playback, input shim
  visual_lab/tree3d/main.c   network link instead of the shared-memory file and
                             child process; no embedded secondary; scope and
                             RFID section published; project-root lookup
  visual_lab/tree3d/secondary_main.c  new: the secondary program
  visual_lab/tree3d/rfid_slice.[ch]   new: the companion field section, moved
                             out of secondary_rfid.c so the master can compute it
  visual_lab/tree3d/secondary_rfid.c  streamed or local section; OpenGL 2.1 path
  visual_lab/display.c       fullscreen CRT window from the launcher's settings
  live_view.c, trace.c, worker.c      RAM session directory, cleanup, core pin
  Body font: Liberation Sans is bundled (metric-compatible with Arial, which
  the laptop uses) so text keeps its layout on a Pi.
No renderer, shader or engine algorithm was changed.

DEVELOPMENT MACHINE TOOLS (tools/)
  deploy.sh         copy a project to its Pi over SSH and build it there
                    (only how code gets there; the Pis talk over Ethernet only)
  crt.py            the "crt" frame-rate monitor; runs on the Pis
  flash_card.py     write a Raspberry Pi OS image to the card in this Mac's reader
                    (checks it is an SD card, verifies by reading back)
  stage_card.py     put a project on an SD card's boot partition
  sync_rpi3b.py     copy shared sources to ../demo_phase2_RPI3B (--check)
  ext4ro.py         read-only browser for a card's Linux partition
  make_user.py      stage a login password hash for a fresh card (optional:
                    without it the card gets a login nobody knows the password of)
  pngdiff.py        compare two captures pixel by pixel
  linux_check/      syntax-check every source for ARM Linux with clang

NOT DONE
  * The frame rate of the RFID, scan and system phases (PERFORMANCE).
  * The laptop's visual_check_* tests are not wired into this Makefile.
  * The shared pointer has never been used with real devices.
