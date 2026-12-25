"""What the build needs on this computer, checked before the setup starts building (tools/setup.py).

A missing tool stops the setup with the line that installs it (as rac1's and rac2's setups do), not with a Python error
later. The libraries the build downloads itself (cmake/dependencies.cmake: GLFW, GLM, Dear ImGui, miniaudio, the Vulkan
headers, volk) are not checked; GLFW needs the system's X11 and Wayland development files on Linux.
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from setup_update import ROOT, SETUP_CMD, WINDOWS, ask, color, fail, ok, warn

MACOS = sys.platform == "darwin"


def detect_distro():
    """debian, fedora or arch (os-release's ID and ID_LIKE), or None."""
    data = {}
    try:
        with open("/etc/os-release", encoding="utf-8") as f:
            for line in f:
                if "=" in line:
                    k, v = line.rstrip("\n").split("=", 1)
                    data[k] = v.strip('"').lower()
    except OSError:
        return None
    ids = [data.get("ID", "")] + data.get("ID_LIKE", "").split()
    for family, names in (("debian", ("debian", "ubuntu")), ("fedora", ("fedora", "rhel", "centos")),
                          ("arch", ("arch",))):
        if any(i in names for i in ids):
            return family
    return None


def pkg_config(*modules):
    if not shutil.which("pkg-config"):
        return False
    return subprocess.run(["pkg-config", "--exists", *modules], stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0


def has_header(*paths):
    return any(Path(root, p).exists() for root in ("/usr/include", "/usr/local/include") for p in paths)


def cmake_ok():
    """CMake 3.20 or newer (CMakeLists.txt's cmake_minimum_required)."""
    if not shutil.which("cmake"):
        return False
    try:
        ver = subprocess.check_output(["cmake", "--version"], text=True).split()[2]
        return tuple(int(x) for x in ver.split(".")[:2]) >= (3, 20)
    except (subprocess.SubprocessError, ValueError, IndexError, OSError):
        return False


def compiler_version(name):
    """(is clang, major version) of a C++ compiler in PATH, or None."""
    path = shutil.which(name)
    if not path:
        return None
    try:
        out = subprocess.check_output([path, "--version"], text=True)
        ver = int(subprocess.check_output([path, "-dumpversion"], text=True).strip().split(".")[0])
    except (subprocess.SubprocessError, ValueError, OSError):
        return None
    return "clang" in out.lower(), ver


def compiler_ok():
    """A C++20 compiler: clang 15+ (the one the game is built and checked with), or GCC 13+."""
    for name in ("clang++", "c++", "g++"):
        v = compiler_version(name)
        if v is not None and v[1] >= (15 if v[0] else 13):
            return True
    return False


def make_ok():
    """The build tool CMake's default generator uses (make on Linux; Ninja when CMAKE_GENERATOR says so)."""
    if os.environ.get("CMAKE_GENERATOR", "").lower().startswith("ninja"):
        return shutil.which("ninja") is not None
    return shutil.which("make") is not None or shutil.which("gmake") is not None


def opengl_ok():
    return pkg_config("gl") or has_header("GL/gl.h")


def x11_ok():
    """GLFW 3.4's X11 backend: Xlib with RandR, Xinerama, Xcursor and XInput2's headers."""
    return all(has_header(h) for h in ("X11/Xlib.h", "X11/extensions/Xrandr.h", "X11/extensions/Xinerama.h",
                                       "X11/Xcursor/Xcursor.h", "X11/extensions/XInput2.h"))


def wayland_ok():
    """GLFW 3.4's Wayland backend: libwayland, wayland-scanner and xkbcommon."""
    return (shutil.which("wayland-scanner") is not None and (pkg_config("wayland-client") or has_header("wayland-client.h"))
            and (pkg_config("xkbcommon") or has_header("xkbcommon/xkbcommon.h")))


def glslc_ok():
    return shutil.which("glslc") is not None or shutil.which("glslangValidator") is not None


def avcodec_ok():
    return pkg_config("libavcodec", "libavutil") or has_header("libavcodec/avcodec.h")


def vulkan_driver_ok():
    """A Vulkan driver (an ICD's manifest where the loader looks for it): Mesa's, or a GPU vendor's."""
    dirs = ["/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d"]
    return any(Path(d).is_dir() and any(Path(d).glob("*.json")) for d in dirs)


# (what, required, check, packages on Debian / Ubuntu, Fedora, Arch)
DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "cmake", "cmake", "cmake"),
    ("make (the build tool)", True, make_ok, "make", "make", "make"),
    ("clang 15 or newer (or GCC 13+)", True, compiler_ok, "clang", "clang", "clang"),
    ("pkg-config", True, lambda: shutil.which("pkg-config") is not None, "pkg-config", "pkgconf-pkg-config", "pkgconf"),
    ("OpenGL's development files", True, opengl_ok, "libgl-dev", "mesa-libGL-devel", "mesa"),
    ("X11's development files (the window, GLFW)", True, x11_ok,
     "libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev",
     "libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel",
     "libx11 libxrandr libxinerama libxcursor libxi"),
    ("Wayland's development files (the window, GLFW)", True, wayland_ok,
     "libwayland-dev libxkbcommon-dev wayland-protocols", "wayland-devel libxkbcommon-devel wayland-protocols-devel",
     "wayland libxkbcommon wayland-protocols"),
    ("glslc (the shader compiler: the Vulkan renderer)", True, glslc_ok, "glslc", "glslc", "shaderc"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, avcodec_ok,
     "libavcodec-dev", "libavcodec-free-devel", "ffmpeg"),
    ("a Vulkan driver (optional for the build: the Vulkan renderer needs one)", False, vulkan_driver_ok,
     "mesa-vulkan-drivers", "mesa-vulkan-drivers", "vulkan-radeon"),
]
INSTALL = {"debian": "sudo apt install", "fedora": "sudo dnf install", "arch": "sudo pacman -S --needed"}
DISTRO_NAME = {"debian": "Debian / Ubuntu", "fedora": "Fedora", "arch": "Arch"}

# Windows: the MSYS2 CLANG64 packages (tools/windows/toolchain.ps1 installs them for setup.cmd)
WINDOWS_DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "mingw-w64-clang-x86_64-cmake"),
    ("clang (the compiler)", True, compiler_ok, "mingw-w64-clang-x86_64-clang"),
    ("Ninja (the build tool)", True, lambda: shutil.which("ninja") is not None, "mingw-w64-clang-x86_64-ninja"),
    ("pkg-config", True, lambda: shutil.which("pkg-config") is not None, "mingw-w64-clang-x86_64-pkgconf"),
    ("glslc (the shader compiler)", True, glslc_ok, "mingw-w64-clang-x86_64-shaderc"),
    ("FFmpeg's libavcodec (optional: plays the game's movies)", False, lambda: pkg_config("libavcodec", "libavutil"),
     "mingw-w64-clang-x86_64-ffmpeg"),
]


def report(missing_req, missing_opt):
    for dep in missing_opt:
        warn(f"Not found: {dep[0]}.")
    if not missing_req:
        ok("Everything needed to build the game is installed.")
    for dep in missing_req:
        print(color("1;31", f"  Missing: {dep[0]}"))


def check_windows():
    # (tools/windows/toolchain.ps1 says the same before it downloads the tools: this is for a shell with its own)
    bad = re.search(r"[&^;]" if " " in str(ROOT) else r"[&^;(,=]", str(ROOT))
    if bad:
        fail(f"The game's folder has a character the build tools cannot handle: {bad.group()}\n"
             f"    {ROOT}\n"
             f"  Move the game to a folder without it in its path, for example C:\\Games\\rac3-native, then run {SETUP_CMD} again.")
    missing = [d for d in WINDOWS_DEPENDENCIES if not d[2]()]
    missing_req = [d for d in missing if d[1]]
    report(missing_req, [d for d in missing if not d[1]])
    if missing:
        cmd = "pacman -S --needed " + " ".join(d[3] for d in missing)
        print("\n  setup.cmd prepares these tools itself (in .toolchain\\). From your own MSYS2 CLANG64 shell:\n    "
              + color("1", cmd))
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


def brew_file(*paths):
    return any(Path(root, p).exists() for root in ("/opt/homebrew", "/usr/local") for p in paths)


# macOS: (what, required, check, Homebrew's formula; None: Apple's command line tools)
MACOS_DEPENDENCIES = [
    ("CMake 3.20 or newer", True, cmake_ok, "cmake"),
    ("Apple's command line tools (clang)", True, compiler_ok, None),
    ("glslc (the shader compiler)", True, glslc_ok, "shaderc"),
    ("the Vulkan loader", True, lambda: brew_file("lib/libvulkan.1.dylib"), "vulkan-loader"),
    ("MoltenVK (Vulkan on Metal)", True, lambda: brew_file("lib/libMoltenVK.dylib"), "molten-vk"),
    # (without it the front end asks for the first movie again and again: the game does not reach its menu)
    ("FFmpeg's libavcodec (the game's movies)", True, lambda: brew_file("include/libavcodec/avcodec.h"), "ffmpeg"),
]


def check_macos():
    missing = [d for d in MACOS_DEPENDENCIES if not d[2]()]
    report([d for d in missing if d[1]], [d for d in missing if not d[1]])
    if not missing:
        return
    if any(d[3] is None for d in missing):
        print(f"\n  Apple's tools: {color('1', 'xcode-select --install')}")
    brew = [d[3] for d in missing if d[3] is not None]
    if brew:
        print(f"\n  With Homebrew (https://brew.sh): {color('1', 'brew install ' + ' '.join(brew))}")
    if any(d[1] for d in missing):
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


def check_system():
    """Stops the setup (exit 1) with the install line when a required tool or library is missing."""
    if WINDOWS:
        check_windows()
        return
    if MACOS:
        check_macos()
        return
    distro = detect_distro()
    column = {"debian": 3, "fedora": 4, "arch": 5}.get(distro)
    missing = [d for d in DEPENDENCIES if not d[2]()]
    missing_req = [d for d in missing if d[1]]
    report(missing_req, [d for d in missing if not d[1]])
    if not missing:
        return
    if column is None:
        print(f"\n  Install {'them' if len(missing) > 1 else 'it'} with your distribution's package manager.")
    else:
        cmd = f"{INSTALL[distro]} " + " ".join(d[column] for d in missing)
        print(f"\n  To install {'them' if len(missing) > 1 else 'it'} on {DISTRO_NAME[distro]}:\n    {color('1', cmd)}")
        if missing_req and ask("Run this command now (it asks for your password)?", False):
            if subprocess.run(cmd, shell=True).returncode == 0 and not [d for d in missing_req if not d[2]()]:
                ok("Installed.")
                return
            fail(f"Something is still missing. Install it and run {SETUP_CMD} again.")
    if missing_req:
        print(f"\n  Then run {SETUP_CMD} again.")
        sys.exit(1)


# ---- how many jobs at once (tools/setup.py, when no -j is given) ----
# Measured on rac3 0.1.0's code: generating a level's code is one Python process of about 1.7 GB (one core, 5-8 minutes);
# compiling the biggest generated unit takes BUILD_GB_PER_JOB. The system and the desktop keep SYSTEM_GB.
GEN_GB_PER_JOB = 2.0
BUILD_GB_PER_JOB = 3.0
SYSTEM_GB = 4.0


def memory_gb():
    """(total, available) in GB, or (None, None) when unknown. RAC3_SETUP_MEMORY_GB=<total> pretends (testing)."""
    fake = os.environ.get("RAC3_SETUP_MEMORY_GB")
    if fake:
        return float(fake), float(fake)
    try:
        if WINDOWS:
            import ctypes

            class Status(ctypes.Structure):
                _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                            ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                            ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                            ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                            ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
            s = Status()
            s.dwLength = ctypes.sizeof(Status)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s)):
                return s.ullTotalPhys / 2**30, s.ullAvailPhys / 2**30
            return None, None
        if MACOS:
            total = int(subprocess.run(["sysctl", "-n", "hw.memsize"], capture_output=True, text=True).stdout) / 2**30
            return total, total  # (macOS keeps its free memory in caches: the total is the better guide)
        info = {}
        with open("/proc/meminfo") as f:
            for line in f:
                k, v = line.split(":", 1)
                info[k] = int(v.split()[0]) / 2**20
        return info["MemTotal"], info.get("MemAvailable", info["MemTotal"])
    except Exception:
        return None, None


def auto_jobs(gb_per_job):
    """Jobs at once for work of gb_per_job each: the CPU's cores, and the memory left to the system (SYSTEM_GB of the
    total kept, and no more than what is free now); at least 1. 4 when the memory is unknown (the old default)."""
    cores = os.cpu_count() or 1
    total, available = memory_gb()
    if total is None:
        return max(1, min(cores, 4))
    budget = min(total - SYSTEM_GB, available - 1.0)
    return max(1, min(cores, int(budget // gb_per_job)))
