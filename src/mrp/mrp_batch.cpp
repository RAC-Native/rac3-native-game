// See mrp_batch.h.
#include <mrp/mrp_batch.h>

#include <runtime/vk/vk_context.h>

#include <glad/glad.h>
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2  // (GL 4.3; the loader here is 3.3's)
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac3::mrp {

// (every operation `precise`: no contraction into FMAs, no reassociation; no fma() for an error term: RADV computes it as a
// multiply and an add, the term then 0 and half the products a unit off)
const char* const kVuGlsl = R"(
// the window depth of a render target's vertex, 1 - z 2^-s toward zero (gs_draw.cpp mk: in double, then a float): `scale` the power of
// two 2^-s (the ZBUF's format: s 16, 24, 32). In integers, the same float for every z: no shaderFloat64, which Intel's integrated GPUs
// lack (and their OpenGL works out in software)
float vu_rt_depth(float scale, uint z) {
    int s = 127 - int((floatBitsToUint(scale) >> 23) & 0xffu);
    if (z == 0u) return 1.0;
    uint n = 0u - z;
    if (s < 32) {
        uint one = 1u << s;
        if (z >= one) return 0.0;
        n = one - z;
    }
    int m = findMSB(n) - 23;
    if (m > 0) n = (n >> m) << m;
    return float(n) * scale;
}
const uint VU_SIGN = 0x80000000u, VU_MAX = 0x7f7fffffu;
const float VU_FLT_MIN = 1.17549435e-38;
uint vu_cop_u(uint u) {
    uint e = u & 0x7f800000u;
    if (e == 0u) return u & VU_SIGN;
    if (e == 0x7f800000u) return (u & VU_SIGN) | VU_MAX;
    return u;
}
float vu_cop(uint u) { return uintBitsToFloat(vu_cop_u(u)); }
uint vu_res(float f) {
    uint v = floatBitsToUint(f);
    uint e = (v >> 23) & 0xffu;
    if (e == 0u) return v & VU_SIGN;
    if (e == 255u) return (v & VU_SIGN) | VU_MAX;
    return v;
}
// the flush to zero and the round toward zero's overflow (the largest float) of a result `r` of sign `sg`
float vu_fix(float r, uint sg) {
    if (isinf(r)) return uintBitsToFloat(sg | VU_MAX);
    if (abs(r) < VU_FLT_MIN) return uintBitsToFloat(sg);
    return r;
}
// one unit in the last place toward zero (r finite, not zero)
float vu_down(float r) { return uintBitsToFloat(floatBitsToUint(r) - 1u); }
// The product toward zero, from the mantissas' exact 48-bit product (an input's denormal: zero; an infinity or a NaN: the
// largest float, as an overflow). Not from the FMA's residual: GLSL's fma need not be fused, and on RADV (Mesa 26.2,
// the Radeon 890M) the tfrags' s t q z came out a unit off the VU1's; the integers are the same on every device.
float vu_mul(float a, float b) {
    uint ua = floatBitsToUint(a), ub = floatBitsToUint(b), sg = (ua ^ ub) & VU_SIGN;
    int ea = int((ua >> 23) & 0xffu), eb = int((ub >> 23) & 0xffu);
    if (ea == 0 || eb == 0) return uintBitsToFloat(sg);
    uint hi, lo;
    umulExtended((ua & 0x7fffffu) | 0x800000u, (ub & 0x7fffffu) | 0x800000u, hi, lo);
    int e = ea + eb - 127;
    uint m;
    if ((hi & 0x8000u) != 0u) {  // (the product in [2, 4): bit 47)
        m = (hi << 8) | (lo >> 24);
        ++e;
    } else {
        m = (hi << 9) | (lo >> 23);
    }
    if (e >= 255) return uintBitsToFloat(sg | VU_MAX);
    if (e <= 0) return uintBitsToFloat(sg);
    return uintBitsToFloat(sg | (uint(e) << 23) | (m & 0x7fffffu));
}
// q d <= n, exactly (normal positive floats, q within a few units of n / d)
bool vu_prod_le(float q, float d, float n) {
    uint uq = floatBitsToUint(q), ud = floatBitsToUint(d), un = floatBitsToUint(n);
    uint hi, lo;
    umulExtended((uq & 0x7fffffu) | 0x800000u, (ud & 0x7fffffu) | 0x800000u, hi, lo);
    int k = int(un >> 23) - int(uq >> 23) - int(ud >> 23) + 150;  // (n's mantissa x 2^k against the product: 22 .. 25)
    uint mn = (un & 0x7fffffu) | 0x800000u;
    uint nhi = mn >> (32 - k), nlo = mn << k;
    return hi < nhi || (hi == nhi && lo <= nlo);
}
float vu_add(float a, float b) {
    precise float s = a + b;
    if (isinf(s)) return vu_fix(s, floatBitsToUint(s) & VU_SIGN);
    if (s == 0.0) return s;
    precise float bb = s - a;
    precise float e = (a - (s - bb)) + (b - bb);
    if (e != 0.0 && ((e < 0.0) != (s < 0.0))) s = vu_down(s);
    return vu_fix(s, floatBitsToUint(s) & VU_SIGN);
}
float vu_div(uint fs_u, uint ft_u) {
    float ft = vu_cop(ft_u), fs = vu_cop(fs_u);
    if (ft == 0.0) return uintBitsToFloat(((ft_u ^ fs_u) & VU_SIGN) != 0u ? 0xff7fffffu : VU_MAX);
    if (fs == 0.0) return uintBitsToFloat((floatBitsToUint(fs) ^ floatBitsToUint(ft)) & VU_SIGN);
    uint sg = (floatBitsToUint(fs) ^ floatBitsToUint(ft)) & VU_SIGN;
    float n = abs(fs), d = abs(ft);
    // the quotient toward zero: the largest q with q d <= n, from the rounded one (a few units off at most), q d <= n
    // decided exactly (vu_prod_le)
    precise float q = n / d;
    if (isinf(q)) return uintBitsToFloat(sg | VU_MAX);
    if (q < VU_FLT_MIN) return uintBitsToFloat(sg);
    for (int i = 0; i < 4; ++i) {
        if (vu_prod_le(q, d, n)) break;
        q = vu_down(q);
    }
    for (int i = 0; i < 4; ++i) {
        precise float q1 = uintBitsToFloat(floatBitsToUint(q) + 1u);
        if (isinf(q1) || !vu_prod_le(q1, d, n)) break;
        q = q1;
    }
    return uintBitsToFloat(vu_cop_u(floatBitsToUint(vu_fix(q, 0u)) | sg));
}
uint vu_ftoi4(uint u) {
    precise float f = vu_mul(uintBitsToFloat(u), 16.0);
    uint r = floatBitsToUint(f);
    if ((r & 0x7f800000u) >= 0x4f000000u) return (r & VU_SIGN) != 0u ? 0x80000000u : 0x7fffffffu;
    return uint(int(f));
}
uint vu_madd(uint acc, uint a, uint b) { return vu_res(vu_add(vu_cop(acc), vu_mul(vu_cop(a), vu_cop(b)))); }
uint vu_mulr(uint a, uint b) { return vu_res(vu_mul(vu_cop(a), vu_cop(b))); }
)";

// orig: (none)
uint32_t GpuWords::append(const uint32_t* w, size_t n) {
    const std::lock_guard<std::mutex> hold(lock_);
    const auto it = n != 0 ? free_.lower_bound(static_cast<uint32_t>(n)) : free_.end();
    if (it != free_.end()) {  // (the smallest released run it fits in; the rest released again)
        const uint32_t at = it->second, len = it->first;
        free_.erase(it);
        free_at_.erase(at);
        std::copy(w, w + n, words_.begin() + at);
        if (len > n) {
            free_.emplace(len - static_cast<uint32_t>(n), at + static_cast<uint32_t>(n));
            free_at_.emplace(at + static_cast<uint32_t>(n), len - static_cast<uint32_t>(n));
        }
        if (at < uploaded_) dirty_.emplace_back(at, static_cast<uint32_t>(n));
        for (int k = 0; k < 2; ++k)  // (M23)
            if (at < vk_uploaded_[k]) vk_dirty_[k].emplace_back(at, static_cast<uint32_t>(n));
        return at;
    }
    const uint32_t at = static_cast<uint32_t>(words_.size());
    words_.insert(words_.end(), w, w + n);
    return at;
}

// orig: (none)
uint64_t GpuWords::debug_hash(uint32_t upto) {
    const std::lock_guard<std::mutex> hold(lock_);
    uint64_t h = 0xcbf29ce484222325ull;
    const auto* b = reinterpret_cast<const uint8_t*>(words_.data());
    for (size_t i = 0, n = std::min<size_t>(upto, words_.size()) * 4; i < n; ++i) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

// orig: (none)
void GpuWords::release(uint32_t at, size_t n) {
    if (n == 0) return;
    const std::lock_guard<std::mutex> hold(lock_);
    uint32_t len = static_cast<uint32_t>(n);
    const auto by_size = [this](uint32_t size, uint32_t off) {
        for (auto [i, e] = free_.equal_range(size); i != e; ++i)
            if (i->second == off) return void(free_.erase(i));
    };
    auto next = free_at_.lower_bound(at);
    if (next != free_at_.end() && next->first == at + len) {  // (the released run after it joined)
        len += next->second;
        by_size(next->second, next->first);
        next = free_at_.erase(next);
    }
    if (next != free_at_.begin()) {  // (the one before)
        const auto prev = std::prev(next);
        if (prev->first + prev->second == at) {
            at = prev->first;
            len += prev->second;
            by_size(prev->second, prev->first);
            free_at_.erase(prev);
        }
    }
    free_.emplace(len, at);
    free_at_.emplace(at, len);
}

// orig: (none)
unsigned GpuWords::buffer() {
    const std::lock_guard<std::mutex> hold(lock_);
    if (buf_ == 0) glGenBuffers(1, &buf_);
    if (uploaded_ == words_.size() && dirty_.empty()) return buf_;
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf_);
    if (words_.size() > cap_) {  // (grown: all of it again)
        cap_ = std::max<size_t>(words_.size() * 2, 1u << 16);
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(cap_ * 4), nullptr, GL_STATIC_DRAW);
        uploaded_ = 0;
        dirty_.clear();
    }
    for (const auto& [at, n] : dirty_)  // (released words reused)
        if (at < uploaded_)
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, static_cast<GLintptr>(at) * 4, static_cast<GLsizeiptr>(std::min<size_t>(n, uploaded_ - at) * 4), words_.data() + at);
    dirty_.clear();
    if (words_.size() > uploaded_)
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, static_cast<GLintptr>(uploaded_ * 4), static_cast<GLsizeiptr>((words_.size() - uploaded_) * 4), words_.data() + uploaded_);
    uploaded_ = words_.size();
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    return buf_;
}

// orig: (none) (M23) the Vulkan form of buffer(): a host-visible storage buffer per frame slot, written while that slot's frame is
// not on the GPU (vk_context: the slot's fence waited for at its frame's start)
uint64_t GpuWords::vk_buffer(uint32_t slot) {
    const std::lock_guard<std::mutex> hold(lock_);
    const uint32_t k = slot & 1u;
    if (vk_buf_[k] == nullptr) vk_buf_[k] = new vk::GpuBuffer();
    vk::GpuBuffer& b = *static_cast<vk::GpuBuffer*>(vk_buf_[k]);
    if (b.buffer == VK_NULL_HANDLE || words_.size() * 4 > b.size) {  // (grown: all of it again)
        const size_t cap = std::max<size_t>(words_.size() * 2, 1u << 16) * 4;
        vk::destroy_buffer(b);
        const VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (!vk::create_buffer(cap, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, hv | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, b, true) || b.mapped == nullptr)
            vk::create_buffer(cap, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, hv, b, true);
        vk_uploaded_[k] = 0;
        vk_dirty_[k].clear();
        if (b.mapped == nullptr) return 0;
    }
    uint32_t* dst = static_cast<uint32_t*>(b.mapped);
    for (const auto& [at, n] : vk_dirty_[k])
        if (at < vk_uploaded_[k]) std::memcpy(dst + at, words_.data() + at, std::min<size_t>(n, vk_uploaded_[k] - at) * 4);
    vk_dirty_[k].clear();
    if (words_.size() > vk_uploaded_[k]) std::memcpy(dst + vk_uploaded_[k], words_.data() + vk_uploaded_[k], (words_.size() - vk_uploaded_[k]) * 4);
    vk_uploaded_[k] = words_.size();
    return reinterpret_cast<uint64_t>(b.buffer);
}

// The CPU templates outlive the last frame. Their two GPU copies belong to this device.
void GpuWords::vk_shutdown() {
    const std::lock_guard<std::mutex> hold(lock_);
    for (unsigned k = 0; k < 2; ++k) {
        auto* b = static_cast<vk::GpuBuffer*>(vk_buf_[k]);
        if (!b) continue;
        vk::destroy_buffer_now(*b);
        delete b;
        vk_buf_[k] = nullptr;
        vk_uploaded_[k] = 0;
        vk_dirty_[k].clear();
    }
}

namespace {
std::shared_ptr<FrameWords> g_frame;
const FrameWords* g_on_gpu = nullptr;  // (the records the buffer holds: identity only)
std::weak_ptr<FrameWords> g_on_gpu_ref;
GLuint g_rec_buf = 0;
}  // namespace

// orig: (none)
std::shared_ptr<FrameWords> frame_words() {
    if (!g_frame || g_frame->sealed) g_frame = std::make_shared<FrameWords>();
    return g_frame;
}

// orig: (none)
void frame_words_cut() {
    g_frame.reset();
    frame_end();
}

namespace {
std::atomic<uint64_t> g_frame_serial{0};
}  // namespace
// orig: (none)
uint64_t frame_serial() { return g_frame_serial.load(std::memory_order_relaxed); }
// orig: (none)
TemplateClock::TemplateClock(uint64_t keep, uint64_t every) : keep_(keep) {
    const char* e = std::getenv("RAC3_MRP_TPL_KEEP");
    if (e != nullptr && std::atoll(e) > 0) keep_ = static_cast<uint64_t>(std::atoll(e));
    every_ = std::min(keep_, every);
}
// orig: (none)
bool TemplateClock::tick() {
    const uint64_t f = frame_serial();
    if (f == seen_) return false;
    seen_ = f;
    ++now_;
    if (now_ < swept_ + every_) return false;
    swept_ = now_;
    return true;
}
// orig: (none)
uint64_t TemplateClock::oldest() const { return now_ > keep_ ? now_ - keep_ : 0; }
// orig: (none)
void frame_end() { g_frame_serial.fetch_add(1, std::memory_order_relaxed); }

// orig: (none)
void bind_frame_words(const std::shared_ptr<FrameWords>& f, unsigned binding) {
    if (g_rec_buf == 0) glGenBuffers(1, &g_rec_buf);
    if (f.get() != g_on_gpu || g_on_gpu_ref.expired()) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, g_rec_buf);
        const size_t n = std::max<size_t>(f->words.size(), 4);
        glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(n * 4), nullptr, GL_STREAM_DRAW);
        if (!f->words.empty()) glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(f->words.size() * 4), f->words.data());
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        g_on_gpu = f.get();
        g_on_gpu_ref = f;
    }
    f->sealed = true;
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, binding, g_rec_buf);
}

// orig: (none)
bool batch_drawers_available() {
    if (!vk::is_active()) return true;
    static bool said = false;
    if (!said) std::fprintf(stderr, "[mrp] Vulkan: the batch drawers (OpenGL's only) are not used\n");
    said = true;
    return false;
}

// orig: (none)
void set_byte_table(int loc) {
    float t[256];
    for (int b = 0; b < 256; ++b) t[b] = static_cast<float>(static_cast<uint8_t>(b)) / 255.0f;  // (as gs_draw.cpp's mk: v.r / 255.0f)
    glUniform1fv(loc, 256, t);
}

}  // namespace rac3::mrp
