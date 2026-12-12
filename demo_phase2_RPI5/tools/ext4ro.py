#!/usr/bin/env python3
"""Strictly read-only ext4 browser (stdlib only).

The device or image is opened with O_RDONLY and this program contains no
write path to it. The journal is not replayed, so files changed just before an
unclean shutdown may read as their previous on-disk version.

  ext4ro.py DEV sb
  ext4ro.py DEV ls PATH
  ext4ro.py DEV stat PATH
  ext4ro.py DEV cat PATH [MAXBYTES]
  ext4ro.py DEV find PATH [MAXDEPTH] [SUBSTRING]
  ext4ro.py DEV get PATH OUTDIR [MAXFILEBYTES]   copy a file or tree out
"""
import os
import posixpath
import stat as st
import struct
import sys
import time

EXTENTS_FL = 0x80000
INLINE_FL = 0x10000000
ALIGN = 4096


class Ext4:
    def __init__(self, path):
        # "IMAGE@BYTES" reads a partition inside a whole-disk image file.
        self.base = 0
        if '@' in path:
            path, offset = path.rsplit('@', 1)
            self.base = int(offset)
        self.fd = os.open(path, os.O_RDONLY)
        sb = self.pread(1024, 1024)
        (self.inodes_count, blocks_lo) = struct.unpack_from('<II', sb, 0)
        self.first_data_block, log_bs = struct.unpack_from('<II', sb, 0x14)
        self.blocks_per_group = struct.unpack_from('<I', sb, 0x20)[0]
        self.inodes_per_group = struct.unpack_from('<I', sb, 0x28)[0]
        magic, self.state = struct.unpack_from('<HH', sb, 0x38)
        if magic != 0xEF53:
            raise SystemExit('Not an ext2/3/4 filesystem (magic %#x)' % magic)
        self.bs = 1024 << log_bs
        self.inode_size = struct.unpack_from('<H', sb, 0x58)[0]
        self.compat, self.incompat, self.ro_compat = struct.unpack_from('<III', sb, 0x5C)
        self.volume = sb[0x78:0x88].split(b'\0')[0].decode('latin1')
        self.is64 = bool(self.incompat & 0x80)
        self.desc_size = struct.unpack_from('<H', sb, 0xFE)[0] if self.is64 else 32
        if self.desc_size < 32:
            self.desc_size = 32
        blocks_hi = struct.unpack_from('<I', sb, 0x150)[0] if self.is64 else 0
        self.blocks_count = blocks_lo | (blocks_hi << 32)
        self.first_meta_bg = struct.unpack_from('<I', sb, 0x104)[0]
        self.groups = (self.blocks_count - self.first_data_block + self.blocks_per_group - 1) // self.blocks_per_group
        self.desc_per_block = self.bs // self.desc_size
        self._desc_cache = {}
        self._block_cache = {}

    def pread(self, offset, size):
        start = offset - offset % ALIGN
        end = offset + size
        end += (-end) % ALIGN
        data = os.pread(self.fd, end - start, self.base + start)
        return data[offset - start:offset - start + size]

    def block(self, number):
        cached = self._block_cache.get(number)
        if cached is None:
            cached = self.pread(number * self.bs, self.bs)
            if len(self._block_cache) > 4096:
                self._block_cache.clear()
            self._block_cache[number] = cached
        return cached

    def _has_super(self, group):
        if group <= 1 or not (self.ro_compat & 1):
            return True
        for base in (3, 5, 7):
            n = base
            while n < group:
                n *= base
            if n == group:
                return True
        return False

    def _desc_block(self, index):
        if not (self.incompat & 0x10) or index < self.first_meta_bg:
            return self.first_data_block + 1 + index
        group = self.desc_per_block * index
        first = self.first_data_block + group * self.blocks_per_group
        return first + (1 if self._has_super(group) else 0)

    def group_desc(self, group):
        if group not in self._desc_cache:
            data = self.block(self._desc_block(group // self.desc_per_block))
            off = (group % self.desc_per_block) * self.desc_size
            table = struct.unpack_from('<I', data, off + 8)[0]
            if self.desc_size >= 64:
                table |= struct.unpack_from('<I', data, off + 0x28)[0] << 32
            self._desc_cache[group] = table
        return self._desc_cache[group]

    def inode(self, number):
        if number < 1 or number > self.inodes_count:
            raise ValueError('inode %d out of range' % number)
        group, index = divmod(number - 1, self.inodes_per_group)
        raw = self.pread(self.group_desc(group) * self.bs + index * self.inode_size, self.inode_size)
        mode, uid, size_lo, atime, ctime, mtime, dtime, gid, links, blocks, flags = struct.unpack_from('<HHIIIIIHHII', raw, 0)
        size = size_lo | (struct.unpack_from('<I', raw, 0x6C)[0] << 32)
        uid |= struct.unpack_from('<H', raw, 0x78)[0] << 16
        gid |= struct.unpack_from('<H', raw, 0x7A)[0] << 16
        return {'ino': number, 'mode': mode, 'uid': uid, 'gid': gid, 'size': size, 'mtime': mtime,
                'links': links, 'flags': flags, 'iblock': raw[0x28:0x28 + 60], 'blocks': blocks}

    def _extents(self, node):
        magic, entries, _max, depth = struct.unpack_from('<HHHH', node, 0)
        if magic != 0xF30A:
            raise ValueError('bad extent header')
        for i in range(entries):
            off = 12 + i * 12
            if depth == 0:
                lblock, length, hi, lo = struct.unpack_from('<IHHI', node, off)
                init = length <= 32768
                if not init:
                    length -= 32768
                yield lblock, length, lo | (hi << 32), init
            else:
                _lblock, lo, hi = struct.unpack_from('<IIH', node, off)
                yield from self._extents(self.block(lo | (hi << 32)))

    def _mapped(self, ino):
        """Yield (logical_block, physical_block or None) runs as (lblock, count, pblock)."""
        if ino['flags'] & EXTENTS_FL:
            for lblock, length, pblock, init in sorted(self._extents(ino['iblock'])):
                yield lblock, length, pblock if init else None
            return
        ptrs = struct.unpack('<15I', ino['iblock'])
        per = self.bs // 4
        logical = 0

        def walk(block, level):
            nonlocal logical
            if level == 0:
                yield logical, 1, block or None
                logical += 1
                return
            if not block:
                yield logical, per ** level, None
                logical += per ** level
                return
            for child in struct.unpack('<%dI' % per, self.block(block)):
                yield from walk(child, level - 1)

        for p in ptrs[:12]:
            yield from walk(p, 0)
        for level, p in ((1, ptrs[12]), (2, ptrs[13]), (3, ptrs[14])):
            yield from walk(p, level)

    def read(self, ino, limit=None):
        size = ino['size'] if limit is None else min(ino['size'], limit)
        if ino['flags'] & INLINE_FL:
            return ino['iblock'][:size]
        if st.S_ISLNK(ino['mode']) and ino['size'] < 60 and not (ino['flags'] & EXTENTS_FL):
            return ino['iblock'][:size]
        out = bytearray(size)
        for lblock, count, pblock in self._mapped(ino):
            start = lblock * self.bs
            if start >= size:
                break
            if pblock is None:
                continue
            length = min(count * self.bs, size - start)
            done = 0
            while done < length:
                chunk = min(length - done, 4 << 20)
                out[start + done:start + done + chunk] = self.pread(pblock * self.bs + done, chunk)
                done += chunk
        return bytes(out)

    def listdir(self, ino):
        data = self.read(ino)
        entries, off = [], 0
        while off + 8 <= len(data):
            child, rec_len, name_len, ftype = struct.unpack_from('<IHBB', data, off)
            if rec_len < 8:
                off = (off // self.bs + 1) * self.bs
                continue
            if child and name_len:
                name = data[off + 8:off + 8 + name_len].decode('utf-8', 'replace')
                if name not in ('.', '..'):
                    entries.append((name, child, ftype))
            off += rec_len
        return sorted(entries)

    def lookup(self, path, follow=True, depth=0):
        if depth > 16:
            raise ValueError('too many symlinks: ' + path)
        ino = self.inode(2)
        parts = [p for p in posixpath.normpath('/' + path).split('/') if p]
        walked = []
        for i, part in enumerate(parts):
            if not st.S_ISDIR(ino['mode']):
                raise FileNotFoundError(path)
            match = next((c for n, c, _t in self.listdir(ino) if n == part), None)
            if match is None:
                raise FileNotFoundError(path)
            ino = self.inode(match)
            last = i == len(parts) - 1
            if st.S_ISLNK(ino['mode']) and (follow or not last):
                target = self.read(ino).decode('utf-8', 'replace')
                base = '' if target.startswith('/') else '/'.join(walked)
                return self.lookup('/'.join([base, target] + parts[i + 1:]), follow, depth + 1)
            walked.append(part)
        return ino


def describe(fs, name, ino):
    kind = st.filemode(ino['mode'])
    when = time.strftime('%Y-%m-%d %H:%M', time.localtime(ino['mtime']))
    extra = ''
    if st.S_ISLNK(ino['mode']):
        extra = ' -> ' + fs.read(ino).decode('utf-8', 'replace')
    return '%s %5d %5d %10d %s %s%s' % (kind, ino['uid'], ino['gid'], ino['size'], when, name, extra)


def walk(fs, path, ino, maxdepth, depth=0):
    yield path, ino
    if st.S_ISDIR(ino['mode']) and depth < maxdepth:
        for name, child, _t in fs.listdir(ino):
            try:
                yield from walk(fs, path.rstrip('/') + '/' + name, fs.inode(child), maxdepth, depth + 1)
            except (ValueError, OSError, struct.error) as error:
                print('!! %s/%s: %s' % (path, name, error), file=sys.stderr)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    fs = Ext4(sys.argv[1])
    cmd, args = sys.argv[2], sys.argv[3:]
    if cmd == 'sb':
        print('volume=%r block=%d blocks=%d (%.1f GiB) groups=%d inode_size=%d desc_size=%d' % (
            fs.volume, fs.bs, fs.blocks_count, fs.blocks_count * fs.bs / 2**30, fs.groups, fs.inode_size, fs.desc_size))
        print('incompat=%#x ro_compat=%#x compat=%#x state=%#x needs_journal_recovery=%s' % (
            fs.incompat, fs.ro_compat, fs.compat, fs.state, bool(fs.incompat & 4)))
    elif cmd == 'ls':
        ino = fs.lookup(args[0])
        if not st.S_ISDIR(ino['mode']):
            print(describe(fs, args[0], fs.lookup(args[0], follow=False)))
        else:
            for name, child, _t in fs.listdir(ino):
                print(describe(fs, name, fs.inode(child)))
    elif cmd == 'stat':
        print(describe(fs, args[0], fs.lookup(args[0], follow=False)))
    elif cmd == 'cat':
        limit = int(args[1]) if len(args) > 1 else None
        sys.stdout.buffer.write(fs.read(fs.lookup(args[0]), limit))
    elif cmd == 'find':
        maxdepth = int(args[1]) if len(args) > 1 else 3
        needle = args[2] if len(args) > 2 else ''
        for path, ino in walk(fs, args[0].rstrip('/') or '/', fs.lookup(args[0]), maxdepth):
            if needle in path:
                print(describe(fs, path, ino))
    elif cmd == 'get':
        out = args[1]
        cap = int(args[2]) if len(args) > 2 else 8 << 20
        root = args[0].rstrip('/') or '/'
        copied = skipped = 0
        for path, ino in walk(fs, root, fs.lookup(root, follow=False), 64):
            rel = path[len(root):].lstrip('/')
            target = os.path.join(out, rel) if rel else os.path.join(out, os.path.basename(root))
            if st.S_ISDIR(ino['mode']):
                os.makedirs(os.path.join(out, rel), exist_ok=True)
            elif st.S_ISREG(ino['mode']):
                if ino['size'] > cap:
                    skipped += 1
                    print('skip (%d bytes) %s' % (ino['size'], path), file=sys.stderr)
                    continue
                os.makedirs(os.path.dirname(target) or '.', exist_ok=True)
                with open(target, 'wb') as handle:
                    handle.write(fs.read(ino))
                copied += 1
            elif st.S_ISLNK(ino['mode']):
                os.makedirs(os.path.dirname(target) or '.', exist_ok=True)
                with open(target + '.symlink.txt', 'w') as handle:
                    handle.write(fs.read(ino).decode('utf-8', 'replace') + '\n')
        print('copied %d files, skipped %d over %d bytes' % (copied, skipped, cap))
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    try:
        main()
    except FileNotFoundError as error:
        raise SystemExit('not found: %s' % error)
    except BrokenPipeError:
        pass
