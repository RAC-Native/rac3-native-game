// The in-game Graphics page (M7; docs/settings.md "The in-game pages"): the Graphics settings (graphics.h) as rows of a page of the
// pause menu's Options, shown by the game's own GUI code (src/game/ovl/gui_pages.h). rac1-native-game's Graphics page's display
// rows that RAC3 has: Display, Window Size, V-Sync, Frame Rate Cap, Render Resolution, Aspect Ratio, Fit to Screen, HUD, Field of View,
// Level of Detail, Texture Detail (HUD and Level of Detail since M8: docs/settings.md); M12: rac1's lighting rows (Lighting, Shadow
// Strength, Shadow Distance, Dynamic Shadows, Secondary Lights, Ambient Occlusion, Sun Rays: docs/lighting.md). Host code.
#ifndef RAC3_ENHANCE_GRAPHICS_PAGE_H
#define RAC3_ENHANCE_GRAPHICS_PAGE_H

#include <game/ovl/gui_pages.h>

#include <string>

namespace rac3::enhance {

// The page (its rows read and step graphics(); a step is a graphics_set, written to the preferences as the debug menu's)
const GuiPage& graphics_page();
// (testing, the pages' text) row i's name and value as the page shows them
void graphics_page_row(int i, std::string& name, std::string& value);

}  // namespace rac3::enhance

#endif
