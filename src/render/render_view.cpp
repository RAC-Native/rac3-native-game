// The host renderer's view (render_view.h; rac1-native-game's src/game/render/render_view.cpp, adapted). Host code.
#include <render/render_view.h>

#include <game/level_map.h>

#include <render/view_widen.h>
#include <runtime/kernel/ee_memory.h>

#include <cmath>
#include <cstdlib>

namespace rac3::mrpw {

namespace {
constexpr uint32_t kCamRot = 0x1e2900, kCamPos = 0x1e2a40, kTangents = 0x1e76b0, kScreenOff = 0x1e77a0;
// (M12) the light sets and the point lights after them (render_view.h LightSnap), the hero's moby (the player block 0x1a4be0 +
// 0x25c0: src/_devtools/dev_menu.cpp HERO_MOBY), the level 0x1d545c, the game mode 0x1d6694
constexpr uint32_t kLightSets = 0x1f17c0, kHeroMoby = 0x1a71a0, kLevelNum = 0x1d545c, kGameMode = 0x1d6694;
constexpr uint32_t kZoneCount = 0x1dfef0, kZoneBlock = 0x1dfef4;  // (the level's own point lights: their count, their block)
float fov_env() {
    const char* e = std::getenv("RAC3_VIEW_FOV_SCALE");
    const float f = e != nullptr ? static_cast<float>(std::atof(e)) : 1.0f;
    return f > 0.05f && f < 20.0f ? f : 1.0f;
}
}  // namespace

float g_view_widen = 1.0f;
float g_view_fov_scale = fov_env();

RenderView render_view_snapshot() {
    RenderView v;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) v.rot[r][c] = ee_read<float>(LV(kCamRot) + 16 * r + 4 * c);
    for (int i = 0; i < 3; ++i) v.cam[i] = ee_read<float>(LV(kCamPos) + 4 * i);
    v.tx = ee_read<float>(LV(kTangents));
    v.ty = ee_read<float>(LV(kTangents) + 4);
    view_window_tangents(v.tx, v.ty);  // (M7: the widened view's, when the frame was drawn in it)
    v.offx = ee_read<float>(LV(kScreenOff));
    v.offy = ee_read<float>(LV(kScreenOff) + 4);
    v.ok = std::isfinite(v.tx) && std::isfinite(v.ty) && v.tx > 0.0f && v.ty > 0.0f;
    {  // (M12) the lights (render_view.h LightSnap): read only
        LightSnap& L = v.light;
        const uint32_t sets = LV(kLightSets);
        for (int i = 0; i < 16; ++i)
            for (int k = 0; k < 16; ++k) L.sets[i][k] = ee_read<float>(sets + 0x40 * i + 4 * k);
        for (int i = 0; i < 8; ++i)
            for (int k = 0; k < 8; ++k) L.points[i][k] = ee_read<float>(sets + 0x400 + 0x20 * i + 4 * k);
        const uint32_t hero = ee_read<uint32_t>(kHeroMoby);
        L.hero = hero >= 0x100000u && hero < 0x2000000u && (hero & 0xfu) == 0;
        if (L.hero) {
            L.hero_a = ee_read<uint8_t>(hero + 0x38);
            L.hero_b = ee_read<uint8_t>(hero + 0x39);
            L.hero_w = ee_read<uint8_t>(hero + 0x3a);
            for (int i = 0; i < 3; ++i) L.hero_pos[i] = ee_read<float>(hero + 0x10 + 4 * i);
        }
        L.nzone = 0;
        const int32_t nz = ee_read<int32_t>(LV(kZoneCount));
        const uint32_t zb = ee_read<uint32_t>(LV(kZoneBlock));
        if (nz > 0 && nz <= 128 && zb >= 0x100000u && zb < 0x2000000u) {
            for (int i = 0; i < nz; ++i) {
                const uint32_t a = zb + 0x800 + 0x10 * static_cast<uint32_t>(i);
                for (int k = 0; k < 4; ++k) L.zone[i][k] = static_cast<float>(ee_read<uint16_t>(a + 2 * k)) / 64.0f;
                for (int k = 0; k < 4; ++k) L.zone[i][4 + k] = static_cast<float>(ee_read<uint16_t>(a + 8 + 2 * k)) / 4096.0f;
            }
            L.nzone = nz;
        }
        if (const uint32_t fa = LV(0x1e2f40); fa != 0) {
            L.flare = ee_read<int32_t>(fa + 4);
            const uint32_t fm = ee_read<uint32_t>(fa);
            if (fm >= 0x100000u && fm < 0x2000000u)
                for (int i = 0; i < 3; ++i) L.flare_pos[i] = ee_read<float>(fm + 0x10 + 4 * i);
        }
        {  // (M14) the fog the frame draws with (0x1e7600's +0x228 near, +0x22c far, +0x238 / +0x23c their strengths, +0x250..0x258 the
           // colour: set from the level block's 0x1dfa64.. by 0x3fec2c, or from a zone's), the frame counter
            const uint32_t fn = LV(0x1e7828), ff = LV(0x1e782c), kn = LV(0x1e7838), kf = LV(0x1e783c), cr = LV(0x1e7850), cg = LV(0x1e7854), cb = LV(0x1e7858);
            if (fn != 0 && ff != 0 && kn != 0 && kf != 0 && cr != 0 && cg != 0 && cb != 0) {
                L.fog_rgb[0] = ee_read<uint8_t>(cr), L.fog_rgb[1] = ee_read<uint8_t>(cg), L.fog_rgb[2] = ee_read<uint8_t>(cb);
                L.fog[0] = ee_read<float>(fn), L.fog[1] = ee_read<float>(ff), L.fog[2] = ee_read<float>(kn), L.fog[3] = ee_read<float>(kf);
            }
        }
        if (const uint32_t fc = LV(0x1df9c8); fc != 0) L.frame = ee_read<uint32_t>(fc);
        L.level = ee_read<int32_t>(kLevelNum);
        L.mode = ee_read<int32_t>(LV(kGameMode));
        L.ok = true;
    }
    return v;
}

void render_view_matrix(const RenderView& v, float out[16]) {
    // (rac1's: the game's rotation maps a world offset d (row vector, d M) to x right, y down, z forward; GL's rows are M's columns 0,
    // -1, -2, with the translation of the camera's position)
    const float sign[3] = {1.0f, -1.0f, -1.0f};
    for (int i = 0; i < 16; ++i) out[i] = i % 5 == 0 ? 1.0f : 0.0f;
    for (int r = 0; r < 3; ++r) {
        float axis[3];
        for (int i = 0; i < 3; ++i) axis[i] = sign[r] * v.rot[i][r];
        out[0 * 4 + r] = axis[0];
        out[1 * 4 + r] = axis[1];
        out[2 * 4 + r] = axis[2];
        out[3 * 4 + r] = -(axis[0] * v.cam[0] + axis[1] * v.cam[1] + axis[2] * v.cam[2]);
    }
}

float render_proj_x(const RenderView& v) { return v.ok ? 1.0f / (v.tx * g_view_fov_scale * g_view_widen) : 1.0f; }
float render_proj_y(const RenderView& v) { return v.ok ? 1.0f / (v.ty * g_view_fov_scale) : 1.0f; }

void render_view_ndc_scale(const RenderView& v, float& sx, float& sy) {
    sx = v.ok ? render_proj_x(v) * v.tx : 1.0f;
    sy = v.ok ? render_proj_y(v) * v.ty : 1.0f;
}

void render_gs_depth(uint32_t zpsm, double& a, double& b) {
    a = 1.0;
    b = -(zpsm == 0 ? 1.0 / 4294967296.0 : zpsm == 1 ? 1.0 / 16777216.0 : 1.0 / 65536.0);
}

}  // namespace rac3::mrpw
