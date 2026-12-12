"""Read the team's Altium files: the compound-file container and its text records.

An Altium .SchDoc or .PcbDoc is an OLE2 compound file (the old Microsoft Office container):
a small file system of named streams ("FileHeader", "Components6/Data"). Compound(path)
finds a stream by its path and returns its bytes. Inside, most records are text of the form
"|KEY=VALUE|KEY=VALUE|", each behind a 4-byte length; fields() splits one, sch_records() reads
every record of a schematic sheet and pcb_text_records() the property records of a board stream.

Used by tools/build_bom.py (the PCB viewer's bill of materials) and tools/build_schematics.py
(its sheets). Python standard library only; the Altium files are opened read only and never
written. Record meanings: https://dev-docs.kicad.org/en/import-formats/altium/
"""
import struct
from pathlib import Path


class Compound:
    """The streams of a compound file, by path ("Components6/Data"). Read only."""
    FREE, END = 0xFFFFFFFF, 0xFFFFFFFE

    def __init__(self, path):
        self.data = d = Path(path).read_bytes()
        if d[:8] != bytes.fromhex("D0CF11E0A1B11AE1"):
            raise ValueError("not a compound file: %s" % path)
        self.sector = 1 << struct.unpack_from("<H", d, 0x1E)[0]
        self.mini = 1 << struct.unpack_from("<H", d, 0x20)[0]
        fat_sectors, dir_start = struct.unpack_from("<II", d, 0x2C)
        self.cutoff, minifat_start, minifat_count, difat_start, difat_count = struct.unpack_from("<IIIII", d, 0x38)
        # The allocation table's sectors: 109 named in the header, the rest in a chain of DIFAT sectors.
        difat = list(struct.unpack_from("<109I", d, 0x4C))
        per = self.sector // 4
        while difat_start not in (self.FREE, self.END) and difat_count > 0:
            block = struct.unpack_from("<%dI" % per, d, self.offset(difat_start))
            difat += block[:-1]
            difat_start = block[-1]
            difat_count -= 1
        self.fat = []
        for s in difat[:fat_sectors]:
            if s not in (self.FREE, self.END):
                self.fat += struct.unpack_from("<%dI" % per, d, self.offset(s))
        # The directory: 128-byte entries forming a tree of storages (folders) and streams.
        self.entries = []
        raw = self.chain(dir_start)
        for i in range(0, len(raw), 128):
            e = raw[i:i + 128]
            n = struct.unpack_from("<H", e, 0x40)[0]
            if n < 2:
                self.entries.append(None)
                continue
            left, right, child = struct.unpack_from("<III", e, 0x44)
            size = struct.unpack_from("<Q", e, 0x78)[0]
            if self.sector == 512:
                size &= 0xFFFFFFFF
            self.entries.append((e[:n - 2].decode("utf-16-le"), e[0x42], left, right, child,
                                 struct.unpack_from("<I", e, 0x74)[0], size))
        root = self.entries[0]
        self.ministream = self.chain(root[5])[:root[6]]
        self.minifat = []
        if minifat_count:
            m = self.chain(minifat_start)
            self.minifat = list(struct.unpack_from("<%dI" % (len(m) // 4), m, 0))
        self.paths = {}
        self.walk(root[4], "")

    def offset(self, sector):
        return (sector + 1) * self.sector

    def chain(self, start):
        out, steps = [], 0
        while start not in (self.FREE, self.END):
            out.append(self.data[self.offset(start):self.offset(start) + self.sector])
            start = self.fat[start]
            steps += 1
            if steps > len(self.fat):
                raise ValueError("a sector chain loops")
        return b"".join(out)

    def walk(self, index, prefix):
        if index == self.FREE or index >= len(self.entries) or self.entries[index] is None:
            return
        name, kind, left, right, child, start, size = self.entries[index]
        self.walk(left, prefix)
        if kind == 2:
            self.paths[prefix + name] = (start, size)
        elif kind == 1:
            self.walk(child, prefix + name + "/")
        self.walk(right, prefix)

    def exists(self, path):
        return path in self.paths

    def read(self, path):
        start, size = self.paths[path]
        if size >= self.cutoff:
            return self.chain(start)[:size]
        out = []                                    # a small stream lives in the mini stream
        while start not in (self.FREE, self.END):
            out.append(self.ministream[start * self.mini:(start + 1) * self.mini])
            start = self.minifat[start]
        return b"".join(out)[:size]


def fields(raw):
    """One '|KEY=VALUE|...' record as a dict. Keys upper case. A %UTF8%KEY value is UTF-8,
    every other one Windows-1252 (Altium writes both spellings when a text is not plain ASCII)."""
    out = {}
    for part in raw.rstrip(b"\0").split(b"|"):
        if b"=" not in part:
            continue
        key, value = part.split(b"=", 1)
        key = key.decode("cp1252", errors="replace").upper()
        out[key] = value.decode("utf-8" if key.startswith("%UTF8%") else "cp1252", errors="replace")
    return out


def sch_records(path):
    """Every record of a schematic sheet's FileHeader stream, in file order (the order the
    OWNERINDEX fields count in). A binary record is {'RECORD': '-1'}; the header is left out."""
    data = Compound(path).read("FileHeader")
    at, records = 0, []
    while at + 4 <= len(data):
        length = struct.unpack_from("<I", data, at)[0]
        at += 4
        binary, length = length >> 24, length & 0xFFFFFF
        if at + length > len(data):
            raise ValueError("a truncated record in %s" % path)
        raw = data[at:at + length]
        at += length
        record = {"RECORD": "-1"} if binary else fields(raw)
        if "HEADER" not in record:
            records.append(record)
    return records


def stream_count(compound, name):
    """The record count a board stream's Header holds (0 when the stream is absent)."""
    header = name + "/Header"
    return struct.unpack("<I", compound.read(header)[:4])[0] if compound.exists(header) else 0


def pcb_text_records(compound, name):
    """The property records of a board stream such as Components6 (4-byte length, then text)."""
    path = name + "/Data"
    data = compound.read(path) if compound.exists(path) else b""
    at, out = 0, []
    while at + 4 <= len(data):
        n = struct.unpack_from("<I", data, at)[0]
        at += 4
        out.append(fields(data[at:at + n]))
        at += n
    return out


def pcb_binary_records(compound, name, kind, blocks):
    """The binary records of a board stream such as Pads6: each one byte of type, then
    `blocks` blocks, each behind a 4-byte length. Returns a list of block lists."""
    path = name + "/Data"
    data = compound.read(path) if compound.exists(path) else b""
    at, out = 0, []
    while at < len(data):
        if data[at] != kind:
            raise ValueError("%s: record type %d where %d was expected" % (name, data[at], kind))
        at += 1
        record = []
        for _ in range(blocks):
            n = struct.unpack_from("<I", data, at)[0]
            at += 4
            record.append(data[at:at + n])
            at += n
        out.append(record)
    return out
