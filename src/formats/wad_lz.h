// Insomniac's "WAD" LZ77 stream: "WAD", the stream's size (u32, header included), 9 more header bytes,
// then packets. The algorithm of ReRAC's wad.rs (ISC; THIRD_PARTY_NOTICES.md), as rac2-native-game's
// src/formats/wad_lz (taken as it is: RAC3's level data uses the same stream). Spec: docs/formats/level-core.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac3::formats {

bool is_wad_lz(const std::uint8_t* b, std::size_t n);
// Decompresses the stream at `b` into `out`. False on a malformed stream.
bool wad_lz_decompress(const std::uint8_t* b, std::size_t n, std::vector<std::uint8_t>& out);

}  // namespace rac3::formats
