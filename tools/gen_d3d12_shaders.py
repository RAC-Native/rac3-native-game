#!/usr/bin/env python3
"""The Direct3D 12 renderer's shaders, made from the Vulkan renderer's GLSL (tools/gen_vk_shaders.py) on Windows when the game is built.

Run by the engine's rac_vk_d3d12_shaders (CMakeLists.txt), as

    gen_d3d12_shaders.py <out_dir> <engine>/tools/d3d12 <glslc> <spirv-cross> <dxc>

The work is the engine's, tools/d3d12/gen_shaders.py (GLSL, SPIR-V, HLSL, DXIL; its text says what differs from Vulkan). Here only
which of RAC3's shaders are made and what they need changed first (d3d_source).
"""
import os
import re
import sys

# umulExtended: SPIRV-Cross writes it into the HLSL as it is, which HLSL does not have: the same 64-bit product
UMUL_EXT = re.compile(r"\bumulExtended\((.+), (.+), hi, lo\);")


def d3d_source(name: str, stage: str, src: str) -> str:
    src = UMUL_EXT.sub(r"{ uint64_t p64 = uint64_t(\1) * uint64_t(\2); hi = uint(p64 >> 32); lo = uint(p64); }", src)
    if re.search(r"\bumulExtended\s*\(", src):
        raise SystemExit(f"gen_d3d12_shaders: an umulExtended left in {name} (its text changed?)")
    if "uint64_t" in src:
        head, sep, rest = src.partition("\n")
        src = head + "\n#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require\n" + rest
    return src


def vulkan_shaders(engine_src: str):
    """tools/gen_vk_shaders.py's list. It reads the engine's src/ from its own command line (the parts whose GLSL is the engine's)."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    argv, sys.argv = sys.argv, ["gen_vk_shaders.py", "", "", engine_src]
    try:
        import gen_vk_shaders
    finally:
        sys.argv = argv
    return gen_vk_shaders.SHADERS


def main():
    if len(sys.argv) != 6:
        print("usage: gen_d3d12_shaders.py <out_dir> <the engine's tools/d3d12> <glslc> <spirv-cross> <dxc>", file=sys.stderr)
        sys.exit(2)
    out_dir, engine_tools = sys.argv[1:3]
    sys.path.insert(0, engine_tools)
    import gen_shaders

    shaders = vulkan_shaders(os.path.normpath(os.path.join(engine_tools, "..", "..", "src")))
    gen_shaders.generate(out_dir, shaders, spirv_header="runtime/vk/vk_shaders.h", spirv_namespace="rac3::vk::shaders",
                         namespace="rac3", source=d3d_source, tools=sys.argv[3:6])


if __name__ == "__main__":
    main()
