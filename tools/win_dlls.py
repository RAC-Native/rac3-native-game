#!/usr/bin/env python3
"""The DLLs a Windows build needs, copied beside it: the toolchain's (libstdc++, winpthread) and FFmpeg's, which the movies use.

    win_dlls.py <exe> [<folder to look in> ...]

Started by a double click, the game finds only the DLLs beside it and the system's: the toolchain's folder is on the PATH of its
own shell alone. The folders given are looked in first, then the PATH's. Exit code 1 when a DLL is found nowhere: each is named.
"""
import os
import shutil
import struct
import sys


def imports(path):
    """The names of the DLLs the PE file at `path` imports (its import and delay-import tables)."""
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    if d[:2] != b"MZ" or d[pe:pe + 4] != b"PE\0\0":
        raise ValueError(f"{path}: not a Windows program")
    sections, opt_size = struct.unpack_from("<H", d, pe + 6)[0], struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    dirs = opt + (112 if struct.unpack_from("<H", d, opt)[0] == 0x20B else 96)
    table = [struct.unpack_from("<IIII", d, opt + opt_size + 40 * i + 8) for i in range(sections)]

    def at(rva):
        for size, va, raw_size, raw in table:
            if va <= rva < va + max(size, raw_size):
                return raw + rva - va
        raise ValueError(f"{path}: an address outside its sections")

    out = []
    for index, step, name_at in ((1, 20, 12), (13, 32, 4)):  # (the import table; the delay-import table)
        if struct.unpack_from("<I", d, dirs - 4)[0] <= index:
            continue
        rva = struct.unpack_from("<I", d, dirs + 8 * index)[0]
        if rva == 0:
            continue
        p = at(rva)
        while (name := struct.unpack_from("<I", d, p + name_at)[0]) != 0:
            o = at(name)
            out.append(d[o:d.index(b"\0", o)].decode("ascii"))
            p += step
    return out


def find(name, folders):
    for f in folders:
        p = os.path.join(f, name)
        if os.path.isfile(p):
            return p
    return None


def bundle(exe, folders):
    """(copied, missing): the DLLs `exe` needs, and those they need, put beside it; the system's are left where they are."""
    here = os.path.dirname(os.path.abspath(exe))
    windows = os.environ.get("SystemRoot", r"C:\Windows")
    system = [os.path.join(windows, "System32"), windows]
    path = [p for p in os.environ.get("PATH", "").split(os.pathsep) if p and not p.lower().startswith(windows.lower())]
    copied, missing, seen, todo = [], [], set(), [exe]
    while todo:
        for name in imports(todo.pop()):
            if name.lower() in seen:
                continue
            seen.add(name.lower())
            src = find(name, folders)
            if src is None and (name.lower().startswith(("api-ms-", "ext-ms-")) or find(name, system)):
                continue
            src = src or find(name, [here] + path)
            if src is None:
                missing.append(name)
                continue
            dst = os.path.join(here, name)
            if os.path.abspath(src) != dst:
                shutil.copy2(src, dst)  # (again at each build: the toolchain may have been updated)
                copied.append(name)
            todo.append(src)
    return copied, missing


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    copied, missing = bundle(sys.argv[1], sys.argv[2:])
    print(f"[dlls] {len(copied)} beside {sys.argv[1]}" + (": " + ", ".join(copied) if copied else ""))
    if missing:
        print("[dlls] MISSING, the game will not start without them: " + ", ".join(missing))
        sys.exit(1)


if __name__ == "__main__":
    main()
