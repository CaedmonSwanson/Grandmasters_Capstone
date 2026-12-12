#!/usr/bin/env python3
"""Keep the stripped Pi 3B+ project in step with this (Pi 5) project.

The Pi 5 folder is the single place shared code is edited. The Pi 3B+ folder
carries byte-identical copies of exactly the files its program needs, plus its
own Makefile, README and device settings, so it can be copied to that Pi alone.

What is copied: the list SHARED below, every source of this project's
SECONDARY_RENDER and every file or pattern of its RPI3B_SHARED, both asked of
this project's Makefile (make print-NAME), so the talk's lane fragments
(visual_lab/talk/mk/<lane>.lists.mk) add to them without editing this tool. The
Pi 3B+ Makefile compiles the sources this tool writes into its sources.mk, each
name once, sorted.

  python3 tools/sync_rpi3b.py           copy shared files into ../demo_phase2_RPI3B
  python3 tools/sync_rpi3b.py --check   verify only; exit 1 on any difference

Development-machine tool; it is not needed on either Pi.
"""
from pathlib import Path
import filecmp
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT.parent / "demo_phase2_RPI3B"

# Everything the secondary program is built from or loads at run time.
SHARED = [
    "pieces.c", "pieces.h",
    "tools/setup_raylib.py", "tools/patch_raylib_drm.py",
    "tools/crt.py",
    "tests/link_test.c",
    "visual_lab/display.c", "visual_lab/display.h", "visual_lab/dac_encode.h", "visual_lab/display_redirect.h",
    "visual_lab/output_map.c", "visual_lab/output_map.h", "visual_lab/output_control.c", "visual_lab/output_control.h",
    "visual_lab/test_patterns.c", "visual_lab/test_patterns.h",
    "visual_lab/video.c", "visual_lab/video.h",
    "visual_lab/video_avf.h", "visual_lab/video_avf.m",  # the video on a Mac (AVFoundation); unused on the Pi
    "visual_lab/tree3d/show.c", "visual_lab/tree3d/show.h",
    # Headers for the direct-to-display (DRM/KMS) build, which the image lacks.
    "vendor/linux_headers/SOURCES.txt", "vendor/linux_headers/copyright/libdrm-dev.txt",
    "vendor/linux_headers/copyright/libgbm-dev.txt", "vendor/linux_headers/include/gbm.h",
    "vendor/linux_headers/include/xf86drm.h", "vendor/linux_headers/include/xf86drmMode.h",
    "vendor/linux_headers/include/libdrm/**/*.h",
    "visual_lab/quality.c", "visual_lab/quality.h",
    "visual_lab/link/*.c", "visual_lab/link/*.h", "visual_lab/link/LINK_PROTOCOL.txt",
    "visual_lab/pcb/data.c", "visual_lab/pcb/render.c", "visual_lab/pcb/pcb.h",
    "visual_lab/schematic/schematic.c", "visual_lab/schematic/schematic.h",
    "visual_lab/tree3d/secondary_main.c",
    "visual_lab/play/play_screen.c", "visual_lab/play/play_screen.h",             # play mode: the same screen
    "visual_lab/tree3d/secondary_board.c", "visual_lab/tree3d/secondary_board.h",
    "visual_lab/tree3d/secondary_inspect.c", "visual_lab/tree3d/secondary_inspect.h",  # the search inspector
    "visual_lab/tree3d/eval_view.c", "visual_lab/tree3d/eval_view.h",                  # ...and its evaluation view:
    "piece_tables.c", "piece_tables.h", "chess.h", "search.h",                         # the engine's tables (read only)
    "visual_lab/tree3d/secondary_rfid.c", "visual_lab/tree3d/secondary_rfid.h",
    "visual_lab/tree3d/secondary_system.c", "visual_lab/tree3d/secondary_system.h",
    "visual_lab/tree3d/secondary_sensor.c", "visual_lab/tree3d/secondary_sensor.h",    # the live control board
    "visual_lab/tree3d/sensor_history.c", "visual_lab/tree3d/sensor_history.h",        # ...and its history
    "visual_lab/tree3d/secondary_pcb.c", "visual_lab/tree3d/secondary_pcb.h",
    "visual_lab/tree3d/vga_signal.c", "visual_lab/tree3d/vga_signal.h", "visual_lab/tree3d/vga_signal_data.h",
    "visual_lab/tree3d/fast_lines.h",
    "visual_lab/tree3d/presentation.h", "visual_lab/tree3d/navigation.h",
    "visual_lab/tree3d/system_timeline.h", "visual_lab/tree3d/system_packet.h",
    "visual_lab/tree3d/acquisition_model.c", "visual_lab/tree3d/acquisition_model.h",
    "visual_lab/tree3d/circuit_model.c", "visual_lab/tree3d/circuit_model.h",
    "visual_lab/tree3d/rfid_model.c", "visual_lab/tree3d/rfid_model.h",
    "visual_lab/tree3d/rfid_physics.c", "visual_lab/tree3d/rfid_physics.h",
    "visual_lab/tree3d/rfid_diagnostics.c", "visual_lab/tree3d/rfid_diagnostics.h",
    "visual_lab/tree3d/rfid_field_math.h",
    "visual_lab/tree3d/rfid_slice.c", "visual_lab/tree3d/rfid_slice.h",
    "visual_lab/tree3d/profile.c", "visual_lab/tree3d/profile.h",
    "visual_lab/assets/fonts/*",
    "visual_lab/assets/boards/index.tsv", "visual_lab/assets/boards/*.pcbviz",
    "visual_lab/assets/schematics/*.schviz", "visual_lab/assets/schematics/*.index.tsv",
    "platform/crtctl.py", "platform/dac_gamma.py", "platform/phase2_launcher.py",
    "platform/kms.py", "platform/ece453-phase2.service.in", "platform/vga_swap.py",
]
# Written here from the Pi 5 Makefile: the list of sources the Pi 3B+ compiles.
SOURCES_MK = "sources.mk"
# Present in the Pi 3B+ folder but owned by it, never overwritten from here.
OWN = {"Makefile", "README.md", "README.txt", "config/link.conf", "config/quality.conf", "platform/display.ini", "platform/firstboot.sh"}
# Must never appear on the stripped device.
FORBIDDEN = ["chess.c", "search.c", "bot_worker.c", "bot_fight", "tree_view", "opponents",
             "visual_lab/live", "visual_lab/tree3d/main.c", "visual_lab/tree3d/tree_geometry.inc",
             "visual_lab/tree3d/rfid.c", "visual_lab/tree3d/system_scene.c", "visual_lab/tree3d/full_board.c",
             "visual_lab/tree3d/chess_models.c", "visual_lab/assets/chess", "visual_lab/assets/hardware",
             "visual_lab/assets/search_trace.tsv"]


def make_list(name):
    """A list variable of this project's Makefile, the lane fragments' additions included."""
    done = subprocess.run(["make", "-s", "--no-print-directory", "-C", str(ROOT), "print-" + name],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
    if done.returncode != 0:
        sys.exit("make print-%s failed: %s" % (name, done.stderr.strip()))
    return done.stdout.split()


def secondary_sources():
    """What the secondary is compiled from, each name once and sorted, without the files the
    build itself writes (the Pi 3B+ Makefile makes its own list of companions)."""
    return sorted({name for name in make_list("SECONDARY_RENDER") if not name.startswith("build/")})


def sources_mk(sources):
    return ("# Written by ../demo_phase2_RPI5/tools/sync_rpi3b.py from that project's SECONDARY_RENDER\n"
            "# (its Makefile and the lane fragments in visual_lab/talk/mk). Do not edit: run the tool.\n"
            "RENDER_SOURCES = \\\n" + " \\\n".join("    " + name for name in sources) + "\n")


def shared_files():
    files, seen = [], set()
    for pattern in SHARED + secondary_sources() + make_list("RPI3B_SHARED"):
        matches = sorted(ROOT.glob(pattern))
        if not matches and "*" not in pattern:
            print("missing in the Pi 5 project:", pattern)
        for m in matches:
            if m.is_file() and m.name != ".DS_Store" and m not in seen:
                seen.add(m)
                files.append(m)
    return files


def main():
    check = "--check" in sys.argv
    problems = copied = 0
    files = shared_files()
    for source in files:
        relative = source.relative_to(ROOT)
        target = DEST / relative
        same = target.exists() and filecmp.cmp(source, target, shallow=False)
        if same:
            continue
        if check:
            print("differs:" if target.exists() else "missing:", relative)
            problems += 1
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
            copied += 1
    # The list of sources, as a makefile the Pi 3B+ Makefile includes.
    wanted = sources_mk(secondary_sources())
    target = DEST / SOURCES_MK
    if not target.exists() or target.read_text() != wanted:
        if check:
            print("differs:" if target.exists() else "missing:", SOURCES_MK)
            problems += 1
        else:
            target.write_text(wanted)
            copied += 1
    for name in FORBIDDEN:
        if (DEST / name).exists():
            print("must not be in the Pi 3B+ project:", name)
            problems += 1
    # Anything else under the shared trees would be an unlisted, drifting copy.
    listed = {f.relative_to(ROOT).as_posix() for f in files} | OWN | {SOURCES_MK}
    for path in sorted(DEST.rglob("*")) if DEST.exists() else []:
        relative = path.relative_to(DEST).as_posix()
        if not path.is_file() or path.name == ".DS_Store":
            continue
        if relative.startswith(("build/", "vendor/", "generated/", "platform/generated/", "platform/__pycache__/")):
            continue
        if relative not in listed:
            print("unlisted file in the Pi 3B+ project:", relative)
            problems += 1
    if check:
        print("Pi 3B+ project %s (%d shared files)" % ("matches" if not problems else "DIFFERS", len(files)))
    else:
        print("copied %d of %d shared files into %s" % (copied, len(files), DEST))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
