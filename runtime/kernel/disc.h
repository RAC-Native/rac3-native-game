// The disc: the game's CD / DVD reads served from the user's ISO image (the host stands in for
// the IOP's CDVD driver). Sectors are 2048 bytes.
//
// One disc is the *code disc*: the one the game boots from, whose reads the game's code makes. The
// ports are written against the North American build (SCUS-97353, kReferenceBootElf); a disc of
// another region is the same game relinked (disc_other_region). Other discs may be added as *data
// discs*: sources of data only (another region's languages: text, dialogue, fonts), never of code.
// Nothing reads them yet; they are listed so that the setup and the host can grow into them
// (docs/decisions.md, "Several discs").
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rac3 {

// The boot ELF of the build the ports are written against (the NTSC-U disc, SCUS-97353).
inline constexpr const char* kReferenceBootElf = "SCUS_973.53";

// The code disc's path: $RAC3_ISO, else the setup's link to the image (assets/iso/rac3-ntsc-u.iso, or
// assets/iso/rac3-pal.iso for the PAL disc), else the path written in disc_path_file() (where the setup
// could not make the link: Windows).
std::string disc_path();
// assets/iso/disc-path.txt: the image's path, one line, written by the setup when it cannot link it.
const char* disc_path_file();
// The code disc's boot ELF as its SYSTEM.CNF names it (BOOT2 = cdrom0:\XXXX_NNN.NN): "SCUS_973.53" on the
// NTSC-U disc (SCUS-97353), "SCES_524.56" on the PAL one (SCES-52456); kReferenceBootElf when the disc
// cannot be read. Read once, through its own handle (the game's reads are not touched).
const std::string& disc_boot_elf();
// "assets/dumps/" + disc_boot_elf(): the boot ELF the setup extracted from that disc.
std::string disc_boot_elf_path();
// The code disc is not the build the ports are written against (the PAL disc).
bool disc_other_region();
// Opens the code disc (default disc_path()). False if it cannot be read.
bool disc_open(const std::string& path = "");
bool disc_is_open();
// Reads `sectors` sectors from `lba` of the code disc to the host buffer `dst`. False past the end of the image.
bool disc_read(uint32_t lba, uint32_t sectors, void* dst);
// Reads to EE memory at `ee_dst`.
bool disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors);
// The host asks its OS to read these sectors ahead (into its page cache, in the background).
void disc_will_need(uint32_t lba, uint32_t sectors);

// SYSTEM.CNF's BOOT2 file name of the image at `path` ("" when it cannot be read).
std::string disc_read_boot2(const std::string& path);

// The data discs: assets/iso/data-discs.txt, one image path per line (empty or missing: none).
struct DataDisc {
    std::string path;
    std::string boot_elf;  // its SYSTEM.CNF's BOOT2 ("SCES_524.56"...): which build it is
};
const std::vector<DataDisc>& disc_data_discs();
// Reads `sectors` sectors from `lba` of data disc `index`. False if there is no such disc or past its end.
bool disc_data_read(size_t index, uint32_t lba, uint32_t sectors, void* dst);

}  // namespace rac3
