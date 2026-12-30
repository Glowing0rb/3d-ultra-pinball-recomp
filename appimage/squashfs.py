"""Writes a SquashFS 4.0 image (zlib, no fragments), so that an AppImage can be made on any system."""
import concurrent.futures as cf
import hashlib
import os
import struct
import time
import zlib

BLOCK, META = 1 << 17, 8192
DIR, FILE, LINK = 1, 2, 3


def pack(data):
    c = zlib.compress(data, 6)
    return (c, True) if len(c) < len(data) else (data, False)


class Table:
    """Metadata: compressed blocks of 8 KB. A reference is (start of the block << 16 | offset in it)."""

    def __init__(self):
        self.out, self.cur = bytearray(), bytearray()

    def ref(self):
        return len(self.out) << 16 | len(self.cur)

    def add(self, data):
        self.cur += data
        while len(self.cur) >= META:
            self.flush(self.cur[:META])
            self.cur = self.cur[META:]

    def flush(self, block):
        data, small = pack(bytes(block))
        self.out += struct.pack("<H", len(data) | (0 if small else 0x8000)) + data

    def finish(self):
        if self.cur:
            self.flush(self.cur)
            self.cur = bytearray()
        return bytes(self.out)


def write(f, tree, jobs=4):
    """f: file, writes from its position. tree: {name: dict | (path or bytes, mode) | 'target of a symbolic link'}"""
    base, now = f.tell(), int(time.time())
    f.write(b"\0" * 96)
    number, count = {}, 0

    def enumerate_(t):
        nonlocal count
        count += 1
        number[id(t)] = count
        for n in sorted(t, key=os.fsencode):
            if isinstance(t[n], dict):
                enumerate_(t[n])
            else:
                count += 1
                number[id(t), n] = count

    enumerate_(tree)
    inodes, listing = Table(), Table()
    known = {}                                               # same content is stored once

    def data(source, pool):
        size, sizes, start = 0, [], f.tell() - base
        h = hashlib.sha256()

        def blocks():
            nonlocal size
            if isinstance(source, bytes):
                parts = (source[i:i + BLOCK] for i in range(0, len(source), BLOCK))
                for b in parts:
                    size += len(b)
                    h.update(b)
                    yield b
                return
            with open(source, "rb") as g:
                while True:
                    b = g.read(BLOCK)
                    if not b:
                        return
                    size += len(b)
                    h.update(b)
                    yield b

        queue = []

        def take():
            c, small = queue.pop(0).result()
            sizes.append(len(c) | (0 if small else 1 << 24))
            f.write(c)

        for b in blocks():
            queue.append(pool.submit(pack, b))
            if len(queue) > 4 * jobs:
                take()
        while queue:
            take()
        digest = h.digest()
        if digest in known:
            f.seek(base + start)
            f.truncate()
            return known[digest]
        known[digest] = start, size, sizes
        return known[digest]

    def head(kind, mode, num):
        return struct.pack("<HHHHII", kind, mode, 0, 0, now, num)

    def folder(t, parent, pool):
        entries = []
        for n in sorted(t, key=os.fsencode):
            v = t[n]
            if isinstance(v, dict):
                entries.append((n, DIR, folder(v, number[id(t)], pool), number[id(v)]))
                continue
            num = number[id(t), n]
            if isinstance(v, str):
                target = os.fsencode(v)
                ref = inodes.ref()
                inodes.add(head(LINK, 0o777, num) + struct.pack("<II", 1, len(target)) + target)
                entries.append((n, LINK, ref, num))
                continue
            start, size, sizes = data(v[0], pool)
            assert start < 1 << 32 and size < 1 << 32, "too large"
            ref = inodes.ref()
            inodes.add(head(FILE, v[1], num) + struct.pack("<IIII", start, 0xffffffff, 0, size) + struct.pack("<%dI" % len(sizes), *sizes))
            entries.append((n, FILE, ref, num))
        at, size, i = listing.ref(), 3, 0
        while i < len(entries):
            block, first = entries[i][2] >> 16, entries[i][3]
            k = i
            while k < len(entries) and k - i < 256 and entries[k][2] >> 16 == block and abs(entries[k][3] - first) < 32000:
                k += 1
            out = struct.pack("<III", k - i - 1, block, first)
            for n, kind, ref, num in entries[i:k]:
                name = os.fsencode(n)
                out += struct.pack("<HhHH", ref & 0xffff, num - first, kind, len(name) - 1) + name
            listing.add(out)
            size += len(out)
            i = k
        assert size < 1 << 16, "too many files in one folder"
        ref = inodes.ref()
        links = 2 + sum(e[1] == DIR for e in entries)
        inodes.add(head(DIR, 0o755, number[id(t)]) + struct.pack("<IIHHI", at >> 16, links, size, at & 0xffff, parent))
        return ref

    with cf.ThreadPoolExecutor(jobs) as pool:
        root = folder(tree, count + 1, pool)
    inode_table = f.tell() - base
    f.write(inodes.finish())
    dir_table = f.tell() - base
    f.write(listing.finish())
    ids = f.tell() - base
    f.write(struct.pack("<HI", 4 | 0x8000, 0))               # one owner: root
    id_table = f.tell() - base
    f.write(struct.pack("<Q", ids))
    used = f.tell() - base
    f.write(b"\0" * (-used % 4096))
    none = 0xffffffffffffffff
    f.seek(base)
    f.write(struct.pack("<IIIIIHHHHHHQQQQQQQQ", 0x73717368, count, now, BLOCK, 0, 1, 17, 0x10 | 0x200, 1, 4, 0,
                        root, used, id_table, none, inode_table, dir_table, ids, none))      # an empty fragment table
    f.seek(0, 2)
