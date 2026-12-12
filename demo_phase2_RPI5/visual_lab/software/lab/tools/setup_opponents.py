#!/usr/bin/env python3
"""Install pinned GPL-3.0 UCI engines for the local platform once."""
from pathlib import Path
import hashlib
import io
import platform
import subprocess
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parent.parent
DEST = ROOT / "opponents/vendor/fairy-stockfish"
REVISION = "9f778da667f6e07dae1e85d3e2ea204fc6dee94d"
URL = "https://codeload.github.com/fairy-stockfish/Fairy-Stockfish/tar.gz/" + REVISION


def setup_fairy():
    executable = DEST / "src/stockfish"
    stamp = DEST / ".build-platform"
    platform_tag = platform.system() + "/" + platform.machine()
    if executable.exists() and stamp.exists() and stamp.read_text() == platform_tag:
        return
    if not (DEST / "SOURCE.txt").exists():
        print("Downloading pinned Fairy-Stockfish source...", flush=True)
        data = urllib.request.urlopen(URL, timeout=60).read()
        archive = tarfile.open(fileobj=io.BytesIO(data), mode="r:gz")
        DEST.mkdir(parents=True, exist_ok=True)
        for member in archive:
            relative = Path(*Path(member.name).parts[1:])
            target = (DEST / relative).resolve()
            if DEST.resolve() not in [target, *target.parents]:
                raise ValueError("Invalid archive path")
            if member.isdir():
                target.mkdir(parents=True, exist_ok=True)
            elif member.isfile():
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.extractfile(member).read())
        (DEST / "SOURCE.txt").write_text(
            "https://github.com/fairy-stockfish/Fairy-Stockfish\n"
            + "Commit: " + REVISION + "\nArchive SHA256: "
            + hashlib.sha256(data).hexdigest() + "\n"
            + "Unmodified source. License: Copying.txt (GPL-3.0).\n"
        )
    machine = platform.machine().lower()
    if machine in ("arm64", "aarch64"):
        arch = "apple-silicon" if platform.system() == "Darwin" else "armv8"
    else:
        arch = "x86-64"
    compiler = "clang" if platform.system() == "Darwin" else "gcc"
    # A copied Mac executable/object file cannot run on Raspberry Pi Linux.
    if executable.exists():
        subprocess.run(["make", "clean"], cwd=DEST / "src", check=True)
    print("Building Fairy-Stockfish for " + arch + "...", flush=True)
    subprocess.run(["make", "-j2", "build", "ARCH=" + arch,
                    "COMP=" + compiler, "nnue=no"], cwd=DEST / "src", check=True)
    stamp.write_text(platform_tag)
    print("UCI opponent ready: " + str(executable), flush=True)


def setup_stockfish():
    """Official release includes its NNUE network and GPL/source information."""
    dest = ROOT / "opponents/vendor/stockfish-17.1"
    executable = dest / "stockfish"
    tag = platform.system() + "/" + platform.machine()
    stamp = dest / ".build-platform"
    if executable.exists() and stamp.exists() and stamp.read_text() == tag:
        return
    machine = platform.machine().lower()
    # SF 17.1 has no official Linux ARM release archive. Build its source
    # on Raspberry Pi instead; make also downloads the required NNUE nets.
    from_source = platform.system() == "Linux" and machine in ("arm64", "aarch64")
    if platform.system() == "Darwin":
        arch = "macos-m1-apple-silicon" if machine in ("arm64", "aarch64") else "macos-x86-64"
    else:
        arch = "armv8" if from_source else "ubuntu-x86-64"
    url = ("https://codeload.github.com/official-stockfish/Stockfish/tar.gz/refs/tags/sf_17.1"
           if from_source else
           "https://github.com/official-stockfish/Stockfish/releases/download/sf_17.1/stockfish-" + arch + ".tar")
    print("Downloading official Stockfish 17.1 for " + arch + "...", flush=True)
    data = urllib.request.urlopen(url, timeout=60).read()
    dest.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as archive:
        for member in archive:
            relative = Path(*Path(member.name).parts[1:])
            target = (dest / relative).resolve()
            if dest.resolve() not in [target, *target.parents]:
                raise ValueError("Invalid archive path")
            if member.isfile():
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(archive.extractfile(member).read())
    if from_source:
        subprocess.run(["make", "clean"], cwd=dest / "src", check=True)
        subprocess.run(["make", "-j2", "build", "ARCH=armv8", "COMP=gcc"],
                       cwd=dest / "src", check=True)
        binary = dest / "src/stockfish"
    else:
        binary = next(p for p in dest.rglob("stockfish-" + arch) if p.is_file())
    executable.write_bytes(binary.read_bytes())
    executable.chmod(0o755)
    stamp.write_text(tag)
    (dest / "SOURCE.txt").write_text(
        "Official Stockfish 17.1, " + ("unmodified source build" if from_source else "unmodified release binary") + ". GPL-3.0.\n"
        + url + "\nSource: https://github.com/official-stockfish/Stockfish/tree/sf_17.1\n"
        + "Archive SHA256: " + hashlib.sha256(data).hexdigest() + "\n"
    )


if __name__ == "__main__":
    if platform.system() not in ("Darwin", "Linux") or platform.machine().lower() not in (
            "arm64", "aarch64", "x86_64", "amd64"):
        raise SystemExit("Opponents require 64-bit macOS or Linux; native Windows and 32-bit OSes are unsupported.")
    setup_fairy()
    setup_stockfish()
