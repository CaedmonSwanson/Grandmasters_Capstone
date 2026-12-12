#!/usr/bin/env python3
"""Download pinned raylib 5.5 if needed and build its static desktop library.

  setup_raylib.py [RAYLIB_SRC_DIR] [GRAPHICS_API]
  setup_raylib.py --drm RAYLIB_SRC_DIR DRM_SRC_DIR [GRAPHICS_API]

GRAPHICS_API is raylib's own name, for example GRAPHICS_API_OPENGL_33 (Pi 5
master, run with the Mesa version override) or GRAPHICS_API_OPENGL_21 (Pi 3B+,
whose VC4 driver offers OpenGL 2.1). The library is rebuilt whenever the
platform or the graphics API differs from the last build in that folder.

--drm builds the direct-to-display library (raylib's DRM platform, no X): a
fresh copy of RAYLIB_SRC_DIR (which carries this project's batch patch) in
DRM_SRC_DIR, patched by tools/patch_raylib_drm.py. It is rebuilt from a new
copy whenever the platform, the graphics API, the batch patch or the contents
of patch_raylib_drm.py change. Run it after the desktop library exists.

Only Python's standard library is used. RAYLIB_BUILD_JOBS limits parallel
compiles; the 1 GB Pi 3B+ needs 1.
"""
from pathlib import Path
import hashlib
import io
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

VERSION = "5.5"
URL = "https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/" + VERSION
SHA256 = "aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e"
PROJECT = Path(__file__).resolve().parent.parent
PATCH_TAG = "ece453-batch-orphan-1"
PATCH_NOTE = (
    "        // ECE453 (" + PATCH_TAG + "): each batch buffer gets fresh storage when it is filled.\n"
    "        // raylib writes the start of the same four buffers on every batch flush. On a tile-based\n"
    "        // driver (Mesa V3D/VC4 on the Raspberry Pi) writing part of a buffer that a queued GPU job\n"
    "        // still reads submits that job and waits for it, and the next draw reloads the whole\n"
    "        // framebuffer: measured 158 GPU jobs per frame in the system phase, about 2.2 ms each.\n"
    "        // glBufferData replaces the storage instead, so the queued job keeps the old one.\n")


def apply_patches(src):
    """The project's one change to raylib (see PATCH_NOTE). Only this project's own copy is touched."""
    if PROJECT not in src.parents:
        return False  # e.g. the laptop project's raylib on the development Mac: left exactly as it is
    path = src / "rlgl.h"
    text = path.read_text()
    if PATCH_TAG in text:
        return True
    pattern = re.compile(r"glBufferSubData\(GL_ARRAY_BUFFER, 0, (RLGL\.State\.vertexCounter\*[^,]+), ([^)]+)\);")
    patched, count = pattern.subn(r"glBufferData(GL_ARRAY_BUFFER, \1, \2, GL_STREAM_DRAW);", text)
    if count != 4:
        sys.exit("rlgl.h does not look like raylib " + VERSION + ": expected 4 batch uploads, found " + str(count))
    anchor = "        // Vertex positions buffer\n"
    if patched.count(anchor) != 1:
        sys.exit("rlgl.h does not look like raylib " + VERSION + ": batch upload section not found")
    path.write_text(patched.replace(anchor, PATCH_NOTE + anchor))
    (src.parent / "SOURCE.txt").write_text(
        "raylib " + VERSION + " with one change by this project, applied by tools/setup_raylib.py:\n"
        "  src/rlgl.h, rlDrawRenderBatch: the four batch vertex uploads use glBufferData\n"
        "  (fresh storage) instead of glBufferSubData. Marked \"" + PATCH_TAG + "\" in the source.\n"
        "License: LICENSE (zlib).\n" + URL + "\nArchive SHA256: " + SHA256 + "\n")
    print("Patched rlgl.h (" + PATCH_TAG + ").", flush=True)
    return True


def build_jobs():
    default_jobs = min(os.cpu_count() or 2, 4)
    try:
        if "MemTotal" in Path("/proc/meminfo").read_text() and \
                int(Path("/proc/meminfo").read_text().split("MemTotal:")[1].split()[0]) < 2000000:
            default_jobs = 1
    except (OSError, ValueError, IndexError):
        pass
    return int(os.environ.get("RAYLIB_BUILD_JOBS", default_jobs))


def build_drm(base, dest, graphics):
    """raylib for PLATFORM_DRM next to the desktop library (see the module notes)."""
    patcher = PROJECT / "tools" / "patch_raylib_drm.py"
    if platform.system() != "Linux":
        sys.exit("The direct-to-display (DRM) library is built on the Raspberry Pis only.")
    if not (base / "raylib.h").exists() or not apply_patches(base):
        sys.exit("Build the desktop raylib in " + str(base) + " first (make deps).")
    library = dest / "libraylib.a"
    stamp = dest / ".chess-build-platform"
    # raylib's own Makefile adds an optimization level only for its desktop (GLFW),
    # web and Android platforms; built for PLATFORM_DRM without one, every raylib
    # call (the immediate-mode batch, text, shapes) would run unoptimized.
    optimize = "-O1"  # what the desktop library is built with
    tag = "/".join((platform.system(), platform.machine(), "raylib-" + VERSION, graphics, PATCH_TAG,
                    "drm-" + hashlib.sha256(patcher.read_bytes()).hexdigest()[:16], optimize))
    if library.exists() and stamp.exists() and stamp.read_text() == tag:
        return
    if dest.parent.exists():
        shutil.rmtree(dest.parent)
    shutil.copytree(base, dest, ignore=shutil.ignore_patterns("*.o", "*.a", ".chess-build-platform"))
    if (base.parent / "LICENSE").exists():
        shutil.copy2(base.parent / "LICENSE", dest.parent / "LICENSE")
    subprocess.run([sys.executable, str(patcher), str(dest)], check=True)
    if PATCH_TAG not in (dest / "rlgl.h").read_text():
        sys.exit("The copy for the DRM library lacks the batch patch")
    (dest.parent / "SOURCE.txt").write_text(
        "Generated by tools/setup_raylib.py --drm: a copy of " + str(base) + " (raylib " + VERSION +
        " with the batch patch \"" + PATCH_TAG + "\")\nplus tools/patch_raylib_drm.py, built for PLATFORM_DRM, " +
        graphics + ".\nLicense: LICENSE (zlib). Do not edit; it is replaced whenever its inputs change.\n")
    headers = PROJECT / "vendor" / "linux_headers" / "include"
    flags = ["-idirafter", str(headers), "-idirafter", str(headers / "libdrm")] if (headers / "gbm.h").exists() else []
    jobs = build_jobs()
    print("Building raylib " + VERSION + " direct-to-display (DRM) library, " + graphics + ", " + str(jobs) + " job(s)...", flush=True)
    subprocess.run(["make", "-j" + str(jobs), "PLATFORM=PLATFORM_DRM", "RAYLIB_LIBTYPE=STATIC", "RAYLIB_RELEASE_PATH=.",
                    "GRAPHICS=" + graphics, "CUSTOM_CFLAGS=" + " ".join(flags + [optimize])], cwd=dest, check=True)
    if not library.exists():
        sys.exit("Raylib DRM build completed without libraylib.a")
    stamp.write_text(tag)


def main():
    if platform.system() not in ("Darwin", "Linux"):
        sys.exit("This project supports Linux (Raspberry Pi OS) and macOS.")
    for tool in ("make", "cc"):
        if not shutil.which(tool):
            sys.exit("Missing " + tool + ": install build-essential (or Xcode Command Line Tools) first.")
    if len(sys.argv) > 1 and sys.argv[1] == "--drm":
        if len(sys.argv) < 4:
            sys.exit("usage: setup_raylib.py --drm RAYLIB_SRC_DIR DRM_SRC_DIR [GRAPHICS_API]")
        build_drm(Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve(),
                  sys.argv[4] if len(sys.argv) > 4 else "GRAPHICS_API_OPENGL_33")
        return
    src = Path(sys.argv[1] if len(sys.argv) > 1 else "vendor/raylib/src").resolve()
    graphics = sys.argv[2] if len(sys.argv) > 2 else "GRAPHICS_API_OPENGL_33"
    library = src / "libraylib.a"
    stamp = src / ".chess-build-platform"
    tag = platform.system() + "/" + platform.machine() + "/raylib-" + VERSION + "/" + graphics
    if (src / "rlgl.h").exists() and apply_patches(src):
        tag += "/" + PATCH_TAG  # a library built before the patch is rebuilt
    if library.exists() and stamp.exists() and stamp.read_text() == tag:
        return

    if not (src / "raylib.h").exists():
        dest = src.parent
        if dest.exists() and any(dest.iterdir()):
            sys.exit("Raylib header missing in nonempty " + str(dest) + "; use a valid RAYLIB_DIR.")
        print("Downloading raylib " + VERSION + "...", flush=True)
        data = urllib.request.urlopen(URL, timeout=120).read()
        digest = hashlib.sha256(data).hexdigest()
        if digest != SHA256:
            sys.exit("Raylib archive checksum mismatch: " + digest)
        dest.mkdir(parents=True, exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
            for member in archive:
                relative = Path(*Path(member.name).parts[1:])
                # Only the library sources are needed on a Pi, not examples or projects.
                if relative.parts[:1] != ("src",) and relative.name != "LICENSE":
                    continue
                target = (dest / relative).resolve()
                if dest not in (target, *target.parents):
                    raise ValueError("Invalid raylib archive path")
                if member.isdir():
                    target.mkdir(parents=True, exist_ok=True)
                elif member.isfile():
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                    target.chmod(member.mode & 0o777)
        (dest / "SOURCE.txt").write_text(
            "Unmodified raylib " + VERSION + " (src only). License: LICENSE (zlib).\n"
            + URL + "\nArchive SHA256: " + digest + "\n"
        )

    if not (src / "Makefile").exists():
        sys.exit("RAYLIB_DIR must point to raylib's src folder containing its Makefile.")
    if apply_patches(src) and PATCH_TAG not in tag:
        tag += "/" + PATCH_TAG  # freshly downloaded sources were patched just now
    # Rebuild objects copied from a different machine, platform or graphics API.
    subprocess.run(["make", "clean"], cwd=src, check=True)
    jobs = build_jobs()
    print("Building raylib " + VERSION + " desktop library, " + graphics + ", " + str(jobs) + " job(s)...", flush=True)
    command = ["make", "-j" + str(jobs), "PLATFORM=PLATFORM_DESKTOP",
               "RAYLIB_LIBTYPE=STATIC", "GRAPHICS=" + graphics]
    # A Pi without the X11/OpenGL -dev packages builds against bundled headers.
    extra = os.environ.get("RAYLIB_EXTRA_CFLAGS", "").strip()
    if extra:
        command.append("CUSTOM_CFLAGS=" + extra)
    subprocess.run(command, cwd=src, check=True)
    if not library.exists():
        sys.exit("Raylib build completed without libraylib.a")
    stamp.write_text(tag)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit("Raylib setup failed: " + str(error))
