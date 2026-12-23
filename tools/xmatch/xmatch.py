#!/usr/bin/env python3
"""R&C1's functions (above all those rac1-native-game has ported) mapped to their RAC3 counterparts: the matcher is the engine's
(its tools/codegen/xmatch.py, with the method and the files it writes), RAC3's side is here (docs/reversing/xmatch.md).

RAC3's code: assets/dumps/rac3_level1.bin (the core and level 1's overlay, the counterpart of Veldin's) and rac3_main.bin (the core
and the boot module, `boot:`), read by tools/codegen/image.py; the functions' starts from Ghidra's inventories
(scratch/function_inventory_{lvl01,main}.csv) and the jal targets.

Usage (repo root):
  tools/xmatch/xmatch.py [--rac1 ../rac1-native-game] [--out assets/generated/xmatch] [--levels ported|none|1,2,...]
"""
import csv
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = str(Path(__file__).resolve().parent)
sys.path[:0] = [str(ROOT / 'engine/tools/codegen'), str(ROOT / 'tools/codegen')]
while HERE in sys.path:  # (this file has the matcher's name)
    sys.path.remove(HERE)
import image  # noqa: E402
import xmatch  # noqa: E402

RAC3_GP = 0x001DC8B0  # (tools/codegen/image.py)
RAC3_CODE = {'core': (0x00116F80, 0x0013D420), 'lvl1': (0x002F7880, 0x0051DC78), 'boot': (0x00381180, 0x003F25B8)}


class Side(xmatch.GameSide):
    name, root = 'RAC3', ROOT
    # (rac1, rac3, what, where the RAC3 side is known from); the RAC3 side read in its docs, not from the tool
    spot = [
        # (rac1, rac3, what, where the RAC3 side is known from); the RAC3 side read in its docs, not from this tool
        ((1, 'L0', 0x245C28), (3, 'lvl1', 0x3EE988), "the overlay's entry, the main loop", 'main_loop.md §1-2'),
        ((1, 'core', 0x11AB20), (3, 'core', 0x121FE8), 'sceSifInitRpc', 'iop.md'),
        ((1, 'core', 0x11B3B8), (3, 'core', 0x122A10), 'sceSifCheckStatRpc', 'iop.md'),
        ((1, 'L0', 0x1EE858), (3, 'lvl1', 0x3F6FF0), "the mobys' VU0 skinning (moby_skin.h; the same microcode)",
         'gen/hooks.txt'),
        ((1, 'L0', 0x2671B0), (3, 'lvl1', 0x45D5C8), "pad_build (RAC3's boot copy 0x3a3088)", 'pad.md'),
        ((1, 'L0', 0x264848), (3, 'lvl1', 0x45B2B8), 'the moby update (walks +0x28, calls the update pointer)',
         'main_loop.md §5'),
        ((1, 'L0', 0x297F78), (3, 'lvl1', 0x4B5368), 'the gameplay frame (START / SELECT open the pause menu)',
         'main_loop.md §3.1'),
        ((1, 'L0', 0x28ED58), (3, 'lvl1', 0x4A91D8), 'planet_travel = level_change (the same level: a restart)',
         'main_loop.md §4'),
        ((1, 'L0', 0x284C50), (3, 'lvl1', 0x474978), 'the 1/60 s clock, +11 every 50th frame on PAL', 'main_loop.md §3'),
        ((1, 'L0', 0x1ED0A8), (3, 'lvl1', 0x3F3660), 'camera_update (a hypothesis of the RAC3 doc)', 'main_loop.md §5'),
    ]
    spot_data = [
        (0x15ED40, 0x1D4AC0, 'the time since the frame start (timer 1)', 'main_loop.md §3 step 1'),
        (0x15F5D0, 0x1DFBCC, "the frame's load", 'main_loop.md §3 step 13'),
        (0x15F5D4, 0x1DFBD0, "the draw's load", 'main_loop.md §5'),
        (0x15F5C4, 0x1D6694, 'the game mode', 'main_loop.md §2'),
        (0x13F3D0, 0x1A4C60, "the hero's position", 'main_loop.md §6 (0x1a4c60)'),
        (0x15F3F8, 0x1DF9C8, 'the frame counter (+1 after each vsync)', 'main_loop.md §3'),
    ]

    def arguments(self, ap):
        ap.add_argument('--inventories', default=str(ROOT / 'scratch'), help="Ghidra's function inventories (RAC3)")

    def load(self, args):
        inventories = Path(args.inventories)
        lvl, main = image.image('level1'), image.image('main')

        def code(img, lo, hi):
            return xmatch.words_of(img.data[lo - img.base:hi - img.base])
        spaces = {
            'core': xmatch.Space(3, 'core', RAC3_CODE['core'][0], code(lvl, *RAC3_CODE['core']), RAC3_GP, ['core']),
            'lvl1': xmatch.Space(3, 'lvl1', RAC3_CODE['lvl1'][0], code(lvl, *RAC3_CODE['lvl1']), RAC3_GP, ['lvl1', 'core']),
            'boot': xmatch.Space(3, 'boot', RAC3_CODE['boot'][0], code(main, *RAC3_CODE['boot']), RAC3_GP, ['boot', 'core']),
        }
        names = {}
        for inv, spn in ((inventories / 'function_inventory_lvl01.csv', ('core', 'lvl1')),
                         (inventories / 'function_inventory_main.csv', ('boot',))):
            if not inv.exists():
                print('[xmatch] %s missing: RAC3 function starts from the jal targets only' % inv)
                continue
            for row in csv.DictReader(open(inv)):
                a = int(row['address'], 16)
                for sn in spn:
                    if spaces[sn].has(a):
                        spaces[sn].starts.add(a)
                        if not row['name'].startswith(('FUN_', 'thunk_')):
                            names[(sn, a)] = row['name']
        xmatch.add_jal_starts(spaces)
        # the codegen units' names (tools/codegen/gen/mkall/*.json: "addr:name" entries)
        for p in (ROOT / 'tools/codegen/gen/mkall').glob('*.json'):
            try:
                d = json.load(open(p))
            except Exception:
                continue
            img = d.get('image', '')
            for e in d.get('entries', []):
                if ':' in e:
                    a, nm = e.split(':', 1)
                    a = int(a, 16)
                    for sn in (('core', 'lvl1') if img.startswith('level') else ('core', 'boot')):
                        if spaces[sn].has(a):
                            names[(sn, a)] = nm
        return spaces, names


if __name__ == '__main__':
    xmatch.run(Side())
