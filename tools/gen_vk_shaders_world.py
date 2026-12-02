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


def ubo_block(block, members, set_, binding):
    """A block's GLSL declaration (members by alignment, largest first: little padding) and its offsets in HEADER"""
    order = sorted(members, key=lambda m: -(16 if m[2] else _BASE[m[0]][1]))
    laid, size = std140(order)
    decl = f"layout(std140, set = {set_}, binding = {binding}) uniform {block}Ubo {{\n"
    for t, n, cnt, off in laid:
        decl += f"    {t} {n}{'[' + str(cnt) + ']' if cnt else ''};  // {off}\n"
        HEADER.append(f"inline constexpr uint32_t k{block}_{n} = {off};")
    decl += "};\n"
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

# (the replica's colour bytes, b / 255.0f as the drawing's mk rounds them: mrp_batch.cpp set_byte_table - a table, not a uniform)
_BYTES = "const float uByte[256] = float[256](" + ", ".join(f32_exact(Fraction(b, 255)) for b in range(256)) + ");\n"

_WPUSH = ["uPass", "uCheck"]
_wu = [u for u in uniforms_of(VS_HEAD) + uniforms_of(WORLD_FS) if u[1] not in _WPUSH and u[1] != "uByte"]
_seen = set()
_wu = [u for u in _wu if not (u[1] in _seen or _seen.add(u[1]))]
_WBLOCK = (ubo_block("World", _wu, 1, 0), [u[1] for u in _wu])
_WPUSH_DECL = ("layout(push_constant) uniform WorldPush { int uPass; int uCheck; };\n", _WPUSH)
_lu = uniforms_of(LIT_VS) + uniforms_of(LIT_FS)
_seen = set()
_lu = [u for u in _lu if not (u[1] in _seen or _seen.add(u[1]))]
_LBLOCK = (ubo_block("Lit", _lu, 2, 0), [u[1] for u in _lu])
_WSAMP = {"uArr": (1, 1), "uShMap": (2, 1), "uPtMap": (2, 2)}
_WLOC = {"vColor": 0, "vTex": 1, "vFog": 2, "vClamp": 3, "vShW": 4, "vShKind": 5}


def world_vs(kind, lit, cast=False, replay=False, world=False, merged=False, cmerged=False, orig=None):
    """(M34) cast: the casters' first pass, its vertices kept (MRP_CAST); replay: the passes after it (kVsReplay); world: the world's
    lit passes from them (kVsReplayW); (M41) merged: kVsReplayWM. (M42) orig: Original's (no lighting) - "store" the kind's own main
    keeping its vertices (sh_store) with every vertex then put outside the clip volume (nothing rasterised: the store pass), "world"
    kVsReplayW and "merged" kVsReplayWM without the lighting's parts. The C++'s raw strings are not edited for these: the lighting's
    gShWp (sh_store's world point; none without the lighting: 0) declared here, before the VU's GLSL"""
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
        extra = ("#define MRP_CAST 1\n" if cast or replay else "") + ("#define MRP_REPLAY 1\n" if replay else "")
        src = src[:nl] + f"#define MRP_LIT 1\n#define MRP_KIND {kind}\n" + extra + src[nl:]
    return vk_form(src, [_WBLOCK] + ([_LBLOCK] if lit else []), _WSAMP, _WLOC, _WPUSH_DECL, {"uByte": _BYTES})


def world_fs(early, lit):
    src = WORLD_FS
    if early:
        nl = src.index("\n") + 1
        src = src[:nl] + "layout(early_fragment_tests) in;\n" + src[nl:]
    if lit:
        nl = src.index("\n") + 1
        src = src[:nl] + "#define MRP_LIT 1\n" + src[nl:]
        at = src.index("void main() {")
        src = src[:at] + LIT_FS + src[at:]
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
]

# ---- the terrain's compute program (mrp_tfrag_gpu.cpp kCs) ------------------------------------------------------------------------
SHADERS.append(("kMrpwTfragCs", "comp", vk_form(cpp_glsl("src/render/mrp_tfrag_gpu.cpp", "kCs"), [], {}, {})))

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
