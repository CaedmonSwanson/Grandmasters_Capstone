#!/usr/bin/env python3
"""The Pis' Linux headers for the Linux check, copied from an SD card image: no network.

  sysroot.py IMAGE OUT [--libs]     from a whole-card image of a Pi's system card
  sysroot.py --from-host HOST OUT   from a running Pi over ssh (written, not yet tried)

The Linux check (run.py beside this file) compiles the Pis' C code on this Mac with clang for
aarch64 Linux. It needs the Pi's own system headers, and this tool copies them, read only, out of
a backup of a Pi's card (by default ~/SD_backups/pi3b_sd_backup_2026-11-19.img, Raspberry Pi OS
2024-07-04 like both Pis). It reads the card's partition table, opens the first Linux partition
(type 0x83) with the ext4 reader of tools/ext4ro.py (the image is opened O_RDONLY and never
written), and copies two folders: /usr/include, and /usr/lib/linux, where the kernel headers that
/usr/include/aarch64-linux-gnu/asm links to live. Every link becomes a relative link that stays
inside OUT. --libs also copies eleven runtime libraries from /usr/lib/aarch64-linux-gnu, which
linkcheck.py resolves link lines against. OUT/READY is written last; it names the source and the
first line of the image's /etc/rpi-issue (the OS release).

Nothing else is read from the image: no path is looked up but the ones named here, and no link is
followed while looking (so nothing under /home, /root or the rest of /etc; RULES.md 8). The copy
is made in OUT.partial and moved into place when it is complete, so a stopped run never leaves a
folder that looks ready. OUT is replaced only when it is empty or was made by this tool.
"""
import argparse
import os
import posixpath
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import time

sys.dont_write_bytecode = True          # no __pycache__ beside the tools
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from ext4ro import Ext4  # noqa: E402  (tools/ext4ro.py: a read-only ext4 reader)

TREES = ("/usr/include", "/usr/lib/linux")
LIBDIR = "/usr/lib/aarch64-linux-gnu"
LIBRARIES = ("libc.so.6", "libm.so.6", "libpthread.so.0", "libdl.so.2", "librt.so.1", "libGL.so.1",
             "libX11.so.6", "libOpenGL.so.0", "libEGL.so.1", "libgbm.so.1", "libdrm.so.2")
RELEASE_FILE = "/etc/rpi-issue"
SECTOR = 512


# ---- the image ----------------------------------------------------------------------------
def linux_partition(image):
    """(number from 1, byte offset) of the first Linux (type 0x83) partition in the card's MBR."""
    with open(image, "rb") as handle:
        mbr = handle.read(SECTOR)
    if len(mbr) < SECTOR or mbr[510:512] != b"\x55\xaa":
        raise SystemExit("%s: no MBR partition table (a whole-card image is needed)" % image)
    for number in range(4):
        entry = mbr[446 + 16 * number:446 + 16 * (number + 1)]
        first_sector, sectors = struct.unpack_from("<II", entry, 8)
        if entry[4] == 0x83 and sectors:
            return number + 1, first_sector * SECTOR
    raise SystemExit("%s: no Linux (type 0x83) partition in its MBR" % image)


def find(fs, path):
    """The inode at an absolute path; no link on the way is followed (a link at the end is returned)."""
    node = fs.inode(2)
    parts = [part for part in path.split("/") if part]
    for index, part in enumerate(parts):
        if not stat.S_ISDIR(node["mode"]):
            raise FileNotFoundError(path)
        number = next((child for name, child, _kind in fs.listdir(node) if name == part), None)
        if number is None:
            raise FileNotFoundError(path)
        node = fs.inode(number)
        if stat.S_ISLNK(node["mode"]) and index < len(parts) - 1:
            raise SystemExit("%s: %s is a link in the image; refusing to follow it" % (path, "/".join(parts[:index + 1])))
    return node


class Copy:
    """Writes files, folders and links into one output folder; image paths map to OUT/<path>."""

    def __init__(self, root):
        self.root = root
        self.files = self.links = self.folders = self.size = 0

    def local(self, path):
        return os.path.join(self.root, path.lstrip("/"))

    def folder(self, path):
        os.makedirs(self.local(path), exist_ok=True)
        self.folders += 1

    def file(self, path, data, mode, mtime):
        target = self.local(path)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with open(target, "wb") as handle:
            handle.write(data)
        os.chmod(target, 0o755 if mode & 0o111 else 0o644)
        os.utime(target, (mtime, mtime))
        self.files += 1
        self.size += len(data)

    def link(self, path, target):
        """The link as a relative link from its own folder. It is resolved inside the image first
        (an absolute target, or one with too many "..", ends at the image's root), so it can never
        point out of OUT."""
        folder = posixpath.dirname(path)
        resolved = posixpath.normpath(posixpath.join(folder, target))
        local = self.local(path)
        os.makedirs(os.path.dirname(local), exist_ok=True)
        os.symlink(posixpath.relpath(resolved, folder), local)
        self.links += 1


def copy_tree(fs, path, node, out):
    """One folder of the image, everything below it; devices, pipes and sockets are left out."""
    out.folder(path)
    for name, number, _kind in fs.listdir(node):
        if not name or "/" in name or name in (".", ".."):
            continue
        child_path = path + "/" + name
        child = fs.inode(number)
        if stat.S_ISDIR(child["mode"]):
            copy_tree(fs, child_path, child, out)
        elif stat.S_ISREG(child["mode"]):
            out.file(child_path, fs.read(child), child["mode"], child["mtime"])
        elif stat.S_ISLNK(child["mode"]):
            out.link(child_path, fs.read(child).decode("utf-8", "replace"))


def copy_library(fs, name, out):
    """One library; a soname link is copied together with the file it names (same folder)."""
    path = LIBDIR + "/" + name
    node = find(fs, path)
    if stat.S_ISLNK(node["mode"]):
        target = fs.read(node).decode("utf-8", "replace")
        if "/" in target:
            raise SystemExit("%s links to %s, outside its folder" % (path, target))
        out.link(path, target)
        path = LIBDIR + "/" + target
        node = find(fs, path)
    if not stat.S_ISREG(node["mode"]):
        raise SystemExit("%s is not a file in the image" % path)
    out.file(path, fs.read(node), node["mode"], node["mtime"])


def from_image(image, out, libs):
    """Copies the trees (and the libraries) out of IMAGE; returns READY's lines."""
    number, offset = linux_partition(image)
    fs = Ext4("%s@%d" % (image, offset))
    for tree in TREES:
        node = find(fs, tree)
        if not stat.S_ISDIR(node["mode"]):
            raise SystemExit("%s is not a folder in the image" % tree)
        copy_tree(fs, tree, node, out)
    if libs:
        for name in LIBRARIES:
            copy_library(fs, name, out)
    release = "unknown (no %s)" % RELEASE_FILE
    try:
        node = find(fs, RELEASE_FILE)
        if stat.S_ISREG(node["mode"]):
            release = fs.read(node, 4096).decode("utf-8", "replace").splitlines()[0].strip() or release
    except (FileNotFoundError, IndexError):
        pass
    return ["image " + os.path.abspath(image), "partition %d at byte %d" % (number, offset), "release " + release]


# ---- a running Pi (K4 of platform.md: the Pi 5's own headers) ------------------------------
def from_host(host, out):
    """The same two trees as a tar stream over ssh. Members are copied one by one, as from the image."""
    ssh = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", host]
    stream = subprocess.Popen(ssh + ["tar -C / -cf - usr/include usr/lib/linux"], stdout=subprocess.PIPE)
    try:
        copy_tar(stream.stdout, out)
    except BaseException:
        stream.kill()
        raise
    if stream.wait() != 0:
        raise SystemExit("ssh %s: tar ended with status %d" % (host, stream.returncode))
    release = subprocess.run(ssh + ["head -n 1 " + RELEASE_FILE], stdout=subprocess.PIPE, text=True).stdout.strip()
    return ["host " + host, "release " + (release or "unknown (no %s)" % RELEASE_FILE)]


def copy_tar(handle, out):
    """Folders, files and links of a tar stream; a member outside usr/include or usr/lib/linux is refused."""
    def inside(name):
        path = "/" + posixpath.normpath(name).lstrip("/")
        if not any(path == tree or path.startswith(tree + "/") for tree in TREES):
            raise SystemExit("unexpected member in the stream: " + name)
        return path

    with tarfile.open(fileobj=handle, mode="r|") as archive:
        for member in archive:
            path = inside(member.name)
            if member.isdir():
                out.folder(path)
            elif member.isfile():
                out.file(path, archive.extractfile(member).read(), member.mode, member.mtime)
            elif member.issym():
                out.link(path, member.linkname)
            elif member.islnk():            # a hard link: the same bytes as a file copied before it
                with open(out.local(inside(member.linkname)), "rb") as first:
                    out.file(path, first.read(), member.mode, member.mtime)


# ---- the output folder ----------------------------------------------------------------------
def made_here(folder):
    """True when FOLDER may be replaced: missing, empty, or made by this tool."""
    if not os.path.lexists(folder):
        return True
    if not os.path.isdir(folder) or os.path.islink(folder):
        return False
    names = os.listdir(folder)
    if not names or ".sysroot-partial" in names:
        return True
    try:
        with open(os.path.join(folder, "READY")) as handle:
            return handle.readline().startswith("# Made by tools/linux_check/sysroot.py")
    except OSError:
        return False


def build(out, make):
    """Runs make(Copy) into OUT.partial, writes READY last, then moves the folder to OUT."""
    out = os.path.abspath(out)
    partial = out + ".partial"
    for folder in (out, partial):
        if not made_here(folder):
            raise SystemExit("%s exists and was not made by sysroot.py: not replaced" % folder)
    if os.path.lexists(partial):
        shutil.rmtree(partial)
    os.makedirs(partial)
    open(os.path.join(partial, ".sysroot-partial"), "w").close()
    started = time.time()
    copy = Copy(partial)
    try:
        lines = make(copy)
    except BaseException:                # a refusal, an error or Ctrl-C: no half copy is left behind
        shutil.rmtree(partial, ignore_errors=True)
        raise
    lines.append("copied %d files, %d links, %d folders, %.1f MB in %.1f s" % (
        copy.files, copy.links, copy.folders, copy.size / 1e6, time.time() - started))
    lines.append("made " + time.strftime("%Y-%m-%d %H:%M:%S"))
    with open(os.path.join(partial, "READY"), "w") as handle:
        handle.write("# Made by tools/linux_check/sysroot.py. The Linux check (run.py) uses this folder.\n")
        handle.write("\n".join(lines) + "\n")
    os.remove(os.path.join(partial, ".sysroot-partial"))
    if os.path.lexists(out):
        shutil.rmtree(out)
    os.rename(partial, out)
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("source", help="a whole-card image, or with --from-host the Pi's ssh name")
    parser.add_argument("out", help="the folder to make (e.g. build/linux_sysroot)")
    parser.add_argument("--libs", action="store_true", help="also copy the eleven runtime libraries (images only)")
    parser.add_argument("--from-host", action="store_true", help="SOURCE is a host: copy over ssh")
    args = parser.parse_args()
    if args.from_host:
        if args.libs:
            raise SystemExit("--libs works with an image only")
        lines = build(args.out, lambda copy: from_host(args.source, copy))
    else:
        if not os.path.isfile(args.source):
            raise SystemExit("no OS image: " + args.source)
        lines = build(args.out, lambda copy: from_image(args.source, copy, args.libs))
    print("sysroot %s: %s" % (args.out, "; ".join(lines)))


if __name__ == "__main__":
    main()
