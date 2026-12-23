# The mouse in the menus

The HD menus (`src/host/menu_screen.h`, Display > HD Menus on) take the mouse: the pointer shows (ivory and gold, the
engine's `rac::ui::cursor_image`) and the capture is released while a menu is open, then taken again on its close if the
game had it before or the mouse was used there. The classic layout publishes nothing: the mouse there is the game's.

## How it works

- `menu_screen.h` draws each page in a centred 640 × 480 area and, as it draws, publishes what can be clicked to
  `rac3::host::menu_mouse` (`src/host/menu_mouse.h`): one `rac::ui::Item` per row, tab, save slot, dialog action, footer
  or bar prompt, with the page's id (a hash of its title and rows) and the rows chosen now.
- An item's index is `group << 8 | index`. Group 0: rows and slots, walked with Up/Down; group 1: tabs, walked with L1/R1.
- A row's action: 0 presses Cross once it is chosen, `kNoConfirm` only chooses it (a row whose Cross does nothing),
  anything else is the buttons pressed (a value's arrows: Left / Right; a slider: Left left of its thumb, Right right of it).
  A button's action is the pad bits it presses (the glyph's button: X, O, Triangle, Square, L1, R1, L2, R2; Resume: Start).
- `menu_mouse::pad()` turns a click into the pad: it walks to the target one press every other frame, waits for the page
  to show the new choice, then confirms. A row that a press skips (the game wraps past it) is marked dead and not tried
  again on that page. Right click: Back (Triangle). The wheel: Up / Down.

## Turned off

Options > Controls > Mouse > **Mouse in Menus** (On; `menu_mouse` in `controls.txt`, the engine's `Bindings::menu_mouse`): off, no
pointer shows and the mouse keeps its capture and its bindings in the menus, as before. The pad's and the keyboard's Yes / No
goes on working: `question()` does not ask for the pointer, `open()` does.

## Testing

`RAC3_MOUSE_SCRIPT="frame:x,y[,l|r];..."` moves a test pointer (thousandths of the window; `l` left button down,
`r` right button down, nothing: released) in any run, headless too. `RAC3_MENU_MOUSE_LOG=1` logs the pages, the pointer
and what is pressed. A headless run needs `RAC3_GUI_PAGES=1` for the HD menus. Example (title, Options, Graphics, Back):

    RAC3_HEADLESS=1 RAC3_GUI_PAGES=1 RAC3_FRAMES=1900 RAC3_PAD_SCRIPT="1350:start,1356:-" \
    RAC3_MOUSE_SCRIPT="1500:500,603,l;1504:500,603;1610:500,451,l;1614:500,451;1720:500,451,r;1724:500,451" \
    RAC3_MENU_MOUSE_LOG=1 RAC3_SHOTS=1600,1700,1790 ./build/shared/rac3-native

## HD confirmations

The title and Pause > Options offer Exit to Desktop. Quit Game in Pause returns to the title. Left or Right changes the answer, which starts on No. Enter or Cross confirms the choice. Escape, Triangle and right click cancel.

Save and quit dialogs with a pair of action glyphs use two targets above the footer. The pointer and pad share one selection for the current question. Enter and Escape have separate actions while the dialog is open. The game receives its own affirmative or cancel button and remains in charge of the save.
