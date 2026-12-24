// The assets read for a level (the world's, mrp_world_scene.cpp; the mobys', mrp_moby_renderer.cpp): which levels' stay in memory.
// The last levels used are held here (RAC3_MRPW_LEVELS, 2: the level left and the one gone to, both read while the frames of the one
// end); an older one by what still reads it alone - the frames built of it, a walker - and freed with the last of them. While one lives
// its level gets that very one again: there are never two of a level, so an address names one asset for all who hold it. A level
// whose asset is gone reads it again, as the first time.
#ifndef RAC3_RENDER_LEVEL_ASSETS_H
#define RAC3_RENDER_LEVEL_ASSETS_H

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace rac3 {

// (an instance is never destroyed: the preload's thread may be reading as the game ends)
template <class T>
class LevelAssets {
public:
    explicit LevelAssets(const char* name) : name_(name) {}
    using Ptr = std::shared_ptr<const T>;

    // orig: (none) the level's if it is read already (null: not yet, or let go), without waiting for one being read
    Ptr ready(int level) const {
        const std::lock_guard<std::mutex> lk(mu_);
        const auto it = level_.find(level);
        return it != level_.end() ? it->second.lock() : nullptr;
    }
    // orig: (none) the level's, read by `load(level)` when it is not in memory (null: the level has none, asked for once); any thread
    template <class Load>
    Ptr get(int level, Load&& load) {
        if (const Ptr a = ready(level)) return hold(level, a);
        const std::lock_guard<std::mutex> one(load_);
        if (const Ptr a = ready(level)) return hold(level, a);  // (read by another thread meanwhile)
        if (missing_.count(level) != 0) return nullptr;
        const Ptr a = load(level);
        if (a == nullptr) {
            missing_.insert(level);
            return nullptr;
        }
        return hold(level, a);
    }

private:
    static size_t levels() {
        static const size_t n = [] {
            const char* e = std::getenv("RAC3_MRPW_LEVELS");
            return e != nullptr ? static_cast<size_t>(std::max(1, std::atoi(e))) : size_t{2};
        }();
        return n;
    }
    Ptr hold(int level, const Ptr& a) {
        std::vector<Ptr> gone;  // (freed after the lock, here when nothing else holds them)
        const std::lock_guard<std::mutex> lk(mu_);
        if (!held_.empty() && held_.front().second == a) return a;
        level_[level] = a;
        std::erase_if(held_, [&](const auto& h) { return h.second == a; });
        held_.insert(held_.begin(), {level, a});
        while (held_.size() > levels()) {
            std::fprintf(stderr, "[mrpw] level %d's %s let go\n", held_.back().first, name_);
            gone.push_back(std::move(held_.back().second));
            held_.pop_back();
        }
        return a;
    }

    const char* name_;
    std::mutex load_;        // one read at a time
    std::set<int> missing_;  // (under load_)
    mutable std::mutex mu_;
    std::map<int, std::weak_ptr<const T>> level_;
    std::vector<std::pair<int, Ptr>> held_;  // the last used first
};

}  // namespace rac3

#endif
