#pragma once
// The cook steps RAC3 takes of a mod (docs/mods.md), for the setup that runs them (src/setup/mod_cook.cpp) and the game that says
// whether their builds can be used (mods.cpp). Models are not among them: they are rac1's OBJ, which RAC3 does not read.
#include <rac/content/cook_tools.h>

#include <filesystem>
#include <system_error>
#include <vector>

namespace rac3 {

inline std::vector<rac::content::ToolStep> mod_steps() {
    return {rac::content::tool_step("textures"), {"rac3-gameplay", "gameplay", 1}};
}
// The mod has something for the step
inline bool mod_step_has_inputs(const std::filesystem::path& mod, const rac::content::ToolStep& s) {
    std::error_code ec;
    return std::filesystem::is_directory(mod / s.inputs, ec);
}

}  // namespace rac3
