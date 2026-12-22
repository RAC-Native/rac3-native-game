"""Verify the HUD and HD menu replay against a classic run and another 3D scale."""
from argparse import ArgumentParser
from pathlib import Path


def shot(folder, frame):
    path = folder / f"shot_{frame}.ppm"
    with path.open('rb') as f:
        assert f.readline().strip() == b'P6', path
        w, h = map(int, f.readline().split())
        assert f.readline().strip() == b'255', path
        data = f.read()
    assert len(data) == w * h * 3 and max(data) > 160, path
    return data


def check(classic, hd, half, full):
    # Before pausing there is no HUD on screen. In particular there must
    # be no palette transform on the scene that will be frozen for Pause.
    assert shot(classic, 2900) == shot(hd, 2900), 'scene changed'
    for f in (1450, 3050, 3650):
        assert shot(classic, f) != shot(hd, f), f'missing UI change at {f}'
    for f in (1450, 1700):
        assert shot(half, f) == shot(full, f), f'3D scale affected UI at {f}'


if __name__ == '__main__':
    args = ArgumentParser(description=__doc__)
    for name in ('classic', 'hd', 'half', 'full'):
        args.add_argument(name, type=Path)
    check(**vars(args.parse_args()))
    print('HD pages, untouched gameplay and scale-independent title and dialog passed')
