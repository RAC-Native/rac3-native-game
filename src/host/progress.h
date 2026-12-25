// The player's progress for the RAC Native launcher: progress.json in the data folder (platform::data_dir()), the engine's
// rac::progress with RAC3's planets (its docs/progress.md; docs/settings.md "The launcher's progress"). Host code.
#pragma once

namespace rac3::host {

// Turns it on. Never in a headless run, whose games are not the player's, unless RAC3_PROGRESS=<file> names one (testing);
// RAC3_PROGRESS=0: none.
void progress_start(bool headless);

// Once a host frame that ran the game, on the game's thread, after its game frames: the level in memory, or the front end.
void progress_frame();

// The time played since the last write, on the disk: before the program ends.
void progress_finish();

}  // namespace rac3::host
