// (M17, Intro Movies: Skip, src/enhance/advanced.h) the host's choice of a movie the player ends at its first picture, through
// its own skip (as START): the player's loop (libmovie.cpp, the stand-in of 0x3afc70 and its levels' copies) asks it at the
// movie's start. Kept out of libmovie.h, the generators' input (tools/codegen/generate_all.py: a change there asks for the code
// to be generated again). Host code.
#ifndef RAC3_GAME_LIB_MOVIE_SKIP_H
#define RAC3_GAME_LIB_MOVIE_SKIP_H

#include <cstdint>

namespace rac3 {

// `lsn` the movie's sector, `mode` the front end's mode word 0x1d4d40 at its start, `front` the boot module's player (not a
// level's). nullptr (the default): none, the original's
using MovieSkipFn = bool (*)(uint32_t lsn, uint32_t mode, bool front);
void movie_set_skip(MovieSkipFn fn);
// (M19, Voice: src/enhance/voice.h) the sound track the player opens, from the one the game asks for (its third argument, the
// language). nullptr (the default): the game's
using MovieTrackFn = uint32_t (*)(uint32_t track);
void movie_set_track(MovieTrackFn fn);

}  // namespace rac3

#endif
