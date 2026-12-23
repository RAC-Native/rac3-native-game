# src/game/ — the port: every function ports one function of the original (`// orig: 0xADDR`, docs/overview.md).
# Nothing here may include src/_devtools/.
add_library(rac3_game STATIC
    loader/loader_entry.cpp
    core/crt0.cpp
    level_map.cpp
    lib/libkernel.cpp
    lib/libhw.cpp
    lib/libsif.cpp
    lib/libmovie.cpp
    lib/wad.cpp
    vu/vu_programs.cpp
    # level 1's renderer code ported by hand (docs/renderer-port.md, M2), installed at its hook points
    render/render_frame.cpp
    ovl/moby_pass.cpp
    ovl/crate.cpp
    ovl/crate_bridge.cpp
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
    # The levels: each is the whole engine linked again at its own addresses, so what is compiled is their fold (game/level/fold/:
    # one body of the functions the levels repeat and a table a level, engine docs/codegen.md; dispatch_set_overlay selects the
    # table). An object library, linked into the game's executable whole (nothing references the functions but the dispatcher's
    # registrations: from a static library the linker would leave them out), without debug information.
    # RAC3_LEVELS_FOLDED=OFF (testing: the fold compared with what it is made from): the units tools/codegen/level_unit.py writes,
    # ~40 MB of C++ a level, an object library each. Built one at a time (-j1, ~10 GB each).
    option(RAC3_LEVELS_FOLDED "Compile the levels' shared functions once (OFF, testing: every level's own unit)" ON)
    set(RAC3_LEVEL_UNITS "" CACHE INTERNAL "")
    set(_rac3_core_gen "")
    set(_rac3_fold "")
    foreach(_f IN LISTS _rac3_gen_files)
        if(_f MATCHES "/game/level/fold/fold_(shared|level)")
            list(APPEND _rac3_fold "${_f}")
        elseif(_f MATCHES "/game/level/fold/")
            if(RAC3_LEVELS_FOLDED)  # (fold_select.cpp: the level's table in use, which the dispatcher sets)
                list(APPEND _rac3_core_gen "${_f}")
            endif()
        elseif(_f MATCHES "/game/level/level[0-9]+\\.cpp$" AND RAC3_LEVELS_FOLDED)
            # (not compiled: the fold is made from it, and the VU0 copies below)
        elseif(_f MATCHES "/game/level/level([0-9]+)\\.cpp$" AND NOT CMAKE_MATCH_1 STREQUAL "1")
            set(_lv "rac3_level${CMAKE_MATCH_1}")
            add_library(${_lv} OBJECT "${_f}")
            target_link_libraries(${_lv} PRIVATE rac3_game)
            target_compile_options(${_lv} PRIVATE -g0)
            list(APPEND RAC3_LEVEL_UNITS ${_lv})
        elseif(_f MATCHES "/front2\\.cpp$")  # (the front end read back: as a level, reached by the dispatcher alone)
            add_library(rac3_front2 OBJECT "${_f}")
            target_link_libraries(rac3_front2 PRIVATE rac3_game)
            target_compile_options(rac3_front2 PRIVATE -g0)
            list(APPEND RAC3_LEVEL_UNITS rac3_front2)
        else()
            list(APPEND _rac3_core_gen "${_f}")
        endif()
    endforeach()
    if(RAC3_LEVELS_FOLDED)
        add_library(rac3_levels OBJECT ${_rac3_fold})
        target_link_libraries(rac3_levels PRIVATE rac3_game)
        target_compile_options(rac3_levels PRIVATE -g0)
        list(APPEND RAC3_LEVEL_UNITS rac3_levels)
        target_compile_definitions(rac3_game PRIVATE RAC3_LEVELS_FOLDED=1)
    endif()
    set(RAC3_LEVEL_UNITS "${RAC3_LEVEL_UNITS}" CACHE INTERNAL "the levels' object libraries (src/game/CMakeLists.txt)")
    target_sources(rac3_game PRIVATE ${_rac3_core_gen})
    # the generated units are the original game's code as it was: their warnings (unused labels and parameters, the register
    # copies' memcpy) are the translation's, not ours, and only bury the port's own in a setup's log (rac3 issue 22)
    set_source_files_properties(${_rac3_gen_files} PROPERTIES COMPILE_OPTIONS -w)
    # (M25, every level since M30b) each level's hottest VU0 routines copied from its own unit, their macro ops on a copy of VU0's
    # registers (tools/vu0local/gen_vu0l.py, made here at build time from the generated units, never kept: src/perf/vu0l.h; the
    # level's roots found through its map), and the host's side of them. Level 1's copy is a source of rac3_game (as since M25); the
    # others and their index are an object library of their own (rac3_vu0l, linked into the game's executable whole, without debug
    # information as the units): neither is a source of a level's object library, nor changes rac3_game's flags, so a copy made
    # again rebuilds that copy alone, never a level unit. The pose (0x439e00) on level 1 only (the hand port's, M30a, everywhere).
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_rac3_vu0l_dir "${CMAKE_BINARY_DIR}/generated_vu0l")
    set(_rac3_vu0l_roots 439e00,437b48,4a0830,4af6d0,4a2198,4adbc0,405768,45e810,402830)
    set(_rac3_vu0l_roots_n 437b48,4a0830,4af6d0,4a2198,4adbc0,405768,45e810,402830)
    set(_rac3_vu0l_map "${RAC3_GENERATED_SRC}/game/level/level_map_data.cpp")
    set(_rac3_vu0l_levels "")
    set(_rac3_vu0l_srcs "")
    foreach(_f IN LISTS _rac3_gen_files)
        if(NOT _f MATCHES "/game/level/level([0-9]+)\\.cpp$")
            continue()
        endif()
        set(_n ${CMAKE_MATCH_1})
        set(_o "${_rac3_vu0l_dir}/vu0l_lv${_n}.cpp")  # (not "level<n>.cpp": tools/native/gate.sh reads such objects as level units)
        if(_n STREQUAL "1")
            set(_args "${_f}" lv1 "${_o}" ${_rac3_vu0l_roots})
            set(_deps "${_f}")
        else()
            set(_args "${_f}" lv${_n} "${_o}" ${_rac3_vu0l_roots_n} "${_rac3_vu0l_map}" ${_n})
            set(_deps "${_f}" "${_rac3_vu0l_map}")
            list(APPEND _rac3_vu0l_srcs "${_o}")
        endif()
        add_custom_command(OUTPUT "${_o}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_rac3_vu0l_dir}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py" ${_args}
            DEPENDS ${_deps} "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py"
            COMMENT "Level ${_n}'s VU0 routines copied onto a copy of VU0's registers (tools/vu0local/gen_vu0l.py)" VERBATIM)
        list(APPEND _rac3_vu0l_levels ${_n})
    endforeach()
    set(_rac3_vu0l_index "${_rac3_vu0l_dir}/vu0l_index.cpp")
    add_custom_command(OUTPUT "${_rac3_vu0l_index}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_rac3_vu0l_dir}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py" --index "${_rac3_vu0l_index}" ${_rac3_vu0l_levels}
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0l.py" "${_rac3_gen_list}"
        COMMENT "The index of the levels' VU0 copies (tools/vu0local/gen_vu0l.py)" VERBATIM)
    target_sources(rac3_game PRIVATE "${_rac3_vu0l_dir}/vu0l_lv1.cpp" "${CMAKE_SOURCE_DIR}/src/perf/vu0l.cpp")
    add_library(rac3_vu0l OBJECT ${_rac3_vu0l_srcs} "${_rac3_vu0l_index}")
    set_source_files_properties(${_rac3_vu0l_srcs} "${_rac3_vu0l_index}" "${_rac3_vu0l_dir}/vu0l_lv1.cpp" PROPERTIES COMPILE_OPTIONS -w)
    target_link_libraries(rac3_vu0l PRIVATE rac3_game)
    target_compile_options(rac3_vu0l PRIVATE -g0)
    # the pose 0x439e00 from the engine on every level (src/perf/pose.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/pose.cpp")
    # the mobys' lists and places, which the folded levels call (src/perf/mobys.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/mobys.cpp")
    target_link_libraries(rac3_game PUBLIC rac::math rac::moby rac::anim rac::logic)
    # (M29a) the world passes' culls by hand on every level (src/perf/world_cull.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/world_cull.cpp" "${CMAKE_SOURCE_DIR}/src/perf/world_shrub_hand.cpp"
                                     "${CMAKE_SOURCE_DIR}/src/perf/world_tfrag_hand.cpp"
                                     "${CMAKE_SOURCE_DIR}/src/perf/world_tie_hand.cpp")
    # (M54) tfrag's lighting 0x4aec50 by hand on every level, at M54's hook point and the draw frame's step 1 (src/perf/tfrag_light.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/tfrag_light.cpp" "${CMAKE_SOURCE_DIR}/src/perf/tfrag_light_hand.cpp")
    # (M55) the ties' lighting 0x4b3368 by hand on every level, at the draw frame's step 2 (src/perf/tie_light.h)
    target_sources(rac3_game PRIVATE "${CMAKE_SOURCE_DIR}/src/perf/tie_light.cpp" "${CMAKE_SOURCE_DIR}/src/perf/tie_light_hand.cpp")
    # (M28a) the VU1 programs that had no port, ported at build time from the game image by the generators' translators
    # (tools/vu1local/gen_vu1l.py; outside tools/codegen/, so the generated code's fingerprint stays; never kept), registered
    # by vu/vu_programs.cpp
    set(_rac3_vu1l_dir "${CMAKE_BINARY_DIR}/generated_vu1l")
    set(_rac3_vu1l_out "${_rac3_vu1l_dir}/vu1l_programs.cpp" "${_rac3_vu1l_dir}/vu1l_core_116078.cpp" "${_rac3_vu1l_dir}/vu1l_core_116078_fast.cpp")
    add_custom_command(OUTPUT ${_rac3_vu1l_out}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu1local/gen_vu1l.py" "${_rac3_vu1l_dir}"
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/vu1local/gen_vu1l.py" "${CMAKE_SOURCE_DIR}/assets/dumps/rac3_main.bin"
                "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu2cpp.py" "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu2cpp_fast.py"
                "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu_micro.py" "${CMAKE_SOURCE_DIR}/tools/codegen/image.py"
        COMMENT "The VU1 programs with no port, ported at build time (tools/vu1local/gen_vu1l.py)" VERBATIM)
    target_sources(rac3_game PRIVATE ${_rac3_vu1l_out})
    # (M39) VU0's sets of FMAC operations (the tie pass's 0xd4, the 0xc9 beside it) as clean runs, ported at build time from the
    # game image with tools/codegen's fast translator as it is (tools/vu0local/gen_vu0d.py; src/perf/vu0d.h; never kept),
    # registered by vu/vu_programs.cpp ahead of the generated fast forms
    set(_rac3_vu0d_out "${CMAKE_BINARY_DIR}/generated_vu0d/vu0d_sets.cpp")
    add_custom_command(OUTPUT ${_rac3_vu0d_out}
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0d.py" "${CMAKE_BINARY_DIR}/generated_vu0d"
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/vu0local/gen_vu0d.py" "${CMAKE_SOURCE_DIR}/assets/dumps/rac3_main.bin"
                "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu2cpp.py" "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu2cpp_fast.py"
                "${CMAKE_SOURCE_DIR}/engine/tools/codegen/vu_micro.py" "${CMAKE_SOURCE_DIR}/tools/codegen/image.py"
        COMMENT "VU0's sets of FMAC operations as clean runs, ported at build time (tools/vu0local/gen_vu0d.py)" VERBATIM)
    target_sources(rac3_game PRIVATE ${_rac3_vu0d_out})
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
