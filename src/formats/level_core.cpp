// See level_core.h.
#include <formats/level_core.h>

namespace rac3::formats {

bool read_level_core(const LevelFiles& files, LevelCore& out, std::string& error) {
    out = LevelCore{};
    out.level = files.level;
    if (!primary_range(files, PrimaryRange::CoreIndex, out.index, error) || !primary_range(files, PrimaryRange::GsRam, out.gs_ram, error) ||
        !primary_range(files, PrimaryRange::CoreData, out.data, error))
        return false;
    return parse_level_core(out, files.ranges[static_cast<int>(PrimaryRange::CoreData)].size, error);
}

}  // namespace rac3::formats
