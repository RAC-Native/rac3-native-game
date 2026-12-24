"""Mobys whose class is placed on one RAC3 level only (or on few): candidates for the lasers of Qwark's Hideout.
From the repository's root: python3 tools/checks/level_only_mobys.py <iso> [level, default 19] [other levels allowed, default 0]
Reads your disc, writes nothing. Prints each class number, its count and the positions (the debug tools teleport there)."""
import collections
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "engine", "tools", "cook"))
import rac3_gameplay as g  # noqa: E402


def mobys(iso, level):
    doc = g.to_doc(g.wad_decompress(g.level_gameplay_packed(iso, level)), level)
    return [m for r in doc["regions"] if r.get("instances") == "moby" for m in r["records"]]


def main(iso, level=19, others=0):
    here, on = mobys(iso, level), collections.defaultdict(set)
    for k in range(1, 56):
        try:
            for m in mobys(iso, k):
                on[m["class"]].add(k)
        except Exception as e:  # (a level the disc does not have)
            print(f"level {k}: {type(e).__name__}: {e}", file=sys.stderr)
    by = collections.defaultdict(list)
    for m in here:
        by[m["class"]].append(m)
    print(f"level {level}: {len(here)} mobys, {len(by)} classes")
    for c, ms in sorted(by.items(), key=lambda x: (len(on[x[0]]), x[0])):
        elsewhere = sorted(on[c] - {level})
        if len(elsewhere) > others:
            continue
        print(f"class {c}: {len(ms)} here, also on {elsewhere or 'no other level'}")
        for m in ms[:40]:
            pos = m["position"]
            print("    " + " ".join(f"{v:9.2f}" for v in pos))


if __name__ == "__main__":
    main(sys.argv[1], *map(int, sys.argv[2:4]))
