# src/game/ — the port: every function ports one function of the original (`// orig: 0xADDR`, docs/overview.md).
# Nothing here may include src/_devtools/.
add_library(rac3_game STATIC
    loader/loader.cpp
    loader/loader_entry.cpp
    core/crt0.cpp
    dispatch.cpp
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
    ovl/options_page.cpp
    ovl/gui_pages.cpp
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
    target_sources(rac3_game PRIVATE ${_rac3_gen_files})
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
