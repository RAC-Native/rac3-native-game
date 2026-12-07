#pragma once
// src/io/mapped_file.h — forwarding header (stage A1 of the shared engine, docs/architecture.md "The engine"): MappedFile, a
// read-only mapped file, lives in the engine now, engine/src/rac/io/mapped_file.h (rac::io, header-only; its docs/DESIGN.md
// section 7), the same code apart from names. RAC3 keeps the name rac3::MappedFile (src/formats/level_container.h) through
// the using-declaration below. The setup's exporters, which compile generated VU units of their own, keep their flags: they
// have no engine include path and reach the header by its place in the submodule (as src/platform/platform.h does).
#if __has_include(<rac/io/mapped_file.h>)
#include <rac/io/mapped_file.h>
#else
#include "../../engine/src/rac/io/mapped_file.h"
#endif

namespace rac3 {
using ::rac::io::MappedFile;
}  // namespace rac3
