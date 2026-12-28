"""(M23) The world renderer's Vulkan shaders (src/render/mrp_world_renderer.cpp, mrp_tfrag_gpu.cpp, mrp_moby_renderer.cpp, mrp_lighting.cpp,
mrp_particles.cpp): read out of the OpenGL programs' own GLSL in those files (their raw strings, word for word), then put in Vulkan's
form by vk_form() below - the uniforms gathered into std140 blocks (their offsets written to vk_shaders.h: namespace ubo, k<Block>_<name>,
the C++ fills the blocks by them), the samplers and storage buffers given their sets and bindings, the stages' interfaces their
locations, gl_VertexID / gl_BaseInstance as Vulkan names them. One text, two APIs: an edit of the GL's GLSL is the Vulkan's too (the
build runs this again: CMakeLists.txt lists those files as the shaders' inputs). Exec'd by tools/gen_vk_shaders.py (SHADERS, HEADER).
"""

import os
import re
import struct
import sys
from fractions import Fraction

_ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def cpp_glsl(rel, name):
    """The raw string `name` (`... name = R"(...)";`) of the C++ file `rel`"""
    with open(os.path.join(_ROOT, rel), encoding="utf-8") as f:
        text = f.read()
    m = re.search(r"\b" + re.escape(name) + r'\s*=\s*R"\((.*?)\)";', text, re.S)
    assert m, f"{rel}: no raw string {name}"
    return m.group(1)


# ---- std140 ------------------------------------------------------------------------------------------------------------------------
_BASE = {"float": (4, 4), "int": (4, 4), "uint": (4, 4), "bool": (4, 4), "vec2": (8, 8), "ivec2": (8, 8), "uvec2": (8, 8),
         "vec3": (12, 16), "ivec3": (12, 16), "vec4": (16, 16), "ivec4": (16, 16), "uvec4": (16, 16), "mat3": (48, 16), "mat4": (64, 16)}


def std140(members):
    """members: [(type, name, count or 0)] -> ([(type, name, count, offset)], size)"""
    out, off = [], 0
    for t, n, cnt in members:
        size, align = _BASE[t]
        if cnt:
            stride = (size + 15) // 16 * 16 if t not in ("mat3", "mat4") else size
            align = 16
            size = stride * cnt
        off = (off + align - 1) // align * align
        out.append((t, n, cnt, off))
        off += size
    return out, (off + 15) // 16 * 16


_UNIFORM = re.compile(r"^[ \t]*uniform[ \t]+(\w+)[ \t]+([^;{]+);[^\n]*\n?", re.M)


def uniforms_of(src):
    """[(type, name, count)] of the plain uniforms (not the samplers), in order"""
    out = []
    for m in _UNIFORM.finditer(src):
        t = m.group(1)
        if t.startswith("sampler"):
            continue
        for part in m.group(2).split(","):
            part = part.strip()
            am = re.match(r"(\w+)\s*\[\s*(\d+)\s*\]$", part)
            out.append((t, am.group(1), int(am.group(2))) if am else (t, part, 0))
    return out


HEADER = []


def ubo_layout(block, members, set_, binding):
    """A block's GLSL declaration (members by alignment, largest first: little padding), laid-out offsets, and size"""
    order = sorted(members, key=lambda m: -(16 if m[2] else _BASE[m[0]][1]))
    laid, size = std140(order)
    decl = f"layout(std140, set = {set_}, binding = {binding}) uniform {block}Ubo {{\n"
    for t, n, cnt, off in laid:
        decl += f"    {t} {n}{'[' + str(cnt) + ']' if cnt else ''};  // {off}\n"
    decl += "};\n"
    return decl, laid, size


def ubo_block(block, members, set_, binding):
    """A block's GLSL declaration and its offsets appended to HEADER"""
    decl, laid, size = ubo_layout(block, members, set_, binding)
    for _, n, _, off in laid:
        HEADER.append(f"inline constexpr uint32_t k{block}_{n} = {off};")
    HEADER.append(f"inline constexpr uint32_t k{block}_size = {size};")
    return decl


def vk_form(src, blocks, samplers, locations, push=None, consts=None):
    """GL GLSL -> Vulkan GLSL. blocks: [(decl, names)] the UBOs (names: the uniforms they hold); samplers: name -> (set, binding);
    locations: interface name -> location; push: (decl, names) the push constants; consts: name -> GLSL declaration that stands for
    the uniform (a table the same for every draw)"""
    consts = consts or {}
    held = {}
    for decl, names in blocks + ([push] if push else []):
        for n in names:
            held[n] = decl

    def repl(m):
        t = m.group(1)
        if t.startswith("sampler"):
            n = m.group(2).strip()
            assert n in samplers, f"sampler {n} has no binding"
            s, b = samplers[n]
            return f"layout(set = {s}, binding = {b}) uniform {t} {n};\n"
        for part in m.group(2).split(","):
            n = re.match(r"\s*(\w+)", part).group(1)
            assert n in held or n in consts, f"uniform {n} in no block"
        return ""

    src = _UNIFORM.sub(repl, src)
    head = "".join(decl for decl, _ in blocks) + (push[0] if push else "") + "".join(consts.values())
    # (the stages' interfaces: a location each)
    def loc(m):
        n = m.group(4)
        assert n in locations, f"interface {n} has no location"
        return f"layout(location = {locations[n]}) {m.group(1)}"
    src = re.sub(r"^((?:(?:noperspective|flat|smooth)\s+)?(out|in)\s+(\w+)\s+(\w+)\s*;)", loc, src, flags=re.M)
    src = re.sub(r"layout\(std430, binding = (\d+)\)", r"layout(std430, set = 0, binding = \1)", src)
    if sys.platform == "darwin" and "uByte" in consts:  # (_BYTES)
        src = re.sub(r"\buByte\[([^\[\]]*)\]", r"byte_unit(\1)", src)
        assert "uByte" not in src, "a use of uByte left"
    src = src.replace("gl_VertexID", "gl_VertexIndex").replace("gl_BaseInstance", "gl_InstanceIndex")
    # the version line: Vulkan's, the blocks after it (and after the #defines put there)
    lines = src.split("\n")
    assert lines[0].startswith("#version"), lines[0]
    i = 1
    while i < len(lines) and lines[i].startswith("#define"):
        i += 1
    return "\n".join(["#version 460"] + lines[1:i] + [head] + lines[i:])


def f32_exact(fr):
    """the float nearest the fraction (ties to even): its shortest decimal that reads back as it"""
    best = None
    # (the double nearest, then the floats around it: the one nearest the exact value)
    x = struct.unpack("<f", struct.pack("<f", float(fr)))[0]
    u = struct.unpack("<I", struct.pack("<f", x))[0]
    cands = [struct.unpack("<f", struct.pack("<I", v))[0] for v in (u - 1, u, u + 1) if 0 <= v < 0x7f800000]
    best = min(cands, key=lambda c: (abs(Fraction(c) - fr), struct.unpack("<I", struct.pack("<f", c))[0] & 1))
    return repr(best) if float(repr(best)) == best else "%.9g" % best


# ---- the world's programs (mrp_world_renderer.cpp init_gl) --------------------------------------------------------------------------
_W = "src/render/mrp_world_renderer.cpp"
VS_HEAD = cpp_glsl(_W, "kVsHead")
VS_EMIT = cpp_glsl(_W, "kVsEmit")
VS_MAINS = [cpp_glsl(_W, n) for n in ("kVsStream", "kVsTfrag", "kVsShrub", "kVsTie")] + [cpp_glsl("src/render/mrp_moby_renderer.cpp", "kMobyVsMain")]
VS_REPLAY = cpp_glsl(_W, "kVsReplay")  # (M34: the casters' passes after the frame's first)
VS_REPLAY_W = cpp_glsl(_W, "kVsReplayW")  # (M34: the world's lit passes from the casters' kept vertices)
VS_REPLAY_WM = cpp_glsl(_W, "kVsReplayWM")  # (M41: the same, a subrange's runs as one draw)
VS_REPLAY_M = cpp_glsl(_W, "kVsReplayM")  # (M41: the casters' later passes, a subrange's runs as one draw)
WORLD_FS = cpp_glsl(_W, "kFs")
VU_GLSL = cpp_glsl("src/mrp/mrp_batch.cpp", "kVuGlsl")
LIT_VS = cpp_glsl("src/render/mrp_lighting.cpp", "kLitVs")
LIT_FS = cpp_glsl("src/render/mrp_lighting.cpp", "kLitFs")

# (the materials, src/render/mrp_materials.cpp material_fs: the engine's GLSL, its src/ the generator's third argument or the submodule's)
MAT_HEAD = cpp_glsl("src/render/mrp_materials.cpp", "kMatHead")
MAT_DEFINES = ("MRP_MAT", "SH_POINTS", "RAC_LOOK_NO_TILES", "RAC_LOOK_NO_AIM", "RAC_LOOK_NO_SKY", "RAC_LOOK_NO_PICTURE")
MAT_BODIES = ("kLightAim", "kLightGlow", "kMatCommon", "kMatSky", "kMatLight", "kMatPicture", "kMatWaterSky", "kMatShimmer", "kMatRelief", "kMatGrass", "kMatSurface")
_ENGINE_SRC = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] else os.path.join(_ROOT, "engine", "src")
sys.path.insert(0, os.path.join(_ENGINE_SRC, "rac", "look"))
import look_glsl  # noqa: E402  (the engine's)

_LOOK = look_glsl.bodies(_ENGINE_SRC)
MAT_FS = "".join(_LOOK[n] for n in MAT_BODIES)
# (Per-Pixel Lighting, mrp_world_renderer.cpp pixel_fs)
with open(os.path.join(_ENGINE_SRC, "rac", "scene", "shaders", "model_light.glsl"), encoding="utf-8") as _f:
    PX_FS = _f.read() + _LOOK["kLightWorldNormal"]

# (the replica's colour bytes, b / 255.0f as the drawing's mk rounds them: mrp_batch.cpp set_byte_table - a table, not a uniform)
_BYTES = "const float uByte[256] = float[256](" + ", ".join(f32_exact(Fraction(b, 255)) for b in range(256)) + ");\n"
# macOS: the same 256 values worked out, not looked up (checked with exact fractions: b * K rounded once with b * L, 1 / 255 = K + L).
# MoltenVK's Metal copies the table into each vertex's stack four times, and Metal's compiler then fails on the terrain's program
# ("Internal compiler error"): its pipeline is not made
if sys.platform == "darwin":
    _BYTES = ("float byte_unit(uint b) { float f = float(b); return fma(f, uintBitsToFloat(0x3b808081u), f * uintBitsToFloat(0xaf7efeffu)); }\n")

_WPUSH = ["uPass", "uCheck"]
_wu = [u for u in uniforms_of(VS_HEAD) + uniforms_of(WORLD_FS) if u[1] not in _WPUSH and u[1] != "uByte"]
_seen = set()
_wu = [u for u in _wu if not (u[1] in _seen or _seen.add(u[1]))]
_WBLOCK = (ubo_block("World", _wu, 1, 0), [u[1] for u in _wu])
_WPUSH_DECL = ("layout(push_constant) uniform WorldPush { int uPass; int uCheck; };\n", _WPUSH)
_WPUSH_MAT = ("layout(push_constant) uniform WorldPush { int uPass; int uCheck; int uMatSlot; };\n", [*_WPUSH, "uMatSlot"])
_lu = uniforms_of(LIT_VS) + uniforms_of(LIT_FS)
_seen = set()
_lu = [u for u in _lu if not (u[1] in _seen or _seen.add(u[1]))]
_LBLOCK = (ubo_block("Lit", _lu, 2, 0), [u[1] for u in _lu])
_WSAMP = {"uArr": (1, 1), "uShMap": (2, 1), "uPtMap": (2, 2)}
_WLOC = {"vColor": 0, "vTex": 1, "vFog": 2, "vClamp": 3, "vShW": 4, "vShKind": 5, "vShNormalP": 6, "vShNormalG": 7}


def native_receiver():
    """The same light block as vk_lit_set, in a scene storage binding.
    The two varyings reconstructed from GS coordinates in Classic come
    directly from the scene vertex and the texture layer here."""
    block = ubo_layout("Lit", _lu, 0, 6)[0].replace("uniform LitUbo", "readonly buffer LitUbo")
    lit = LIT_FS.replace("noperspective in vec4 vShW;", "").replace("flat in int vShKind;", "")
    lit = lit.replace("samplerCubeArrayShadow", "samplerCubeArray").replace("texture(uPtMap,", "cube_visibility(uPtMap,")
    head = MAT_HEAD.replace("uniform int uMatSlot;", "").replace("vec4 uMat2[256];", "vec4 uMat2[256]; uint layers[];")
    with open(os.path.join(_ROOT, "src/native/receiver.frag"), encoding="utf-8") as f:
        src = f.read().replace("// RAC3_LIGHTING", lit + head)
    defines = "".join(f"#define {d} 1\n" for d in ("MRP_LIT", *MAT_DEFINES))
    src = vk_form("#version 460\n" + defines + src, [(block, _LBLOCK[1])], {"uShMap": (0, 11), "uPtMap": (0, 9)}, _WLOC)
    return src.replace("void main() {", MAT_FS + "void main() {")


def world_vs(kind, lit, cast=False, replay=False, world=False, merged=False, cmerged=False, orig=None, px=False):
    """(M34) cast: the casters' first pass, its vertices kept (MRP_CAST); replay: the passes after it (kVsReplay); world: the world's
    lit passes from them (kVsReplayW); (M41) merged: kVsReplayWM. (M42) orig: Original's (no lighting) - "store" the kind's own main
    keeping its vertices (sh_store) with every vertex then put outside the clip volume (nothing rasterised: the store pass), "world"
    kVsReplayW and "merged" kVsReplayWM without the lighting's parts. The C++'s raw strings are not edited for these: the lighting's
    gShWp (sh_store's world point; none without the lighting: 0) declared here, before the VU's GLSL. px: the lit moby's with its
    vertices' normals (MRP_PX, Per-Pixel Lighting)"""
    if orig is not None:
        main = VS_MAINS[kind] if orig == "store" else VS_REPLAY_W if orig == "world" else VS_REPLAY_WM
        if orig == "store":
            assert main.count("void main() {") == 1
            main = main.replace("void main() {", "void kind_main() {") + "void main() {\n    kind_main();\n    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);\n}\n"
        src = VS_HEAD + "vec3 gShWp = vec3(0.0);\n" + VU_GLSL + VS_EMIT + main
        nl = src.index("\n") + 1
        src = src[:nl] + "#define MRP_CAST 1\n" + ("" if orig == "store" else "#define MRP_REPLAY 1\n") + src[nl:]
        return vk_form(src, [_WBLOCK], _WSAMP, _WLOC, _WPUSH_DECL, {"uByte": _BYTES})
    src = VS_HEAD + (LIT_VS if lit else "") + VU_GLSL + VS_EMIT + (VS_REPLAY_M if cmerged else VS_REPLAY_WM if merged else VS_REPLAY_W if world else VS_REPLAY if replay else VS_MAINS[kind])
    if lit:
        nl = src.index("\n") + 1
        extra = ("#define MRP_CAST 1\n" if cast or replay else "") + ("#define MRP_REPLAY 1\n" if replay else "") + ("#define MRP_PX 1\n" if px else "")
        src = src[:nl] + f"#define MRP_LIT 1\n#define MRP_KIND {kind}\n" + extra + src[nl:]
    return vk_form(src, [_WBLOCK] + ([_LBLOCK] if lit else []), _WSAMP, _WLOC, _WPUSH_DECL, {"uByte": _BYTES})


def world_fs(early, lit, drop=0, mat=False, px=False, cast=False):
    """mat: a lit program's material form (mrp_materials.cpp material_fs), its slot the push constants' third word, its table in the lit set;
    px: the lit mobys' per pixel (mrp_world_renderer.cpp pixel_fs); cast: for the shadow maps, whose targets have no colour: none written"""
    src = WORLD_FS
    if cast:
        src, n = re.subn(r"^layout\(location = 0, index = [01]\) out (vec4 \w+;)", r"\1", src, flags=re.M)
        assert n == 2, n
    if drop:  # (M59, RAC3_PERF_FX_DROP) a blended pixel that leaves its target as it is discarded: its alpha 0, with 2 its colour black
        at = "    if (uCheck != 0 && pass) discard;\n"
        assert src.count(at) == 1
        src = src.replace(at, at + "    if (o.a == 0.0) discard;\n" + ("    if (o.rgb == vec3(0.0)) discard;\n" if drop == 2 else ""))
    if early:
        nl = src.index("\n") + 1
        src = src[:nl] + "layout(early_fragment_tests) in;\n" + src[nl:]
    if lit:
        nl = src.index("\n") + 1
        src = src[:nl] + "#define MRP_LIT 1\n" + src[nl:]
        at = src.index("void main() {")
        src = src[:at] + LIT_FS + src[at:]
    if px:
        assert lit
        nl = src.index("\n") + 1
        src = src[:nl] + "#define MRP_PX 1\n" + src[nl:]
        at = src.index("void main() {")
        src = src[:at] + PX_FS + src[at:]
    if mat:
        assert lit
        nl = src.index("\n") + 1
        src = src[:nl] + "".join(f"#define {d} 1\n" for d in MAT_DEFINES + (("SH_MOBY", "SH_PIXEL") if px else ())) + src[nl:]
        at = src.index("void main() {")
        src = src[:at] + MAT_HEAD + src[at:]
        src = vk_form(src, [_WBLOCK, _LBLOCK], _WSAMP, _WLOC, _WPUSH_MAT)
        at = src.index("void main() {")  # (the engine's bodies have their Vulkan form in them)
        src = src[:at] + MAT_FS + src[at:]
        assert src.count("layout(std430, set = 0, binding = 7) readonly buffer RacMatTable") == 1
        return src.replace("layout(std430, set = 0, binding = 7) readonly buffer RacMatTable", "layout(std430, set = 2, binding = 3) readonly buffer RacMatTable")
    return vk_form(src, [_WBLOCK] + ([_LBLOCK] if lit else []), _WSAMP, _WLOC, _WPUSH_DECL)


SHADERS = []
for _k, _n in enumerate(("Stream", "Tfrag", "Shrub", "Tie", "Moby")):
    SHADERS.append((f"kMrpw{_n}Vs", "vert", world_vs(_k, False)))
    SHADERS.append((f"kMrpw{_n}LitVs", "vert", world_vs(_k, True)))
    if _k >= 2:  # (M34: shrub, tie, moby - the casters whose vertices are kept)
        SHADERS.append((f"kMrpw{_n}CastVs", "vert", world_vs(_k, True, cast=True)))
        SHADERS.append((f"kMrpw{_n}ReplVs", "vert", world_vs(_k, True, replay=True)))
        SHADERS.append((f"kMrpw{_n}WReplVs", "vert", world_vs(_k, True, replay=True, world=True)))
        SHADERS.append((f"kMrpw{_n}WReplMVs", "vert", world_vs(_k, True, replay=True, world=True, merged=True)))
        if _k <= 3:
            SHADERS.append((f"kMrpw{_n}ReplMVs", "vert", world_vs(_k, True, replay=True, cmerged=True)))
        # (M42: Original's world, no lighting - the store pass's program and the world's replays, one draw a run / a subrange)
        SHADERS.append((f"kMrpw{_n}OStoreVs", "vert", world_vs(_k, False, orig="store")))
        SHADERS.append((f"kMrpw{_n}OWReplVs", "vert", world_vs(_k, False, orig="world")))
        SHADERS.append((f"kMrpw{_n}OWReplMVs", "vert", world_vs(_k, False, orig="merged")))
SHADERS += [
    ("kMrpwFs", "frag", world_fs(False, False)),
    ("kMrpwEarlyFs", "frag", world_fs(True, False)),
    ("kMrpwLitFs", "frag", world_fs(False, True)),
    ("kMrpwLitEarlyFs", "frag", world_fs(True, True)),
    ("kMrpwLitCastFs", "frag", world_fs(False, True, cast=True)),
    ("kMrpwDropFs", "frag", world_fs(False, False, drop=1)),
    ("kMrpwDropAddFs", "frag", world_fs(False, False, drop=2)),
    ("kMrpwMatFs", "frag", world_fs(False, True, mat=True)),
    ("kMrpwMatEarlyFs", "frag", world_fs(True, True, mat=True)),
    ("kMrpwMobyPxVs", "vert", world_vs(4, True, px=True)),
    ("kMrpwPxFs", "frag", world_fs(False, True, px=True)),
    ("kMrpwPxEarlyFs", "frag", world_fs(True, True, px=True)),
    ("kMrpwPxMatFs", "frag", world_fs(False, True, mat=True, px=True)),
    ("kMrpwPxMatEarlyFs", "frag", world_fs(True, True, mat=True, px=True)),
]

# ---- the terrain's compute program (mrp_tfrag_gpu.cpp kCs) ------------------------------------------------------------------------
SHADERS.append(("kMrpwTfragCs", "comp", vk_form(cpp_glsl("src/render/mrp_tfrag_gpu.cpp", "kCs"), [], {}, {})))

# ---- (M49, RAC3_PERF_KEEP_CS) Vulkan compute vertex-keep for Shrub (2), Tie (3), Moby (4) + live comparator -------------------------
_LIT_KEEP_UBO = ubo_layout("Lit", _lu, 0, 6)[0]

_KEEP_CS_HEAD = """#version 460
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
#define MRP_KIND {kind}
{lit_def}
layout(std430, set = 0, binding = 0) readonly buffer Tw {{ uint tw[]; }};
layout(std430, set = 0, binding = 1) readonly buffer Rw {{ uint rw[]; }};
layout(std430, set = 0, binding = 2) readonly buffer Dsc {{ uvec4 dsc[]; }};
layout(std430, set = 0, binding = 3) writeonly buffer Wpc {{ uvec4 wpc[]; }};
layout(std430, set = 0, binding = 4) readonly buffer Jobs {{ uvec2 jobs[]; }};
layout(std430, set = 0, binding = 5) readonly buffer WgFirst {{ uint wg_first[]; }};
{lit_ubo}
#ifdef MRP_LIT
layout(std430, set = 0, binding = 7) writeonly buffer WpcPos {{ uvec4 wpc_pos[]; }};
#endif
layout(push_constant) uniform KeepPush {{ uint uTotalItems; uint uNumJobs; }};
int uKv, uLw, uPos, uUv, uRec, uFirst, uDyn, uDynAt, uSlot;
void load_desc_at(uint r) {{
    uvec4 a = dsc[2u * r], b = dsc[2u * r + 1u];
    uKv = int(a.x);
    uLw = int(a.y);
    uPos = int(a.y);
    uUv = int(a.z);
    uRec = int(a.w);
    uFirst = int(b.x);
    uDyn = int(b.y);
    uDynAt = int(b.z);
    uSlot = int(b.w);
}}
"""

_KEEP_CS_STORE = """
#ifdef MRP_LIT
vec3 compute_wp(uint X, uint Y, uint z, float gw) {
    precise float dz = float(z) - uShZAB.x;
    precise float wz = dz > 1.0 ? uShZAB.y / dz : 1e4;
    precise float wv = (MRP_KIND == 1 || MRP_KIND == 4) ? gw : wz;
    if (!(wv > 1e-6 && wv < 1e30)) wv = 1.0;
    precise vec2 nd = (vec2(float(X & 0xffffu), float(Y & 0xffffu)) * 0.0625 - uShScr.xy) / uShScr.zw;
    precise float px = nd.x * wv;
    precise float py = nd.y * wv;
    precise vec3 t2 = uShRot[2] * wv;
    precise vec3 t1 = fma(uShRot[1], vec3(py), t2);
    precise vec3 t0 = fma(uShRot[0], vec3(px), t1);
    precise vec3 wp = uShCamPos + t0;
    return wp;
}
#endif
void cs_store(int slot, uint drop, uint c_own, uint c_flat, uint s, uint t, uint h, uint X, uint Y, uint z, uint f, float gw) {
#ifdef MRP_LIT
    vec3 wp = compute_wp(X, Y, z, gw);
    wpc_pos[slot] = uvec4(floatBitsToUint(wp), drop);
#else
    vec3 wp = vec3(0.0);
#endif
    int i = 4 * slot;
    wpc[i] = uvec4(floatBitsToUint(wp), drop);
    wpc[i + 1] = uvec4(c_own, c_flat, s, t);
    wpc[i + 2] = uvec4(h, X, Y, z);
    wpc[i + 3] = uvec4(f, floatBitsToUint(gw), 0u, 0u);
}
"""

_KEEP_CS_PROLOGUE = """
    uint gid = gl_GlobalInvocationID.x;
    if (gid >= uTotalItems) return;
    uint lo = wg_first[gl_WorkGroupID.x], hi = wg_first[gl_WorkGroupID.x + 1u];
    while (lo < hi) {
        uint mid = (lo + hi) >> 1u;
        if (jobs[mid].y <= gid) lo = mid + 1u;
        else hi = mid;
    }
    load_desc_at(jobs[lo].x);
    uint start = lo > 0u ? jobs[lo - 1u].y : 0u;
    uint item = gid - start;
"""

_KEEP_CS_MAINS = {
    2: """
void main() {
""" + _KEEP_CS_PROLOGUE + """
    uint vid_rel = item;
    uint vid = uint(uFirst) + vid_rel;
    uint k = tw[uKv + int(tw[vid])];
    int rec = uRec;
    uint vp = k & 0xffu, vw = (k >> 8) & 0xffu;
    uint P[4], W[4];
    xform(rec, vp, P);
    if (vw == vp) { W[0] = P[0]; W[1] = P[1]; W[2] = P[2]; W[3] = P[3]; }
    else xform(rec, vw, W);
    uint q = floatBitsToUint(vu_div(0x3f800000u, W[3]));
    int u = uUv + int((k >> 16) & 0xffu) * 4;
    uint s = vu_mulr(tw[u], q), t = vu_mulr(tw[u + 1], q), h = vu_mulr(tw[u + 2], q);
    uint X = vu_ftoi4(vu_mulr(P[0], q)), Y = vu_ftoi4(vu_mulr(P[1], q)), Z = vu_ftoi4(vu_mulr(P[2], q));
    float gw = abs(uintBitsToFloat(W[3]));
    uint c0 = uint(uFirst) + (vid_rel / 3u) * 3u;
    uint c_own = rw[rec + 16 + int(k >> 24)];
    uint c_flat = (vid_rel % 3u == 2u) ? c_own : rw[rec + 16 + int(tw[uKv + int(tw[c0 + 2u])] >> 24)];
    cs_store(uSlot + int(vid_rel), 0u, c_own, c_flat, s, t, h, X, Y, (Z >> 4) & 0xffffffu, rw[rec + 40], gw);
}
""",
    3: """
void tie_vert(uint kv, out uint X, out uint Y, out uint z, out float gw, out uint c_own, out uint s, out uint t, out uint h) {
    int ko = uKv + int(kv) * 5;
    uint d0 = tw[ko], d1 = tw[ko + 1];
    uint pos = d0 & 0x7fffu, pm = (d0 >> 15) & 1u, qs = (d0 >> 16) & 0x7fffu, qm = d0 >> 31;
    uint q1s = d1 & 0x7fffu, q1m = (d1 >> 15) & 1u, uv = d1 >> 16;
    uint p[3];
    pos_of(pos, pm, p);
    uint P[4];
    xform(p, P);
    uint q = (qs == pos && qm == pm) ? floatBitsToUint(vu_div(0x3f800000u, P[3])) : qof(qs, qm);
    X = vu_ftoi4(vu_mulr(P[0], q));
    Y = vu_ftoi4(vu_mulr(P[1], q));
    uint Z = vu_ftoi4(vu_mulr(P[2], q));
    z = (Z >> 4) & 0xffffffu;
    gw = abs(uintBitsToFloat(P[3]));
    uint q1 = (q1s == qs && q1m == qm) ? q : qof(q1s, q1m);
    s = vu_mulr(lwv(uv, 0), q1);
    t = vu_mulr(lwv(uv, 1), q1);
    h = vu_mulr(lwv(uv, 2), q1);
    c_own = rw[R + 20 + int(tw[ko + 2] - 1u)];
}
void main() {
""" + _KEEP_CS_PROLOGUE + """
    R = uRec;
    uint vid0 = uint(uFirst) + item * 3u;
    uint kv0 = tw[vid0], kv1 = tw[vid0 + 1u], kv2 = tw[vid0 + 2u];
    uint X0, Y0, z0, c0, s0, t0, h0; float gw0;
    uint X1, Y1, z1, c1, s1, t1, h1; float gw1;
    uint X2, Y2, z2, c2, s2, t2, h2; float gw2;
    tie_vert(kv0, X0, Y0, z0, gw0, c0, s0, t0, h0);
    tie_vert(kv1, X1, Y1, z1, gw1, c1, s1, t1, h1);
    tie_vert(kv2, X2, Y2, z2, gw2, c2, s2, t2, h2);
    bool drop = false;
    int ko2 = uKv + int(kv2) * 5;
    uint c3 = tw[ko2 + 3];
    if ((c3 & 1u) != 0u) {
        uint c4 = tw[ko2 + 4];
        uint ka = c4 & 0xffffu, kb = c4 >> 16;
        uint xa, ya, xb, yb;
        if (ka == kv0) { xa = X0; ya = Y0; }
        else if (ka == kv1) { xa = X1; ya = Y1; }
        else if (ka == kv2) { xa = X2; ya = Y2; }
        else xy_of(ka, xa, ya);
        if (kb == kv0) { xb = X0; yb = Y0; }
        else if (kb == kv1) { xb = X1; yb = Y1; }
        else if (kb == kv2) { xb = X2; yb = Y2; }
        else xy_of(kb, xb, yb);
        uint e1x = subw(itof4w(xb), itof4w(xa)), e1y = subw(itof4w(yb), itof4w(ya));
        uint e2x = subw(itof4w(X2), itof4w(xb)), e2y = subw(itof4w(Y2), itof4w(yb));
        float m1 = vu_mul(vu_cop(e1x), vu_cop(e2y)), m2 = vu_mul(vu_cop(e2x), vu_cop(e1y));
        float pr = (c3 & 2u) != 0u ? vu_add(m2, -m1) : vu_add(m1, -m2);  // (the cross product's z: mrp_world_renderer.cpp culled)
        uint pat = ((floatBitsToUint(pr) & 0x80000000u) != 0u ? 0x20u : 0u) | (pr == 0.0 ? 0x02u : 0u);
        uint cs = rw[R + 19], ew = c3 >> 16;
        drop = pat == ((((cs | ew) & 0xffffu) - ((cs & ew) & 0xffffu)) & 0xffffu);
    }
    uint drop_u = drop ? 1u : 0u;
    uint fog = (rw[R + 17] >> 4) & 0xffu;
    int base_slot = uSlot + int(item * 3u);
    cs_store(base_slot,      drop_u, c0, c2, s0, t0, h0, X0, Y0, z0, fog, gw0);
    cs_store(base_slot + 1,  drop_u, c1, c2, s1, t1, h1, X1, Y1, z1, fog, gw1);
    cs_store(base_slot + 2,  drop_u, c2, c2, s2, t2, h2, X2, Y2, z2, fog, gw2);
}
""",
    4: """
void main() {
""" + _KEEP_CS_PROLOGUE + """
    uint vid_rel = item;
    uint vid = uint(uFirst) + vid_rel;
    uint kv = tw[vid];
    uint d0 = tw[uKv + int(kv) * 2], d1 = tw[uKv + int(kv) * 2 + 1];
    uint pos = d0 & 0x7fu, pord = (d0 >> 7) & 1u, qs = (d0 >> 8) & 0x7fu, qord = (d0 >> 15) & 1u, uv = (d0 >> 24) & 0xffu;
    uint P[4];
    mxform(pos, pord, P);
    uint q = (qs == pos && qord == pord) ? floatBitsToUint(vu_div(rw[uRec + 19], P[3])) : mqof(qs, qord);
    uint X = vu_ftoi4(vu_addr(vu_mulr(P[0], q), rw[uRec + 16]));
    uint Y = vu_ftoi4(vu_addr(vu_mulr(P[1], q), rw[uRec + 17]));
    uint Z = vu_ftoi4(vu_addr(vu_mulr(P[2], q), rw[uRec + 18]));
    float gw = abs(uintBitsToFloat(P[3]));
    uint f = (d1 & (1u << 17)) != 0u ? rw[uRec + 21] : rw[uRec + 20];
    uint q1s = d1 & 0x7fu, q1ord = (d1 >> 7) & 1u;
    uint q1 = (q1s == qs && q1ord == qord) ? q : mqof(q1s, q1ord);
    bool two = (d1 & (1u << 16)) != 0u;
    uint q2 = two ? mqof((d1 >> 8) & 0x7fu, (d1 >> 15) & 1u) : 0u;
    int u = uUv + int(uv - 1u) * 3;
    uint s = vu_mulr(tw[u], q1), t = vu_mulr(tw[u + 1], q1), h = vu_mulr(tw[u + 2], q1);
    if (two) {
        s = vu_mulr(s, q2);
        t = vu_mulr(t, q2);
        h = vu_mulr(h, q2);
    }
    uint c0 = uint(uFirst) + (vid_rel / 3u) * 3u;
    int col_base = uRec + int(rw[uRec + 23]);
    uint c_own = rw[col_base + int(((d0 >> 16) & 0xffu) - 1u)];
    uint c_flat = (vid_rel % 3u == 2u) ? c_own : rw[col_base + int(((tw[uKv + int(tw[c0 + 2u]) * 2] >> 16) & 0xffu) - 1u)];
    cs_store(uSlot + int(vid_rel), 0u, c_own, c_flat, s, t, h, X, Y, (Z >> 4) & 0xffffffu, (f >> 4) & 0xffu, gw);
}
""",
}


def keep_cs(kind, lit):
    assert VS_MAINS[kind].count("void main() {") == 1
    helpers = VS_MAINS[kind].split("void main() {", 1)[0]
    head = _KEEP_CS_HEAD.format(kind=kind, lit_def="#define MRP_LIT 1" if lit else "", lit_ubo=_LIT_KEEP_UBO)
    return head + VU_GLSL + _KEEP_CS_STORE + helpers + _KEEP_CS_MAINS[kind]


for _k, _n in ((2, "Shrub"), (3, "Tie"), (4, "Moby")):
    SHADERS.append((f"kMrpw{_n}KeepCs", "comp", keep_cs(_k, False)))
    SHADERS.append((f"kMrpw{_n}KeepLitCs", "comp", keep_cs(_k, True)))

_KEEP_CMP_CS = """#version 460
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(std430, set = 0, binding = 0) readonly buffer WpcA { uvec4 wpc_a[]; };
layout(std430, set = 0, binding = 1) readonly buffer WpcB { uvec4 wpc_b[]; };
layout(std430, set = 0, binding = 2) readonly buffer Dsc { uvec4 dsc[]; };
layout(std430, set = 0, binding = 3) readonly buffer Jobs { uvec2 jobs[]; };
layout(std430, set = 0, binding = 4) readonly buffer WgFirst { uint wg_first[]; };
layout(std430, set = 0, binding = 5) buffer OutCnt { uint out_cnt[2]; };
layout(push_constant) uniform CmpPush { uint uTotalItems; uint uNumJobs; };
void main() {
    uint gid = gl_GlobalInvocationID.x;
    if (gid >= uTotalItems) return;
    uint lo = wg_first[gl_WorkGroupID.x], hi = wg_first[gl_WorkGroupID.x + 1u];
    while (lo < hi) {
        uint mid = (lo + hi) >> 1u;
        if (jobs[mid].y <= gid) lo = mid + 1u;
        else hi = mid;
    }
    uint r = jobs[lo].x;
    uint start = lo > 0u ? jobs[lo - 1u].y : 0u;
    uint slot = dsc[2u * r + 1u].w + (gid - start);
    uint i = 4u * slot;
    bool same = wpc_a[i] == wpc_b[i] && wpc_a[i + 1u] == wpc_b[i + 1u] &&
                wpc_a[i + 2u] == wpc_b[i + 2u] && wpc_a[i + 3u] == wpc_b[i + 3u];
    atomicAdd(out_cnt[0], 1u);
    if (!same) atomicAdd(out_cnt[1], 1u);
}
"""
SHADERS.append(("kMrpwKeepCmpCs", "comp", _KEEP_CMP_CS))

# ---- (M51, RAC3_PERF_CASTER_OPT) Solid caster VS from 16B wpc_pos + per-chunk AABB & frustum cull CS -------------------------------
_CAST_SOLID_VS = (
    "#version 460\n"
    "layout(std430, set = 0, binding = 6) readonly buffer WpcPos { uvec4 wpc_pos[]; };\n"
    + _LBLOCK[0]
    + """invariant gl_Position;
void main() {
    uvec4 a = wpc_pos[gl_VertexIndex];
    vec4 p = uShLight * vec4(uintBitsToFloat(a.xyz), 1.0);
    if (a.w != 0u) p = vec4(2.0, 2.0, 2.0, 1.0);
    gl_Position = p;
}
"""
)

_CAST_AABB_CS = """#version 460
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(std430, set = 0, binding = 0) readonly buffer WpcPos { uvec4 wpc_pos[]; };
layout(std430, set = 0, binding = 1) readonly buffer Chunks { uvec4 chunks[]; };
layout(std430, set = 0, binding = 2) writeonly buffer Aabbs { vec4 aabbs[]; };
layout(push_constant) uniform CastAabbPush { uint uNumChunks; };
shared vec3 s_min[64];
shared vec3 s_max[64];
shared uint s_valid[64];
void main() {
    uint cid = gl_WorkGroupID.x;
    uint lid = gl_LocalInvocationID.x;
    vec3 bmin = vec3(1e30);
    vec3 bmax = vec3(-1e30);
    uint valid = 0u;
    if (cid < uNumChunks) {
        uvec4 ch = chunks[cid];
        uint first = ch.x;
        uint cnt = ch.y;
        for (uint k = lid; k < cnt; k += 64u) {
            uvec4 a = wpc_pos[first + k];
            if (a.w == 0u) {
                vec3 p = uintBitsToFloat(a.xyz);
                if (valid == 0u) {
                    bmin = p;
                    bmax = p;
                    valid = 1u;
                } else {
                    bmin = min(bmin, p);
                    bmax = max(bmax, p);
                }
            }
        }
    }
    s_min[lid] = bmin;
    s_max[lid] = bmax;
    s_valid[lid] = valid;
    barrier();
    for (uint s = 32u; s > 0u; s >>= 1u) {
        if (lid < s && s_valid[lid + s] != 0u) {
            if (s_valid[lid] == 0u) {
                s_min[lid] = s_min[lid + s];
                s_max[lid] = s_max[lid + s];
                s_valid[lid] = 1u;
            } else {
                s_min[lid] = min(s_min[lid], s_min[lid + s]);
                s_max[lid] = max(s_max[lid], s_max[lid + s]);
            }
        }
        barrier();
    }
    if (lid == 0u && cid < uNumChunks) {
        aabbs[2u * cid] = vec4(s_min[0], s_valid[0] != 0u ? 1.0 : 0.0);
        aabbs[2u * cid + 1u] = vec4(s_max[0], 0.0);
    }
}
"""

_CAST_CULL_CS = """#version 460
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
layout(std430, set = 0, binding = 0) readonly buffer Aabbs { vec4 aabbs[]; };
layout(std430, set = 0, binding = 1) readonly buffer Chunks { uvec4 chunks[]; };
layout(std430, set = 0, binding = 2) writeonly buffer SolidCmds { uvec4 solid_cmds[]; };
layout(std430, set = 0, binding = 3) buffer SolidCnt { uint solid_cnt; };
layout(std430, set = 0, binding = 4) writeonly buffer AlphaCmds { uvec4 alpha_cmds[]; };
layout(std140, set = 0, binding = 5) uniform CullUbo {
    mat4 uLightVp;
    vec4 uSphere;
    uint uNumChunks;
    uint uDepthClamp;
    uint uSolidCount;
    uint uDiag;
};
layout(std430, set = 0, binding = 6) buffer DiagCnt { uint diag_cnt[4]; };
void main() {
    uint cid = gl_GlobalInvocationID.x;
    if (cid >= uNumChunks) return;
    vec4 b0 = aabbs[2u * cid];
    vec4 b1 = aabbs[2u * cid + 1u];
    uvec4 ch = chunks[cid];
    bool visible = b0.w > 0.5;
    if (visible) {
        vec3 bmin = b0.xyz;
        vec3 bmax = b1.xyz;
        uint all_lt_nx = 1u, all_gt_px = 1u;
        uint all_lt_ny = 1u, all_gt_py = 1u;
        uint all_lt_nz = 1u, all_gt_pz = 1u;
        uint all_le_w0 = 1u;
        for (int i = 0; i < 8; ++i) {
            vec3 corner = vec3(
                (i & 1) != 0 ? bmax.x : bmin.x,
                (i & 2) != 0 ? bmax.y : bmin.y,
                (i & 4) != 0 ? bmax.z : bmin.z
            );
            vec4 c = uLightVp * vec4(corner, 1.0);
            float eps = 1e-3 * max(abs(c.w), 1.0) + 1e-3;
            if (!(c.x < -c.w - eps)) all_lt_nx = 0u;
            if (!(c.x >  c.w + eps)) all_gt_px = 0u;
            if (!(c.y < -c.w - eps)) all_lt_ny = 0u;
            if (!(c.y >  c.w + eps)) all_gt_py = 0u;
            if (!(c.z < -c.w - eps)) all_lt_nz = 0u;
            if (!(c.z >  c.w + eps)) all_gt_pz = 0u;
            if (!(c.w <= 0.0)) all_le_w0 = 0u;
        }
        if (all_lt_nx != 0u || all_gt_px != 0u || all_lt_ny != 0u || all_gt_py != 0u) {
            visible = false;
        }
        if (uDepthClamp == 0u) {
            if (all_le_w0 != 0u || all_lt_nz != 0u || all_gt_pz != 0u) visible = false;
            if (visible && uSphere.w > 0.0) {
                vec3 d = max(max(bmin - uSphere.xyz, uSphere.xyz - bmax), vec3(0.0));
                float lim = 1.73205081 * uSphere.w + 0.05;
                if (dot(d, d) > lim * lim) visible = false;
            }
        } else {
            if (all_gt_pz != 0u) visible = false;
        }
    }
    if (cid < uSolidCount) {
        if (visible) {
            uint dst = atomicAdd(solid_cnt, 1u);
            solid_cmds[dst] = uvec4(ch.y, 1u, ch.x, 0u);
        }
        if (uDiag != 0u) {
            atomicAdd(diag_cnt[0], 1u);
            if (visible) atomicAdd(diag_cnt[1], 1u);
        }
    } else {
        alpha_cmds[ch.z] = uvec4(ch.y, visible ? 1u : 0u, ch.x, 0u);
        if (uDiag != 0u) {
            atomicAdd(diag_cnt[2], 1u);
            if (visible) atomicAdd(diag_cnt[3], 1u);
        }
    }
}
"""

SHADERS.append(("kMrpwCastSolidVs", "vert", _CAST_SOLID_VS))
SHADERS.append(("kMrpwCastAabbCs", "comp", _CAST_AABB_CS))
SHADERS.append(("kMrpwCastCullCs", "comp", _CAST_CULL_CS))

# ---- the lighting's post pass (mrp_lighting.cpp post_link: kPostVs, "#version" + kPostCommon + the pass's fragment shader) -------------
_L = "src/render/mrp_lighting.cpp"
POST_VS = cpp_glsl(_L, "kPostVs")
POST_COMMON = cpp_glsl(_L, "kPostCommon")
_POST_FS = {
    "Ao": cpp_glsl(_L, "kAoFs"),
    "AoModes": cpp_glsl(_L, "kAoModesFs"),
    "MxPyr": cpp_glsl(_L, "kMxaoCommon") + cpp_glsl(_L, "kMxaoPyrBody"),
    "MxAo": cpp_glsl(_L, "kMxaoCommon") + cpp_glsl(_L, "kMxaoBody"),
    "BlurSep": cpp_glsl(_L, "kAoBlurSepFs"),
    "RaysMask": cpp_glsl(_L, "kRaysMaskFs"),
    "RaysBlur": cpp_glsl(_L, "kRaysBlurFs"),
    "Comp": cpp_glsl(_L, "kCompFs"),
}
_pu = []
for _src in [POST_COMMON] + list(_POST_FS.values()):
    _pu += uniforms_of(_src)
_seen = set()
_pu = [u for u in _pu if not (u[1] in _seen or _seen.add(u[1]))]
_PBLOCK = (ubo_block("Post", _pu, 0, 0), [u[1] for u in _pu])
_PSAMP = {"uDepth": (0, 1), "uColor": (0, 2), "uAo": (0, 3), "uRays": (0, 4), "uMask": (0, 5), "uPyr": (0, 6)}
_PLOC = {"vUv": 0, "AO": 0, "Pyr": 0, "Mask": 0, "Rays": 0, "Out": 0}
SHADERS.append(("kLitPostVs", "vert", vk_form(POST_VS, [], {}, _PLOC)))
for _n, _fs in _POST_FS.items():
    SHADERS.append((f"kLitPost{_n}Fs", "frag", vk_form("#version 460 core\n" + POST_COMMON + _fs, [_PBLOCK], _PSAMP, _PLOC)))

_POST_CS_HEAD = (
    "#version 460\n"
    + _PBLOCK[0]
    + "layout(set = 0, binding = 1) uniform sampler2D uDepth;\n"
    + "layout(set = 0, binding = 2) uniform sampler2D uColor;\n"
    + "layout(set = 0, binding = 3) uniform sampler2D uAo;\n"
    + "layout(set = 0, binding = 4) uniform sampler2D uRays;\n"
    + "float view_w(float d) {\n"
    + "    float Z = (1.0 - d) / uZ.x;\n"
    + "    float dz = Z - uZ.y;\n"
    + "    return dz > 1.0 ? uZ.z / dz : 1e4;\n"
    + "}\n"
    + "float rtz_f16(float x) {\n"
    + "    float cx = clamp(x, 0.0, 1.0);\n"
    + "    return cx < 6.103515625e-5 ? 0.0 : uintBitsToFloat(floatBitsToUint(cx) & 0xffffe000u);\n"
    + "}\n"
)

_POST_BLUR_H_CS = _POST_CS_HEAD + """layout(local_size_x = 32, local_size_y = 4, local_size_z = 1) in;
layout(set = 0, binding = 5, r8) uniform writeonly image2D uAoOut;
shared float shD[4][40];
shared float shW[4][40];
shared float shA[4][40];
void main() {
    ivec2 sz = imageSize(uAoOut);
    ivec2 aoSz = textureSize(uAo, 0);
    vec2 invSz = 1.0 / vec2(sz);
    int baseX = int(gl_WorkGroupID.x) * 32;
    uint lx = gl_LocalInvocationID.x, ly = gl_LocalInvocationID.y;
    int px = int(gl_GlobalInvocationID.x);
    int py = int(gl_GlobalInvocationID.y);
    float v = (float(py) + 0.5) * invSz.y;
    bool use_lds = (aoSz.x == sz.x && aoSz.y == sz.y);
    if (use_lds) {
        int sx0 = baseX - 4 + int(lx);
        vec2 uv0 = vec2((float(sx0) + 0.5) * invSz.x, v);
        float d0s = textureLod(uDepth, uv0, 0.0).r;
        shD[ly][lx] = d0s;
        shW[ly][lx] = view_w(d0s);
        shA[ly][lx] = textureLod(uAo, uv0, 0.0).r;
        if (lx < 8u) {
            int sx1 = baseX - 4 + 32 + int(lx);
            vec2 uv1 = vec2((float(sx1) + 0.5) * invSz.x, v);
            float d1s = textureLod(uDepth, uv1, 0.0).r;
            shD[ly][32u + lx] = d1s;
            shW[ly][32u + lx] = view_w(d1s);
            shA[ly][32u + lx] = textureLod(uAo, uv1, 0.0).r;
        }
        barrier();
    }
    if (px >= sz.x || py >= sz.y) return;
    if (use_lds) {
        uint c = lx + 4u;
        float d0 = shD[ly][c];
        if (d0 >= 1.0) {
            imageStore(uAoOut, ivec2(px, py), vec4(1.0, 0.0, 0.0, 1.0));
            return;
        }
        float w0 = shW[ly][c];
        const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
        float sum = shA[ly][c] * gw[0], w = gw[0];
        for (int i = 1; i <= 4; ++i) {
            float k1 = gw[i] * exp(-abs(shW[ly][int(c) + i] - w0) / w0 * 40.0);
            float k2 = gw[i] * exp(-abs(shW[ly][int(c) - i] - w0) / w0 * 40.0);
            sum += shA[ly][int(c) + i] * k1 + shA[ly][int(c) - i] * k2;
            w += k1 + k2;
        }
        float ao = w > 1e-5 ? sum / w : 1.0;
        imageStore(uAoOut, ivec2(px, py), vec4(rtz_f16(ao), 0.0, 0.0, 1.0));
        return;
    }
    vec2 vUv = vec2((float(px) + 0.5) * invSz.x, v);
    float d0 = textureLod(uDepth, vUv, 0.0).r;
    if (d0 >= 1.0) {
        imageStore(uAoOut, ivec2(px, py), vec4(1.0, 0.0, 0.0, 1.0));
        return;
    }
    float w0 = view_w(d0);
    const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    float sum = textureLod(uAo, vUv, 0.0).r * gw[0], w = gw[0];
    for (int i = 1; i <= 4; ++i) {
        vec2 off = uTexel * float(i);
        vec2 uv1 = vUv + off, uv2 = vUv - off;
        float k1 = gw[i] * exp(-abs(view_w(textureLod(uDepth, uv1, 0.0).r) - w0) / w0 * 40.0);
        float k2 = gw[i] * exp(-abs(view_w(textureLod(uDepth, uv2, 0.0).r) - w0) / w0 * 40.0);
        sum += textureLod(uAo, uv1, 0.0).r * k1 + textureLod(uAo, uv2, 0.0).r * k2;
        w += k1 + k2;
    }
    float ao = w > 1e-5 ? sum / w : 1.0;
    imageStore(uAoOut, ivec2(px, py), vec4(rtz_f16(ao), 0.0, 0.0, 1.0));
}
"""

_POST_COMP_BLUR_CS = _POST_CS_HEAD + """layout(local_size_x = 8, local_size_y = 32, local_size_z = 1) in;
layout(set = 0, binding = 5, rgba8) uniform image2D uOut;
shared float shD[8][40];
shared float shW[8][40];
shared float shA[8][40];
void main() {
    ivec2 sz = imageSize(uOut);
    vec2 invSz = 1.0 / vec2(sz);
    uint lx = gl_LocalInvocationID.x, ly = gl_LocalInvocationID.y;
    int px = int(gl_GlobalInvocationID.x);
    int py = int(gl_GlobalInvocationID.y);
    int baseY = int(gl_WorkGroupID.y) * 32;
    float u = (float(px) + 0.5) * invSz.x;
    int sy0 = baseY - 4 + int(ly);
    vec2 uv0 = vec2(u, (float(sy0) + 0.5) * invSz.y);
    float d0s = textureLod(uDepth, uv0, 0.0).r;
    shD[lx][ly] = d0s;
    shW[lx][ly] = view_w(d0s);
    shA[lx][ly] = textureLod(uAo, uv0, 0.0).r;
    if (ly < 8u) {
        int sy1 = baseY - 4 + 32 + int(ly);
        vec2 uv1 = vec2(u, (float(sy1) + 0.5) * invSz.y);
        float d1s = textureLod(uDepth, uv1, 0.0).r;
        shD[lx][32u + ly] = d1s;
        shW[lx][32u + ly] = view_w(d1s);
        shA[lx][32u + ly] = textureLod(uAo, uv1, 0.0).r;
    }
    barrier();
    if (px >= sz.x || py >= sz.y) return;
    uint cy = ly + 4u;
    float d0 = shD[lx][cy];
    float ao = 1.0;
    if (d0 < 1.0) {
        float w0 = shW[lx][cy];
        const float gw[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
        float sum = shA[lx][cy] * gw[0], w = gw[0];
        for (int i = 1; i <= 4; ++i) {
            float k1 = gw[i] * exp(-abs(shW[lx][int(cy) + i] - w0) / w0 * 40.0);
            float k2 = gw[i] * exp(-abs(shW[lx][int(cy) - i] - w0) / w0 * 40.0);
            sum += shA[lx][int(cy) + i] * k1 + shA[lx][int(cy) - i] * k2;
            w += k1 + k2;
        }
        ao = w > 1e-5 ? sum / w : 1.0;
        ao = roundEven(rtz_f16(ao) * 255.0) / 255.0;
    }
    vec4 c = imageLoad(uOut, ivec2(px, py));
    vec3 o = c.rgb * max(mix(1.0, ao, uMode.y), 0.0);
    if (uMode.z > 0.0) {
        vec2 vUv = (vec2(px, py) + 0.5) / vec2(sz);
        vec3 r = min(textureLod(uRays, vUv, 0.0).rgb * uMode.w, vec3(uRaysMax));
        o = 1.0 - (1.0 - o) * (1.0 - r);
    }
    o = vec3(rtz_f16(o.r), rtz_f16(o.g), rtz_f16(o.b));
    imageStore(uOut, ivec2(px, py), vec4(o, c.a));
}
"""

_POST_COMP_CS = _POST_CS_HEAD + """layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;
layout(set = 0, binding = 5, rgba8) uniform image2D uOut;
void main() {
    ivec2 sz = imageSize(uOut);
    int px = int(gl_GlobalInvocationID.x);
    int py = int(gl_GlobalInvocationID.y);
    if (px >= sz.x || py >= sz.y) return;
    vec2 vUv = (vec2(px, py) + 0.5) / vec2(sz);
    vec4 c = imageLoad(uOut, ivec2(px, py));
    vec3 o = c.rgb;
    if (uMode.x > 1.5) {
        o *= max(mix(1.0, textureLod(uAo, vUv, 0.0).r, uMode.y), 0.0);
    } else if (uMode.x > 0.0) {
        float d0 = view_w(textureLod(uDepth, vUv, 0.0).r);
        vec2 ao_px = 1.0 / vec2(textureSize(uAo, 0));
        float s = 0.0, ws = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                vec2 uv = vUv + vec2(float(x), float(y)) * ao_px;
                float dw = view_w(textureLod(uDepth, uv, 0.0).r);
                float wt = 1.0 / (1.0 + abs(dw - d0) * 4.0);
                s += textureLod(uAo, uv, 0.0).r * wt;
                ws += wt;
            }
        float ao = s / max(ws, 1e-4);
        o *= max(mix(1.0, ao, uMode.y), 0.0);
    }
    if (uMode.z > 0.0) {
        vec3 r = min(textureLod(uRays, vUv, 0.0).rgb * uMode.w, vec3(uRaysMax));
        o = 1.0 - (1.0 - o) * (1.0 - r);
    }
    o = vec3(rtz_f16(o.r), rtz_f16(o.g), rtz_f16(o.b));
    imageStore(uOut, ivec2(px, py), vec4(o, c.a));
}
"""

_POST_CMP_CS = """#version 460
layout(local_size_x = 16, local_size_y = 16, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba8) uniform readonly image2D uImgA;
layout(set = 0, binding = 1, rgba8) uniform readonly image2D uImgB;
layout(std430, set = 0, binding = 2) buffer CmpOut { uint cnt[4]; };
void main() {
    ivec2 sz = imageSize(uImgA);
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    if (px.x >= sz.x || px.y >= sz.y) return;
    uvec4 a = uvec4(round(clamp(imageLoad(uImgA, px), 0.0, 1.0) * 255.0));
    uvec4 b = uvec4(round(clamp(imageLoad(uImgB, px), 0.0, 1.0) * 255.0));
    uvec4 d = uvec4(abs(ivec4(a) - ivec4(b)));
    uint mx = max(max(d.r, d.g), max(d.b, d.a));
    atomicAdd(cnt[0], 1u);
    if (mx > 0u) atomicAdd(cnt[1], 1u);
    if (mx > 1u) atomicAdd(cnt[2], 1u);
    atomicMax(cnt[3], mx);
}
"""

SHADERS.append(("kLitPostBlurHCs", "comp", _POST_BLUR_H_CS))
SHADERS.append(("kLitPostCompBlurCs", "comp", _POST_COMP_BLUR_CS))
SHADERS.append(("kLitPostCompCs", "comp", _POST_COMP_CS))
SHADERS.append(("kLitPostCmpCs", "comp", _POST_CMP_CS))

# ---- the ambient particles (mrp_particles.cpp gl_init: "#version" + kCommon + kVs / kFs) ---------------------------------------------
_P = "src/render/mrp_particles.cpp"
PART_COMMON = cpp_glsl(_P, "kCommon")
PART_VS = cpp_glsl(_P, "kVs")
PART_FS = cpp_glsl(_P, "kFs")
_au = uniforms_of(PART_COMMON)
_ABLOCK = (ubo_block("Part", _au, 0, 0), [u[1] for u in _au])
_ALOC = {"vQ": 0, "vA": 1, "vW": 2, "vC": 3, "FragColor": 0}
SHADERS.append(("kPartVs", "vert", vk_form("#version 460 core\n" + PART_COMMON + PART_VS, [_ABLOCK], {"uDepth": (0, 1)}, _ALOC)))
SHADERS.append(("kPartFs", "frag", vk_form("#version 460 core\n" + PART_COMMON + PART_FS, [_ABLOCK], {"uDepth": (0, 1)}, _ALOC)))

# ---- Anti-Aliasing (mrp_fxaa.cpp gl_init: "#version" + kHead + the engine's kFxaaBody + kMain) ----------------------------------------
_F = "src/render/mrp_fxaa.cpp"
_FPUSH = ("layout(push_constant) uniform Push {\n    vec4 uBox;\n    vec2 uTexel;\n};\n", ["uBox", "uTexel"])
SHADERS.append(("kFxaaVs", "vert", vk_form(cpp_glsl(_F, "kVs"), [], {}, {"vUv": 0})))
SHADERS.append(("kFxaaFs", "frag", vk_form("#version 460 core\n" + cpp_glsl(_F, "kHead") + _LOOK["kFxaaBody"] + cpp_glsl(_F, "kMain"), [], {"uColor": (0, 0)},
                                           {"vUv": 0, "FragColor": 0}, push=_FPUSH)))

_receiver = native_receiver()
for _name, _variant in (("", ""), ("Opaque", "#define ORIGINAL 1\n"), ("Cutout", "#define CUTOUT 1\n"), ("Fringe", "#define FRINGE 1\n")):
    SHADERS.append((f"kNative{_name}Fs", "frag", _receiver.replace("#version 460\n", "#version 460\n" + _variant)))
