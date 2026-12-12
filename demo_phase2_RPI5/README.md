# Raspberry Pi 5 · Main display

This project is the presentation host. It runs the chess engine, reads the input board over USB serial, and owns the game and slide state. It renders the main CRT and sends presentation state over the Ethernet link to the Pi 3B+.

| Area | Source |
| --- | --- |
| Rules, evaluation, and search | `chess.c`, `piece_tables.c`, `search.c` |
| Final presentation | [`visual_lab/talk`](visual_lab/talk), [`visual_lab/tree3d`](visual_lab/tree3d) |
| Physical board and input | [`visual_lab/board_io`](visual_lab/board_io), [`visual_lab/play`](visual_lab/play) |
| Companion display protocol | [`visual_lab/link`](visual_lab/link) |
| RFID, PCB, and source viewers | [`visual_lab/rf`](visual_lab/rf), [`visual_lab/pcb`](visual_lab/pcb), [`visual_lab/software`](visual_lab/software) |
| Display and launch tools | [`platform`](platform), [`config`](config) |

Follow the [top-level setup](../README.md#run-the-presentation-on-both-pis), including the RFID asset. The presentation uses the opening search in [`talk_session`](talk_session). For development on a desktop, build with `make -j4` and run `./build/phase2_primary --talk` from this directory.

For the 1600 × 1200 at 70 Hz CRT, `platform/display.ini` contains the DPI mode and the direct DRM backend settings. With the CRT output configured, use `make start`, `make status`, `make log`, and `make stop`. `make show-mode` enables the CRT program at boot and `make desktop-mode` returns to desktop boot.

The [link protocol](visual_lab/link/LINK_PROTOCOL.txt) describes display synchronization. After changing shared companion code, run `python3 tools/sync_rpi3b.py` to update the Pi 3B+ project. `python3 tools/software_view.py` refreshes the source viewer.
