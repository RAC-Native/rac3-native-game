# src/game/ — the port: every function ports one function of the original (`// orig: 0xADDR`, docs/overview.md).
# Nothing here may include src/_devtools/.
add_library(rac3_game STATIC
    loader/loader.cpp
    loader/loader_entry.cpp
    core/crt0.cpp
    dispatch.cpp
    level_map.cpp
    lib/libkernel.cpp
    lib/libhw.cpp
    lib/libsif.cpp
    lib/libmc.cpp
    lib/libpad.cpp
    lib/libmovie.cpp
    lib/wad.cpp
    vu/vu_programs.cpp
    # level 1's renderer code ported by hand (docs/renderer-port.md, M2), installed at its hook points
    render/render_frame.cpp
    ovl/moby_pass.cpp
    ovl/moby_draw.cpp
    ovl/moby_skin_shadow.cpp
    ovl/options_page.cpp
    ovl/gui_pages.cpp
    front/fe_pages.cpp  # (M10: the main menu's Options with our pages)
)
target_include_directories(rac3_game PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3_game PUBLIC rac3_runtime)

# ---- the generated sources ----
# Part of the game's code is generated from the game's own MIPS code, read from your disc, by the generators in
# tools/codegen/ (docs/architecture.md, "The generated code"). It is not in the repository: ./setup.sh generates it into
# assets/generated/src/ (the same tree as src/), with generated_sources.cmake, the list of its files and the fingerprint
# of the generators and of the headers they read. RAC3_NO_GENERATED: the setup's first configure, which builds only
# rac3-unpack (the game unpacked from the disc, which the generators read): the game's executables do not link then.
option(RAC3_NO_GENERATED "Leave out the generated sources (the setup's first step: only rac3-unpack builds)" OFF)
set(RAC3_GENERATED_SRC "${CMAKE_SOURCE_DIR}/assets/generated/src" CACHE PATH "Where ./setup.sh generated the game's generated sources")
if(RAC3_NO_GENERATED)
    message(STATUS "RAC3_NO_GENERATED: the game's generated sources are left out (only rac3-unpack links)")
else()
    set(_rac3_gen_list "${RAC3_GENERATED_SRC}/generated_sources.cmake")
    if(NOT EXISTS "${_rac3_gen_list}")
        message(FATAL_ERROR "The game's generated sources are missing (${_rac3_gen_list}).\n"
                            "Run ./setup.sh first: it generates them from your disc image, then builds the game.")
    endif()
    include("${_rac3_gen_list}")  # RAC3_GENERATED_SOURCES (paths under src/), RAC3_CODEGEN_FINGERPRINT
    set(_rac3_gen_files "")
    foreach(_f IN LISTS RAC3_GENERATED_SOURCES)
        if(NOT EXISTS "${RAC3_GENERATED_SRC}/${_f}")
            message(FATAL_ERROR "A generated source is missing: ${RAC3_GENERATED_SRC}/${_f}\n"
                                "Run ./setup.sh again: it generates the code again.")
        endif()
        list(APPEND _rac3_gen_files "${RAC3_GENERATED_SRC}/${_f}")
    endforeach()
    # The levels after level 1 (tools/codegen/level_unit.py: ~40 MB of C++ each, nothing references them but the
    # dispatcher's registration): an object library each, linked into the game's executable whole (in a static library
    # the linker would leave them out), without debug information (level 1's object is ~300 MB with it, ~25 MB of code),
    # each its own flags (a level added builds that level alone). Built one at a time (-j1, ~10 GB each).
    set(RAC3_LEVEL_UNITS "" CACHE INTERNAL "")
    set(_rac3_core_gen "")
    foreach(_f IN LISTS _rac3_gen_files)
        if(_f MATCHES "/game/level/level([0-9]+)\\.cpp$" AND NOT CMAKE_MATCH_1 STREQUAL "1")
            set(_lv "rac3_level${CMAKE_MATCH_1}")
            add_library(${_lv} OBJECT "${_f}")
            target_link_libraries(${_lv} PRIVATE rac3_game)
            target_compile_options(${_lv} PRIVATE -g0)
            list(APPEND RAC3_LEVEL_UNITS ${_lv})
        else()
            list(APPEND _rac3_core_gen "${_f}")
        endif()
    endforeach()
    set(RAC3_LEVEL_UNITS "${RAC3_LEVEL_UNITS}" CACHE INTERNAL "the levels' object libraries (src/game/CMakeLists.txt)")
    target_sources(rac3_game PRIVATE ${_rac3_core_gen})
    # (M25) level 1's hottest VU0 routines copied from its unit, their macro ops on a copy of VU0's registers (tools/vu0local/
    # gen_vu0l.py, made here at build time from the generated unit, never kept: src/perf/vu0l.h), and the host's side of them
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_rac3_vu0l_roots 439e00,437b48,4a0830,4af6d0,4a2198,4adbc0,405768,45e810,402830)
    set(_rac3_vu0l_out "${CMAKE_BINARY_DIR}/generated_vu0l/vu0l_level1.cpp")
    add_custom_command(OUTPUT "${_rac3_vu0l_out}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/generated_vu0l"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py" "${RAC3_GENERATED_SRC}/game/level/level1.cpp" lv1
                "${_rac3_vu0l_out}" ${_rac3_vu0l_roots}
        DEPENDS "${RAC3_GENERATED_SRC}/game/level/level1.cpp" "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py"
        COMMENT "Level 1's VU0 routines copied onto a copy of VU0's registers (tools/vu0local/gen_vu0l.py)" VERBATIM)
    target_sources(rac3_game PRIVATE "${_rac3_vu0l_out}" "${CMAKE_SOURCE_DIR}/src/perf/vu0l.cpp")
    # (M30a) the pose 0x439e00 by hand on every level (src/perf/pose.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/pose.cpp" "${CMAKE_SOURCE_DIR}/src/perf/pose_hand.cpp")
    # (M28a) the VU1 programs that had no port, ported at build time from the game image by tools/codegen's own translators
    # (tools/vu1local/gen_vu1l.py; outside tools/codegen/, so the generated code's fingerprint stays; never kept), registered
    # by vu/vu_programs.cpp
    set(_rac3_vu1l_dir "${CMAKE_BINARY_DIR}/generated_vu1l")
    set(_rac3_vu1l_out "${_rac3_vu1l_dir}/vu1l_programs.cpp" "${_rac3_vu1l_dir}/vu1l_core_116078.cpp" "${_rac3_vu1l_dir}/vu1l_core_116078_fast.cpp")
    add_custom_command(OUTPUT ${_rac3_vu1l_out}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu1local/gen_vu1l.py" "${_rac3_vu1l_dir}"
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/vu1local/gen_vu1l.py" "${CMAKE_SOURCE_DIR}/assets/dumps/rac3_main.bin"
                "${CMAKE_SOURCE_DIR}/tools/codegen/vu2cpp.py" "${CMAKE_SOURCE_DIR}/tools/codegen/vu2cpp_fast.py"
                "${CMAKE_SOURCE_DIR}/tools/codegen/vu_micro.py" "${CMAKE_SOURCE_DIR}/tools/codegen/image.py"
        COMMENT "The VU1 programs with no port, ported at build time (tools/vu1local/gen_vu1l.py)" VERBATIM)
    target_sources(rac3_game PRIVATE ${_rac3_vu1l_out})
    # The generated code must match the generators and the headers it is built against: a `git pull` that changes them
    # reconfigures the build (CMAKE_CONFIGURE_DEPENDS), and this check then asks for ./setup.sh, which generates it again.
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/codegen/generate_all.py" --code-inputs
                    OUTPUT_VARIABLE _rac3_gen_inputs RESULT_VARIABLE _rac3_r OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _rac3_r EQUAL 0)
        message(FATAL_ERROR "tools/codegen/generate_all.py --code-inputs failed")
    endif()
    string(REPLACE "\n" ";" _rac3_gen_inputs "${_rac3_gen_inputs}")
    list(POP_FRONT _rac3_gen_inputs _rac3_fingerprint)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_rac3_gen_list}" ${_rac3_gen_inputs})
    if(NOT _rac3_fingerprint STREQUAL RAC3_CODEGEN_FINGERPRINT)
        message(FATAL_ERROR "The game's generated sources are out of date: the generators (tools/codegen/) or the headers "
                            "they read changed since they were generated.\n"
                            "Run ./setup.sh again: it generates the code again, then builds the game.")
    endif()
endif()
