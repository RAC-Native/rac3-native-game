// A subset of the PS2's Graphics Synthesizer for the game's own 2D packets (the HUD, text, the
// texture uploads into the GS memory): the VIF1 DMA chain the game builds in EE memory is walked,
// its DIRECT data (GIF packets, path 2) runs on the GS registers, IMAGE transfers fill the 4 MB
// local memory (with its swizzled page / block / column layouts), and drawing kicks are kept as
// primitives (with the drawing state of their kick) for the host to draw. VU1 programs and their
// data (the 3D, drawn by the host from the game's structures) are skipped.
#ifndef RAC3_RUNTIME_GS_GS_EMU_H
#define RAC3_RUNTIME_GS_GS_EMU_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rac3::gs {

// orig: (none)
// (host) the hash of a texture's key (TEX0 without CLD, TEXA) for the caches of decoded / uploaded textures
struct TexKeyHash {
    size_t operator()(const std::pair<uint64_t, uint64_t>& k) const {
        uint64_t x = k.first * 0x9e3779b97f4a7c15ull ^ (k.second + 0x632be59bd9b4e019ull);
        x ^= x >> 29;
        return static_cast<size_t>(x * 0xbf58476d1ce4e5b9ull);
    }
};

struct Vertex {
    float x = 0, y = 0;   // pixels, XYOFFSET removed
    uint32_t z = 0;
    uint8_t r = 0, g = 0, b = 0, a = 0;
    float q = 1.0f, s = 0, t = 0;  // ST / Q
    float u = 0, v = 0;            // UV, texels
    uint8_t fog = 0;
};

// orig: (none) (M36) a primitive's vertices: up to kIn held in the primitive itself, more on the heap. A kicked primitive has 1 to 3
// (a sprite or a line 2, a triangle 3): a vector of its own was a heap block per primitive (some 25,000 a frame on the levels of
// the core's VU1 set 0x116078, made on the DMA sink's thread and freed on another). The vector's interface as the code uses it.
class VertList {
public:
    static constexpr uint32_t kIn = 3;
    using value_type = Vertex;
    using iterator = Vertex*;
    using const_iterator = const Vertex*;
    VertList() = default;
    VertList(const VertList& o) { assign(o.begin(), o.end()); }
    VertList(VertList&& o) noexcept { take(o); }
    VertList& operator=(const VertList& o) {
        if (this != &o) assign(o.begin(), o.end());
        return *this;
    }
    VertList& operator=(VertList&& o) noexcept {
        if (this != &o) {
            heap_.reset();
            take(o);
        }
        return *this;
    }
    size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    Vertex* data() { return n_ > kIn ? heap_->data() : in_; }
    const Vertex* data() const { return n_ > kIn ? heap_->data() : in_; }
    Vertex* begin() { return data(); }
    Vertex* end() { return data() + n_; }
    const Vertex* begin() const { return data(); }
    const Vertex* end() const { return data() + n_; }
    Vertex& operator[](size_t i) { return data()[i]; }
    const Vertex& operator[](size_t i) const { return data()[i]; }
    Vertex& front() { return data()[0]; }
    const Vertex& front() const { return data()[0]; }
    Vertex& back() { return data()[n_ - 1]; }
    const Vertex& back() const { return data()[n_ - 1]; }
    void clear() {
        heap_.reset();
        n_ = 0;
    }
    template <class It>
    void assign(It first, It last) {
        const size_t n = static_cast<size_t>(std::distance(first, last));
        if (n > kIn) {
            if (!heap_) heap_.reset(new std::vector<Vertex>());
            heap_->assign(first, last);
        } else {
            heap_.reset();
            std::copy(first, last, in_);
        }
        n_ = static_cast<uint32_t>(n);
    }
    void push_back(const Vertex& x) {
        if (n_ < kIn) {
            in_[n_++] = x;
            return;
        }
        if (n_ == kIn) heap_.reset(new std::vector<Vertex>(in_, in_ + kIn));
        heap_->push_back(x);
        ++n_;
    }
    void resize(size_t n) {
        if (n > kIn) {
            if (n_ <= kIn) heap_.reset(new std::vector<Vertex>(in_, in_ + n_));
            heap_->resize(n);
        } else {
            if (n_ > kIn) std::copy(heap_->begin(), heap_->begin() + static_cast<long>(n), in_);
            else
                for (size_t i = n_; i < n; ++i) in_[i] = Vertex{};
            heap_.reset();
        }
        n_ = static_cast<uint32_t>(n);
    }

private:
    void take(VertList& o) {
        n_ = o.n_;
        if (o.n_ > kIn) heap_ = std::move(o.heap_);
        else std::copy(o.in_, o.in_ + o.n_, in_);
        o.n_ = 0;
        o.heap_.reset();
    }
    uint32_t n_ = 0;
    Vertex in_[kIn];
    // (n_ > kIn: all of them; M37: a pointer, 8 bytes in the primitive instead of a vector's 24 - more than kIn never comes from a kick)
    std::unique_ptr<std::vector<Vertex>> heap_;
};

// The drawing state a primitive was kicked with (raw GS register values, the context's).
struct DrawState {
    uint64_t prim = 0, tex0 = 0, tex1 = 0, clamp = 0, alpha = 0, test = 0, scissor = 0;
    uint64_t texa = 0, fba = 0, frame = 0, zbuf = 0, colclamp = 0, pabe = 0, fogcol = 0, dthe = 0;
    uint64_t miptbp1 = 0;  // MIPTBP1: the mip levels 1..3's bases / widths
    uint64_t xyoffset = 0;  // (host) XYOFFSET of the context: the kicked X / Y are the vertices' x / y x 16 + its x / y
};

// A texture as the local memory held it when a primitive sampled it (TEX0's size, CLUT and
// TEXA applied, RGBA with the raw alpha): the memory is rewritten during a frame (the same
// blocks reused by later uploads), so a texture is read at its draw, as the GS does.
struct TexImage {
    uint64_t id = 0;  // unique per decode
    int w = 0, h = 0;
    std::vector<uint32_t> px;
};

// (host) An MRP batch (a Primitive of type 9): the triangles a VU1 program's kicks would have made, drawn by the host's
// GPU vertex shader at the place in the primitives' order the kicks would have taken (Gs::add_host_batch). The GS
// replica gives it the drawing states it would have given those triangles (`groups`: the DrawState, the textures read
// at the kick); the drawing (gs_draw.h) sets each group's GS state as for the replica's own triangles and hands the
// segments, in order, to the drawer registered for `kind` (gs_draw.h set_batch_drawer). The rest is the MRP's.
struct HostBatch {
    struct Group {
        DrawState st;
        std::shared_ptr<const TexImage> tex;  // TEX0's (level 0)
        // mipmapped (as the replica: TEX1 MXL > 0, MMIN a mipmap filter, not FST): levels 1..mip_n, their TEX0 and pictures (all
        // the levels, as the replica's kicked primitives have them)
        int mip_n = 0;
        uint64_t mip_tex0[3] = {};
        std::shared_ptr<const TexImage> mip_tex[3];
        bool flat = false;  // PRIM IIP 0: the last vertex's colour over the triangle
    };
    // a draw: the group whose state it is drawn with and the drawer's own words (what to draw)
    struct Segment {
        uint32_t group = 0;
        uint32_t a = 0, b = 0, c = 0, d = 0;
    };
    uint32_t kind = 0;  // the drawer (gs_draw.h set_batch_drawer)
    std::vector<Group> groups;
    std::vector<Segment> segs;
    virtual ~HostBatch() = default;
};

// (host) The world renderer's place (a Primitive of type 10, src/render/mrp_world_renderer.h): a world pass's range of the chain
// met by vif1_stream with its pieces dry (Gs::set_stream_dry): the GS's registers as the range starts (the world's draws there are
// drawn by the host from these and the range's own writes) and the pass (`pass`, the range's mark).
struct WorldMark : HostBatch {
    uint64_t regs[0x80] = {};
    uint32_t pass = 0;
    // (a dry span with `dbuf`: the mobys') the pictures of the TEX0s its V4-32 UNPACKs carry (the texture prims' A+D) as the GS's
    // memory holds them there (texture_at_kick with the TEXA then): the moby renderer's textures the assets do not name
    std::vector<std::pair<uint64_t, std::shared_ptr<const struct TexImage>>> textures;
};

struct Primitive {
    // (M37) the members in the order the drawing's loop reads them (draw_list: the type and the flags, the state, the vertices, the
    // texture), the rarer ones last, packed: 408 bytes, 24 fewer than M36's (its VertList's 432); the frame's ~25,000 primitives on the
    // levels of the core's VU1 set 0x116078 are walked by the main thread from memory
    //
    // 0 point, 1 line, 2 line strip, 3 triangle, 4 strip, 5 fan, 6 sprite (assembled: 1 line, 3 triangle, 6 sprite);
    // (host) 7: IMAGE transfers into the frame (Gs::set_screen_area): `tex` the frame's picture after them
    // (fbw x 64 by the frame's height, CT32 as the memory holds it), two vertices at its corners;
    // (host) 8: the host's 3D drawn here (a skip range's host_3d in fx_id), no vertices;
    // (host) 9: an MRP batch (`batch`, HostBatch above), no vertices
    // (host) 10: the world renderer's place (`batch` a WorldMark: the GS's registers then; fx_id its mark), no vertices
    // (host) 11: the frame's sections noted (Gs::set_stream_hud), no vertices, nothing drawn
    int type = 0;
    bool vu = false;    // kicked by a VU1 program (XGKICK, path 1): the game's projected 3D
    bool moby = false;  // kicked specifically by the moby VU1 program
    bool wide = false;  // (host) from a substituted chain (Gs::add_chain_substitute): drawn past the frame's sides
    // (host) 1: from a substitute, 2: from the real range it stands for. The drawing takes the projected 3D from the
    // substitute and the 2D (the HUD, the text: the substitute's may use VRAM its texture uploads did not reach) from the real range.
    uint8_t sub = 0;
    // (host) kicked inside an effects range (Gs::set_chain_fx): the MRP draws it (mrp_fx.h); its value the range's kind
    // (the producer, whose projection takes the vertices back to the world), fx_id the range's id
    uint8_t fx = 0;
    // (host, testing: the MRP's dual check) 1: a batch whose kicks were made too, 2: one of those kicks' primitives
    // (gs_draw.h Viewport::twins: the picture drawn with the one or the other)
    uint8_t twin = 0;
    // (host, M8: src/render/hud_wide.h, Gs::set_stream_hud) the element it was drawn by: the HUD block's 1 left side (a HUD wider than
    // 4:3), 2 right side, 3 middle; 5 the frame's 3D section; 0 none; `hud_id` the element's note (testing: RAC3_HUD_LOG)
    uint8_t hud = 0;
    uint32_t fx_id = 0;
    DrawState st;
    VertList v;  // 2 (line, sprite) or 3 (triangle) (M36: held in the primitive)
    std::shared_ptr<const TexImage> tex;  // textured: its texture at the kick (mipmapped: level mip_lo)
    // mipmapped (TEX1 MXL > 0): the levels mip_lo + 1 .. mip_lo + mip_n its pixels may sample (the
    // GS picks the level per pixel from Q), their TEX0 (base / width / size of the level); a kicked primitive's: all of them
    // (mip_lo 0, mip_n MXL)
    int mip_lo = 0, mip_n = 0;
    uint64_t mip_tex0[3] = {};
    std::shared_ptr<const TexImage> mip_tex[3];
    std::shared_ptr<const HostBatch> batch;  // (type 9)
    uint32_t vu_start = 0;  // the micro address of the VU1 program that kicked it (testing: RAC3_GS_PRIMDBG)
    uint32_t hud_id = 0;
};

class Gs {
public:
    Gs();
    void reset_frame() { prims_.clear(); tag_left_ = 0; fx_mark_ = SIZE_MAX; moby_mark_ = SIZE_MAX; fx_external_ = false; scr_prim_ = -1; hud_marked_ = false; }
    // Host: the frame the game draws into (block `bp`, `bw` x 64 pixels wide, `h` rows, CT32; bw 0: none). The GS
    // replica draws no pixels into its memory (the host draws its primitives), so an IMAGE transfer into the frame - the game
    // putting a stored picture back as the frame, the Vendor's screens (0x2a0fc8) - is kept as a primitive of type 7 in the
    // primitives' order: the picture of the frame's memory once the transfers in a row are done (before the next primitive, or
    // at the chain's end). Kept until set again.
    void set_screen_area(uint32_t bp, uint32_t bw, uint32_t h) { scr_bp_ = bp; scr_bw_ = bw; scr_h_ = h; }
    // Host: a second such area, a render target's (the host wrote its picture into the memory there: gs_store.h): an IMAGE
    // transfer into it is a type-7 primitive too (its FRAME that page; gs_draw.h: the target's picture replaced by the
    // memory's), as the pause menu putting the stored frame back into level 1's draw buffer (0x47ac60). Kept until set again.
    void set_picture_area(uint32_t bp, uint32_t bw, uint32_t h) { pic_bp_ = bp; pic_bw_ = bw; pic_h_ = h; }
    // A GS register write (A+D / REGLIST / the PACKED forms' results).
    void write_reg(uint32_t reg, uint64_t value);
    // GIF packets (path 2 / 3) of `qwc` quadwords at `p` (EE memory, host pointer).
    void gif(const uint8_t* p, uint32_t qwc);
    // A VIF1 stream of `bytes` (its VIF codes and their data, the DMA's tags already taken off): DIRECT / DIRECTHL to the
    // GIF, the rest to the VU1 (runtime/kernel/ee_hw.h's DMA sink hands it a transfer's stream)
    // VIF1's data as it comes (a DMA transfer, a quadword stored into its FIFO): a stream, a command whose data has not
    // all come yet kept until it has (the VIF waits for it)
    void vif1_stream(const uint8_t* p, uint32_t bytes);
    // (host, the world renderer: src/render/mrp_world_scene.h) the next vif1_stream call's spans [first, end) of its bytes that
    // are a world pass's chain, drawn by the host: their VU1 side is not run (UNPACK, MPG and the program starts skipped; the VIF's
    // registers set; DIRECT / DIRECTHL to the GIF as always: the GS's registers, the uploads, the EE's own GIF primitives). A span
    // with a `mark` puts a type-10 primitive (WorldMark: the registers then, fx_id the mark) where its first code is met.
    // `dbuf`: its program starts still turn the VIF's double buffer (TOPS / TOP / ITOP, as a start does: the moby ranges, whose
    // later pieces the replica may run)
    // `gif` (M6: the sky's and the effects' ranges, drawn by the world renderer from its walk of the same bytes): not dry - its VU1 side
    // and its DIRECT packets taken as usual (the registers, the uploads, the programs run) - but its primitives (the DIRECT packets' and
    // the programs' kicks) are the host's: none made; the picture of each textured kick's TEX0 (texture_at_kick, level 0) recorded in its
    // mark's textures, a TEX0 again only when its picture changed
    struct DrySpan {
        uint32_t first = 0, end = 0;
        uint32_t mark = 0;
        bool dbuf = false;
        bool gif = false;
    };
    void set_stream_dry(std::vector<DrySpan> spans) { dry_spans_ = std::move(spans); }
    uint64_t dry_bytes() const { return dry_bytes_; }
    // (host, M8: a HUD wider than 4:3, src/render/hud_wide.h) the next vif1_stream call's spans [first, end) of its bytes that a HUD
    // element's draw appended to the frame's packet: the primitives of their DIRECT packets get the element's side (Primitive::hud,
    // `side` 1 left, 2 right, 3 the HUD's middle) and note (`id`); in the order of the bytes, not overlapping. Not dry: everything is
    // taken as usual. Cleared by that call.
    struct HudSpan {
        uint32_t first = 0, end = 0;
        uint32_t id = 0;
        uint8_t side = 0;
    };
    // The first such call of a frame with spans puts a type-11 primitive (no vertices) into the frame's primitives: the frame's
    // sections were noted (gs_draw.cpp: the frame-sized target's 2D is then the HUD block's primitives only).
    void set_stream_hud(std::vector<HudSpan> spans) {
        if (!spans.empty() && !hud_marked_) {
            Primitive pm;
            pm.type = 11;
            prims_.push_back(std::move(pm));
            hud_marked_ = true;
        }
        hud_spans_ = std::move(spans);
    }
    // (testing, the world renderer's report) the `gif` spans' kicks not made, and the times a TEX0 recorded in a mark came again with
    // another picture (the renderer takes a TEX0's last picture of the frame)
    uint64_t dry_gif_kicks() const { return dry_gif_kicks_; }
    uint64_t dry_tex_changed() const { return dry_tex_changed_; }
    // Testing (the frame hooks' check, src/mrp/frame_hooks.h): while vif1_stream runs a VIF code, its offset in the bytes that
    // call was given (-1: a code of the bytes kept from the call before, a command whose data had not all come)
    int64_t vif1_code_at() const { return vif1_at_; }
    // The VIF1 DMA chain (source chain mode, tags with VIF codes) from `tag` (EE address), up
    // to `end` (its last tag + 1) when the chain has no END.
    void vif1_chain(uint32_t tag, uint32_t end);
    // the same in two steps: the tags and data it reads captured (on the game's thread, after the skips are set), then the
    // chain run on the capture (any thread; the skips set before the capture apply)
    struct ChainCapture {
        uint32_t tag = 0, end = 0;
        std::unique_ptr<uint8_t[]> bytes;  // (grown without zeroing: copied over at once)
        size_t size = 0, cap = 0;
        std::vector<std::array<uint32_t, 3>> spans;  // (EE address, offset in bytes, length; 0xffffffff: a null pointer)
        std::vector<std::array<uint32_t, 3>> subs;  // the substitutes the capture was made with (add_chain_substitute): first, end, size
    };
    void capture_chain(uint32_t tag, uint32_t end, ChainCapture& c) const;
    void vif1_chain(const ChainCapture& c);
    // Host (the MRP skipping the GS / VU1 work of the mobys): the DMA tags of the next
    // vif1_chain at an address in one of the ranges [first, last] (tag addresses, inclusive) are walked but
    // their VIF codes and data are not processed (the skipped skinning leaves the codes the VU0 wrote
    // there unwritten). The range's `mscals` (the VU1 program starts the range's chain makes, in order) are
    // run when its first tag is met, so that the VU1's double buffer flips as it does with the data.
    // Cleared by the next vif1_chain.
    struct SkipRange {
        uint32_t first = 0, last = 0;
        std::vector<uint16_t> mscals;
        // (host) non-zero: the host draws this range's 3D itself (the MRP's moby drawn into a render target, the menus'
        // item models): at the range's first tag a type-8 primitive goes into the primitives' order, with the drawing state of
        // context 1 then (its FRAME the target) and fx_id = host_3d (the MRP: the moby's address)
        uint32_t host_3d = 0;
        // (host) a range of the moby pass's draw loop (the MRP's mobys): moby_mark() is the primitives' count when the first of
        // these is met, where the MRP's mobys go in the primitives' order
        bool moby = false;
    };
    void set_chain_skips(std::vector<SkipRange> ranges);
    // (host) the primitives' count when the chain met its first SkipRange::moby range (SIZE_MAX: none): what the GS replica
    // draws before it (the draw lists that run before the moby pass, 0x1f85b8) belongs under the MRP's mobys
    size_t moby_mark() const { return moby_mark_; }
    // Host (the widescreen's sides): the next chain's range [first, end) (its tags from the tag at `first` up to the
    // tag at `end`) is preceded by `chain`, the chain a shadow run of the same code wrote at `first` (mrp_lod.h): that chain is
    // walked first (its tags and data at [first, first + size) read from `chain`, the rest from EE memory, the skip ranges not
    // applied), its primitives marked sub 1 / `wide`; then the VU1, VIF, GIF and GS register state and the local memory it changed
    // are put back as they were before it and the real range is walked, its primitives marked sub 2 (the drawing picks: Primitive
    // ::sub). Several (kMaxSubs at most), one per range, the ranges disjoint; substitute k's effects ranges are FxRange::sub k + 1.
    // Cleared by the next chain.
    static constexpr int kMaxSubs = 4;
    void add_chain_substitute(uint32_t first, uint32_t end, std::vector<uint8_t> chain);
    uint64_t skipped_tags() const { return skipped_tags_; }
    // Host (the MRP's particles): the next chain's tags at addresses in [first, last] (inclusive; `sub`: the substitute's
    // tags, add_chain_substitute, else the real chain's) are processed as usual - VIF codes, the VU1 programs, the GS registers -,
    // their primitives marked `fx`. `external`: the MRP draws them, draw() leaves them. fx_mark(): the primitives' count when the
    // first range was met (SIZE_MAX: none), where the MRP's draw goes in the primitives' order. Cleared by the next chain.
    // `kind` (non-zero) and `id` are copied to the primitives (Primitive::fx / fx_id); the ranges may come in any order
    // and must not overlap.
    struct FxRange {
        uint32_t first = 0, last = 0;
        uint8_t sub = 0;  // 0: the real chain's tags, k: substitute k - 1's (in the order add_chain_substitute was called)
        uint8_t kind = 1;
        uint32_t id = 0;
    };
    void set_chain_fx(std::vector<FxRange> ranges, bool external);
    size_t fx_mark() const { return fx_mark_; }
    bool fx_external() const { return fx_external_; }

    const std::vector<Primitive>& primitives() const { return prims_; }
    // (host, the pipelined frame: src/host/gs_display.h) the frame's primitives handed over: swapped with `out`'s (empty, its
    // capacity reused), the replica's list left empty for reset_frame
    void take_primitives(std::vector<Primitive>& out) { prims_.swap(out); }
    // (host, the MRP) a batch (HostBatch, type 9) where the next kicked primitive would go, marked as a VU1 kick's of the
    // program started last (Primitive::vu, vu_start; moby / sub / fx as a kicked primitive's)
    void add_host_batch(std::shared_ptr<const HostBatch> b, bool twin = false);
    // (host, testing: the MRP's dual check) the primitives kicked from now on marked as a batch's twins (Primitive::twin 2)
    void set_twin_kicks(bool on) { twin_kicks_ = on; }
    // (host, the MRP) a group's drawing state as a primitive kicked now would have it, with the registers `regs` (the GS's
    // own with what the batch's packets write before the group's triangles; PRIM's the triangles' own, as kicked): the
    // DrawState, the textures read (and mip levels) as the kick reads them. False when the replica would not draw such
    // triangles as plain triangles (FST: UV from the UV register, which the batch does not carry).
    bool host_group(const uint64_t* regs, HostBatch::Group& g);
    // (host, the MRP) GIF packets taken for their register writes only (the state the kicks a batch stands for leave: PRIM,
    // the A+D, RGBAQ, ST, the vertex queue), no primitive made
    void gif_state_only(const uint8_t* p, uint32_t qwc) {
        no_prims_ = true;
        gif(p, qwc);
        no_prims_ = false;
    }
    const uint64_t* regs() const { return regs_; }
    // (host, testing: the MRP's check of the state gif_state_only leaves) the GIF and GS register state: the registers, the
    // vertex in progress and the vertex queue, the GIF tag in progress
    struct RegState {
        uint64_t regs[0x80] = {};
        Vertex cur;
        std::vector<Vertex> queue;
        uint32_t tag_left = 0, tag_flg = 0, tag_nreg = 0, tag_reg = 0;
        uint64_t tag_regs = 0;
    };
    RegState reg_state() const {
        RegState r;
        std::copy(regs_, regs_ + 0x80, r.regs);
        r.cur = cur_;
        r.queue = queue_;
        r.tag_left = tag_left_, r.tag_flg = tag_flg_, r.tag_nreg = tag_nreg_, r.tag_reg = tag_reg_, r.tag_regs = tag_regs_;
        return r;
    }
    void set_reg_state(const RegState& r) {
        std::copy(r.regs, r.regs + 0x80, regs_);
        cur_ = r.cur;
        queue_ = r.queue;
        tag_left_ = r.tag_left, tag_flg_ = r.tag_flg, tag_nreg_ = r.tag_nreg, tag_reg_ = r.tag_reg, tag_regs_ = r.tag_regs;
    }
    // A texel of the texture TEX0 `tex0` (CLUT applied, TEXA for 16/24 bit): RGBA, alpha raw (0x80 = 1).
    uint32_t texel(uint64_t tex0, uint64_t texa, int x, int y) const;
    uint8_t* vram() { return vram_.data(); }
    const uint8_t* vram() const { return vram_.data(); }
    uint64_t reg(uint32_t r) const { return regs_[r & 0x7f]; }
    uint64_t generation() const { return gen_; }  // bumped by every upload into the local memory
    uint64_t store_seq() const { return store_seq_; }  // bumped by every TRXDIR 1 (a local -> host transfer set up: gs_store.h)

    // Local memory addressing (bytes; PSMT4: half bytes) of pixel (x, y) in a buffer at block
    // `bp` of width `bw` (in 64 pixels).
    static uint32_t addr32(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr16(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, bool s);
    static uint32_t addr8(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);
    static uint32_t addr4(uint32_t bp, uint32_t bw, uint32_t x, uint32_t y);  // half bytes
    uint32_t read_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y) const;
    void write_pixel(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    void write_pixel_raw(uint32_t psm, uint32_t bp, uint32_t bw, uint32_t x, uint32_t y, uint32_t v);
    // (host) a w x h CT32 picture written at block bp (bw x 64 wide) at once: the memory's change noted once (a store
    // hook's frame: write_pixel's per-pixel bookkeeping cost ~150 ms for a 512 x 416 frame)
    void write_ct32_rect(uint32_t bp, uint32_t bw, uint32_t w, uint32_t h, const uint32_t* px);
    // The texture TEX0 / TEXA as the memory holds it now (kept while the memory it read holds the same bytes). Testing:
    // RAC3_TEX_VERIFY=1 checks every image it returns after a change of the memory against texel()'s, texel by texel, and
    // every fast IMAGE transfer (image_data_fast) against write_pixel's, pixel by pixel ("[gs verify]" on stderr).
    std::shared_ptr<const TexImage> texture_at_kick(uint64_t tex0, uint64_t texa);
    // (host, RAC3_FRAME_PROF) the texture work since the last take: texture_at_kick's calls and decodes, the texels decoded,
    // the pixels the IMAGE transfers wrote
    struct TexStats {
        uint64_t lookups = 0, decodes = 0, texels = 0, upload_px = 0;
        // (M37) the uploaded pixels that changed the memory, those of the uploads skipped (RAC3_PERF_UPLOAD_SKIP); the CT32 images
        // made again from a snapshot's changed blocks, those made in a kept image of theirs (RAC3_PERF_TEX_RECYCLE), the texels copied
        uint64_t upload_chg = 0, upload_skip = 0, remakes = 0, recycled = 0, copied = 0;
    };
    TexStats take_tex_stats() const {
        const TexStats s = tex_stats_;
        tex_stats_ = TexStats{};
        return s;
    }

private:
    bool tag_skipped(uint32_t addr, size_t* range) const;
    template <class Mem>
    void chain_walk(uint32_t tag, uint32_t end, Mem&& mem);
    void vertex_kick(const Vertex& v, bool draw);
    void packed(const uint8_t* q, uint32_t reg);
    void image_data(const uint8_t* p, uint32_t bytes);
    bool image_data_fast(const uint8_t* p, uint32_t bytes);
    void image_data_pixels(const uint8_t* p, uint32_t bytes);
    // the codes from `from` (a 4-byte position, p 16-byte aligned); returns where it stopped: n, or the start of a
    // command whose data goes past n
    uint32_t vif_stream(const uint8_t* p, uint32_t bytes, bool tag_codes, uint32_t from = 0);
    int64_t vif1_at_ = -1, vif1_base_ = 0;  // (vif1_code_at; the bytes before the call's own in the stream run)
    std::vector<DrySpan> dry_spans_;     // (set_stream_dry: the next vif1_stream call's)
    std::shared_ptr<WorldMark> dry_mark_;  // (the last mark of a `dbuf` / `gif` span: the TEX0s' pictures go to it)
    WorldMark* gif_dry_ = nullptr;         // (a `gif` span's DIRECT being taken: its kicks' pictures go to this mark, no primitive)
    uint64_t dry_gif_kicks_ = 0, dry_tex_changed_ = 0;
    void dry_picture(WorldMark& m, uint64_t tex0);
    bool in_gif_span() const;
    size_t dry_at_ = 0;
    uint64_t dry_bytes_ = 0;
    std::vector<uint8_t> vif1_pending_;  // (vif1_stream) the stream's bytes not used yet, from a quadword boundary
    uint32_t vif1_from_ = 0;             // where in them the next code is

    std::vector<uint8_t> vram_;
    uint64_t regs_[0x80] = {};
    Vertex cur_;          // RGBAQ / ST / UV / FOG accumulated
    std::vector<Vertex> queue_;
    // the host -> local transfer in progress
    bool xfer_ = false;
    uint32_t xx_ = 0, xy_ = 0;
    std::vector<uint8_t> xpend_;  // partial pixels between packets (24 / 4 bit)
    std::vector<Primitive> prims_;
    // the GIF tag in progress (its data left: quadwords, or REGLIST double words)
    uint32_t tag_left_ = 0, tag_flg_ = 0, tag_nreg_ = 1, tag_reg_ = 0;
    uint64_t tag_regs_ = 0;
    // VIF state
    uint32_t vif_cl_ = 1, vif_wl_ = 1;
    bool no_prims_ = false;   // (gif_state_only) the registers written, no primitive made
    bool twin_kicks_ = false;  // (set_twin_kicks)
    bool vu_kick_ = false;    // the GIF data being read comes from the VU1 (path 1)
    bool moby_kick_ = false;  // the GIF data comes from the moby VU1 program
    uint64_t gen_ = 0;
    uint64_t store_seq_ = 0;
    std::vector<SkipRange> skip_ranges_;  // sorted by first
    std::vector<bool> skip_started_;
    bool dry_ = false;                                        // the tag in hand is in a skipped range
    // the substitutes (add_chain_substitute); while walking one, addresses in it carry kSubFlag and its index (bits 26..28)
    struct Sub {
        uint32_t first = 0, end = 0;
        std::vector<uint8_t> chain;
        uint32_t replay_size = 0xffffffffu;  // (a capture's replay: the substitute's size it was made with)
    };
    std::vector<Sub> subs_;
    bool sub_wide_ = false, sub_drop_ = false;
    static constexpr uint32_t kSubFlag = 0x80000000u;
    static constexpr int kSubShift = 26;
    static uint32_t sub_flagged(uint32_t a, int k) { return a | kSubFlag | (static_cast<uint32_t>(k) << kSubShift); }
    size_t sub_prims0_ = 0;
    struct VUndo {
        uint32_t a, n, before;
    };
    std::vector<VUndo> vundo_;  // the local memory's bytes the substitute's walk changed, as they were
    bool vundo_on_ = false;
    uint64_t sub_dropped_ = 0;
    uint32_t sub_size_of(int k) const;
    const uint8_t* sub_mem(uint32_t a) const;
    uint64_t skipped_tags_ = 0;
    uint32_t scr_bp_ = 0, scr_bw_ = 0, scr_h_ = 0;  // set_screen_area
    uint32_t pic_bp_ = 0, pic_bw_ = 0, pic_h_ = 0;     // set_picture_area
    uint32_t area_bp_ = 0, area_bw_ = 0, area_h_ = 0;  // the area of the type-7 primitive in progress
    long scr_prim_ = -1;                            // the type-7 primitive whose picture is still to read
    std::shared_ptr<const TexImage> scr_snap_;
    uint64_t scr_seq_ = 0;
    uint32_t scr_snap_bp_ = ~0u, scr_snap_bw_ = 0, scr_snap_h_ = 0;
    void screen_transfer(uint32_t dbp);
    void screen_picture();
    std::vector<FxRange> fx_ranges_;  // (sorted by sub then first)
    bool fx_external_ = false;
    uint8_t fx_now_ = 0;
    uint32_t fx_id_ = 0;
    void hud_log(const Primitive& p);
    std::vector<HudSpan> hud_spans_;  // (set_stream_hud: the next vif1_stream call's)
    bool hud_marked_ = false;         // (this frame's type-11 marker made)
    size_t hud_at_ = 0;
    uint8_t hud_now_ = 0;             // (the DIRECT packet being taken: its HUD element's side and note)
    uint32_t hud_id_ = 0;
    size_t fx_mark_ = SIZE_MAX;
    size_t moby_mark_ = SIZE_MAX;
    const FxRange* fx_tag(uint32_t addr, uint8_t sub) const;
public:
    void set_moby_kick(bool mk) { moby_kick_ = mk; }
    bool moby_kick() const { return moby_kick_; }
private:
    // the textures read since the memory last changed (TEX0 without CLD, TEXA) -> image
    // (valid while the local memory it read, [rd_lo, rd_hi), has not changed since `seq`: an upload that
    // writes the bytes already there changes nothing, so a texture the game loads again each frame is
    // decoded once; and, when it has, while the blocks it read hold the bytes they held at the decode: `runs` /
    // `bytes`, the memory changed and changed back - the substitutes' uploads undone, another texture loaded over it and
    // this one again - leaves the same image)
    struct TexSnap {
        uint64_t gen = ~0ull;
        std::shared_ptr<const TexImage> img;
        uint64_t seq = 0;
        uint32_t rd_lo[2] = {0, 0}, rd_hi[2] = {0, 0};  // the texture's bytes, and its CLUT's
        std::vector<std::pair<uint32_t, uint32_t>> runs;  // (host) the 256-byte blocks read: (first, count) in address order
        std::vector<uint8_t> bytes;                       // their bytes at the decode
        // (M36) the log's number when `bytes` were last the memory's in every block (the decode, snap_changed): the changes logged
        // after it hold every block that can differ (snap_changed compares only those)
        uint64_t bseq = 0;
        // (M37, CT32: RAC3_PERF_TEX_RECYCLE) the snapshot's earlier images kept (the primitives that sampled them may still hold
        // them), each with the blocks changed since it was the snapshot's image (the blocks of every later remake, a block more than
        // once at most kSpareBlocks): one no primitive holds any more is made the next image in place, those blocks taken again
        struct Spare {
            std::shared_ptr<TexImage> img;
            std::vector<uint32_t> blocks;
        };
        std::vector<Spare> spares;
        std::shared_ptr<TexImage> own;  // (the image the snapshot made last, writable: `img`)
    };
    std::unordered_map<std::pair<uint64_t, uint64_t>, TexSnap, TexKeyHash> tex_snaps_;
    // the last kicked primitive's textures (vertex_kick: the next one with the same TEX0 / TEXA / mip bases, the memory not
    // changed since, takes them without the lookups)
    struct TexMemo {
        bool valid = false;
        uint64_t gen = 0, tex0 = 0, texa = 0, miptbp1 = 0;
        uint32_t mxl = 0;
        std::shared_ptr<const TexImage> tex;
        uint64_t mip_tex0[3] = {};
        std::shared_ptr<const TexImage> mip_tex[3];
    };
    TexMemo tex_memo_;
    mutable TexStats tex_stats_;  // (taken by the drawing, RAC3_FRAME_PROF)
    uint64_t tex_ids_ = 0;
    // the writes that changed the local memory's bytes: [lo, hi) per run of changes, numbered
    struct WrRange {
        uint64_t seq;
        uint32_t lo, hi;
    };
    std::vector<WrRange> wr_log_;
    // (M37) every change of the memory numbered (note_change), and per 8 KB of it the number of its last change: the IMAGE transfers'
    // skip (RAC3_PERF_UPLOAD_SKIP) asks whether anything changed the bytes a transfer wrote since it last ran
    uint64_t chg_ = 0;
    uint64_t page_chg_[4 * 1024 * 1024 / 8192] = {};
    // (M37) a piece of an IMAGE transfer as it last ran (its registers, where in the area it started, its bytes): when the same piece
    // comes again and nothing changed the memory it wrote since (`chg`, its pages [pg_lo, pg_hi]), the memory holds its bytes already
    struct UpKey {
        uint64_t bb = 0, pos = 0, rg = 0;
        uint32_t xx = 0, xy = 0, n = 0;
        bool operator==(const UpKey& o) const { return bb == o.bb && pos == o.pos && rg == o.rg && xx == o.xx && xy == o.xy && n == o.n; }
    };
    struct UpKeyHash {
        size_t operator()(const UpKey& k) const {
            uint64_t x = k.bb * 0x9e3779b97f4a7c15ull ^ k.pos * 0xbf58476d1ce4e5b9ull ^ k.rg * 0x94d049bb133111ebull;
            x ^= (static_cast<uint64_t>(k.xx) << 40) ^ (static_cast<uint64_t>(k.xy) << 20) ^ k.n;
            x ^= x >> 31;
            return static_cast<size_t>(x * 0xd6e8feb86659fd93ull);
        }
    };
    struct UpRun {
        std::unique_ptr<uint8_t[]> src;  // (n bytes)
        uint64_t chg = 0;
        uint32_t pg_lo = 0, pg_hi = 0;  // the 8 KB pages it may have written
        uint32_t xx = 0, xy = 0;        // the transfer's position after it
        uint64_t npx = 0;               // the pixels it took
    };
    std::unordered_map<UpKey, UpRun, UpKeyHash> up_runs_;
    size_t up_bytes_ = 0;
    bool upload_skipped(const uint8_t* p, uint32_t n, const UpKey& k);
    uint64_t wr_seq_ = 0;    // the last number given
    uint64_t wr_floor_ = 0;  // the log is complete after this number
    bool wr_open_ = false;   // the last entry still takes changes
    void note_change(uint32_t a, uint32_t n);
    bool snap_stale(const TexSnap& s) const;
    bool snap_same(const TexSnap& s) const;
    void snap_keep(TexSnap& s) const;
    uint32_t snap_changed(TexSnap& s) const;
    bool snap_diff(const TexSnap& s, bool logged, std::vector<std::pair<uint32_t, size_t>>& out) const;
    size_t redecode_ct32(uint64_t tex0, TexImage& img) const;
    std::shared_ptr<const TexImage> ct32_remake(uint64_t tex0, TexSnap& s);
    std::shared_ptr<const TexImage> texture_find(uint64_t tex0, uint64_t texa);
    void decode_texture(uint64_t tex0, uint64_t texa, TexImage& img) const;
    uint32_t clut_entry(uint64_t tex0, uint64_t texa, uint32_t raw) const;
    mutable bool rd_track_ = false;  // a texture decode notes the bytes it reads
    mutable uint32_t rd_lo_[2] = {0xffffffffu, 0xffffffffu}, rd_hi_[2] = {0, 0};
    mutable int rd_slot_ = 0;  // 0: the texture's pixels, 1: its CLUT
    mutable uint64_t rd_blocks_[4 * 1024 * 1024 / 256 / 64] = {};  // (host) the blocks a decode read, a bit each
    bool find_kept_ = false;  // (testing, RAC3_TEX_VERIFY) texture_find returned the image its memory has not changed since
};

// The one GS the game's packets and uploads (libgraph's image loads, the frame's chain) go to.
Gs& gs_global();
// gs_global().vif1_chain(capture) on a worker thread (the capture kept alive until chain_join); chain_join waits for it
// (before anything else uses gs_global(): the drawing, the next chain, libgraph's image transfers)
void chain_start_async(const Gs::ChainCapture& c);
void chain_join();
// (host) a wait chain_join runs first: the host's DMA sink, when it runs on a thread of its own (src/host/gs_display.cpp), done
// with what was sent (nullptr: none)
void set_join_hook(void (*hook)());
// Host: called by the game's GS -> EE transfers (libgraph's 0x1227d8) before they read the local memory at block `bp`
// (`bw` x 64 pixels wide, format `psm`): the host may put there what the GS would hold - the frame it drew, which the replica
// does not draw into its memory. nullptr: none.
using StoreImageHook = void (*)(uint32_t bp, uint32_t bw, uint32_t psm);
void set_store_image_hook(StoreImageHook hook);
StoreImageHook store_image_hook();

}  // namespace rac3::gs

#endif
