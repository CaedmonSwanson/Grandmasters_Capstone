#!/usr/bin/env python3
"""Download raylib 5.5 and build its static desktop library once.

Only Python's standard library is needed. No Homebrew, pip, CMake, global
library installation, or neighboring prototype checkout is required.
"""
from pathlib import Path
import hashlib
import io
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import urllib.request

VERSION = "5.5"
URL = "https://codeload.github.com/raysan5/raylib/tar.gz/refs/tags/" + VERSION


def main():
    if platform.system() not in ("Darwin", "Linux"):
        sys.exit("This app currently supports macOS and Linux (POSIX workers), not native Windows.")
    for tool in ("make", "cc"):
        if not shutil.which(tool):
            sys.exit("Missing " + tool + ": install Xcode Command Line Tools or build-essential first.")
    src = Path(sys.argv[1] if len(sys.argv) > 1 else "vendor/raylib/src").resolve()
    library = src / "libraylib.a"
    stamp = src / ".chess-build-platform"
    tag = platform.system() + "/" + platform.machine() + "/raylib-" + VERSION
    if library.exists() and stamp.exists() and stamp.read_text() == tag:
        return

    if not (src / "raylib.h").exists():
        dest = src.parent
        if dest.exists() and any(dest.iterdir()):
            sys.exit("Raylib header missing in nonempty " + str(dest) + "; use a valid RAYLIB_DIR.")
        print("Downloading raylib " + VERSION + "...", flush=True)
        data = urllib.request.urlopen(URL, timeout=120).read()
        dest.mkdir(parents=True, exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as archive:
            for member in archive:
                relative = Path(*Path(member.name).parts[1:])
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
            "Unmodified raylib " + VERSION + ". License: LICENSE (zlib).\n"
            + URL + "\nArchive SHA256: " + hashlib.sha256(data).hexdigest() + "\n"
        )

    if not (src / "Makefile").exists():
        sys.exit("RAYLIB_DIR must point to raylib's src folder containing its Makefile.")
    # Rebuild objects copied from a different machine/platform too.
    subprocess.run(["make", "clean"], cwd=src, check=True)
    jobs = min(os.cpu_count() or 2, 4)
    print("Building raylib desktop library...", flush=True)
    subprocess.run(["make", "-j" + str(jobs), "PLATFORM=PLATFORM_DESKTOP",
                    "RAYLIB_LIBTYPE=STATIC"], cwd=src, check=True)
    if not library.exists():
        sys.exit("Raylib build completed without libraylib.a")
    stamp.write_text(tag)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit("Raylib setup failed: " + str(error))
