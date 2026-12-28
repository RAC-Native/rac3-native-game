// The MRP's GPU side, shared by its batch drawers (shrubs now; ties, tfrags and mobys next): what a VU1 program's draw
// start would have kicked, drawn by the GPU inside the GS replica's primitive order (gs_emu.h HostBatch, a Primitive of
// type 9; gs_draw.h BatchDrawer). A drawer keeps:
//   - templates: what does not change from one draw to the next (a model's vertices, its kick program read as the GS
//     would: the triangles' corners), interned by content and uploaded once into one storage buffer (`GpuWords`);
//   - records: what a draw start changes (an instance's rows, colours, fog), appended per frame into another
//     (`FrameWords`), uploaded once per frame when the first batch of the frame is drawn;
//   - a vertex shader that works each vertex out as the VU does (`kVuGlsl`: the arithmetic the ported programs run on the
//     game's thread, round toward zero with denormals flushed, operands and results clamped), its outputs the replica's
//     vertex shader's (gs_draw.h batch_program).
// Host code (`// orig: (none)`).
#ifndef RAC3_MRP_MRP_BATCH_H
#define RAC3_MRP_MRP_BATCH_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace rac3::mrp {

// GLSL (4.30, after the #version line): the VU's arithmetic as the ports do it on the game's thread (MXCSR round toward
// zero, flush to zero, denormals are zero: runtime/ee/ps2_fpu.h; the operations of runtime/vu/vu_native.h):
//   float vu_cop(uint)            an operand (vun::cop: denormals to signed zero, Inf / NaN to the signed largest)
//   uint  vu_res(float)           a result through the MAC flags (vun::macw's value)
//   float vu_mul(float, float)    a * b rounded toward zero (flushed), the FMA's exact error deciding the rounding
//   float vu_add(float, float)    a + b rounded toward zero (flushed), TwoSum's exact error deciding it
//   float vu_div(uint fs, uint ft)  DIV's Q (vun::vdiv): fs / ft toward zero, the largest on a zero divisor
//   uint  vu_ftoi4(uint)          FTOI4 (vun::ftoi with 16)
//   float vu_madd(uint acc, uint a, uint b)  macw(cop(acc) + cop(a) * cop(b)) as bits through vu_res: MADD / MADDA
extern const char* const kVuGlsl;

// Whether the batch drawers can draw: they are OpenGL's only (docs/vulkan.md). With Vulkan there is no GL context to build their
// shaders in, and nothing is missing: the world renderer draws, and with it off the VU1 programs' own path does. Said once in the log.
bool batch_drawers_available();

// A storage buffer of 32-bit words appended on the CPU, the new ones uploaded before a draw (grown as needed). Offsets
// are in words. append / release / size / data on the game's thread; buffer on the drawing's, which may be another one (the
// pipelined frame, src/host/gs_display.h): the two meet under a lock. Words released (a template dropped: no batch the drawing
// may still draw reads them) are reused by later appends, uploaded again before the next draw. release may come from any thread.
class GpuWords {
public:
    uint32_t append(const uint32_t* w, size_t n);
    void release(uint32_t at, size_t n);
    uint32_t size() const { return static_cast<uint32_t>(words_.size()); }
    uint64_t debug_hash(uint32_t upto);  // (testing, M28b) the first `upto` words' FNV-1a, under the lock
    const uint32_t* data() const { return words_.data(); }
    // the buffer, its words up to date (GL: called while drawing)
    unsigned buffer();
    // (M23) Vulkan: frame slot `slot`'s copy (one per frame in flight: a slot's is written once its frame is done), its words up to
    // date; the VkBuffer's handle (called while drawing)
    uint64_t vk_buffer(uint32_t slot);
    void vk_shutdown();  // after waiting for the device, before destroying it

private:
    std::mutex lock_;
    std::vector<uint32_t> words_;
    std::multimap<uint32_t, uint32_t> free_;            // (the words released: size -> offset)
    std::map<uint32_t, uint32_t> free_at_;              // (the same by offset -> size: neighbours joined, or they would break up for good)
    std::vector<std::pair<uint32_t, uint32_t>> dirty_;  // (reused, not uploaded yet: offset, size)
    unsigned buf_ = 0;
    size_t cap_ = 0, uploaded_ = 0;
    // (M23) the Vulkan copies (vk::GpuBuffer each, mrp_batch.cpp), their words uploaded and the reused ones not yet
    void* vk_buf_[2] = {nullptr, nullptr};
    size_t vk_uploaded_[2] = {0, 0};
    std::vector<std::pair<uint32_t, uint32_t>> vk_dirty_[2];
};

// A template's words in a GpuWords, given back with it. The template is held by the interning table and by every batch that draws it
// (std::shared_ptr): its words are reused only once neither does. The GpuWords must outlive every batch (never destroyed).
class OwnedWords {
public:
    OwnedWords() = default;
    OwnedWords(const OwnedWords&) {}  // (a template made from another: the words stay the other's, its own are put in)
    OwnedWords& operator=(const OwnedWords&) = delete;
    ~OwnedWords() {
        for (const auto& [at, n] : runs_) words_->release(at, n);
    }
    uint32_t append(GpuWords& to, const uint32_t* w, size_t n) {
        const uint32_t at = to.append(w, n);
        words_ = &to;
        runs_.emplace_back(at, n);
        return at;
    }

private:
    GpuWords* words_ = nullptr;
    std::vector<std::pair<uint32_t, size_t>> runs_;
};

// The clock a drawer's templates age by: the frames in which the VU1 ran a program (not frame_serial itself, which goes on while a frame
// is shown again: a pause ages nothing). tick at every start, on the VU1's thread; true: time for a sweep.
class TemplateClock {
public:
    explicit TemplateClock(uint64_t keep = 3600, uint64_t every = 600);
    bool tick();
    uint64_t now() const { return now_; }
    // the templates last used before this frame are dropped (kept for `keep` frames, looked for every `every`: a minute, the ties' ten
    // seconds; RAC3_MRP_TPL_KEEP, testing: every drawer's)
    uint64_t oldest() const;

private:
    uint64_t keep_, every_;
    uint64_t now_ = 0, seen_ = ~0ull, swept_ = 0;
};
// The entries of an interning table (hash -> the templates of that hash, each with `used`) not used since `oldest` dropped; how many
template <class Table>
size_t drop_unused(Table& table, uint64_t oldest) {
    size_t n = 0;
    for (auto it = table.begin(); it != table.end();) {
        n += std::erase_if(it->second, [oldest](const auto& t) { return t->used < oldest; });
        it = it->second.empty() ? table.erase(it) : std::next(it);
    }
    return n;
}

// The frames taken so far (gs_display.cpp: each frame's end, where the DMA sink runs): the clock the templates' use is told by.
uint64_t frame_serial();
void frame_end();

// A frame's records: words the batches of a frame append, uploaded at once when the first of them is drawn (the
// batches hold it; the next frame's go to a new one).
struct FrameWords {
    std::vector<uint32_t> words;
    std::atomic<bool> sealed{false};  // uploaded: no more words go into it (set by the drawing's thread)
};
// The frame's records the batches made now append to (a new one once the last was uploaded).
std::shared_ptr<FrameWords> frame_words();
// (the pipelined frame, src/host/gs_display.h) the frame handed to the drawing: the next batches' records go to a new one (the
// drawing's thread uploads and seals this one while the game's fills the next)
void frame_words_cut();
// `f` in the records' buffer (uploaded unless it is the one there), bound to the storage binding `binding`.
void bind_frame_words(const std::shared_ptr<FrameWords>& f, unsigned binding);

// The byte -> float table the replica's drawing makes its colours with (b / 255.0f, in the drawing's own rounding):
// set into the uniform array `loc` (256 floats) of the program in use. A vertex shader turns bytes into the very floats.
void set_byte_table(int loc);

}  // namespace rac3::mrp

#endif
