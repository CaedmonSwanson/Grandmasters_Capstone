# Raspberry Pi 3B+ · Second display

This project renders the companion CRT at 1024 × 768 and 60 Hz. It receives the slide, game, and instrument state from the Pi 5 and draws the 2D board, RFID plots, PCB viewer, and scan traces locally.

- [`visual_lab/talk`](visual_lab/talk) contains the companion layouts and presentation state handling.
- [`visual_lab/tree3d`](visual_lab/tree3d) contains the secondary renderer and player view.
- [`visual_lab/link`](visual_lab/link) contains the client and the display protocol.
- [`config/link.conf`](config/link.conf) sets the host address and video source. [`platform/display.ini`](platform/display.ini) contains the CRT mode.

Follow the [top-level setup](../README.md#run-the-presentation-on-both-pis). Build with `make -j4`. Run `./build/phase2_secondary` for a window, or configure the DPI output and run `make start` for the direct DRM launcher. `make status`, `make log`, and `make stop` manage the launcher.

Shared presentation files are maintained in the [Pi 5 project](../demo_phase2_RPI5/README.md). Its `tools/sync_rpi3b.py` copies the files used by this renderer.
