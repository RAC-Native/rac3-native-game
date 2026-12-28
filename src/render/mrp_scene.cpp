// orig: (none) The MRP's per-frame scene state for the mobys: see mrp_scene.h. rac1-native-game's src/game/render/mrp_scene.cpp,
// ported: its observers (on_draw, on_pose) on RAC3's moby record and frame; its chain decoding and the check against the faithful
// VU1 path are the world scene's here (mrp_world_scene.cpp: the walker reads the stream the DMA sent; RAC3_MRPW_SCENE_CHECK).
#include <render/mrp_scene.h>

#include <game/level_map.h>
#include <game/ovl/moby_draw.h>
#include <mrp/frame_hooks.h>
#include <render/sun_casters.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace rac3::mrpm {

namespace {

std::shared_ptr<MrpFrame> g_cur, g_pending;
size_t g_next_pose = 0;
struct Totals {
    uint64_t frames = 0, mobys = 0, deferred = 0, far = 0, poses = 0, poses_unmatched = 0, not_posed = 0, record_bytes = 0;
} g_tot;

MrpFrame& cur() {
    if (!g_cur) g_cur = std::make_shared<MrpFrame>();
    return *g_cur;
}

// orig: (none) the class whose model the moby wears. The game gives a moby another class's model and puts its own class back (0x44e140,
// then +0xaa written again: the Tyhrranoids of Tyhrranosis' and the last levels' versions, 6306 wearing 7897's or 7939's): the class
// pointer (+0x24) tells it, looked for in the level's class table (0x1fd200, by the index a class has at 0x1fdc50).
constexpr uint32_t kClassIds = 0x2000;
int16_t model_class(uint32_t class_ptr, int16_t own) {
    if (class_ptr == 0 || own <= 0) return own;  // (0: the hero, his model the armor's)
    const uint32_t index = LV(0x001fdc50), table = LV(0x001fd200);
    const auto model = [&](uint32_t id) { return ee_read<uint32_t>(table + 4u * ee_read<uint8_t>(index + id)); };
    if (model(static_cast<uint32_t>(own)) == class_ptr) return own;
    static std::unordered_map<uint32_t, int16_t> found;  // (the game's thread; the level's; -1: no class has the pointer)
    static uint32_t of_table = 0;
    if (of_table != table || found.size() > 1024) {
        found.clear();
        of_table = table;
    }
    const auto it = found.find(class_ptr);
    if (it != found.end() && it->second < 0) return own;
    if (it != found.end() && model(static_cast<uint32_t>(it->second)) == class_ptr) return it->second;
    int16_t id = -1;
    for (uint32_t i = 1; i < kClassIds && id < 0; ++i)
        if (model(i) == class_ptr) id = static_cast<int16_t>(i);
    found[class_ptr] = id;
    return id < 0 ? own : id;
}

// orig: (none) the draw loop's observer (0x43ea78, at the skinning record's send)
void on_draw(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod, uint32_t deferred) {
    MrpFrame& f = cur();
    MrpMoby m;
    m.moby = moby;
    m.class_ptr = ee_read<uint32_t>(moby + 0x24);
    m.class_id = model_class(m.class_ptr, static_cast<int16_t>(ee_read<uint16_t>(moby + 0xaa)));
    m.flags = ee_read<uint16_t>(moby + 0x34);
    m.state = ee_read<uint8_t>(moby + 0x20);
    m.far_lod = far_lod != 0;
    m.deferred = deferred != 0;
    m.chain_begin = chain_begin & 0x01fffff0u;
    m.chain_end = chain_end & 0x01fffff0u;
    m.ring = ring;
    m.record_qwords = qwords;
    m.record_first = static_cast<uint32_t>(f.records.size());
    if (qwords <= 0x100) {  // (the record as the scratchpad sent it: the parts, the light rows)
        f.records.resize(f.records.size() + 16u * qwords);
        for (uint32_t i = 0; i < 16u * qwords; i += 4) {
            const uint32_t w = ee_read<uint32_t>(spr_rec + i);
            std::memcpy(&f.records[m.record_first + i], &w, 4);
        }
    }
    f.mobys.push_back(m);
    mrpw::sun_casters_drawn(moby);
}

// orig: (none) the pose observer (0x3f6ff0's a0, the record; a1 the work area): its moby, the skinning going through the ring in
// the order the draw loop wrote it
void on_pose(uint32_t rec, uint32_t /*work*/) {
    MrpFrame& f = cur();
    ++f.poses;
    size_t idx = f.mobys.size();
    if (g_next_pose < f.mobys.size() && f.mobys[g_next_pose].ring == rec && !f.mobys[g_next_pose].posed) idx = g_next_pose;
    else
        for (size_t i = f.mobys.size(); i-- > 0;)
            if (f.mobys[i].ring == rec && !f.mobys[i].posed) {
                idx = i;
                break;
            }
    if (idx == f.mobys.size()) {
        ++f.poses_unmatched;
        return;
    }
    f.mobys[idx].posed = true;
    mrpw::sun_casters_posed(rec, f.mobys[idx].moby, f.mobys[idx].class_ptr);
    g_next_pose = idx + 1;
}

}  // namespace

int16_t mrp_model_class(uint32_t class_ptr, int16_t own) { return model_class(class_ptr, own); }

int MrpFrame::moby_at(uint32_t tag) const {
    // (the chains in the packet's order: the draw loop appends them; a deferred moby's after the others)
    int best = -1;
    for (size_t i = 0; i < mobys.size(); ++i)
        if (tag >= mobys[i].chain_begin && tag < mobys[i].chain_end) best = static_cast<int>(i);
    return best;
}

void mrp_scene_install() {
    g_moby_draw_observer = &on_draw;
    mrp::g_moby_pose_observer = &on_pose;
}

void mrp_scene_frame_drawn() {
    MrpFrame& f = cur();
    ++g_tot.frames;
    g_tot.mobys += f.mobys.size();
    g_tot.poses += f.poses;
    g_tot.poses_unmatched += f.poses_unmatched;
    g_tot.record_bytes += f.records.size();
    for (const MrpMoby& m : f.mobys) {
        g_tot.deferred += m.deferred ? 1 : 0;
        g_tot.far += m.far_lod ? 1 : 0;
        g_tot.not_posed += m.posed ? 0 : 1;
    }
    g_pending = std::move(g_cur);
    g_cur.reset();
    g_next_pose = 0;
}

std::shared_ptr<const MrpFrame> mrp_scene_pending() { return g_pending; }

void mrp_scene_report() {
    if (g_tot.frames == 0) return;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::fprintf(stderr, "[mrpm scene] %llu draw frames: %llu mobys drawn (%llu deferred, %llu far), %llu poses (%llu of no moby drawn), %llu mobys not posed; "
                         "%.1f KB of records a frame\n",
                 u(g_tot.frames), u(g_tot.mobys), u(g_tot.deferred), u(g_tot.far), u(g_tot.poses), u(g_tot.poses_unmatched), u(g_tot.not_posed),
                 static_cast<double>(g_tot.record_bytes) / 1024.0 / static_cast<double>(g_tot.frames));
}

}  // namespace rac3::mrpm
