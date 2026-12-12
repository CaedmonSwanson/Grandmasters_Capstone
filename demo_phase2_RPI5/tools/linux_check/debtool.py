#!/usr/bin/env python3
"""Debian bookworm package fetcher / header extractor. Python 3 stdlib only.

  debtool.py index   WORK                    download Release + Packages.xz (arm64, all), verify
  debtool.py fetch   WORK PKG...             resolve in the index, download, verify SHA256
  debtool.py extract WORK DEST MODE PKG...   extract ./usr/include/ of fetched packages
                                             MODE=strip -> DEST/X11/...        (shipped bundle)
                                             MODE=keep  -> DEST/usr/include/.. (check sysroot)
  debtool.py list    WORK PKG                every path inside the package's data archive
  debtool.py info    WORK PKG...             Version / Architecture / Depends from the index
  debtool.py sources WORK BUNDLE_DIR TAG     write BUNDLE_DIR/SOURCES.txt from the extract manifest
  debtool.py files   WORK DEST PKG PATH...   copy individual regular files (scratch only, for analysis)

Only deb.debian.org is contacted; redirects to any other host are refused.
"""
import hashlib
import io
import json
import lzma
import os
import shutil
import sys
import tarfile
import urllib.error
import urllib.parse
import urllib.request

HOST = "deb.debian.org"
BASE = "https://" + HOST + "/debian/"
SUITE = "bookworm"
INDEXES = ["main/binary-arm64/Packages.xz", "main/binary-all/Packages.xz"]
INCLUDE_PREFIX = "usr/include/"


class PinnedRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if urllib.parse.urlsplit(newurl).hostname != HOST:
            raise urllib.error.HTTPError(newurl, code, "redirect leaves " + HOST, headers, fp)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


OPENER = urllib.request.build_opener(PinnedRedirect)
OPENER.addheaders = [("User-Agent", "python-urllib")]


def download(url):
    if urllib.parse.urlsplit(url).hostname != HOST:
        raise SystemExit("refusing non-" + HOST + " URL: " + url)
    with OPENER.open(url, timeout=180) as response:
        return response.read()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


# ---- index -------------------------------------------------------------------
def cmd_index(work):
    folder = os.path.join(work, "indices")
    os.makedirs(folder, exist_ok=True)
    release = download(BASE + "dists/" + SUITE + "/Release")
    with open(os.path.join(folder, "Release"), "wb") as handle:
        handle.write(release)
    wanted = {}
    section = None
    info = {}
    for line in release.decode("utf-8", "replace").splitlines():
        if line and not line.startswith(" "):
            key, _, value = line.partition(":")
            section = key
            if value.strip():
                info[key] = value.strip()
            continue
        if section == "SHA256":
            digest, size, path = line.split()
            wanted[path] = (digest, int(size))
    print("Release: suite=%s codename=%s version=%s date=%s" % (
        info.get("Suite"), info.get("Codename"), info.get("Version"), info.get("Date")))
    for path in INDEXES:
        data = download(BASE + "dists/" + SUITE + "/" + path)
        digest, size = wanted[path]
        if len(data) != size or sha256(data) != digest:
            raise SystemExit("index mismatch against Release: " + path)
        name = path.replace("/", "_")
        with open(os.path.join(folder, name), "wb") as handle:
            handle.write(data)
        print("ok  %-34s %9d bytes  sha256 %s (matches Release)" % (path, size, digest))
    with open(os.path.join(folder, "release_info.json"), "w") as handle:
        json.dump(info, handle, indent=1)


def load_index(work):
    """name -> list of stanza dicts, arm64 index first, then binary-all."""
    table = {}
    for path in INDEXES:
        name = os.path.join(work, "indices", path.replace("/", "_"))
        text = lzma.decompress(open(name, "rb").read()).decode("utf-8", "replace")
        for block in text.split("\n\n"):
            if not block.strip():
                continue
            stanza = {}
            key = None
            for line in block.split("\n"):
                if line[:1] in (" ", "\t"):
                    if key:
                        stanza[key] += "\n" + line
                    continue
                key, _, value = line.partition(":")
                stanza[key] = value.strip()
            stanza["_index"] = path
            table.setdefault(stanza.get("Package"), []).append(stanza)
    return table


def resolve(table, package):
    candidates = table.get(package) or []
    # The same arch:all stanza appears in both indices; collapse identical files.
    unique = {}
    for stanza in candidates:
        unique.setdefault(stanza["Filename"], stanza)
    if not unique:
        raise SystemExit("package not in bookworm index: " + package)
    if len(unique) > 1:
        raise SystemExit("ambiguous versions for " + package + ": " + ", ".join(unique))
    return next(iter(unique.values()))


def manifest_path(work):
    return os.path.join(work, "debs", "manifest.json")


def load_manifest(work):
    try:
        return json.load(open(manifest_path(work)))
    except FileNotFoundError:
        return {}


def cmd_fetch(work, packages):
    table = load_index(work)
    manifest = load_manifest(work)
    folder = os.path.join(work, "debs")
    os.makedirs(folder, exist_ok=True)
    for package in packages:
        stanza = resolve(table, package)
        url = BASE + stanza["Filename"]
        target = os.path.join(folder, os.path.basename(stanza["Filename"]))
        data = None
        if os.path.exists(target):
            data = open(target, "rb").read()
            if sha256(data) != stanza["SHA256"]:
                data = None
        cached = data is not None
        if data is None:
            data = download(url)
        digest = sha256(data)
        if digest != stanza["SHA256"] or len(data) != int(stanza["Size"]):
            raise SystemExit("SHA256/size MISMATCH for %s: got %s (%d bytes), index says %s (%s bytes)" % (
                package, digest, len(data), stanza["SHA256"], stanza["Size"]))
        if not cached:
            with open(target, "wb") as handle:
                handle.write(data)
        manifest[package] = {
            "package": package, "version": stanza["Version"], "architecture": stanza["Architecture"],
            "source": stanza.get("Source", package), "filename": stanza["Filename"], "url": url,
            "sha256": digest, "size": len(data), "depends": stanza.get("Depends", ""),
            "index": stanza["_index"], "file": target,
        }
        print("ok  %-18s %-28s %-5s %8d bytes  sha256 %s%s" % (
            package, stanza["Version"], stanza["Architecture"], len(data), digest,
            "  (cached)" if cached else ""))
    with open(manifest_path(work), "w") as handle:
        json.dump(manifest, handle, indent=1, sort_keys=True)


def cmd_info(work, packages):
    table = load_index(work)
    for package in packages:
        stanza = resolve(table, package)
        print("%s %s [%s]\n    Depends: %s" % (package, stanza["Version"], stanza["Architecture"],
                                               stanza.get("Depends", "(none)")))


# ---- .deb parsing ------------------------------------------------------------
def ar_members(data):
    if data[:8] != b"!<arch>\n":
        raise SystemExit("not an ar archive")
    offset = 8
    while offset + 60 <= len(data):
        header = data[offset:offset + 60]
        if header[58:60] != b"`\n":
            raise SystemExit("corrupt ar member header")
        name = header[:16].decode("ascii").strip().rstrip("/")
        size = int(header[48:58].decode("ascii").strip())
        yield name, data[offset + 60:offset + 60 + size]
        offset += 60 + size + (size & 1)


def data_tar(deb_bytes):
    for name, body in ar_members(deb_bytes):
        if name.startswith("data.tar"):
            if name.endswith(".zst"):
                raise SystemExit("zstd data archive is not supported by the stdlib: " + name)
            return name, tarfile.open(fileobj=io.BytesIO(body), mode="r:*")
    raise SystemExit("no data.tar member in .deb")


def open_package(work, package):
    entry = load_manifest(work).get(package)
    if not entry:
        raise SystemExit("package was not fetched: " + package)
    data = open(entry["file"], "rb").read()
    if sha256(data) != entry["sha256"]:
        raise SystemExit("cached .deb no longer matches its recorded SHA256: " + package)
    return entry, data_tar(data)


def clean_name(name):
    while name.startswith("./"):
        name = name[2:]
    name = name.lstrip("/")
    parts = [part for part in name.split("/") if part not in ("", ".")]
    if ".." in parts:
        raise SystemExit("unsafe archive path: " + name)
    return "/".join(parts)


def cmd_list(work, package):
    _, (member_name, archive) = open_package(work, package)
    print("# " + member_name)
    for member in archive:
        kind = "d" if member.isdir() else "l" if member.issym() else "h" if member.islnk() else "-"
        extra = (" -> " + member.linkname) if (member.issym() or member.islnk()) else ""
        print("%s %9d %s%s" % (kind, member.size, clean_name(member.name), extra))


def cmd_extract(work, dest, mode, packages):
    if mode not in ("strip", "keep"):
        raise SystemExit("MODE must be strip or keep")
    dest = os.path.abspath(dest)
    work_abs = os.path.abspath(work)
    allowed = dest.endswith(os.path.join("vendor", "linux_headers", "include")) or \
        os.path.commonpath([dest, work_abs]) == work_abs
    if not allowed or dest == work_abs:
        raise SystemExit("refusing to write outside the scratch folder / vendor/linux_headers/include: " + dest)
    root = dest if mode == "strip" else os.path.join(dest, "usr", "include")
    if os.path.isdir(root):
        shutil.rmtree(root)          # always a clean, reproducible extraction
    os.makedirs(root)
    owners = {}                      # relative path -> package
    links = []                       # (package, relative path, kind, linkname)
    records = []
    for package in packages:
        entry, (member_name, archive) = open_package(work, package)
        files = []
        for member in archive:
            name = clean_name(member.name)
            if not name.startswith(INCLUDE_PREFIX):
                continue
            relative = name[len(INCLUDE_PREFIX):]
            if not relative:
                continue
            target = os.path.join(root, relative)
            if member.isdir():
                os.makedirs(target, exist_ok=True)
            elif member.isreg():
                content = archive.extractfile(member).read()
                if relative in owners:
                    same = open(target, "rb").read() == content
                    print("NOTE %s also shipped by %s (%s)" % (
                        relative, owners[relative], "identical" if same else "DIFFERENT; keeping first"))
                    if not same:
                        continue
                os.makedirs(os.path.dirname(target), exist_ok=True)
                with open(target, "wb") as handle:
                    handle.write(content)
                os.chmod(target, 0o644)
                owners.setdefault(relative, package)
                files.append((relative, len(content)))
            elif member.issym() or member.islnk():
                links.append((package, relative, "sym" if member.issym() else "hard", member.linkname))
            else:
                print("SKIP special member %s in %s" % (name, package))
        record = dict(entry)
        record["data_member"] = member_name
        record["files"] = sorted(files)
        records.append(record)
    # Links are materialised as plain copies so the tree survives any copy tool or filesystem.
    by_package = {record["package"]: record for record in records}
    for package, relative, kind, linkname in links:
        if kind == "sym":
            if linkname.startswith("/"):
                resolved = clean_name(linkname)
                resolved = resolved[len(INCLUDE_PREFIX):] if resolved.startswith(INCLUDE_PREFIX) else None
            else:
                resolved = os.path.normpath(os.path.join(os.path.dirname(relative), linkname))
                if resolved.startswith(".."):
                    resolved = None
        else:
            resolved = clean_name(linkname)
            resolved = resolved[len(INCLUDE_PREFIX):] if resolved.startswith(INCLUDE_PREFIX) else None
        source = os.path.join(root, resolved) if resolved else None
        target = os.path.join(root, relative)
        if source and os.path.isfile(source):
            os.makedirs(os.path.dirname(target), exist_ok=True)
            shutil.copyfile(source, target)
            os.chmod(target, 0o644)
            by_package[package]["files"].append((relative, os.path.getsize(target)))
            print("LINK %s (%s -> %s) copied as a regular file" % (relative, kind, linkname))
        elif source and os.path.isdir(source):
            shutil.copytree(source, target, dirs_exist_ok=True)
            count = 0
            for folder, _, names in os.walk(target):
                for name in names:
                    path = os.path.join(folder, name)
                    by_package[package]["files"].append((os.path.relpath(path, root), os.path.getsize(path)))
                    count += 1
            print("LINK %s (%s -> %s) copied as a directory, %d files" % (relative, kind, linkname, count))
        else:
            print("UNRESOLVED LINK %s (%s -> %s) from %s: not extracted" % (relative, kind, linkname, package))
    total_files = total_bytes = 0
    for record in records:
        record["files"] = sorted(set(tuple(item) for item in record["files"]))
        count = len(record["files"])
        size = sum(item[1] for item in record["files"])
        total_files += count
        total_bytes += size
        print("%-18s %-28s %4d headers %9d bytes" % (record["package"], record["version"], count, size))
    print("TOTAL %d files, %d bytes -> %s" % (total_files, total_bytes, root))
    tag = "bundle" if mode == "strip" else os.path.basename(dest)
    out = os.path.join(work, "extract_" + tag + ".json")
    with open(out, "w") as handle:
        json.dump({"root": root, "mode": mode, "packages": records,
                   "total_files": total_files, "total_bytes": total_bytes}, handle, indent=1)
    print("manifest: " + out)


def cmd_files(work, dest, package, paths):
    dest = os.path.abspath(dest)
    work_abs = os.path.abspath(work)
    if os.path.commonpath([dest, work_abs]) != work_abs or dest == work_abs:
        raise SystemExit("files are only extracted into the scratch folder")
    os.makedirs(dest, exist_ok=True)
    _, (_, archive) = open_package(work, package)
    wanted = set(paths)
    for member in archive:
        name = clean_name(member.name)
        if name in wanted and member.isreg():
            target = os.path.join(dest, os.path.basename(name))
            with open(target, "wb") as handle:
                handle.write(archive.extractfile(member).read())
            os.chmod(target, 0o644)       # data only: never executable
            wanted.discard(name)
            print("copied %s (%d bytes)" % (name, member.size))
    for name in sorted(wanted):
        print("NOT FOUND as a regular file: " + name)


def cmd_sources(work, bundle_dir, tag):
    bundle_dir = os.path.abspath(bundle_dir)
    if not bundle_dir.endswith(os.path.join("vendor", "linux_headers")):
        raise SystemExit("SOURCES.txt belongs in vendor/linux_headers: " + bundle_dir)
    manifest = json.load(open(os.path.join(work, "extract_" + tag + ".json")))
    release = json.load(open(os.path.join(work, "indices", "release_info.json")))
    # Each package's own copyright statement travels with the headers.
    notices = os.path.join(bundle_dir, "copyright")
    if os.path.isdir(notices):
        shutil.rmtree(notices)
    os.makedirs(notices)
    for record in manifest["packages"]:
        _, (_, archive) = open_package(work, record["package"])
        wanted = "usr/share/doc/%s/copyright" % record["package"]
        found = False
        for member in archive:
            if clean_name(member.name) == wanted and member.isreg():
                target = os.path.join(notices, record["package"] + ".txt")
                with open(target, "wb") as handle:
                    handle.write(archive.extractfile(member).read())
                os.chmod(target, 0o644)
                found = True
        if not found:
            raise SystemExit("no copyright file in " + record["package"])
    lines = [
        "Linux X11 / OpenGL development headers (bundled, unmodified)",
        "===========================================================",
        "",
        "include/ holds C header files copied byte for byte out of official Debian 12",
        "\"bookworm\" arm64 binary packages (the base of Raspberry Pi OS Bookworm). Nothing",
        "was edited, generated or patched. Only what the packages install under",
        "/usr/include/ was taken: no libraries, no pkg-config files, no documentation.",
        "",
        "Why they are here: this program is built on a Raspberry Pi 3B+ that has no",
        "network access. A fresh Raspberry Pi OS desktop image has the compiler and the",
        "X11/OpenGL runtime libraries but not the matching -dev packages, so the headers",
        "needed to compile raylib 5.5 (bundled GLFW 3.4, X11) and visual_lab/display.c",
        "travel with the project. They are only put on the compiler's include path (see",
        "the Makefile); nothing here is linked, installed or run.",
        "",
        "Licences",
        "--------",
        "X11/...                         X.Org: MIT/X11-style permission notices",
        "GL/gl.h, GL/glx.h               Mesa: MIT",
        "GL/glext.h, glcorearb.h,",
        "  glxext.h                      The Khronos Group: MIT (SPDX tag in each file)",
        "KHR/khrplatform.h               The Khronos Group: MIT-style",
        "EGL/*.h                         The Khronos Group: Apache-2.0 (SPDX tag in each file)",
        "GL/glxproto.h, glxint.h, glxmd.h,",
        "  glxtokens.h, GL/internal/     SGI Free Software License B 2.0 (MIT-style)",
        "Each file keeps its original copyright and permission notice. The complete",
        "statement of every package (its /usr/share/doc/<package>/copyright, unmodified)",
        "is in copyright/<package>.txt next to this file.",
        "",
        "Origin",
        "------",
        "Archive : " + BASE,
        "Suite   : %s (Debian %s; Release file dated %s)" % (
            release.get("Codename", SUITE), release.get("Version", "12"), release.get("Date", "?")),
        "Indices : dists/bookworm/main/binary-arm64/Packages.xz and binary-all/Packages.xz,",
        "          both checked against the SHA256 list in dists/bookworm/Release",
        "Each .deb was downloaded over HTTPS from deb.debian.org and its SHA256 and size",
        "were compared with the package index before anything was extracted.",
        "",
        "Packages",
        "--------",
    ]
    for record in manifest["packages"]:
        lines += [
            "%s %s (%s), source package %s" % (
                record["package"], record["version"], record["architecture"],
                record["source"].split(" ")[0]),
            "    url    : " + record["url"],
            "    sha256 : " + record["sha256"],
            "    files  : %d headers, %d bytes (from a %d-byte .deb)" % (
                len(record["files"]), sum(item[1] for item in record["files"]), record["size"]),
            "",
        ]
    lines += [
        "Total: %d header files, %d bytes." % (manifest["total_files"], manifest["total_bytes"]),
        "",
        "Completeness was checked on the development machine by compiling every raylib",
        "source (rcore, rshapes, rtextures, rtext, utils, rglfw, rmodels, raudio; flags",
        "of raylib's own Makefile for Linux/X11, OpenGL 2.1 and 3.3) and every project",
        "source for aarch64-linux-gnu against Debian's libc6-dev and linux-libc-dev plus",
        "this folder only. No further package was needed.",
        "",
        "To reproduce: download each url above, check its SHA256, unpack the data.tar.xz",
        "member of the .deb (an ar archive) and copy ./usr/include/* into include/.",
        "",
    ]
    target = os.path.join(bundle_dir, "SOURCES.txt")
    with open(target, "w") as handle:
        handle.write("\n".join(lines))
    print("wrote " + target)
    print("wrote %d copyright files into %s" % (len(manifest["packages"]), notices))


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    command, work = argv[1], argv[2]
    if command == "index":
        cmd_index(work)
    elif command == "fetch":
        cmd_fetch(work, argv[3:])
    elif command == "info":
        cmd_info(work, argv[3:])
    elif command == "list":
        cmd_list(work, argv[3])
    elif command == "extract":
        cmd_extract(work, argv[3], argv[4], argv[5:])
    elif command == "files":
        cmd_files(work, argv[3], argv[4], argv[5:])
    elif command == "sources":
        cmd_sources(work, argv[3], argv[4])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main(sys.argv)
