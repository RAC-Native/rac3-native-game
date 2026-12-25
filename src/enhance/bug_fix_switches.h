// rac-engine's src/rac/settings/bug_fixes.h (rac-engine PR 77), copied until the engine release this game pins has it: then
// delete this file and include <rac/settings/bug_fixes.h>. Do not change it here.
#pragma once
// rac/settings/bug_fixes.h — a game's Bug Fixes page without its menu: small fixes of the original game's own bugs, each a switch
// of its own, off by default (docs/bug-fixes.md; RAC1's page is the model).
//
// The game has the table and the code of its fixes; this has their switches, their lines in the preferences file and the testing
// override. With every switch off the game must run as the original, its memory the same frame by frame: online play compares it.
// A fix's site asks `on(number)`, on the game's thread while the menu, on another, may set a row: the switches are atomic.
//
// Header only: no module to name in RAC_GAME_MODULES.

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace rac::settings {

struct BugFix {
    int number;        // 1 .. BugFixes::kMaxNumber, for the override and the docs: never renumbered or used again
    const char* key;   // the preferences file's: "bugfix_<name>", its value 0 or 1
    const char* name;  // the row's, in English (a game with its page in other languages looks its texts up by the number)
    const char* help;  // what changes and what the original does
};

class BugFixes {
public:
    static constexpr int kMaxNumber = 63;

    // `fixes` (static storage) in the rows' order; `env` the override's variable, "RAC2_BUG_FIXES": a list of numbers, or `all`, or
    // `none`. When set it decides for the whole run, whatever the rows hold and enable() says. An empty one is `none`.
    template <size_t N>
    BugFixes(const BugFix (&fixes)[N], const char* env) : BugFixes(fixes, N, env) {}
    BugFixes(const BugFix* fixes, size_t count, const char* env) : fixes_(fixes), count_(count) {
        for (size_t i = 0; i < count; ++i) {
            assert(fixes[i].number >= 1 && fixes[i].number <= kMaxNumber && (known_ & bit(fixes[i].number)) == 0);
            known_ |= bit(fixes[i].number);
        }
        if (const char* list = std::getenv(env)) {
            forced_ = true;
            forced_bits_ = parse(list, env);
        }
    }
    BugFixes(const BugFixes&) = delete;
    BugFixes& operator=(const BugFixes&) = delete;

    // The rows apply (a player's run). Off at first: a headless run, a test or a replay has every fix off unless the override asks.
    void enable(bool enabled) { enabled_.store(enabled, std::memory_order_relaxed); }

    // What a fix's site asks
    bool on(int number) const {
        if (number < 1 || number > kMaxNumber) return false;
        if (forced_) return (forced_bits_ & bit(number)) != 0;
        return enabled_.load(std::memory_order_relaxed) && row(number);
    }

    // The rows: what the player chose, applied or not
    size_t count() const { return count_; }
    const BugFix& operator[](size_t i) const { return fixes_[i]; }
    bool row(int number) const { return number >= 1 && number <= kMaxNumber && (rows_.load(std::memory_order_relaxed) & bit(number)) != 0; }
    void set(int number, bool value) {
        if (number < 1 || number > kMaxNumber || (known_ & bit(number)) == 0) return;
        if (value) rows_.fetch_or(bit(number), std::memory_order_relaxed);
        else rows_.fetch_and(~bit(number), std::memory_order_relaxed);
    }

    // The preferences file: a line's key and value; true when the key is one of ours (any value but "1" is off)
    bool read(std::string_view key, std::string_view value) {
        for (size_t i = 0; i < count_; ++i)
            if (key == fixes_[i].key) {
                set(fixes_[i].number, value == "1");
                return true;
            }
        return false;
    }
    // Our lines, one "key value" per fix, in the rows' order
    std::string text() const {
        std::string out;
        for (size_t i = 0; i < count_; ++i) out += std::string(fixes_[i].key) + (row(fixes_[i].number) ? " 1\n" : " 0\n");
        return out;
    }

private:
    static constexpr uint64_t bit(int number) { return uint64_t{1} << number; }

    uint64_t parse(std::string_view list, const char* env) const {
        uint64_t bits = 0;
        while (!list.empty()) {
            const size_t comma = list.find(',');
            const std::string_view item = list.substr(0, comma);
            list = comma == std::string_view::npos ? std::string_view{} : list.substr(comma + 1);
            if (item.empty() || item == "none") continue;
            if (item == "all") {
                bits |= known_;
                continue;
            }
            int number = 0;
            for (const char c : item) number = c >= '0' && c <= '9' && number <= kMaxNumber ? number * 10 + (c - '0') : kMaxNumber + 1;
            if (number < 1 || number > kMaxNumber || (known_ & bit(number)) == 0) {
                std::fprintf(stderr, "%s: %.*s is not one of the fixes (their numbers, all, none)\n", env, static_cast<int>(item.size()), item.data());
                continue;
            }
            bits |= bit(number);
        }
        return bits;
    }

    const BugFix* fixes_;
    size_t count_;
    uint64_t known_ = 0;
    std::atomic<uint64_t> rows_{0};
    std::atomic<bool> enabled_{false};
    bool forced_ = false;
    uint64_t forced_bits_ = 0;
};

}  // namespace rac::settings
