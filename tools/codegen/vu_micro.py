#!/usr/bin/env python3
# usage: vu_micro.py world <name> [out.bin]
#
# The VU micro programs the game uploads, read from the game image (assets/dumps/rac3_main.bin, which the setup unpacks
# from the disc; tools/codegen/image.py): the VIF packets that MPG them into micro memory are data of the core, below the
# boot module (the same bytes in the NTSC-U and PAL cores), so the code generators of the ported VU programs
# (gen_world_vu.py) need no capture of the running game:
#   world   one of the VU1 sets (gen_world_vu.py SETS: the address of its first instruction; the set from micro 0)
# Each set is checked against the fnv1a64 its port registers (the uploaded set's hash), so a wrong image fails here.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import image  # noqa: E402


def fnv(data):
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xffffffffffffffff
    return h


def apply_mpg(img, mem, code_va):
    """The MPG VIF code at code_va (cmd 0x4a, num, load address): its instructions into mem. Returns the address after them."""
    w = img.word(code_va)
    assert (w >> 24) & 0x7f == 0x4a, 'no MPG at 0x%x (0x%08x)' % (code_va, w)
    num = ((w >> 16) & 0xff) or 256
    at = (w & 0xffff) * 8
    off = code_va + 4 - img.base
    mem[at:at + num * 8] = img.data[off:off + num * 8]
    return code_va + 4 + num * 8


def world(img, first_mpg, n, h):
    """A set: the MPGs from first_mpg (consecutive packets of the image's data) until n instructions are loaded."""
    mem = bytearray(16384)
    va = first_mpg
    loaded = 0
    while loaded < n:
        w = img.word(va)
        if (w >> 24) & 0x7f != 0x4a:
            va += 4  # (a VIF NOP / the DMA tag's words between the packets)
            continue
        num = ((w >> 16) & 0xff) or 256
        va = apply_mpg(img, mem, va)
        loaded += num
    got = fnv(mem[:n * 8])
    assert loaded == n and got == h, 'VU1 set at 0x%x: %d instructions, hash %016x, expected %d / %016x' % (first_mpg, loaded, got, n, h)
    return bytes(mem)


def main():
    a = sys.argv[1:]
    if len(a) < 2 or a[0] != 'world':
        sys.exit('usage: vu_micro.py world <name> [out.bin]')
    import gen_world_vu
    s = {x[0]: x for x in gen_world_vu.SETS}[a[1]]
    out = world(image.image('main'), s[3] - 4, s[1], s[2])
    if a[2:]:
        open(a[2], 'wb').write(out)
    else:
        print('%d bytes, fnv1a64 %016x' % (len(out), fnv(out)))


if __name__ == '__main__':
    main()
