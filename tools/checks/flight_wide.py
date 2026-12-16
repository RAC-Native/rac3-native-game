#!/usr/bin/env python3
# usage: flight_wide.py <shot.ppm>..: the flight between planets in a wide picture (docs/rendering.md "The flight between planets")
# Each shot, wider than 16:9, of the flight with the planet in view: stars in both outer parts, on black; the planet round. Exit 1 if not.
import sys

import numpy as np
from PIL import Image

bad = 0
for f in sys.argv[1:]:
    a = np.asarray(Image.open(f).convert('RGB')).astype(int)
    h, w, _ = a.shape
    side = max(1, int((w - h * 4 / 3) / 2) - 8)
    top = a.max(2)
    err = ['no stars at the %s' % n for n, p in (('left', top[:, :side]), ('right', top[:, -side:])) if not 0.002 < (p > 60).mean() < 0.5]
    # the planet: the lit box grown from the middle part's widest lit run
    lit = top[:, w // 4:3 * w // 4] > 40
    best = (0, 0, 0)
    for y in range(h):
        e = np.flatnonzero(np.diff(np.concatenate(([0], lit[y].astype(int), [0]))))
        for s, t in zip(e[::2], e[1::2]):
            if t - s > best[0]:
                best = (t - s, y, (s + t) // 2)
    n, y, x = best
    col = lit[:, x]
    y0 = y1 = y
    while y0 > 0 and col[y0 - 1]:
        y0 -= 1
    while y1 < h - 1 and col[y1 + 1]:
        y1 += 1
    ratio = n / max(1, y1 - y0 + 1)
    if n < h // 40:
        err.append('no planet seen')
    elif not 0.75 < ratio < 1.35:
        err.append('the planet is not round: %d x %d' % (n, y1 - y0 + 1))
    bad += bool(err)
    print('%s: %s' % (f, '; '.join(err) if err else 'ok (planet %d x %d)' % (n, y1 - y0 + 1)))
sys.exit(1 if bad else 0)
