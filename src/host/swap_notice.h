#pragma once

#include <rac/input/host_input.h>
#include <algorithm>

namespace rac3::host {

// Guarded with the bindings. A stick can displace several directions in
// the same row, so report each affected row once, in menu order.
class SwapNotice {
public:
    void clear() { frames_ = 0; }
    void tick() { if (frames_) --frames_; }
    bool take(rac::host_input::Remapper& remap, int target) {
        namespace hi = rac::host_input;
        std::vector<int> swapped;
        const auto result = remap.take_result(&swapped);
        if (result == hi::Remapper::Result::kNone) return false;
        clear();
        if (result != hi::Remapper::Result::kDone) return false;
        target_ = target;
        rows_.clear();
        for (int i = 0; i < hi::kRemapRowCount; ++i) {
            const auto& group = hi::remap_row(i);
            for (int k = 0; k < group.count; ++k)
                if (std::find(swapped.begin(), swapped.end(), static_cast<int>(group.controls[k])) != swapped.end()) {
                    rows_.push_back(i);
                    break;
                }
        }
        frames_ = 120 * static_cast<int>(rows_.size());
        return true;
    }
    const char* displaced(int row) const {
        if (!frames_ || row != target_) return nullptr;
        return rac::host_input::remap_row(rows_[rows_.size() - 1 - (frames_ - 1) / 120]).name;
    }

private:
    std::vector<int> rows_;
    int frames_ = 0, target_ = -1;
};

}  // namespace rac3::host
