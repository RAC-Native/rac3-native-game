#pragma once

#include <enhance/graphics.h>
#include <rac/vk/gpu_name.h>

namespace rac3::enhance {

// The renderer can fall back to another card of the same model. Only the
// saved UUID identifies a particular card when several have the same name.
inline std::string gpu_value(const Graphics& g, const std::vector<Gpu>& devices, const std::string& missing) {
    if (g.gpu.empty() && g.gpu_uuid.empty()) return "Automatic";
    for (const auto& d : devices)
        if (g.gpu_uuid.empty() ? d.name == g.gpu : d.uuid == g.gpu_uuid) return d.label;
    const auto name = rac::vk::gpu_short_name(g.gpu.empty() ? g.gpu_uuid : g.gpu);
    const auto mark = devices.empty() ? std::string() : " (" + missing + ")";
    return rac::vk::gpu_clip(name, 18 - mark.size()) + mark;
}

}  // namespace rac3::enhance
