"""Rebuild the embedded PlayStation strip after editing an SVG. Requires CairoSVG."""
from io import BytesIO
from pathlib import Path
import sys

import cairocffi as cairo
import cairosvg

ROOT = Path(__file__).resolve().parent
SCALE = 8
# Order used by ui_assets.h. No padding between cells.
NAMES = ("dpad cross circle triangle square l1 r1 l2 r2 stick-l stick-r "
         "l3 r3 start select dpad-vertical dpad-horizontal").split()


def raster(name):
    width = 44 if name in ("start", "select") else 24 if name in ("l1", "r1", "l2", "r2") else 16
    png = cairosvg.svg2png(url=str(ROOT / "playstation" / (name + ".svg")),
                           output_width=width * SCALE, output_height=16 * SCALE)
    surface = cairo.ImageSurface.create_from_png(BytesIO(png))
    assert surface.get_format() == cairo.FORMAT_ARGB32
    # Cairo premultiplies RGB. GS textures have straight RGB and 0x80 opaque.
    data = bytearray()
    for pixel in memoryview(surface.get_data()).cast("I"):
        a = pixel >> 24
        rgb = [(min(255, (((pixel >> shift) & 255) * 255 + a // 2) // max(a, 1))) for shift in (0, 8, 16)]
        data.extend(((a + 1) // 2, *rgb))
    return data


if __name__ == "__main__":
    # Preserve the C++ icon order and density. Keep both editable packs
    # below the repository's per-file limit.
    for name, group in (("playstation", NAMES[:9]), ("sticks-and-system", NAMES[9:])):
        strip = b"".join(map(raster, group))
        path = ROOT / (name + ".abgr")
        if "--check" in sys.argv:
            if path.read_bytes() != strip:
                sys.exit(f"Outdated {name} strip")
        else:
            path.write_bytes(strip)
