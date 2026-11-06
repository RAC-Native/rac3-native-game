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
