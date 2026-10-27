// See mrp_switches.h.
#include <mrp/mrp_switches.h>

namespace rac3::mrp {

namespace {
LayerSwitch g_layers[kLayerCount];
}  // namespace

// orig: (none)
LayerSwitch& layer_switch(int layer) { return g_layers[layer < 0 || layer >= kLayerCount ? 0 : layer]; }

// orig: (none)
const char* layer_name(int layer) {
    static const char* const names[kLayerCount] = {"Terrain (tfrag A)", "Instances (tie A)", "Foliage (shrub A)", "Mobys (plain draws)"};
    return layer >= 0 && layer < kLayerCount ? names[layer] : "?";
}

}  // namespace rac3::mrp
