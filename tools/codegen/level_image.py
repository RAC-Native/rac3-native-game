#!/usr/bin/env python3
# usage: level_image.py <iso> <level> [--out assets/dumps]
#
# A level's code as the generators read it (tools/codegen/image.py, image `level<N>`): the core of the unpacked game
# (assets/dumps/rac3_main.bin, 0x100000..0x1d5680) and the level's overlay laid out above it as `load_overlay` 0x13aff8
# lays it out, written to <out>/rac3_level<N>.bin (loaded at 0x100000). Read from the player's disc along the game's own
# path (docs/reversing/level_load.md): the TOC (sector 1001, 16 sectors), the level table at TOC + 0x7400 + 0x18 * N, the
# LEVEL header (+4 its base sector, +0x10 / +0x14 the primary file's relative sector and count), the primary's code
# records at primary + primary[0] ({dest, size, type, entry} then size bytes, up to the first record whose entry differs).
# Beside it, <out>/rac3_level<N>.txt: the entry and the records' places (the last record is the level's code).
# Nothing here is committed game data: the image is the player's own, made by the setup.
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
W = os.path.abspath(os.path.join(HERE, '..', '..'))
SECTOR = 2048
BASE = 0x00100000
CORE_END = 0x001d5680


def read(f, sector, count):
    f.seek(sector * SECTOR)
    return f.read(count * SECTOR)


def level_records(iso, level):
    """(the overlay's entry, [(dest, size, type, data)]) of `level`, or None when the TOC has no entry for it."""
    with open(iso, 'rb') as f:
        toc = read(f, 1001, 16)
        e = struct.unpack_from('<6I', toc, 0x7400 + 0x18 * level)
        if e[2] == 0:
            return None
        lh = read(f, e[2], 1)[:0x60]
        base = struct.unpack_from('<I', lh, 4)[0]
        prel, pn = struct.unpack_from('<II', lh, 0x10)
        prim = read(f, base + prel, pn)
    off = struct.unpack_from('<I', prim, 0)[0]
    first = 0
    recs = []
    while True:
        dest, size, typ, entry = struct.unpack_from('<IIII', prim, off)
        if first == 0:
            first = entry
        elif entry != first:
            return first, recs
        recs.append((dest, size, typ, prim[off + 16:off + 16 + size]))
        off += 16 + size


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        sys.exit(__doc__ or 'usage: level_image.py <iso> <level> [--out DIR]')
    iso, level = a[0], int(a[1], 0)
    out = a[a.index('--out') + 1] if '--out' in a else os.path.join(W, 'assets', 'dumps')
    r = level_records(iso, level)
    if r is None:
        sys.exit('level_image: level %d has no TOC entry' % level)
    entry, recs = r
    core = open(os.path.join(out, 'rac3_main.bin'), 'rb').read()[:CORE_END - BASE]
    end = max(d + s for d, s, _t, _x in recs)
    img = bytearray(end - BASE)
    img[:len(core)] = core
    for dest, size, _typ, data in recs:  # (exactly `size` bytes, as load_overlay copies)
        img[dest - BASE:dest - BASE + size] = data[:size]
    path = os.path.join(out, 'rac3_level%d.bin' % level)
    open(path, 'wb').write(img)
    # its layout beside it (tools/codegen/image.py: the entry, and the records, the last one the code)
    with open(os.path.join(out, 'rac3_level%d.txt' % level), 'w') as f:
        f.write('entry %08x\n' % entry)
        for dest, size, typ, _x in recs:
            f.write('record %08x %08x %d\n' % (dest, size, typ))
    print('level_image: %s (entry 0x%08x, %d records, up to 0x%08x)' % (path, entry, len(recs), end))


if __name__ == '__main__':
    main()
