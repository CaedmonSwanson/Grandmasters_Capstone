#!/usr/bin/env python3
"""Symbol-level link pre-flight for aarch64 ELF objects (no linker available on the Mac).

  linkcheck.py PROJECT_REPORT RAYLIB_REPORT LIBDIR

For every link command recorded in PROJECT_REPORT (from `make -n`), take the
objects check.py emitted for it, add raylib members the way an archive is
searched, and verify that every remaining undefined symbol is exported (default
version) by the Debian bookworm runtime libraries named on that link line.
Also reports strong symbols defined twice.
"""
import json
import os
import struct
import sys

SHT_SYMTAB, SHT_DYNSYM, SHT_VERSYM = 2, 11, 0x6FFFFFFF


def elf_symbols(path, dynamic):
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise SystemExit("not a little-endian ELF64 file: " + path)
    shoff = struct.unpack_from("<Q", data, 0x28)[0]
    shentsize, shnum, _ = struct.unpack_from("<HHH", data, 0x3A)
    sections = []
    for index in range(shnum):
        (_, kind, _, _, offset, size, link, _, _, entsize) = struct.unpack_from("<IIQQQQIIQQ", data, shoff + index * shentsize)
        sections.append((kind, offset, size, link, entsize))
    want = SHT_DYNSYM if dynamic else SHT_SYMTAB
    versym = None
    for kind, offset, size, link, entsize in sections:
        if kind == SHT_VERSYM:
            versym = struct.unpack_from("<%dH" % (size // 2), data, offset)
    defined, undefined, weak_undefined = {}, set(), set()
    for kind, offset, size, link, entsize in sections:
        if kind != want:
            continue
        strtab = sections[link][1]
        for index in range(size // 24):
            name_off, info, _, shndx, _, _ = struct.unpack_from("<IBBHQQ", data, offset + index * 24)
            bind, kind_sym = info >> 4, info & 15
            if bind not in (1, 2) or kind_sym in (3, 4):
                continue
            end = data.index(b"\0", strtab + name_off)
            name = data[strtab + name_off:end].decode("ascii", "replace")
            if not name:
                continue
            if shndx == 0:
                (weak_undefined if bind == 2 else undefined).add(name)
                continue
            if dynamic and versym is not None and versym[index] & 0x8000:
                continue                      # non-default (compat) version: new links cannot bind to it
            defined[name] = "weak" if bind == 2 else ("common" if shndx == 0xFFF2 else "strong")
    return defined, undefined, weak_undefined


def main():
    project = json.load(open(sys.argv[1]))
    raylib = json.load(open(sys.argv[2])) if sys.argv[2] != "-" else {"objects": []}
    libdir = sys.argv[3]
    library_files = {
        "-lm": "libm.so.6", "-lpthread": "libpthread.so.0", "-ldl": "libdl.so.2", "-lrt": "librt.so.1",
        "-lGL": "libGL.so.1.7.0", "-l:libGL.so.1": "libGL.so.1.7.0",
        "-lX11": "libX11.so.6.4.0", "-l:libX11.so.6": "libX11.so.6.4.0",
    }
    exports = {}
    for name in set(library_files.values()) | {"libc.so.6"}:
        exports[name] = elf_symbols(os.path.join(libdir, name), True)[0]
    archive = []
    for item in raylib["objects"]:
        if item["ok"]:
            archive.append((os.path.basename(item["source"]), elf_symbols(item["obj"], False)))
    by_output = {}
    loose = {}
    for item in project["objects"]:
        if not item["ok"]:
            continue
        if item["make_output"]:
            by_output[item["make_output"]] = item
        else:
            loose[item["source"]] = item
    for link in project["links"]:
        print("== %s   (libs: %s)" % (link["output"], " ".join(link["libs"])))
        members = []
        missing = []
        uses_archive = False
        for name in link["objects"]:
            if name.endswith(".a"):
                uses_archive = True
            elif name in by_output:
                members.append((by_output[name]["source"], elf_symbols(by_output[name]["obj"], False)))
            else:
                missing.append(name)
        for name in link["sources"]:
            if name in loose:
                members.append((name, elf_symbols(loose[name]["obj"], False)))
            else:
                missing.append(name)
        if missing:
            print("   NO OBJECT EMITTED FOR: " + ", ".join(missing))
        pool = list(archive) if uses_archive else []
        changed = True
        while changed:                         # archive search: pull members that satisfy an undefined symbol
            changed = False
            have = set()
            need = set()
            for _, (defined, undefined, _) in members:
                have |= set(defined)
                need |= undefined
            need -= have
            for entry in list(pool):
                if need & set(entry[1][0]):
                    members.append(entry)
                    pool.remove(entry)
                    changed = True
        owners = {}
        for source, (defined, _, _) in members:
            for name, strength in defined.items():
                owners.setdefault(name, []).append((source, strength))
        duplicates = {name: who for name, who in owners.items()
                      if sum(1 for _, strength in who if strength == "strong") > 1}
        need, weak = set(), set()
        users = {}
        for source, (_, undefined, weak_undefined) in members:
            need |= undefined
            weak |= weak_undefined
            for name in undefined:
                users.setdefault(name, []).append(source)
        need -= set(owners)
        libs = ["libc.so.6"] + [library_files[flag] for flag in link["libs"] if flag in library_files]
        resolved = {}
        unresolved = []
        for name in sorted(need):
            for lib in libs:
                if name in exports[lib]:
                    resolved.setdefault(lib, []).append(name)
                    break
            else:
                unresolved.append(name)
        print("   objects linked: %d (%d from libraylib.a%s)" % (
            len(members), sum(1 for entry in archive if entry in members) if uses_archive else 0,
            "; not pulled: " + ",".join(e[0] for e in pool) if pool else ""))
        for lib in libs:
            names = resolved.get(lib, [])
            shown = " ".join(names) if lib not in ("libc.so.6", "libm.so.6") else ""
            print("   %-16s resolves %3d symbols %s" % (lib, len(names), shown))
        elsewhere = {}
        for name in unresolved:
            found = [lib for lib, table in exports.items() if name in table]
            elsewhere[name] = found
        print("   UNRESOLVED: %d" % len(unresolved))
        for name in unresolved:
            print("      %-34s used by %s%s" % (name, ", ".join(sorted(set(users[name]))[:4]),
                                                ("   [exported by " + ",".join(elsewhere[name]) + " which is NOT on this link line]") if elsewhere[name] else ""))
        print("   weak undefined (fine): %s" % (" ".join(sorted(weak - set(owners))) or "none"))
        print("   multiply defined strong symbols: %d" % len(duplicates))
        for name, who in sorted(duplicates.items()):
            print("      %s: %s" % (name, ", ".join(source for source, _ in who)))


if __name__ == "__main__":
    main()
