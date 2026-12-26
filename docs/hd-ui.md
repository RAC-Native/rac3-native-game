# HD interface

Options → Display → HD Menus also switches the HUD palette, type and PlayStation prompts. The classic path keeps the game’s packets. The HD renderer reuses the inventory, Help and Special pages, including their illustrations, clips and animations. Only the flat amber panel materials and the pulsing list selection are recoloured. Game-owned labels and host labels keep their advances. The options screen and the pause screen use the same focus rail.

During frame handoff the game thread takes an immutable copy of the large and small font metrics once both banks are resident. The draw thread identifies a character by the font sheet dimensions and its exact GS clamp rectangle. This works even when the game relocates the sheet. Unrecognised sprites retain the original texture. Only host atlases use physical pixel dimensions independent of TEX0. The output height selects a density from 2× to 8×, independent of the 3D setting. The Vulkan and OpenGL upload paths share that snapshot.

Each font bank has its own HD atlas. The small face has different accent bearings and an extra row for descenders. Its signed quarter-unit top bearings place each outline on a shared baseline. Capitals and digits share a scale within a bank. A narrow I keeps the stroke weight of an H. Build and run `rac3-font-test` to check both banks at five densities without launching the game.

The Veldin face retains the wide capitals, pointed A, squared bowls and short Q tail. Edit the quadratic outlines in `fonts/veldin.py`, run it with fontTools installed and keep the TTF alongside the generator. The controller strip is built from the PlayStation SVGs with CairoSVG. Run `python3 icons/pack.py --check` to verify it. Ordinary builds embed both resources without Python font tools.

## Replay

Run the following four captures in separate working directories with access to the same disc and assets, changing the values of `hd_menus` and `render_scale`. Use the same backend throughout. Set ROOT to the repository path.

```sh
RAC3_GUI_PAGES=1 RAC3_HEADLESS=1 RAC3_LANGUAGE=it RAC3_WINDOW=1280x720 \
RAC3_GRAPHICS="aspect 2,hud 4,hd_menus 1" RAC3_NO_AUDIO=1 \
RAC3_PAD_SCRIPT="$(cat "$ROOT/tools/checks/menu_inventory.txt")" \
RAC3_SHOTS=1450,1700,2900,3050,3210,3450,3550,3650,3770,3880,4100 \
RAC3_FRAMES=4110 "$ROOT/build/shared/rac3-native"
```

For the first run use `hd_menus 0`. Keep the second as shown. For the third and fourth, add `,render_scale 50` and `,render_scale 100` respectively. Those two can stop at 1710 and use another common output resolution. Check the four directories in order with `python3 tools/checks/hd_ui.py classic hd half full`. Inspect the armor illustration at 3650 and Help at 3880. For the HUD and a spoken message, replace the pad sequence from 3000 onward with `2870:circle,2980:-,3010:triangle,3100:-` and capture 2950, 3060 and 3150.
