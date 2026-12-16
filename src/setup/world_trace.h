// The world exporter's decoding of a level's tfrags and shrub classes, and the shrub packets' kick traces: see
// world_trace.cpp. rac1-native-game's src/setup/world_trace.h, on RAC3's core (src/formats/level_core.h).
#ifndef RAC3_SETUP_WORLD_TRACE_H
#define RAC3_SETUP_WORLD_TRACE_H

#include <formats/level_core.h>
#include <formats/world_mrp.h>

#include <cstdint>
#include <string>
#include <vector>

namespace rac3::mrpw {

// A level's world asset from its core: the shrub classes (each packet decoded and traced), the tie classes (each packet's
// chain run on the generated tie A, its draws traced: M3c; the pass's constants from the level's code, `overlay`) and the
// tfrags (their three images' lists). `dump`: what was found, to stdout. False with `err`: a class or the tfrag block not as
// expected.
bool export_level(const formats::LevelCore& core, const std::vector<uint8_t>& overlay, World& w, std::string& err, bool dump);
// The tfrags of one of the level's world pieces (its chunk file decompressed: a tfrag block at 0; the missions load it over the
// core's, level code 0x4282c0), after those `w` has; an entry `w` already has (the same data) is left out.
bool export_chunk(const std::vector<uint8_t>& tfrags, World& w, std::string& err);

// The kick trace of one shrub packet (RAC3's ported shrub A program run on inputs that name their sources).
bool trace_shrub_packet(ShrubPacket& p, std::string& note);

}  // namespace rac3::mrpw

#endif
