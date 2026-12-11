// The tie records (native tie records T2, docs/tie-records.md): the names of what the tie pass 0x4af6d0 and its routines read and
// write, level 1's addresses (each read through the level map: `LV(tie_rec::kTies)`), and the records' fields as offsets. A change
// of names, not of state: the RAM layout is the game's. What each is, as the routines' code reads (world_tie_hand.cpp: the cull;
// tie_light_hand.cpp: the lighting; world_tie_rest_hand.cpp: the rest).
// Host code: level 1's addresses are the level map's names (src/game/level_map.h).
#ifndef RAC3_PERF_TIE_RECORDS_H
#define RAC3_PERF_TIE_RECORDS_H

#include <cstdint>

namespace rac3::tie_rec {

// ---- the pass's globals (words) ----
constexpr uint32_t kClassCount = 0x001e0f50u;   // the tie classes' count (the class table kClasses holds as many)
constexpr uint32_t kTies = 0x001e0f54u;         // -> the tie instances (kInst bytes each)
constexpr uint32_t kLights = 0x001e0f5cu;       // -> the ties' lights (64 bytes a tie)
constexpr uint32_t kColours = 0x001e0f64u;      // -> the ties' colour streams
constexpr uint32_t kMatrices = 0x001e0f68u;     // -> (to confirm) written by the cull, staged with kTies and kColours
constexpr uint32_t kNearBytes = 0x001e0f6cu;    // bytes of the near list kNearList (4 a tie: its index, low 12 bits)
constexpr uint32_t kRelightBytes = 0x001e0f70u; // bytes of the relight list kRelightList (2 a tie: its index, bit 15 a flag)
constexpr uint32_t kMidBytes = 0x001e0f74u;     // bytes of the list kMidList
constexpr uint32_t kFarBytes = 0x001e0f78u;     // bytes of the list kFarList
// the colour cache (0x4b2aa0): its slots' links, 8 bytes a slot, staged at the scratchpad's 0x2000; head, tail and free
// (offsets into the staged links, 0x2000-based once staged)
constexpr uint32_t kCacheHead = 0x001e0f7cu;
constexpr uint32_t kCacheTail = 0x001e0f80u;
constexpr uint32_t kCacheFree = 0x001e0f84u;
constexpr uint32_t kCacheLinks = 0x001e0f88u;   // -> the slots' links in RAM
constexpr uint32_t kCacheColours = 0x001e0f8cu; // -> the slots' colours (16 bytes a unit: a tie's at its kInstSlot * 16)
constexpr uint32_t kTexBytes = 0x001e0f90u;     // bytes of the classes' texture flags staged at the scratchpad's 0x3e00 (0x4b27f0)
constexpr uint32_t kMaxTies = 0x001e0f94u;      // the pass's maximum (settings.md: the draw distance's)
constexpr uint32_t kCursor = 0x001e10e8u;       // the frame packet's cursor

// ---- the pass's tables (level data) ----
constexpr uint32_t kClasses = 0x0023c580u;      // -> each class record (a word a class)
constexpr uint32_t kNearList = 0x00240880u;
constexpr uint32_t kRelightList = 0x00241880u;
constexpr uint32_t kSecondList = 0x00242080u;   // (0x80 qw, sent by the cull: 0x4b0990 stages it to the scratchpad's 0x3000)
constexpr uint32_t kMidList = 0x00242880u;
constexpr uint32_t kFarList = 0x00242c80u;
// the classes' texture state (0x4b27f0): per class a word of distance and a word of LOD (kClassLod, kClassDist), 16 bytes of
// texture indices (0xff-ended), the textures' words and flags
constexpr uint32_t kClassTexWord = 0x00243080u;
constexpr uint32_t kClassTexFlag = 0x00243480u;
constexpr uint32_t kClassDist = 0x00243880u;
constexpr uint32_t kClassLod = 0x00243a80u;
constexpr uint32_t kClassTex = 0x00243c80u;

// ---- a tie instance (kInst bytes at *kTies + kInst * index) ----
constexpr uint32_t kInst = 0x20;
constexpr uint32_t kInstLight = 0x18;   // the low nibble its matrix; the high byte non-zero: a blend of two
constexpr uint32_t kInstSlot = 0x14;    // (u16) its colour cache slot, 0xffff: none
constexpr uint32_t kInstSize = 0x16;    // (u16) its colours' size in cache units (0x4b2aa0 sizes the relight list's slots by it)
constexpr uint32_t kInstPoints = 0x1a;  // (u16) its point lights' nibbles (0xffff: none, 0xf the end)
constexpr uint32_t kInstClass = 0x1d;   // (u8) its class's index in kClasses
constexpr uint32_t kInstFlags = 0x1e;   // (u8) bit 0: relit this frame
constexpr uint32_t kInstUncached = 0x1f;// (u8) 0xff: its colours not in the cache (its slot dropped, unused this frame, or no room)

// ---- a tie class (the record *(kClasses + 4 * index) points to; world_tie_hand.cpp has the cull's fields: +0x10.. its LOD
// distances, +0x20 its first instance, +0x3c its flags, +0x3e its instance count, +0x80.. its corners) ----
constexpr uint32_t kClassChunks0 = 0x00;  // -> its LOD 0's chunk table (16 bytes a chunk: +0x0 its packet, +0x4 / +0x5 bytes the draw reads)
constexpr uint32_t kClassChunks1 = 0x04;  // -> LOD 1's
constexpr uint32_t kClassChunks2 = 0x08;  // -> LOD 2's
constexpr uint32_t kClassCount0 = 0x0c;   // (u8) LOD 0's chunk count
constexpr uint32_t kClassCount1 = 0x0d;
constexpr uint32_t kClassCount2 = 0x0e;
constexpr uint32_t kClassData = 0x1c;     // the base the chunks' packet words are offsets from

}  // namespace rac3::tie_rec

#endif
