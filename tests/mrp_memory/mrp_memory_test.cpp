// tests/mrp_memory/mrp_memory_test.cpp: what the MRP lets go of, with no game and no game data. The template words given back and
// taken again (mrp/mrp_batch.h: GpuWords, OwnedWords, drop_unused, TemplateClock): what a holder reads is its own words, in memory, in
// the OpenGL buffer and in both Vulkan copies. The levels' assets (render/level_assets.h): how many stay, and never two of a level.
// Not in the CMake build; the Vulkan headers and glad come from a build directory:
//   tests/mrp_memory/run.sh <build directory>
#include <mrp/mrp_batch.h>
#include <render/level_assets.h>
#include <runtime/vk/vk_context.h>

#include <glad/glad.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
#include <unordered_map>
#include <vector>

// ---- the two drawings' buffers, in memory ----
namespace {
std::vector<uint8_t> g_gl;
void gen(GLsizei, GLuint* b) { *b = 1; }
void bind(GLenum, GLuint) {}
void data(GLenum, GLsizeiptr n, const void*, GLenum) { g_gl.assign(static_cast<size_t>(n), 0xee); }
void sub(GLenum, GLintptr at, GLsizeiptr n, const void* p) { std::memcpy(g_gl.data() + at, p, static_cast<size_t>(n)); }
}  // namespace
namespace rac::vk {
bool create_buffer(VkDeviceSize size, VkBufferUsageFlags, VkMemoryPropertyFlags, GpuBuffer& b, bool) {
    b.mapped = std::malloc(size);
    std::memset(b.mapped, 0xee, size);
    b.size = size;
    b.buffer = reinterpret_cast<VkBuffer>(b.mapped);
    return true;
}
void destroy_buffer(GpuBuffer& b) {
    std::free(b.mapped);
    b = GpuBuffer{};
}
bool is_active() { return true; }
}  // namespace rac::vk

using namespace rac3;

namespace {
int g_fails = 0;
void check(bool ok, const char* what) {
    std::printf("%s: %s\n", what, ok ? "ok" : "BAD");
    g_fails += ok ? 0 : 1;
}

struct Template {
    std::vector<uint32_t> want;
    uint32_t at = 0;
    uint64_t used = 0;
    mrp::OwnedWords words;
};
bool reads(const Template& t, const uint32_t* from) { return std::memcmp(from + t.at, t.want.data(), 4 * t.want.size()) == 0; }

// a drawer's life: 30,000 frames of draws among templates that come and go, a few frames in flight holding theirs
void words_and_templates() {
    auto& W = *new mrp::GpuWords;
    std::mt19937 rnd(1);
    std::unordered_map<uint64_t, std::vector<std::shared_ptr<Template>>> table;
    std::vector<std::vector<std::shared_ptr<const Template>>> flight;  // (the batches not done with)
    mrp::TemplateClock clock;
    bool mem = true, gl = true, vk = true;
    size_t made = 0, dropped = 0, most = 0, kept = 0;
    uint32_t size_mid = 0;
    for (uint32_t frame = 0; frame < 30000; ++frame) {
        mrp::frame_end();
        if (clock.tick()) dropped += mrp::drop_unused(table, clock.oldest());
        std::vector<std::shared_ptr<const Template>> drawn;
        for (int k = 0; k < 8; ++k) {
            const uint64_t key = frame / 40 * 3 + rnd() % 60;  // (a camera moving on)
            auto& bucket = table[key % 97];
            std::shared_ptr<Template> t;
            for (const auto& x : bucket)
                if (x->want[0] == key) t = x;
            if (t == nullptr) {
                t = std::make_shared<Template>();
                t->want.resize(3 + (key * 7919) % 400);
                for (uint32_t& w : t->want) w = rnd();
                t->want[0] = static_cast<uint32_t>(key);
                t->at = t->words.append(W, t->want.data(), t->want.size());
                bucket.push_back(t);
                ++made;
            }
            t->used = clock.now();
            drawn.push_back(t);
        }
        flight.push_back(std::move(drawn));
        if (flight.size() > 3) flight.erase(flight.begin());
        W.buffer();
        const auto* v = reinterpret_cast<const uint32_t*>(W.vk_buffer(frame));
        for (const auto& f : flight)
            for (const auto& t : f) {
                mem = mem && reads(*t, W.data());
                gl = gl && reads(*t, reinterpret_cast<const uint32_t*>(g_gl.data()));
                vk = vk && reads(*t, v);
            }
        kept = 0;
        for (const auto& [h, b] : table) kept += b.size();
        most = std::max(most, kept);
        if (frame == 15000) size_mid = W.size();
    }
    std::printf("%zu templates made, %zu dropped, at most %zu kept; %u words at the middle, %u at the end\n", made, dropped, most, size_mid, W.size());
    check(mem && gl && vk, "a held template's words are its own (memory, OpenGL, Vulkan)");
    check(made == dropped + kept && dropped > made / 2 && most < made / 2, "templates not drawn for a while dropped, the others kept");
    check(W.size() < size_mid + size_mid / 4, "the words' buffer stops growing");
    flight.clear(), table.clear();
    const uint32_t all = W.size();
    std::vector<uint32_t> big(all, 7);
    check(W.append(big.data(), big.size()) == 0 && W.size() == all, "everything given back is one run again");
    {  // (tie_mrp's with_dyn: a template made from another has words of its own only)
        Template a, *b;
        const uint32_t v[4] = {1, 2, 3, 4};
        a.at = a.words.append(W, v, 4);
        b = new Template(a);
        b->at = b->words.append(W, v, 4);
        const uint32_t at = b->at;
        delete b;
        check(W.append(v, 4) == at && at != a.at, "a copy gives back its own words, not those of the template it was made from");
    }
    // (a frame shown again without the VU1: no time passes)
    const uint64_t t0 = clock.now();
    for (int k = 0; k < 5000; ++k) mrp::frame_end();
    clock.tick();
    check(clock.now() == t0 + 1, "a pause ages no template");
}

std::atomic<int> g_alive{0};
struct Asset {
    explicit Asset(int l) : level(l) { ++g_alive; }
    ~Asset() { --g_alive; }
    int level;
};
void levels() {
    auto& A = *new LevelAssets<Asset>("asset");
    int loads = 0;
    auto load = [&](int l) -> std::shared_ptr<const Asset> {
        ++loads;
        return l == 9 ? nullptr : std::make_shared<Asset>(l);
    };
    auto a1 = A.get(1, load);
    A.get(2, load), A.get(1, load), A.get(2, load);
    check(loads == 2 && g_alive == 2, "the level left and the one gone to stay");
    check(A.get(9, load) == nullptr && A.get(9, load) == nullptr && loads == 3 && g_alive == 2, "a level without one is asked for once and pushes nothing out");
    A.get(3, load), A.get(4, load);
    check(g_alive == 3 && a1->level == 1 && A.ready(1) == a1 && A.ready(2) == nullptr, "an asset still held lives on, the others go");
    check(A.get(1, load) == a1 && loads == 5, "its level gets that very one again");
    a1.reset();
    A.get(5, load), A.get(6, load);
    check(g_alive == 2 && A.ready(1) == nullptr, "it goes with its last holder");
    check(A.get(1, load)->level == 1 && loads == 8, "a level come back to reads its asset again");
    // the threads together: the preload's, the scene's, the drawing's
    auto& B = *new LevelAssets<Asset>("asset (threads)");
    std::atomic<bool> bad{false};
    std::vector<std::thread> th;
    for (int k = 0; k < 4; ++k)
        th.emplace_back([&, k] {
            for (int i = 0; i < 3000; ++i) {
                const int l = i / 100 + (k == 0 && i % 100 > 50 ? 1 : 0);
                const auto a = B.get(l, [](int x) { return std::make_shared<Asset>(x); });
                if (a == nullptr || a->level != l) bad = true;
                const auto r = B.ready(l);
                if (r != nullptr && r != a) bad = true;
            }
        });
    for (auto& t : th) t.join();
    check(!bad, "four threads over 30 levels: always their level's, never two of one");
}
}  // namespace

int main() {
    glad_glGenBuffers = gen, glad_glBindBuffer = bind, glad_glBufferData = data, glad_glBufferSubData = sub;
    words_and_templates();
    levels();
    std::printf("%s\n", g_fails == 0 ? "all ok" : "FAILED");
    return g_fails == 0 ? 0 : 1;
}
