// The host's operating system on Linux (POSIX and glibc): see platform.h. Host code.
#include "platform.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <pthread.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif
#include <dirent.h>
#include <sched.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>

extern char** environ;

namespace rac3::platform {

// ---- The coroutine: ucontext ----
namespace {
constexpr std::size_t kGuard = 1u << 16;  // the guard page(s) below the stack

struct Coroutine {
    ucontext_t host{};
    ucontext_t game{};
    void* stack = nullptr;
    std::size_t bytes = 0;
};
Coroutine g_co;
}  // namespace

bool coroutine_create(std::size_t bytes) {
    if (g_co.stack != nullptr) return true;
    void* p = mmap(nullptr, bytes + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (p == MAP_FAILED) return false;
    mprotect(p, kGuard, PROT_NONE);
    g_co.stack = p;
    g_co.bytes = bytes;
    return true;
}

void coroutine_start(void (*entry)()) {
    getcontext(&g_co.game);  // (the host thread's FPU modes, the rounding of decisions 11, carried into the coroutine)
    g_co.game.uc_stack.ss_sp = static_cast<char*>(g_co.stack) + kGuard;
    g_co.game.uc_stack.ss_size = g_co.bytes;
    g_co.game.uc_link = &g_co.host;  // (entry returning resumes the host)
    makecontext(&g_co.game, entry, 0);
}

void coroutine_resume() { swapcontext(&g_co.host, &g_co.game); }

void coroutine_yield() { swapcontext(&g_co.game, &g_co.host); }

// ---- Files ----

std::FILE* open_file(const std::filesystem::path& path, const char* mode) { return std::fopen(path.c_str(), mode); }

std::int64_t read_at(std::FILE* f, std::uint64_t offset, void* dst, std::size_t n) {
    return static_cast<std::int64_t>(pread(fileno(f), dst, n, static_cast<off_t>(offset)));
}

void will_need(std::FILE* f, std::uint64_t offset, std::uint64_t bytes) {
    posix_fadvise(fileno(f), static_cast<off_t>(offset), static_cast<off_t>(bytes), POSIX_FADV_WILLNEED);
}

bool map_file(const std::filesystem::path& path, const std::byte** data, std::size_t* size) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    void* p = ::mmap(nullptr, static_cast<std::size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) return false;
    *data = static_cast<const std::byte*>(p);
    *size = static_cast<std::size_t>(st.st_size);
    return true;
}

void unmap_file(const std::byte* data, std::size_t size) {
    if (data != nullptr) ::munmap(const_cast<std::byte*>(data), size);
}

// ---- The player's folders ----

std::filesystem::path config_dir() {
    if (const char* x = std::getenv("XDG_CONFIG_HOME"); x != nullptr && *x != 0) return std::filesystem::path(x) / "rac3-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::filesystem::path(h) / ".config" / "rac3-native";
    return {};
}

std::filesystem::path data_dir() {
    if (const char* x = std::getenv("XDG_DATA_HOME"); x != nullptr && *x != 0) return std::string(x) + "/rac3-native";
    if (const char* h = std::getenv("HOME"); h != nullptr && *h != 0) return std::string(h) + "/.local/share/rac3-native";
    return {};
}

std::filesystem::path executable_path() {
    std::error_code ec;
    std::filesystem::path p = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path() : p;
}

std::string system_language() {
    for (const char* v : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* s = std::getenv(v);
        if (s == nullptr || *s == 0) continue;
        std::string l;
        for (const char* c = s; *c >= 'a' && *c <= 'z' && l.size() < 3; ++c) l += *c;  // ("it_IT.UTF-8" -> "it")
        return l.size() == 2 ? l : std::string();
    }
    return {};
}

// ---- Processes and the environment ----

int run_quiet(const std::vector<std::string>& args) {
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int err = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (err != 0) return -1;
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

void launch_updater(const std::vector<std::string>& args, const std::filesystem::path& cwd) {
    if (args.empty()) return;
    if (!cwd.empty()) {
        if (::chdir(cwd.c_str()) != 0) return;
    }
    std::vector<char*> argv;
    for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    ::execvp(argv[0], argv.data());
}

std::string python_program() { return "python3"; }

std::vector<std::string> environment_names(const char* prefix) {
    std::vector<std::string> out;
    for (char** e = environ; e != nullptr && *e != nullptr; ++e) {
        const std::string kv = *e;
        if (kv.rfind(prefix, 0) != 0) continue;
        out.push_back(kv.substr(0, kv.find('=')));
    }
    return out;
}

void unset_environment(const char* name) { unsetenv(name); }

// ---- Threads, time ----

std::uint64_t thread_id() { return static_cast<std::uint64_t>(syscall(SYS_gettid)); }

void set_thread_name(const char* name) { pthread_setname_np(pthread_self(), name); }

double thread_cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

bool local_time(std::time_t t, std::tm* out) { return localtime_r(&t, out) != nullptr; }

// ---- The process's resources ----

namespace {
// the whole of a small /proc or /sys file (empty when it cannot be read)
std::string read_small(const char* path) {
    std::string s;
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return s;
    char buf[4096];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf);
        if (n <= 0) break;
        s.append(buf, static_cast<std::size_t>(n));
        if (s.size() > (1u << 20)) break;
    }
    close(fd);
    return s;
}
// the number after `key` ("\nVmRSS:" -> "VmRSS:   1234 kB")
std::uint64_t field_u64(const std::string& s, const char* key) {
    const std::size_t at = s.find(key);
    if (at == std::string::npos) return 0;
    return std::strtoull(s.c_str() + at + std::strlen(key), nullptr, 10);
}
// the rest of the line after `key`, its leading blanks skipped
std::string field_str(const std::string& s, const char* key) {
    std::string v;
    const std::size_t at = s.find(key);
    if (at == std::string::npos) return v;
    const char* p = s.c_str() + at + std::strlen(key);
    while (*p == ' ' || *p == '\t') ++p;
    while (*p != 0 && *p != '\n') v.push_back(*p++);
    return v;
}
}  // namespace

bool process_memory(ProcessMemory* out) {
    const std::string s = read_small("/proc/self/status");
    if (s.empty()) return false;
    out->resident = field_u64(s, "\nVmRSS:") * 1024;
    out->resident_peak = field_u64(s, "\nVmHWM:") * 1024;
    out->virtual_size = field_u64(s, "\nVmSize:") * 1024;
    return true;
}

double process_cpu_ms() {
    timespec ts{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

int cpu_count() {
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? static_cast<int>(n) : 1;
}

bool process_threads(std::vector<ThreadTime>* out) {
    out->clear();
    DIR* d = opendir("/proc/self/task");
    if (d == nullptr) return false;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        ThreadTime t;
        t.tid = std::strtoull(e->d_name, nullptr, 10);
        char path[320];
        std::snprintf(path, sizeof path, "/proc/self/task/%s/comm", e->d_name);
        t.name = read_small(path);
        while (!t.name.empty() && (t.name.back() == '\n' || t.name.back() == ' ')) t.name.pop_back();
        // (schedstat's first field: the time on a CPU in ns; stat's utime + stime are clock ticks only)
        std::snprintf(path, sizeof path, "/proc/self/task/%s/schedstat", e->d_name);
        const std::string ss = read_small(path);
        if (!ss.empty()) {
            t.cpu_ms = static_cast<double>(std::strtoull(ss.c_str(), nullptr, 10)) * 1e-6;
        } else {
            std::snprintf(path, sizeof path, "/proc/self/task/%s/stat", e->d_name);
            const std::string st = read_small(path);
            const std::size_t rp = st.rfind(')');
            if (rp != std::string::npos && rp + 2 < st.size()) {  // (the fields after the name: the state is 3, utime 14, stime 15)
                const char* p = st.c_str() + rp + 2;
                unsigned long long ut = 0, sti = 0;
                for (int field = 3; field <= 15 && *p != 0; ++field) {
                    if (field == 14) ut = std::strtoull(p, nullptr, 10);
                    if (field == 15) sti = std::strtoull(p, nullptr, 10);
                    while (*p != 0 && *p != ' ') ++p;
                    while (*p == ' ') ++p;
                }
                t.cpu_ms = static_cast<double>(ut + sti) * 1000.0 / static_cast<double>(sysconf(_SC_CLK_TCK));
            }
        }
        out->push_back(std::move(t));
    }
    closedir(d);
    return true;
}

bool gpu_client_info(GpuClientInfo* out) {
    *out = GpuClientInfo{};
    DIR* d = opendir("/proc/self/fdinfo");
    if (d == nullptr) return false;
    std::vector<unsigned long long> clients;  // (several descriptors may share one DRM client: counted once)
    std::string pdev;
    bool engine = false;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[320];
        std::snprintf(path, sizeof path, "/proc/self/fdinfo/%s", e->d_name);
        const std::string s = read_small(path);
        if (s.find("drm-driver:") == std::string::npos) continue;
        const std::size_t cid = s.find("drm-client-id:");
        const unsigned long long id = cid != std::string::npos ? std::strtoull(s.c_str() + cid + 14, nullptr, 10) : 0;
        if (std::find(clients.begin(), clients.end(), id) != clients.end()) continue;
        clients.push_back(id);
        out->ok = true;
        if (out->driver.empty()) out->driver = field_str(s, "drm-driver:");
        if (pdev.empty()) pdev = field_str(s, "drm-pdev:");
        // (newer kernels: drm-resident-<region>, older: drm-memory-<region>; the unit after the number)
        auto region = [&s](const char* a, const char* b) -> std::uint64_t {
            std::size_t at = s.find(a), len = std::strlen(a);
            if (at == std::string::npos) at = s.find(b), len = std::strlen(b);
            if (at == std::string::npos) return 0;
            char* end = nullptr;
            const std::uint64_t v = std::strtoull(s.c_str() + at + len, &end, 10);
            while (end != nullptr && (*end == ' ' || *end == '\t')) ++end;
            if (end != nullptr && std::strncmp(end, "KiB", 3) == 0) return v * 1024;
            if (end != nullptr && std::strncmp(end, "MiB", 3) == 0) return v * 1024 * 1024;
            return v;
        };
        out->vram += region("drm-resident-vram:", "drm-memory-vram:");
        out->gtt += region("drm-resident-gtt:", "drm-memory-gtt:");
        const std::size_t eg = s.find("drm-engine-gfx:");
        if (eg != std::string::npos) {
            out->engine_ms = (engine ? out->engine_ms : 0.0) + static_cast<double>(std::strtoull(s.c_str() + eg + 15, nullptr, 10)) * 1e-6;
            engine = true;
        }
    }
    closedir(d);
    if (!pdev.empty() && pdev.find('/') == std::string::npos) {  // the device's own totals (amdgpu's sysfs)
        const std::string base = "/sys/bus/pci/devices/" + pdev + "/";
        auto num = [&base](const char* f) { return static_cast<std::uint64_t>(std::strtoull(read_small((base + f).c_str()).c_str(), nullptr, 10)); };
        out->vram_total = num("mem_info_vram_total");
        out->vram_used = num("mem_info_vram_used");
        out->gtt_total = num("mem_info_gtt_total");
        out->gtt_used = num("mem_info_gtt_used");
    }
    return out->ok;
}

// ---- (M39) The host's threads on the CPU's cores ----

namespace {
// "0-3,12-15" -> 0 1 2 3 12 13 14 15
std::vector<int> parse_cpulist(const std::string& s) {
    std::vector<int> out;
    const char* p = s.c_str();
    while (*p != '\0') {
        char* e = nullptr;
        const long a = std::strtol(p, &e, 10);
        if (e == p) break;
        long b = a;
        p = e;
        if (*p == '-') {
            b = std::strtol(p + 1, &e, 10);
            p = e;
        }
        for (long c = a; c <= b && c < CPU_SETSIZE; ++c) out.push_back(static_cast<int>(c));
        while (*p == ',' || *p == '\n' || *p == ' ') ++p;
    }
    return out;
}
std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
std::string cpulist_text(const std::vector<int>& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size();) {
        std::size_t j = i;
        while (j + 1 < v.size() && v[j + 1] == v[j] + 1) ++j;
        if (!out.empty()) out += ',';
        out += std::to_string(v[i]);
        if (j > i) out += '-' + std::to_string(v[j]);
        i = j + 1;
    }
    return out;
}

// the process's CPUs as it started (read before main: no thread of the host placed yet)
cpu_set_t g_start_cpus;
bool g_start_ok = false;
struct StartCpus {
    StartCpus() {
        CPU_ZERO(&g_start_cpus);
        g_start_ok = sched_getaffinity(0, sizeof g_start_cpus, &g_start_cpus) == 0;
    }
} g_start_cpus_reader;

struct Topology {
    bool ok = false;
    std::string why;                                       // (not ok: why nothing is placed)
    std::vector<int> all, fast, fast1, dense, dense1;     // (the logical CPUs of each set, within the start's)
    unsigned fast_mhz = 0, dense_mhz = 0;
};
// the cores' kinds: the logical CPUs grouped by their last-level cache's sharing list and their top clock; the fast set the group
// with the highest clock (on a tie the one with the lowest CPU), the dense set every other; F1 / D1 a set's first logical CPU of
// each core (thread_siblings_list)
Topology read_topology() {
    Topology t;
    if (!g_start_ok) {
        t.why = "the process's CPUs unknown (sched_getaffinity)";
        return t;
    }
    struct Cpu {
        int id;
        std::string l3;
        unsigned khz;
        int first_sibling;
    };
    std::vector<Cpu> cpus;
    for (int c = 0; c < CPU_SETSIZE; ++c) {
        if (!CPU_ISSET(c, &g_start_cpus)) continue;
        const std::string base = "/sys/devices/system/cpu/cpu" + std::to_string(c) + "/";
        std::string l3;
        for (int k = 0; k < 8 && l3.empty(); ++k) {  // (the cache whose level is 3; else the highest level found)
            const std::string ib = base + "cache/index" + std::to_string(k) + "/";
            if (trimmed(read_small((ib + "level").c_str())) == "3") l3 = trimmed(read_small((ib + "shared_cpu_list").c_str()));
        }
        const unsigned khz = static_cast<unsigned>(std::strtoul(read_small((base + "cpufreq/cpuinfo_max_freq").c_str()).c_str(), nullptr, 10));
        const std::vector<int> sib = parse_cpulist(read_small((base + "topology/thread_siblings_list").c_str()));
        if (l3.empty() && khz == 0) {
            t.why = "the topology's files missing (cpu" + std::to_string(c) + ": no L3 sharing list, no top clock)";
            return t;
        }
        cpus.push_back(Cpu{c, l3, khz, sib.empty() ? c : *std::min_element(sib.begin(), sib.end())});
        t.all.push_back(c);
    }
    // the groups: same L3 list and same top clock
    std::map<std::pair<std::string, unsigned>, std::vector<int>> groups;
    for (const Cpu& c : cpus) groups[{c.l3, c.khz}].push_back(c.id);
    if (groups.size() < 2) {
        t.why = "the cores are of one kind (one L3, one top clock)";
        return t;
    }
    const std::pair<std::string, unsigned>* best = nullptr;
    int best_first = CPU_SETSIZE;
    for (const auto& g : groups) {
        const int first = g.second.front();
        if (best == nullptr || g.first.second > best->second || (g.first.second == best->second && first < best_first)) {
            best = &g.first;
            best_first = first;
        }
    }
    for (const Cpu& c : cpus) {
        const bool fast = c.l3 == best->first && c.khz == best->second;
        (fast ? t.fast : t.dense).push_back(c.id);
        // (one logical CPU a core: its first sibling, when that one is among the process's CPUs; else this one stands for it)
        const bool first = c.first_sibling == c.id || !CPU_ISSET(c.first_sibling, &g_start_cpus);
        if (first) (fast ? t.fast1 : t.dense1).push_back(c.id);
        if (fast) t.fast_mhz = c.khz / 1000;
        else t.dense_mhz = std::max(t.dense_mhz, c.khz / 1000);
    }
    if (t.fast1.size() < 2 || t.dense1.empty()) {
        t.why = "the fast set has fewer than two cores, or no other set";
        return t;
    }
    t.ok = true;
    return t;
}

constexpr int kKinds = 10;
const char* const kKindNames[kKinds] = {"main", "game", "sink", "skin", "scene", "helper", "jobs", "release", "iop", "other"};
// =1's map (docs/performance.md "M39", measured on the Ryzen AI 9 HX 470 under load: the threads that make a frame - the main
// (drawing) thread, the game's, the DMA sink, the skinning and scene workers, the double run's helpers - on the fast cores,
// together on one L3; the job pool, the frames' release and the sound's IOP thread on the dense ones; the rest anywhere)
constexpr const char* kDefaultMap = "main=F,game=F,sink=F,skin=F,helper=F,scene=F,jobs=D,release=D,iop=D,other=A";
// the default of RAC3_PERF_AFFINITY (docs/performance.md "M39": on; nothing is placed where the cores are of one kind)
constexpr int kDefaultMode = 1;

struct Placement {
    int mode = 0;
    Topology topo;
    std::string map;
    std::string sets[kKinds];  // (each kind's set's name: F F1 D D1 A)
    bool said[kKinds] = {};
    std::mutex m;
};
Placement& placement();
void report_start();

const std::vector<int>& set_cpus(const Topology& t, const std::string& name) {
    if (name == "F") return t.fast;
    if (name == "F1") return t.fast1;
    if (name == "D") return t.dense;
    if (name == "D1") return t.dense1;
    return t.all;
}

Placement& placement() {
    static Placement p;
    static std::once_flag once;
    std::call_once(once, [] {
        const char* e = std::getenv("RAC3_PERF_AFFINITY");
        const char* map = std::getenv("RAC3_PERF_AFFINITY_MAP");
        p.mode = e != nullptr && *e != '\0' ? std::atoi(e) : (map != nullptr ? 1 : kDefaultMode);
        p.map = map != nullptr ? map : kDefaultMap;
        for (std::string& s : p.sets) s = "A";
        for (std::size_t i = 0; i < p.map.size();) {  // (kind=set,kind=set...)
            std::size_t j = p.map.find(',', i);
            if (j == std::string::npos) j = p.map.size();
            const std::string kv = p.map.substr(i, j - i);
            const std::size_t eq = kv.find('=');
            if (eq != std::string::npos)
                for (int k = 0; k < kKinds; ++k)
                    if (kv.compare(0, eq, kKindNames[k]) == 0) p.sets[k] = kv.substr(eq + 1);
            i = j + 1;
        }
        p.topo = read_topology();
        if (p.mode == 0) std::fprintf(stderr, "[affinity] (M39) off (RAC3_PERF_AFFINITY=0): the threads where the system puts them\n");
        else if (!p.topo.ok) std::fprintf(stderr, "[affinity] (M39) nothing placed: %s\n", p.topo.why.c_str());
        else
            std::fprintf(stderr, "[affinity] (M39) fast cores %s (%zu cores, %u MHz), dense %s (%zu cores, %u MHz); map %s\n", cpulist_text(p.topo.fast).c_str(),
                         p.topo.fast1.size(), p.topo.fast_mhz, cpulist_text(p.topo.dense).c_str(), p.topo.dense1.size(), p.topo.dense_mhz, p.map.c_str());
        report_start();
    });
    return p;
}

// ---- (testing, RAC3_AFFINITY_REPORT=<seconds>) where the threads ran ----
struct ThreadPlace {
    std::string name;
    unsigned long long ticks_last = 0, ticks[3] = {}, running[3] = {};  // ([0] fast, [1] dense, [2] neither)
    int last_set = -1;
    unsigned long long moves = 0;
};
struct Reporter {
    std::thread th;
    std::atomic<bool> stop{false};
    std::map<long, ThreadPlace> threads;  // (by thread id; the sampler's own)
    bool on = false;
};
Reporter& reporter() {
    static Reporter r;
    return r;
}
void report_sample(Reporter& r, const Topology& t, bool count) {
    DIR* d = opendir("/proc/self/task");
    if (d == nullptr) return;
    while (dirent* de = readdir(d)) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        const long tid = std::strtol(de->d_name, nullptr, 10);
        const std::string st = read_small(("/proc/self/task/" + std::string(de->d_name) + "/stat").c_str());
        const std::size_t lp = st.find('('), rp = st.rfind(')');
        if (lp == std::string::npos || rp == std::string::npos || rp + 2 >= st.size()) continue;
        std::vector<std::string> f;  // (f[0] field 3, the state)
        for (std::size_t i = rp + 2; i < st.size();) {
            std::size_t j = st.find(' ', i);
            if (j == std::string::npos) j = st.size();
            f.push_back(st.substr(i, j - i));
            i = j + 1;
        }
        if (f.size() < 37) continue;
        const unsigned long long ticks = std::strtoull(f[11].c_str(), nullptr, 10) + std::strtoull(f[12].c_str(), nullptr, 10);
        const int cpu = std::atoi(f[36].c_str());
        const int set = std::find(t.fast.begin(), t.fast.end(), cpu) != t.fast.end() ? 0 : std::find(t.dense.begin(), t.dense.end(), cpu) != t.dense.end() ? 1 : 2;
        ThreadPlace& p = r.threads[tid];
        p.name = st.substr(lp + 1, rp - lp - 1);
        const bool ran = ticks != p.ticks_last || f[0] == "R";
        if (count) {
            if (ticks >= p.ticks_last && p.last_set >= 0) p.ticks[set] += ticks - p.ticks_last;
            if (f[0] == "R") ++p.running[set];
            if (ran && p.last_set >= 0 && p.last_set != set) ++p.moves;
        }
        p.ticks_last = ticks;
        if (ran || p.last_set < 0) p.last_set = set;
    }
    closedir(d);
}
void report_start() {
    const char* e = std::getenv("RAC3_AFFINITY_REPORT");
    if (e == nullptr) return;
    Reporter& r = reporter();
    r.on = true;
    const double after_s = std::atof(e);
    r.th = std::thread([&r, after_s] {
        pthread_setname_np(pthread_self(), "rac3-place");
        if (g_start_ok) pthread_setaffinity_np(pthread_self(), sizeof g_start_cpus, &g_start_cpus);
        Topology t = read_topology();
        if (t.fast.empty()) t.fast = t.all;  // (one kind of core: all counted as one set)
        const auto t0 = std::chrono::steady_clock::now();
        while (!r.stop.load()) {
            const bool count = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() >= after_s;
            report_sample(r, t, count);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
}
}  // namespace

void place_thread(ThreadKind kind) {
    Placement& p = placement();
    if (p.mode == 0 || !p.topo.ok) return;
    const int k = static_cast<int>(kind);
    if (k < 0 || k >= kKinds) return;
    const std::vector<int>& cpus = set_cpus(p.topo, p.sets[k]);
    cpu_set_t s;
    CPU_ZERO(&s);
    for (int c : cpus) CPU_SET(c, &s);
    const int rc = pthread_setaffinity_np(pthread_self(), sizeof s, &s);
    std::lock_guard<std::mutex> lk(p.m);
    if (!p.said[k]) {
        p.said[k] = true;
        if (rc != 0) std::fprintf(stderr, "[affinity] %s: not placed (error %d)\n", kKindNames[k], rc);
        else std::fprintf(stderr, "[affinity] %s: %s (cpus %s)\n", kKindNames[k], p.sets[k].c_str(), cpulist_text(cpus).c_str());
    }
}

void placement_report() {
    Reporter& r = reporter();
    if (!r.on) return;
    r.stop = true;
    if (r.th.joinable()) r.th.join();
    struct Row {
        std::string name;
        unsigned long long ticks[3] = {}, running[3] = {}, moves = 0, n = 0;
    };
    std::map<std::string, Row> by;
    for (const auto& kv : r.threads) {
        Row& w = by[kv.second.name];
        w.name = kv.second.name;
        for (int i = 0; i < 3; ++i) {
            w.ticks[i] += kv.second.ticks[i];
            w.running[i] += kv.second.running[i];
        }
        w.moves += kv.second.moves;
        ++w.n;
    }
    std::vector<Row> rows;
    for (auto& kv : by) rows.push_back(kv.second);
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.ticks[0] + a.ticks[1] + a.ticks[2] > b.ticks[0] + b.ticks[1] + b.ticks[2]; });
    const double hz = static_cast<double>(sysconf(_SC_CLK_TCK));
    for (const Row& w : rows) {
        const unsigned long long tt = w.ticks[0] + w.ticks[1] + w.ticks[2], rr = w.running[0] + w.running[1] + w.running[2];
        if (tt == 0 && rr == 0) continue;
        std::fprintf(stderr, "[affinity] where %-16s (%llu): CPU %.1f s, %.0f %% on the fast cores (running when sampled: %llu, %.0f %% fast), %llu moves between the sets\n",
                     w.name.c_str(), w.n, static_cast<double>(tt) / hz, tt != 0 ? 100.0 * static_cast<double>(w.ticks[0]) / static_cast<double>(tt) : 0.0, rr,
                     rr != 0 ? 100.0 * static_cast<double>(w.running[0]) / static_cast<double>(rr) : 0.0, w.moves);
    }
}

// ---- The process's host settings ----

void process_begin() {}

void process_end() {}

// ---- Debugging ----

void print_backtrace(int frames) {
#if defined(__GLIBC__)
    void* f[64];
    const int n = frames < 64 ? frames : 64;
    backtrace_symbols_fd(f, backtrace(f, n), 2);
#else
    (void)frames;
#endif
}

}  // namespace rac3::platform
