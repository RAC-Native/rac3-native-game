#pragma once
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace rac3::hand_ports {

// Exact tokens so selecting a pass does not also select its mode-2 variant.
inline bool listed(std::string_view list, std::string_view name) {
    if (list == "all" || list == "1") return true;
    while (!list.empty()) {
        const auto comma = list.find(',');
        if (list.substr(0, comma) == name) return true;
        if (comma == std::string_view::npos) break;
        list.remove_prefix(comma + 1);
    }
    return false;
}

// Only at installation. Keep the generated entry in every overlay.
inline bool generated(const char* name) {
    const char* list = std::getenv("RAC3_GENERATED");
    if (!list || !listed(list, name)) return false;
    std::fprintf(stderr, "[port] %s: the generated copies (RAC3_GENERATED)\n", name);
    return true;
}

}  // namespace rac3::hand_ports
