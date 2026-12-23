"""Check the game settings after menu_pause.txt and menu_title.txt (docs/settings.md)."""

import argparse
from pathlib import Path
from struct import unpack_from


def check(directory, frame, *, sound, subtitles=0, quick_pause=1, mode=0, camera=(1, 1, 50)):
    path = directory / f"ram_{frame}.bin"
    with path.open("rb") as dump:
        dump.seek(0x143950)
        block = dump.read(0x200)

    def verify(field, got, expected):
        if got != expected:
            raise ValueError(f"{path}: {field} was {got}, expected {expected}")

    verify("stereo, music, effects", unpack_from("<3I", block, 8), sound)
    verify("subtitles", block[6], subtitles)
    verify("Quick Select pause", block[0xB6], quick_pause)
    verify("camera mode", block[0xA4], mode)
    for name, base, stride in (("saved", 0x14, 16), ("live", 0xC0, 32)):
        axes_speed = tuple(unpack_from("<I", block, base + stride * (mode + 3 * axis))[0] for axis in range(3))
        verify(f"{name} camera", axes_speed, camera)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pause", type=Path)
    parser.add_argument("title", type=Path)
    args = parser.parse_args()
    default = (1, 768, 1024)
    check(args.pause, 3260, sound=default)
    check(args.pause, 3840, sound=default, mode=1, camera=(1, 0, 50))
    strafe = dict(mode=1, camera=(0, 0, 52))
    check(args.pause, 4410, sound=default, **strafe)
    check(args.pause, 6010, sound=(0, 798, 994), **strafe)
    check(args.pause, 6580, sound=(1, 798, 994), subtitles=1, **strafe)
    check(args.pause, 7390, sound=(1, 798, 994), subtitles=1, quick_pause=0, **strafe)
    check(args.title, 2180, sound=default)
    check(args.title, 2470, sound=(0, 738, 1024))
    check(args.title, 3030, sound=(1, 738, 1024), subtitles=1)
    print("Camera mode, saved and live axes and speed, sound, subtitles and Quick Select pause passed")
