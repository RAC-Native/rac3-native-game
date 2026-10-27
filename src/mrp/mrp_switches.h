// The MRP's runtime switches (the debug menu's Rendering tab, src/_devtools): per drawer, its batches made (else the VU1
// program's own path draws: the faithful reference, the program's kicks into the GS replica) and its batches drawn (off: that
// layer hidden, a debug view). Only for a drawer installed in its plain mode (RAC3_MRP_*=1); its testing modes ignore them.
// Host code (`// orig: (none)`): read on the sink's thread (the start hooks) and the drawing's (draw_segment), set on the GL's.
#ifndef RAC3_MRP_MRP_SWITCHES_H
#define RAC3_MRP_MRP_SWITCHES_H

#include <atomic>

namespace rac3::mrp {

enum Layer : int { kLayerTfrag, kLayerTie, kLayerShrub, kLayerMoby, kLayerCount };

struct LayerSwitch {
    std::atomic<bool> installed{false};  // the drawer's hook is in, in its plain mode (set by its install)
    std::atomic<bool> batches{true};     // its draw starts made into batches (else the program's own path)
    std::atomic<bool> shown{true};       // its batches drawn
};
LayerSwitch& layer_switch(int layer);
const char* layer_name(int layer);

// (the hooks) whether this drawer's batches are made now / drawn now
inline bool layer_batches(int layer) { return layer_switch(layer).batches.load(std::memory_order_relaxed); }
inline bool layer_shown(int layer) { return layer_switch(layer).shown.load(std::memory_order_relaxed); }

}  // namespace rac3::mrp

#endif
