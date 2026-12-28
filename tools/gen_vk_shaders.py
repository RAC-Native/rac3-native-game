#!/usr/bin/env python3
"""The Vulkan renderer's GLSL shaders (docs/vulkan.md), compiled to SPIR-V at build time (CMakeLists.txt): see main().

rac1-native-game's tools/gen_vk_shaders.py, carried over for RAC3's renderer: each OpenGL program of the renderer has its Vulkan
form here, the same arithmetic with push constants and descriptor sets in place of uniforms. Nothing generated is kept in the
repository (build/generated_vk/).
"""

import os
import re
import struct
import subprocess
import sys
import tempfile

# ---------------------------------------------------------------------------
# 1. runtime/gs/gs_draw.cpp: the GS replica's program (VS / FS there), word for word but the interface
# ---------------------------------------------------------------------------
GS_DRAW_PUSH = """
layout(push_constant) uniform Push {
    vec2 uFb;
    float uScaleX;
    int uRt;
    vec3 uFogCol;
    int uFge;
    vec4 uScrMap;
    int uTme;
    int uTfx;
    int uTcc;
    int uAte;
    int uAtst;
    int uAref;
    int uAfail;
    int uPass;
    int uScrTex;
    int uDate;
    int uDatm;
    int uMipN;
    int uMipLo;
    int uMipLcm;
    int uMipMxl;
    float uMipK;
    float uMipL;
    int _pad0;
    int _pad1;
    int _pad2;
};
"""

GS_DRAW_VS = "#version 450\n" + GS_DRAW_PUSH + """
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec4 aColor;
layout(location = 2) in vec3 aTex;
layout(location = 3) in float aDepth;
layout(location = 4) in float aFog;
layout(location = 5) in vec4 aClamp;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vTex;
layout(location = 2) out float vFog;
layout(location = 3) flat out vec4 vClamp;
invariant gl_Position;
void main() {
    vColor = aColor;
    vFog = aFog;
    vClamp = aClamp;
    vTex = aTex;
    float y = uRt != 0 ? aPos.y / uFb.y * 2.0 - 1.0 : 1.0 - aPos.y / uFb.y * 2.0;
    gl_Position = vec4((aPos.x / uFb.x * 2.0 - 1.0) * uScaleX, y, aDepth * 2.0 - 1.0, 1.0);
}
"""

GS_DRAW_FS_BODY = """
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vTex;
layout(location = 2) in float vFog;
layout(location = 3) flat in vec4 vClamp;
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(set = 0, binding = 1) uniform sampler2D uScreen;
layout(set = 0, binding = 2) uniform sampler2D uMip1;
layout(set = 0, binding = 3) uniform sampler2D uMip2;
layout(set = 0, binding = 4) uniform sampler2D uMip3;
void main() {
    if (uDate != 0) {
        // (a render target's copy holds the GS's raw alpha, 0x80 = 128 / 255: bit 7 is 0x80 and above; the screen's 0x80 = 1.0)
        float da = texelFetch(uScreen, ivec2(gl_FragCoord.xy), 0).a;
        bool b7 = uRt != 0 ? da > 127.5 / 255.0 : da > 254.0 / 255.0;
        if ((uDatm == 0) == b7) discard;
    }
    vec4 c = vColor;
    vec4 o = c;
    if (uTme != 0) {
        vec2 st = vTex.xy / vTex.z;
        vec4 t;
        if (uScrTex != 0) {
            t = texelFetch(uScreen, ivec2(uScrMap.x + uScrMap.y * st.x, uScrMap.z + uScrMap.w * st.y), 0);
            t.a = t.a * (128.0 / 255.0);
        } else {
            int idx = 0;
            if (uMipN > 0) {
                float lod = uMipLcm != 0 ? uMipK : log2(1.0 / max(abs(vTex.z), 1e-20)) * uMipL + uMipK;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), uMipMxl);
                idx = clamp(level - uMipLo, 0, uMipN);
            }
            if (vClamp.x <= vClamp.z) st = clamp(st, vClamp.xy, vClamp.zw);
            if (idx == 0) t = texture(uTexture, st);
            else if (idx == 1) t = texture(uMip1, st);
            else if (idx == 2) t = texture(uMip2, st);
            else t = texture(uMip3, st);
        }
        if (uTfx == 0) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = uTcc != 0 ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (uTfx == 1) { o.rgb = t.rgb; o.a = uTcc != 0 ? t.a : c.a; }
        else if (uTfx == 2) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = uTcc != 0 ? t.a : c.a; }
    }
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    FragColor = uRt != 0 ? o : vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
    FragFactor = vec4(min(o.a * (255.0 / 128.0), 1.0));
}
"""
GS_DRAW_FS = "#version 450\n" + GS_DRAW_PUSH + GS_DRAW_FS_BODY
# The same program with the state of the replica's big fills fixed (gs_draw.cpp full_prog: the frame's clear, the DATE darkening,
# a target or the last picture over the whole frame): the alpha test passes or keeps only the Z, no fog, no mip levels
def _gs_draw_fixed(tme: int, date: int) -> str:
    body = GS_DRAW_FS_BODY
    for name, v in (("uTme", tme), ("uDate", date), ("uAte", 0), ("uFge", 0), ("uScrTex", 0), ("uMipN", 0)):
        assert name in body
        body = re.sub(rf"\b{name}\b", str(v), body)
    return "#version 450\n" + GS_DRAW_PUSH + body


GS_DRAW_FLAT_FS = _gs_draw_fixed(0, 0)
GS_DRAW_FLAT_DATE_FS = _gs_draw_fixed(0, 1)
GS_DRAW_TEX_FS = _gs_draw_fixed(1, 0)
GS_DRAW_DATE_FS_BODY = (
    GS_DRAW_FS_BODY
    .replace(
        "layout(set = 0, binding = 4) uniform sampler2D uMip3;",
        "layout(set = 0, binding = 4) uniform sampler2D uMip3;\n"
        "layout(input_attachment_index = 0, set = 0, binding = 5) uniform subpassInput uInputColor;",
    )
    .replace(
        "texelFetch(uScreen, ivec2(gl_FragCoord.xy), 0).a;",
        "subpassLoad(uInputColor).a;",
    )
)
GS_DRAW_DATE_FS = "#version 450\n" + GS_DRAW_PUSH + GS_DRAW_DATE_FS_BODY

# the GS's views of a render target's Z buffer (gs_draw.cpp ZFX_VS / ZFX_FS: level 8's depth haze)
GS_ZFX_PUSH = """
layout(push_constant) uniform Push {
    vec2 uFb;
    int uMode;
    int uDst;
    int uSrc;
    int uTfx;
    int uTcc;
    int uTa0;
    int uTa1;
    int uAem;
    int uM16;
    int _pad0;
    ivec4 uVc;
};
"""
GS_ZFX_VS = "#version 450\n" + GS_ZFX_PUSH + """
layout(location = 0) in vec2 aPos;
void main() { gl_Position = vec4(aPos.x / uFb.x * 2.0 - 1.0, aPos.y / uFb.y * 2.0 - 1.0, 0.0, 1.0); }
"""
GS_ZFX_FS = "#version 450\n" + GS_ZFX_PUSH + """
layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uColor;
layout(location = 0) out vec4 FragColor;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float d = texelFetch(uDepth, p, 0).r;
    float zf = 1.0 - d;
    if (uMode == 0) {
        gl_FragDepth = zf + 5.9604644775390625e-8;
        FragColor = vec4(0.0);
        return;
    }
    gl_FragDepth = d;
    uint z = uint(clamp(round(zf * 16777216.0), 0.0, 16777215.0));
    uint s = uSrc == 0 ? (z & 0xffffu) : (z >> 16);
    int r = int(s & 31u) << 3, g = int((s >> 5) & 31u) << 3, b = int((s >> 10) & 31u) << 3;
    int a = (s & 0x8000u) != 0u ? uTa1 : ((uAem != 0 && (s & 0x7fffu) == 0u) ? 0 : uTa0);
    if (uTfx == 0) {
        r = min(255, (r * uVc.r) >> 7); g = min(255, (g * uVc.g) >> 7); b = min(255, (b * uVc.b) >> 7);
        a = uTcc != 0 ? min(255, (a * uVc.a) >> 7) : uVc.a;
    } else {
        a = uTcc != 0 ? a : uVc.a;
    }
    uint o16 = uint(r >> 3) | (uint(g >> 3) << 5) | (uint(b >> 3) << 10) | (uint(a >> 7) << 15);
    vec4 old = texelFetch(uColor, p, 0);
    uint lo = uint(round((uDst == 0 ? old.r : old.b) * 255.0)), hi = uint(round((uDst == 0 ? old.g : old.a) * 255.0));
    uint m = uint(uM16);
    uint n16 = ((lo | (hi << 8)) & m) | (o16 & ~m & 0xffffu);
    float nl = float(n16 & 0xffu) / 255.0, nh = float(n16 >> 8) / 255.0;
    FragColor = uDst == 0 ? vec4(nl, nh, old.b, old.a) : vec4(old.r, old.g, nl, nh);
}
"""

# ---------------------------------------------------------------------------
# 2. src/host/gs_display.cpp: a picture over the frame (a movie's, the frame put back by an IMAGE transfer)
# ---------------------------------------------------------------------------
PIC_VS = """#version 450
layout(location = 0) out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexIndex & 1) * 2 - 1, (gl_VertexIndex >> 1) * 2 - 1);
    uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    gl_Position = vec4(p, 0, 1);
}
"""
PIC_FS = """#version 450
layout(push_constant) uniform Push { vec2 s; };
layout(set = 0, binding = 0) uniform sampler2D t;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 c;
void main() { c = vec4(texture(t, uv * s).rgb, 1.0); }
"""

SHADERS = [
    ("kGsDrawVs", "vert", GS_DRAW_VS),
    ("kGsDrawFs", "frag", GS_DRAW_FS),
    ("kGsDrawDateFs", "frag", GS_DRAW_DATE_FS),
    ("kGsDrawFlatFs", "frag", GS_DRAW_FLAT_FS),
    ("kGsDrawFlatDateFs", "frag", GS_DRAW_FLAT_DATE_FS),
    ("kGsDrawTexFs", "frag", GS_DRAW_TEX_FS),
    ("kGsZfxVs", "vert", GS_ZFX_VS),
    ("kGsZfxFs", "frag", GS_ZFX_FS),
    ("kPicVs", "vert", PIC_VS),
    ("kPicFs", "frag", PIC_FS),
]

# The other modules' shaders (the world renderer, the terrain's compute program, the lighting, the ambient particles) add
# themselves here: tools/gen_vk_shaders_*.py beside this file, each with a SHADERS list of its own, read in name order
_here = os.path.dirname(os.path.abspath(__file__))
HEADER_EXTRA = []  # (a part's HEADER: declarations for vk_shaders.h's namespace ubo - its uniform blocks' std140 offsets)
for _f in sorted(os.listdir(_here)):
    if _f.startswith("gen_vk_shaders_") and _f.endswith(".py"):
        _ns = {"__file__": os.path.join(_here, _f), "GS_DRAW_PUSH": GS_DRAW_PUSH, "GS_DRAW_FS_BODY": GS_DRAW_FS_BODY}
        with open(os.path.join(_here, _f), encoding="utf-8") as _fh:
            exec(compile(_fh.read(), _f, "exec"), _ns)
        SHADERS += _ns.get("SHADERS", [])
        HEADER_EXTRA += _ns.get("HEADER", [])


PRESENT_SWAP_VS = """#version 450
layout(push_constant) uniform Push { uint uRot; } pc;
layout(location = 0) out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
    if (pc.uRot == 1u)      vUv = vec2(1.0 - p.y, 1.0 - p.x);  // ROTATE_90
    else if (pc.uRot == 2u) vUv = vec2(1.0 - p.x, p.y);        // ROTATE_180
    else if (pc.uRot == 3u) vUv = vec2(p.y, p.x);              // ROTATE_270
    else                    vUv = vec2(p.x, 1.0 - p.y);        // IDENTITY
}
"""

PRESENT_SWAP_FS = """#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 FragColor;
layout(set = 0, binding = 0) uniform sampler2D uTex;
void main() {
    FragColor = vec4(texture(uTex, vUv).rgb, 1.0);
}
"""


def make_z01_vs(src: str) -> str:
    """Remaps OpenGL clip-space Z [-w, w] to Vulkan [0, w] when VK_EXT_depth_clip_control is absent."""
    assert "void main()" in src
    return (
        src.replace("void main()", "void _rac3_vs_main()", 1)
        + "\nvoid main() {\n    _rac3_vs_main();\n    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;\n}\n"
    )


def make_nodual_fs(src: str) -> str:
    """Removes dual-source blend output FragFactor so SPIR-V works when dualSrcBlend is absent."""
    out = src.replace("layout(location = 0, index = 0) out vec4 FragColor;", "layout(location = 0) out vec4 FragColor;")
    out = re.sub(r"^[ \t]*layout\(location = 0, index = 1\) out vec4 FragFactor;\n?", "", out, flags=re.MULTILINE)
    out = re.sub(r"^[ \t]*FragFactor\s*=[^;]*;\n?", "", out, flags=re.MULTILINE)
    # World pass 2 repeats the colour coverage with only raw GS alpha
    # enabled. The ordinary RGB pass uses the normalized blend factor.
    if "uCheck" in out and "uPass" in out:
        out = out.replace("uPass == 0", "uPass != 1")
        return out.replace("uRt != 0 ? o : vec4(o.rgb,", "(uRt == 1 || uPass == 2) ? o : vec4(o.rgb,")
    # The replica uses uRt 2 for RGB-only draws.
    return out.replace("uRt != 0 ? o : vec4(o.rgb,", "uRt == 1 ? o : vec4(o.rgb,")


def compile_shader(compiler: str, name: str, stage: str, src: str) -> bytes:
    with tempfile.TemporaryDirectory() as td:
        in_path = os.path.join(td, f"{name}.{stage}")
        out_path = os.path.join(td, f"{name}.spv")
        with open(in_path, "w", encoding="utf-8") as f:
            f.write(src)
        if os.path.basename(compiler).lower().startswith("glslangvalidator"):
            cmd = [compiler, "-V", "--target-env", "vulkan1.3", "-S", stage, in_path, "-o", out_path]
        else:
            cmd = [compiler, "--target-env=vulkan1.3", "-O", f"-fshader-stage={stage}", in_path, "-o", out_path]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"ERROR compiling {name} ({stage}):\n{res.stdout}{res.stderr}", file=sys.stderr)
            for idx, line in enumerate(src.splitlines(), 1):
                print(f"{idx:4d}: {line}", file=sys.stderr)
            sys.exit(1)
        with open(out_path, "rb") as f:
            return f.read()


def write_if_changed(path: str, text: str) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    try:
        with open(path, "r", encoding="utf-8") as f:
            if f.read() == text:
                return
    except OSError:
        pass
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main():
    # Usage: gen_vk_shaders.py <out_dir> [<glslc or glslangValidator> [<the engine's src/>]]
    # Writes <out_dir>/runtime/vk/vk_shaders.h (the arrays' declarations, with their sizes) and <out_dir>/vk_shaders.cpp
    # (their SPIR-V). Without a compiler the arrays are one word each and kAvailable is false: the renderer then does not
    # start (main.cpp calls vk::init_no_shaders, the game stays on OpenGL).
    if len(sys.argv) < 2:
        print("usage: gen_vk_shaders.py <out_dir> [glslc|glslangValidator]", file=sys.stderr)
        sys.exit(2)
    out_dir = sys.argv[1]
    compiler = sys.argv[2] if len(sys.argv) > 2 and sys.argv[2] and not sys.argv[2].endswith("NOTFOUND") else ""
    header = [
        "// Generated by tools/gen_vk_shaders.py at build time - not in the repository",
        "#pragma once",
        "#include <cstdint>",
        "#include <cstddef>",
        "",
        "namespace rac3::vk::shaders {",
        "",
        f"inline constexpr bool kAvailable = {'true' if compiler else 'false'};",
        "",
    ]
    body = [
        "// Generated by tools/gen_vk_shaders.py at build time - not in the repository",
        "#include \"runtime/vk/vk_shaders.h\"",
        "",
        "namespace rac3::vk::shaders {",
        "",
    ]
    seen = set()
    def emit(name, stage, src):
        assert name not in seen, name
        seen.add(name)
        if compiler:
            spv = compile_shader(compiler, name, stage, src)
            assert len(spv) % 4 == 0
            words = struct.unpack(f"<{len(spv) // 4}I", spv)
        else:
            words = (0,)
        header.append(f"extern const uint32_t {name}[{len(words)}];  // {stage}")
        body.append(f"const uint32_t {name}[{len(words)}] = {{")
        for i in range(0, len(words), 8):
            body.append("    " + ", ".join(f"0x{w:08x}u" for w in words[i:i + 8]) + ",")
        body.append("};")
    mobile = os.environ.get("RAC_ANDROID_SHADERS") == "1"
    select_cases = []
    for name, stage, src in SHADERS:
        emit(name, stage, src)
        if not mobile:
            continue
        if stage == "vert":
            emit(name + "Z01", stage, make_z01_vs(src))
            select_cases.append((name, "Z01", "z01"))
        elif stage == "frag" and "index = 1" in src:
            emit(name + "NoDual", stage, make_nodual_fs(src))
            select_cases.append((name, "NoDual", "nodual"))

    if mobile:
        emit("kPresentSwapVs", "vert", PRESENT_SWAP_VS)
        emit("kPresentSwapFs", "frag", PRESENT_SWAP_FS)
        # RAC3 does not use gl_ClipDistance. Keep the engine callback signature.
        signature = "const uint32_t* select_variant(const uint32_t* spv, std::size_t& size, bool z01, bool, bool nodual)"
        header.append(signature + ";")
        body.append(signature + " {")
        for name, suffix, flag in select_cases:
            body.append(f"    if ({flag} && spv == {name}) {{ size = sizeof({name}{suffix}); return {name}{suffix}; }}")
        body += ["    return spv;", "}"]

    if HEADER_EXTRA:
        header += ["", "namespace ubo {"] + HEADER_EXTRA + ["}  // namespace ubo"]
    header += ["", "}  // namespace rac3::vk::shaders", ""]
    body += ["", "}  // namespace rac3::vk::shaders", ""]
    write_if_changed(os.path.join(out_dir, "runtime", "vk", "vk_shaders.h"), "\n".join(header))
    write_if_changed(os.path.join(out_dir, "vk_shaders.cpp"), "\n".join(body))
    print(f"[vk] {len(SHADERS)} shaders {'compiled with ' + compiler if compiler else 'left out (no glslc / glslangValidator found): the Vulkan renderer will not start'}")


if __name__ == "__main__":
    main()
