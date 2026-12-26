# Bug fixes: the original game's own bugs

Options > Gameplay has a row for each, named "Fix: ...": **Off** (the default) or **On**. With every one off the game runs as the
original disc does. They are global settings, kept in `advanced_options.txt` (`bugfix_<name> 0|1`), and do nothing in an
online game, whose machines must run the same. `RAC3_BUG_FIXES=1`, a list of the numbers below, `all` or `none`, decides for one run
over the rows (testing, a headless run too).

| Number | Row | What the original does | With the fix |
| --- | --- | --- | --- |
| 1 | Fix: Comic Objects | In Qwark's vid-comics the object he carries is drawn only up close: seen from farther away it disappears from his hands. | It is drawn as far as anything can be. |

What belongs here is a bug of the original's code with a small, local change, best of all one that a later disc of the game fixed.
Tricks that players use are left alone, and what the port itself breaks is fixed for everyone, without a row.

## 1. Comic Objects

The game gives the carried object (classes 0x15d5, 0x1c7c, 0x1c7d and 0x1c7e, levels 30 to 36) a draw distance of 32 on the American
disc (SCUS-97353), 255, the farthest, on the European and Japanese ones. It writes it once, when the object is made, and reads it at
each drawing. The fix (`src/enhance/bug_fixes.cpp`) looks at the carried object between two frames and gives it the later discs'
distance; at most the first picture has the short one. What lies there to be picked up has a distance of its own and is not touched.
Turned off, the object in hand keeps its distance until he puts it down.

## Left alone

The three discs' code was compared function by function: American, European (SCES-52456) and Japanese. Differences that are not here
on purpose:

- In third person the vehicle's up and down do not follow the vertical inversion option, on the later Japanese disc they do. That
  option is inverted by default, so following it would turn the vehicle's controls over for everyone who never touched it.
- An enemy's shot (class 0x1c17) spares the vehicle you drive when it is much higher or lower than the explosion; the later discs
  hit it there too. That is the game's difficulty.
- The Refractor's ray passes through one kind of object (class 0x1a77) on the later discs, a sound is missing in one place, and the
  Japanese disc is stricter about when one enemy pays its reward. Small touches, or nothing certain that a player sees.

Reported by players, with no disc that fixes them:

- The multiplayer's quick select setting (no pause) can reach a new single-player game
  ([The Cutting Room Floor](https://new.tcrf.net/Bugs:Ratchet_%26_Clank_Collection), of the HD version; the PS2 discs keep the option
  in the same place of the save). It cannot be told from the player's own choice, and Options > Gameplay > Quick Select pause sets it
  back.
- The "unlock all weapons" debug cheat skips two planets on later save slots (same page, HD version; not looked for on the PS2 discs).

## Adding one

A number is for good, never used again. A function in `src/enhance/bug_fixes.cpp`, run between game frames only while its fix is on;
a number in `bug_fixes.h` and a line in `kFixes`, which makes its row and its line in the file; its texts in
`src/enhance/page_text.cpp`; a check in `tests/bug_fixes/bug_fixes_test.cpp` (`--target rac3-bug-fixes-test`, no game data); a line
in the table above. A fix inside the game's code needs a hook point, and so the code generated again
([tools/codegen/README.md](../tools/codegen/README.md), "Hook points"). The rules all the games share are in rac-engine's
`docs/bug-fixes.md`.
