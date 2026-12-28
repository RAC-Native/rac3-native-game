cmake_minimum_required(VERSION 3.20)
project(rac3-native VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# (a Debug build runs many times slower than the game needs)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    message(FATAL_ERROR "rac3-native builds with GCC or clang; this is ${CMAKE_CXX_COMPILER_ID}.")
endif()

add_compile_options(-Wall -Wextra -Wpedantic)
# the game's code runs with the host FPU rounding toward zero (runtime/ee/ps2_fpu.h): no folding or
# moving of float operations that assumes round-to-nearest, and no a * b + c fused into one rounding
add_compile_options(-frounding-math -ffp-contract=off)
# the emulated memory is read and written through several types (Vec4 floats, 32-bit words, bytes): no type-based
# alias analysis, which lets the optimizer reorder or drop those accesses
add_compile_options(-fno-strict-aliasing)
# AArch64 (macOS on Apple silicon): the x86 intrinsics of the hand-written SIMD through sse2neon (cmake/arm/immintrin.h)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$")
    set(RAC3_ARM64 ON)
    include_directories(BEFORE ${CMAKE_SOURCE_DIR}/cmake/arm)
    add_compile_options(-Wno-ignored-attributes)
    set(RAC_KNOB_VU_SSE2NEON 1)
endif()

if(WIN32)
    enable_language(RC)  # (the program's manifest: src/platform/win32/)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-Wa,-mbig-obj)
    endif()
endif()

if(ANDROID)
    find_package(SDL3 REQUIRED CONFIG)
else()
    find_package(OpenGL REQUIRED)
endif()

# ---- third-party libraries (THIRD_PARTY_NOTICES.md) ----
# kept in third_party/: glad (a generated loader), 989snd (OpenGOAL's, adapted), gamecontrollerdb (data)
add_subdirectory(third_party/glad EXCLUDE_FROM_ALL)
add_subdirectory(third_party/989snd EXCLUDE_FROM_ALL)
# downloaded at configure time: GLFW, GLM, Dear ImGui, miniaudio
include(cmake/dependencies.cmake)

# ---- engine/ : rac-engine, the engine the native ports share (a git submodule, pinned; its docs/DESIGN.md). It is added
# after the compile options above, so its targets get them (it adds none of its own), and its modules are linked PRIVATE by
# the program and the host libraries, never by the game's or the levels' units. RAC3's description: ----
set(RAC_GAME_ID 3)
set(RAC_GAME_NAME rac3)
set(RAC_GAME_APP_NAME rac3-native)
set(RAC_GAME_ENV_PREFIX RAC3_)  # (every variable the engine reads keeps its RAC3_ name: RAC_ENV("DUALSENSE_OUT"))
set(RAC_GAME_NAMESPACE rac3)
set(RAC_GAME_ENGINE_API 0)
# the engine release engine/ is pinned to (its tag, engine/CHANGELOG.md): the configure stops when they differ
set(RAC_GAME_ENGINE_VERSION 0.1.33)
if(ANDROID AND RAC_ENGINE_DIR)
    # The Android kits share the external engine checkout.
    set(RAC_GAME_ENGINE_VERSION 0.1.34)
endif()
set(RAC_GAME_TRACE_ID 3)  # (A3: the behaviour trace's header word)
set(RAC_GAME_REQUIRED_OPTIONS -frounding-math -ffp-contract=off -fno-strict-aliasing)  # (checked by the engine)
set(RAC_GAME_RENDERER_ROW "Options > Graphics > Renderer")  # (A2: the log's words when the GPU is lost)
# (A2: the profiler's stages, workers and counters; RAC3's own code finds the file by src/ on its include path)
set(RAC_GAME_PROFILER_ZONES ${CMAKE_CURRENT_SOURCE_DIR}/src/rac_game/profiler_zones.def)
# (the knobs, RAC3's behaviour where rac1-native-game's differs: the engine's src/rac/<module>/CMakeLists.txt)
set(RAC_KNOB_COROUTINE 0)          # (the game's coroutine: ucontext; Windows: the fiber resumed from the thread that started it)
if(APPLE OR ANDROID)
    set(RAC_KNOB_COROUTINE 1)      # (macOS: the engine's hand-written switch; ucontext is deprecated there)
endif()
set(RAC_KNOB_WIN32_THREAD_LIST 0)  # (Windows: the profiler's thread list a system snapshot at each sample)
set(RAC_KNOB_JOBS_ONE_CALLER 0)    # (the job pool: no mutex for two callers at once)
set(RAC_KNOB_VU_OPERAND_STALLS 1)  # (the VU's operand stalls count for Q, P and the flags, as in the generated ports: tools/codegen/vu_timing.py)
set(RAC_KNOB_VK_GPU_CHOICE 1)      # (Options > Display > GPU, RAC3_GPU=<a number, a part of the name>: the GPU that draws)
set(RAC_KNOB_VK_RAY_TRACING 0)     # (the device's ray queries left off: RAC3 has no Water Reflections)
if(ANDROID)
    # Mali-G720 stops updating the first world during indirect draws without buffer bounds checks.
    set(RAC_KNOB_VK_ROBUST_BUFFER_ACCESS 1)
endif()
set(RAC_KNOB_VK_GPU_DEVICE 1)      # (the engine's renderers on rac::vk's device: what casts into the sun's maps, src/render/sun_casters.cpp)
# (Windows: the Direct3D 12 renderer beside Vulkan, Options > Graphics > Renderer or RAC3_RENDERER=d3d12, the engine's docs/d3d12.md.
# RAC3_D3D12: AUTO, without dxc built without its shaders and never starting; REQUIRED, no dxc an error; OFF, left out)
if(WIN32)
    set(RAC3_D3D12 AUTO CACHE STRING "the Direct3D 12 renderer: AUTO (no shaders without dxc), REQUIRED (no dxc: an error) or OFF")
    set_property(CACHE RAC3_D3D12 PROPERTY STRINGS AUTO REQUIRED OFF)
    if(NOT RAC3_D3D12 STREQUAL "OFF")
        # (what the layer and ImGui's DX12 backend use that an old MinGW-w64's headers have not: Ubuntu 24.04's, 11)
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles("
            #include <windows.h>
            #include <d3d12.h>
            #include <dxgi1_6.h>
            int main() {
                PFN_D3D12_SERIALIZE_ROOT_SIGNATURE serialize = nullptr;
                ID3D12GraphicsCommandList5* list = nullptr;
                ID3D12DeviceRemovedExtendedData* dred = nullptr;
                ID3D12InfoQueue* queue = nullptr;
                IDXGIFactory6* factory = nullptr;
                D3D12_FEATURE_DATA_D3D12_OPTIONS6 options = {};
                D3D12_RAYTRACING_INSTANCE_DESC instance = {};
                (void)serialize; (void)list; (void)dred; (void)queue; (void)factory; (void)options; (void)instance;
                return D3D12_RAYTRACING_TIER_1_1 + D3D_SHADER_MODEL_6_6 + D3D12_SHADING_RATE_2X2;
            }" RAC3_D3D12_HEADERS)
        # (and an engine whose layer has the commands RAC3 records beyond RAC1's, a register for every push constant block and
        # set_start_shaders, the last of the three to come: later than v0.1.26)
        set(_rac3_d3d12_layer ${CMAKE_CURRENT_SOURCE_DIR}/engine)
        if(RAC_ENGINE_DIR)
            set(_rac3_d3d12_layer ${RAC_ENGINE_DIR})
        endif()
        set(_rac3_d3d12_draws "")
        if(EXISTS ${_rac3_d3d12_layer}/src/rac/vk/d3d12/d3d12_host.h)
            file(STRINGS ${_rac3_d3d12_layer}/src/rac/vk/d3d12/d3d12_host.h _rac3_d3d12_draws REGEX "^void set_start_shaders")
        endif()
        if(NOT _rac3_d3d12_draws)
            if(RAC3_D3D12 STREQUAL "REQUIRED")
                message(FATAL_ERROR "RAC3_D3D12=REQUIRED: this engine's Direct3D 12 layer cannot draw RAC3 (it needs an engine later than v0.1.26).")
            endif()
            message(STATUS "Direct3D 12: this engine's layer cannot draw RAC3 yet - left out")
        elseif(RAC3_D3D12_HEADERS)
            set(RAC_KNOB_VK_D3D12 1)
        elseif(RAC3_D3D12 STREQUAL "REQUIRED")
            message(FATAL_ERROR "RAC3_D3D12=REQUIRED: this compiler's Direct3D 12 headers are too old (MinGW-w64 12 or later).")
        else()
            message(STATUS "Direct3D 12: this compiler's headers are too old - left out")
        endif()
    endif()
endif()
# The movies' MPEG-2 pictures (the engine's ps2 group movie, its form rac3: engine docs/a5-gs-movie.md): FFmpeg's libavcodec
# when pkg-config finds it (optional), the target ffmpeg_avcodec the engine links (RAC_KNOB_MOVIE_DECODER: 1 when it exists).
# Without it the game's player finds a movie that cannot be opened.
option(RAC3_MOVIES "Decode the game's movies with libavcodec when found" ON)
if(ANDROID AND RAC3_MOVIES)
    # The engine decodes PSS video on ARM64 without a host FFmpeg installation.
    set(RAC_KNOB_MOVIE_DECODER 2)
elseif(RAC3_MOVIES)
    find_package(PkgConfig QUIET)
    # (Windows, an ' in the folder's path (C:/Users/O'Neil): pkg-config does not escape it, and its flags come out empty)
    if(PkgConfig_FOUND AND NOT (WIN32 AND "${CMAKE_SOURCE_DIR}${CMAKE_CXX_COMPILER}" MATCHES "'"))
        pkg_check_modules(RAC3_AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
        # (a Homebrew FFmpeg when the system has no development files for it)
        if(NOT RAC3_AVCODEC_FOUND AND NOT CMAKE_CROSSCOMPILING AND EXISTS "/home/linuxbrew/.linuxbrew/lib/pkgconfig/libavcodec.pc")
            set(ENV{PKG_CONFIG_PATH} "/home/linuxbrew/.linuxbrew/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
            pkg_check_modules(RAC3_AVCODEC QUIET IMPORTED_TARGET libavcodec libavutil)
        endif()
    endif()
    if(APPLE AND NOT RAC3_AVCODEC_FOUND)
        # (macOS: Homebrew's ffmpeg, which can be there without pkg-config)
        find_path(RAC3_AVCODEC_INCLUDE libavcodec/avcodec.h PATHS /opt/homebrew/include /usr/local/include)
        find_library(RAC3_AVCODEC_LIB avcodec PATHS /opt/homebrew/lib /usr/local/lib)
        find_library(RAC3_AVUTIL_LIB avutil PATHS /opt/homebrew/lib /usr/local/lib)
        if(RAC3_AVCODEC_INCLUDE AND RAC3_AVCODEC_LIB AND RAC3_AVUTIL_LIB)
            message(STATUS "Movies: libavcodec at ${RAC3_AVCODEC_LIB}")
            add_library(ffmpeg_avcodec INTERFACE)
            target_include_directories(ffmpeg_avcodec SYSTEM INTERFACE ${RAC3_AVCODEC_INCLUDE})
            target_link_libraries(ffmpeg_avcodec INTERFACE ${RAC3_AVCODEC_LIB} ${RAC3_AVUTIL_LIB})
        endif()
    endif()
    if(RAC3_AVCODEC_FOUND)
        message(STATUS "Movies: libavcodec ${RAC3_AVCODEC_libavcodec_VERSION}")
        add_library(ffmpeg_avcodec INTERFACE)
        target_link_libraries(ffmpeg_avcodec INTERFACE PkgConfig::RAC3_AVCODEC)
    elseif(WIN32 AND NOT CMAKE_CROSSCOMPILING AND NOT TARGET ffmpeg_avcodec)
        # (without pkg-config: FFmpeg's headers and libraries where the compiler looks for its own)
        find_path(RAC3_AVCODEC_INCLUDE_DIR libavcodec/avcodec.h)
        find_library(RAC3_AVCODEC_LIBRARY avcodec)
        find_library(RAC3_AVUTIL_LIBRARY avutil)
        if(RAC3_AVCODEC_INCLUDE_DIR AND RAC3_AVCODEC_LIBRARY AND RAC3_AVUTIL_LIBRARY)
            message(STATUS "Movies: libavcodec (${RAC3_AVCODEC_LIBRARY})")
            set(RAC3_AVCODEC_FOUND 1)
            add_library(ffmpeg_avcodec INTERFACE)
            target_include_directories(ffmpeg_avcodec SYSTEM INTERFACE ${RAC3_AVCODEC_INCLUDE_DIR})
            target_link_libraries(ffmpeg_avcodec INTERFACE ${RAC3_AVCODEC_LIBRARY} ${RAC3_AVUTIL_LIBRARY})
        else()
            message(STATUS "Movies: libavcodec not found: the game's movies are skipped")
        endif()
    elseif(NOT TARGET ffmpeg_avcodec)
        message(STATUS "Movies: libavcodec not found (pkg-config): the game's movies cannot be opened")
    endif()
endif()
set(RAC_GAME_PS2_GROUPS xgkick ee_memory ee_interp vu_interp vu0 sif gs_state=rac3 ee_hw=rac3 ee_kernel=rac3 vu1=rac3 iop=rac3 movie=rac3 gs_emu=rac3 disc=rac3 world memcard padlib dispatch boot_loader)  # (A5: the engine's PS2 definitions RAC3 takes, engine docs/a5.md "Groups")
# The engine's opt-in modules RAC3 takes, one a line with what it is for (branches that add one each then merge easily)
set(RAC_GAME_OPT_IN
    content    # the mods: runtime/kernel/mods.cpp, M8 of its docs/modding.md
    formats    # the levels' decoders
    math       # the vector maths, which collision, moby and anim need
    collision  # the queries: src/perf/collision.h
    moby       # the mobys' lists: src/perf/mobys.h
    anim       # the joints' poses: src/perf/pose.h
    control    # the Modern control style
    input      # keyboard, mouse and gamepads to the pad: src/host/game_input.h
    ui         # the mouse in the full-screen menus: src/host/menu_mouse.cpp
    look       # the levels' light files, the materials: src/render/mrp_lighting.cpp, mrp_materials.cpp
    scene      # what casts into the sun's maps, with level: src/render/sun_casters.cpp
    level
    skin       # what Ratchet wears: src/render/skins.cpp
    mods       # the mods' list, choices and page: src/enhance/mods_page.cpp
    games      # where the earlier games' saves are
    kept       # the settings kept with each save
    progress   # the launcher's progress.json
    ps2_card   # the saves to and from PS2 memory cards
    crash      # a crash's report and message
    safe_start # the question at the start after a crash
    glyphs     # that question's letters and buttons
)
# ---- online play (docs/online-mp.md step A, testing): src/net/online.h over the engine's opt-in module net, taken only when ON ----
option(RAC3_NET "testing: online play, step A (src/net/online.h; needs an engine with the module net)" OFF)
if(RAC3_NET)
    list(APPEND RAC_GAME_OPT_IN net)
endif()
# (local engine work: -DRAC_ENGINE_DIR=<a rac-engine checkout> instead of the submodule; tools/native/gate.sh refuses it)
set(RAC_ENGINE_DIR "" CACHE PATH "a rac-engine checkout to build instead of the submodule engine/ (local engine work only)")
if(RAC_ENGINE_DIR)
    add_subdirectory(${RAC_ENGINE_DIR} engine)
elseif(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/engine/CMakeLists.txt)
    add_subdirectory(engine)
else()
    message(FATAL_ERROR "engine/ (the submodule rac-engine) is empty: git submodule update --init (./setup.sh does it)")
endif()

# ---- the operating system: the engine's rac::platform (A1; engine/src/rac/platform, its docs/DESIGN.md section 7). rac3_platform
# keeps the name for the targets that link it: src/ on the include path (src/platform/platform.h forwards to the engine's) and
# the engine's library at the link only ($<LINK_ONLY:>), so the engine's include path never reaches the game's units (rac3_game
# and the levels link it through rac3_runtime: their flags stay as they were). A target that includes platform.h outside them
# links rac::platform PRIVATE. The Windows manifest stays here: src/platform/win32/ ----
add_library(rac3_platform INTERFACE)
target_include_directories(rac3_platform INTERFACE src)
target_link_libraries(rac3_platform INTERFACE $<LINK_ONLY:rac::platform>)

# ---- (M23) the Vulkan renderer (docs/vulkan.md): its context is the engine's rac::vk (A2; runtime/vk/vk_context.h forwards), its
# shaders are here, rac3_vk: GLSL in tools/gen_vk_shaders.py compiled to SPIR-V at build time by glslc (shaderc, the Vulkan SDK)
# or glslangValidator, with Python (main.cpp tells the engine when there are none). RAC3_VULKAN: AUTO (a bare cmake: without a compiler the shaders are left out and the renderer never starts, OpenGL only)
# or REQUIRED (no compiler: an error). Nothing generated is kept in the repository. A library of its own, linked PRIVATE by
# runtime/ and the program: its definitions (VK_NO_PROTOTYPES, the include paths) never reach the game's units ----
set(RAC3_VULKAN AUTO CACHE STRING "the Vulkan renderer's shaders: AUTO (left out without glslc) or REQUIRED (no glslc: an error)")
set_property(CACHE RAC3_VULKAN PROPERTY STRINGS AUTO REQUIRED)
find_program(RAC3_GLSLC NAMES glslc glslangValidator DOC "the GLSL to SPIR-V compiler for the Vulkan renderer")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(RAC3_VK_SHADERS_DIR ${CMAKE_BINARY_DIR}/generated_vk)
set(RAC3_VK_SHADERS_CPP ${RAC3_VK_SHADERS_DIR}/vk_shaders.cpp)
set(_rac3_vk_compiler "")
if(RAC3_GLSLC)
    set(_rac3_vk_compiler ${RAC3_GLSLC})
endif()
# (the compiler chosen, in a stamp the shaders depend on: a build configured without glslc, then configured again once it is
# installed, makes the shaders again)
set(RAC3_VK_COMPILER_STAMP ${RAC3_VK_SHADERS_DIR}/compiler.txt)
# (the modules' shader files beside it: tools/gen_vk_shaders_<module>.py)
file(GLOB _rac3_vk_shader_parts CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders_*.py)
# (and the C++ files whose OpenGL GLSL those parts read and put in Vulkan's form: tools/gen_vk_shaders_world.py)
set(_rac3_vk_glsl_sources src/render/mrp_world_renderer.cpp src/render/mrp_tfrag_gpu.cpp src/render/mrp_moby_renderer.cpp
    src/render/mrp_lighting.cpp src/render/mrp_materials.cpp src/render/mrp_particles.cpp src/render/mrp_fxaa.cpp src/mrp/mrp_batch.cpp)
list(TRANSFORM _rac3_vk_glsl_sources PREPEND ${CMAKE_SOURCE_DIR}/)
# (and the engine's: the lights' and the materials' GLSL of rac::look)
if(RAC_ENGINE_DIR)
    get_filename_component(_rac3_engine_src "${RAC_ENGINE_DIR}/src" ABSOLUTE BASE_DIR ${CMAKE_BINARY_DIR})
else()
    set(_rac3_engine_src ${CMAKE_SOURCE_DIR}/engine/src)
endif()
if(ANDROID)
    target_include_directories(glfw PRIVATE "${_rac3_engine_src}")
endif()
list(APPEND _rac3_vk_glsl_sources ${_rac3_engine_src}/rac/look/look_glsl.py ${_rac3_engine_src}/rac/look/light_glsl.h ${_rac3_engine_src}/rac/look/material_glsl.h
    ${_rac3_engine_src}/rac/look/glsl.h
    ${_rac3_engine_src}/rac/scene/shaders/model_light.glsl)
# (and for OpenGL the engine's model_light.glsl as a string: mrp_world_renderer.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_rac3_engine_src}/rac/scene/shaders/model_light.glsl)
file(READ ${_rac3_engine_src}/rac/scene/shaders/model_light.glsl _rac3_model_light)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated_glsl/model_light_glsl.inc CONTENT "R\"GLSL(@_rac3_model_light@)GLSL\"\n" @ONLY)
file(MAKE_DIRECTORY ${RAC3_VK_SHADERS_DIR})
file(CONFIGURE OUTPUT ${RAC3_VK_COMPILER_STAMP} CONTENT "${_rac3_vk_compiler}\n")
add_custom_command(
    OUTPUT ${RAC3_VK_SHADERS_CPP} ${RAC3_VK_SHADERS_DIR}/runtime/vk/vk_shaders.h
    COMMAND ${CMAKE_COMMAND} -E env RAC_ANDROID_SHADERS=$<BOOL:${ANDROID}> ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${RAC3_VK_SHADERS_DIR} "${_rac3_vk_compiler}" "${_rac3_engine_src}"
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${_rac3_vk_shader_parts} ${_rac3_vk_glsl_sources} ${RAC3_VK_COMPILER_STAMP}
    COMMENT "Vulkan shaders (tools/gen_vk_shaders.py)"
    VERBATIM)
if(NOT RAC3_GLSLC)
    if(RAC3_VULKAN STREQUAL "REQUIRED")
        message(FATAL_ERROR "The Vulkan renderer's shaders need glslc (or glslangValidator), not found. Install it: "
            "Debian / Ubuntu: glslc (older releases: glslang-tools); Fedora: glslc; Arch: shaderc. Then configure again "
            "(or -DRAC3_VULKAN=AUTO to build without them: OpenGL only).")
    endif()
    message(STATUS "Vulkan renderer: no glslc / glslangValidator found - built without its shaders (OpenGL only)")
endif()
add_custom_target(rac3_vk_shaders DEPENDS ${RAC3_VK_SHADERS_CPP})
# (the engine's own renderers' shaders, for what casts into the sun's maps: src/render/sun_casters.cpp. glslc alone makes them; without
# it only what the frame draws casts)
set(RAC3_NATIVE_CASTERS OFF)
if(RAC3_GLSLC)
    get_filename_component(_rac3_glslc_name ${RAC3_GLSLC} NAME_WE)
    if(_rac3_glslc_name STREQUAL "glslc")
        rac_engine_scene_shaders(${RAC3_GLSLC})
        set(RAC3_NATIVE_CASTERS ON)
    endif()
endif()
add_library(rac3_vk STATIC ${RAC3_VK_SHADERS_CPP})
target_include_directories(rac3_vk PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${RAC3_VK_SHADERS_DIR})
target_link_libraries(rac3_vk PUBLIC volk glfw imgui)
add_dependencies(rac3_vk rac3_vk_shaders)

# ---- the Direct3D 12 renderer's shaders (Windows; the engine's docs/d3d12.md; RAC3_D3D12 above): made from the Vulkan renderer's GLSL
# when the game is built, by tools/gen_d3d12_shaders.py with the engine's tools/d3d12/gen_shaders.py (glslc, SPIRV-Cross, then
# DXC: Microsoft's DirectXShaderCompiler, which engine/tools/rac_setup/windows/toolchain.ps1 puts in .toolchain/dxc/) ----
if(RAC_KNOB_VK_D3D12)
    set(_rac3_d3d12_required "")
    if(RAC3_D3D12 STREQUAL "REQUIRED")
        set(_rac3_d3d12_required REQUIRED)
    endif()
    rac_vk_d3d12_shaders(rac3_vk SCRIPT ${CMAKE_SOURCE_DIR}/tools/gen_d3d12_shaders.py
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_vk_shaders.py ${_rac3_vk_shader_parts} ${_rac3_vk_glsl_sources}
        DXC_HINTS ${CMAKE_SOURCE_DIR}/.toolchain/dxc/bin/x64
        ${_rac3_d3d12_required})
    target_compile_definitions(rac3_vk PUBLIC RAC3_HAVE_D3D12=1)
    target_sources(imgui PRIVATE ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp)
    # (testing, not in the game: every pipeline made on this machine's device, docs/vulkan.md)
    add_executable(rac3-d3d12-pipelines EXCLUDE_FROM_ALL tests/d3d12/pipelines.cpp)
    target_link_libraries(rac3-d3d12-pipelines PRIVATE rac3_vk rac::vk)
    if(MINGW)
        target_link_options(rac3-d3d12-pipelines PRIVATE -static)
    endif()
    target_link_libraries(imgui PUBLIC d3d12 dxgi d3dcompiler)  # (ImGui's DX12 backend compiles its two shaders with d3dcompiler_47, part of Windows)
endif()

# ---- runtime/ : the PS2 hardware layer only (EE / VU / GS), no game logic ----
add_library(rac3_runtime STATIC
    runtime/kernel/mods.cpp  # (M8 of the engine's docs/modding.md: the mods' builds through rac::content)
    runtime/gs/gs_draw.cpp
)
target_include_directories(rac3_runtime PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3_runtime PUBLIC rac3_platform glad glfw glm_headers $<$<NOT:$<BOOL:${ANDROID}>>:OpenGL::GL> opengoal_989snd)
target_link_libraries(rac3_runtime PUBLIC rac::ps2)  # (A4: the PS2 runtime, rac/ps2: its headers for runtime/ and every unit that reaches them - the game, the levels, the tools - and its EE thread and timer)
# (online play's game clock, src/host/session_clock.cpp: the engine's rac3 iop form calls iop_clock_net(), so every program
# that links that form (rac3-native, ovl_oracle...) needs it; a library of its own linked by rac_ps2 (in rac3_runtime the
# static link order leaves it undefined). 0 offline: docs/online-mp.md 9)
add_library(rac3_session_clock STATIC src/host/session_clock.cpp)
target_link_libraries(rac_ps2 PRIVATE rac3_session_clock)
target_link_libraries(rac3_runtime PRIVATE rac::platform)  # (A1: the engine's include path for runtime/'s own .cpp files, never its users')
target_link_libraries(rac3_runtime PRIVATE rac::content rac::mods)  # (the mods: runtime/kernel/mods.cpp)
# (M23: the GS replica's drawing with Vulkan, gs_draw.cpp; PRIVATE: nothing of it reaches the game's units' flags. A2: the device
# context and the profiler are the engine's)
target_link_libraries(rac3_runtime PRIVATE rac3_vk rac::vk rac::profiler)


# ---- src/formats/ : decoders for the game's file formats (the level container and core; docs/formats/level-core.md).
# Host code for the setup's export and the dev tools; not linked by the game ----
add_library(rac3_formats STATIC
    src/formats/level_container.cpp
    src/formats/level_core.cpp
    src/formats/moby_mrp.cpp
    src/formats/generated_pack.cpp  # (the setup's assets loose or from their pack, assets/generated/mrp.pack)
)
target_include_directories(rac3_formats PUBLIC src)
target_link_libraries(rac3_formats PUBLIC rac3_platform rac::formats)  # (the decoders RAC3 shares with the other games: the engine's)
# (A1: MappedFile is the engine's, rac/io/mapped_file.h; its include path for the decoders' own .cpp files only: the setup's
# exporters, which link this and compile generated VU units of their own, keep their flags; src/io/mapped_file.h)
target_link_libraries(rac3_formats PRIVATE rac::io rac::content)

# ---- src/game/ : the game's code, ported (`// orig: 0xADDR`) ----
add_subdirectory(src/game)

# ---- src/_devtools/ : the debug menu, openly invented (decision 3); opens only with --debug-tools ----
option(RAC3_DEVTOOLS "Compile src/_devtools/ (the debug menu)" ON)
add_subdirectory(src/_devtools)

# ---- tests/oracle/ : the oracle (docs/oracle.md), for developers ----
option(RAC3_ORACLE "Build the oracle (tests/oracle: build/tests/ovl_oracle)" OFF)
if(RAC3_ORACLE)
    add_subdirectory(tests/oracle)
endif()

# ---- the program ----
set(RAC3_HOST_SOURCES
    src/host/main.cpp
    src/host/gs_display.cpp
    src/host/frame_pipe.cpp
    src/host/game_speed.cpp  # (Options > Display > Game Speed: where it applies)
    src/host/earlier_saves.cpp src/host/host_pad.cpp
    src/host/menu_mouse.cpp
    src/host/ee_run_state.cpp  # (what a stretch of code changes beside EE memory, saved and put back: port_check, the widened view)
    src/perf/collision.cpp  # (the collision queries from the engine, on every level; its docs/shared-collision.md)
    src/host/port_check.cpp  # (testing: the hand ports checked in place against the originals, RAC3_PORT_CHECK)
    src/host/crash_report.cpp  # (the crash report and its message, the engine's rac::crash; docs/native.md)
    src/host/behav_trace.cpp  # (M26, testing: the behaviour trace's fields, RAC3_BEHAV_TRACE; docs/native.md)
    src/game/bridge/guard.cpp  # (M26, testing: the bridge guard's RAC3 part, RAC3_BRIDGE_GUARD; docs/native.md)
    # src/mrp/ : the Modern Rendering Pipeline's host code (docs/mrp.md; decision 10: the world's and the mobys' skinning's
    # CPU references and their in-game checks, RAC3_WORLD_MRP_CHECK=1, RAC3_MRP_MOBY=2; the batches the GPU draws inside the GS
    # replica's order, mrp_batch.h: the shrubs, the mobys, the ties, the terrain; mrp_prof.h the VU1 starts timed). Outside
    # src/game/ (no original function; its headers are not the generators')
    src/mrp/mrp_asset_check.cpp
    src/mrp/moby_mrp.cpp
    src/mrp/moby_skin_ref.cpp
    src/mrp/moby_skin_simd.cpp
    src/mrp/moby_assets.cpp
    src/mrp/mrp_batch.cpp
    src/mrp/shrub_mrp.cpp
    src/mrp/moby_draw_mrp.cpp
    src/mrp/moby_trace.cpp
    src/mrp/moby_skin_mrp.cpp
    src/mrp/tie_mrp.cpp
    src/mrp/tie_trace.cpp
    src/mrp/tfrag_mrp.cpp
    src/mrp/mrp_prof.cpp
    src/mrp/mrp_switches.cpp
    src/mrp/frame_hooks.cpp
    # src/render/ : rac1-native-game's renderer (its src/game/render/), ported and adapted (docs/rendering.md, docs/renderer-port.md M4):
    # the world's scene walked on a private VU1, drawn from the setup's assets inside the GS replica's order
    src/render/mrp_world_scene.cpp
    src/render/mrp_world_renderer.cpp
    src/render/mrp_tfrag_gpu.cpp
    src/render/mrp_scene.cpp
    src/render/mrp_moby_renderer.cpp
    src/render/mrp_moby_normals.cpp
    src/render/render_view.cpp
    src/render/view_flight.cpp
    src/render/view_widen.cpp
    src/render/stage_ends.cpp  # (the vid-comics: the wide picture stops at the stage's ends)
    src/render/hud_wide.cpp
    src/render/view_lod.cpp
    src/render/mrp_lighting.cpp  # (M12: rac1's modern lighting, docs/lighting.md)
    src/render/sun_casters.cpp  # (what casts into the sun's maps out of the view, the engine's rac::level; docs/lighting.md)
    src/render/mrp_materials.cpp  # (rac1's Surface Detail through the engine's rac::look, docs/materials.md)
    src/render/skins.cpp  # (what Ratchet wears, through the engine's rac::skin, docs/skins.md)
    src/render/mrp_particles.cpp  # (M14: rac1's ambient particles, docs/particles.md)
    src/render/mrp_fxaa.cpp  # (Options > Display > Anti-Aliasing, docs/settings.md)
    src/enhance/graphics.cpp  # (M7: the Graphics settings, rac1's preferences; docs/settings.md)
    src/enhance/graphics_page.cpp  # (M7: the in-game Graphics page, src/game/ovl/gui_pages.h)
    src/enhance/advanced.cpp  # (M17: the Advanced page's global rows, advanced_options.txt; docs/settings.md)
    src/enhance/language.cpp  # (M17: the text language, console.txt, the five-language row; docs/settings.md)
    src/enhance/voice.cpp  # (M19: Voice apart from the text: the asset lookup's hook, the movies' track; docs/settings.md)
    src/enhance/bug_fixes.cpp  # (Bug Fixes: the original's own bugs, a switch each; docs/bug-fixes.md)
    src/enhance/fades.cpp  # (M19: Fades Original / Fast: the screen fade's hook; docs/settings.md)
    src/enhance/mods_page.cpp  # (Options > Mods; docs/mods.md)
    src/enhance/page_text.cpp  # (M20: our pages' texts in the five languages; docs/settings.md)
    src/enhance/controls.cpp  # (M21: the PC's next / previous weapon; docs/input.md)
    src/enhance/control_style.cpp  # (the Modern control style, R1: L2 aims on the game's lock-strafe; docs/input.md)
    src/enhance/first_agents.cpp  # (First Agents: the Agents of Doom's unused robot, from level 7 of the player's disc; docs/settings.md)
    src/enhance/corrected_texts.cpp  # (Corrected Texts: the PAL disc's corrections of the North American texts; docs/settings.md)
    src/enhance/corrected_texts_list.cpp  # (its allow-list: numbers only, generated by scratch/ct/gen_list.py)
    src/host/audio_out.cpp
    src/host/progress.cpp  # (the launcher's progress.json; docs/settings.md)
)
if(WIN32)
    list(APPEND RAC3_HOST_SOURCES src/platform/win32/rac3-native.rc)
endif()
if(ANDROID)
    add_library(rac3-native SHARED ${RAC3_HOST_SOURCES})
    # Exporters depend on the player's translated VU programs. Invoke them from
    # the locally linked library once the on-device build is complete.
    target_sources(rac3-native PRIVATE src/setup/world_export_tool.cpp src/setup/moby_export.cpp src/setup/world_trace.cpp)
    target_compile_definitions(rac3-native PRIVATE RAC_ANDROID_EXPORTERS=1)
    target_link_libraries(rac3-native PRIVATE android log SDL3::SDL3)
else()
    add_executable(rac3-native ${RAC3_HOST_SOURCES})
endif()
if(APPLE)
    # (the Vulkan loader and MoltenVK are Homebrew's: volk and GLFW open them by name, which dyld looks up in the rpaths)
    set_target_properties(rac3-native PROPERTIES BUILD_RPATH "/opt/homebrew/lib;/usr/local/lib")
endif()
include(cmake/UIAssets.cmake)

# Check embedded font geometry without a window or disc.
add_executable(rac3-font-test EXCLUDE_FROM_ALL tests/host/font_test.cpp)
target_include_directories(rac3-font-test PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR})
target_link_libraries(rac3-font-test PRIVATE imgui)

set_property(SOURCE src/host/ui_atlas.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
target_sources(rac3-native PRIVATE src/host/ui_atlas.cpp)
target_link_libraries(rac3-native PRIVATE rac3_runtime rac3_game rac3_formats rac3_vk miniaudio_headers ${CMAKE_DL_LIBS})
target_link_libraries(rac3-native PRIVATE rac::control)  # (the Modern control style's settings, rows and shots; docs/input.md)
target_link_libraries(rac3-native PRIVATE rac::kept)  # (the settings kept with each save; docs/settings.md)
target_link_libraries(rac3-native PRIVATE rac::pad)  # (A0: the gamepad's rumble and a DualSense's report, M21's, in the engine; docs/input.md)
target_link_libraries(rac3-native PRIVATE rac::platform rac::audio rac::vk)  # (A1: the OS, the mix's limiter; A2: the Vulkan device context)
target_link_libraries(rac3-native PRIVATE rac::skin stb_headers)  # (src/render/skins.cpp)
target_link_libraries(rac3-native PRIVATE rac::look)  # (the levels' light files, the materials' table and GLSL: src/render/mrp_lighting.cpp, mrp_materials.cpp)
if(RAC3_NATIVE_CASTERS)
    target_link_libraries(rac3-native PRIVATE rac::level rac::scene_shaders)
    target_compile_definitions(rac3-native PRIVATE RAC3_HAS_NATIVE_CASTERS=1)
endif()
target_link_libraries(rac3-native PRIVATE rac::collision rac::input rac::games)  # (src/host/earlier_saves.cpp; src/perf/collision.cpp; src/host/host_pad.cpp)
target_link_libraries(rac3-native PRIVATE rac::mods)  # (Options > Mods: src/enhance/mods_page.cpp)
target_link_libraries(rac3-native PRIVATE rac::progress)  # (src/host/progress.cpp)
target_link_libraries(rac3-native PRIVATE rac::ps2_card)  # (--save-list, --save-import, --save-export: src/host/main.cpp)
target_link_libraries(rac3-native PRIVATE rac::crash)  # (a crash's report and message: src/host/crash_report.cpp)
target_link_libraries(rac3-native PRIVATE rac::safe_start)  # (the question at the start after a crash: src/host/main.cpp, src/enhance/graphics.cpp)
target_compile_definitions(rac3-native PRIVATE RAC3_VERSION="${PROJECT_VERSION}")
target_link_libraries(rac3-native PRIVATE rac::ui)  # (the mouse in the full-screen menus: src/host/menu_mouse.cpp)
target_link_libraries(rac3-native PRIVATE rac::verify)  # (A3, testing: the behaviour trace's file, the bridge guard's core)
target_link_libraries(rac3-native PRIVATE rac::profiler rac::jobs)  # (A2: the frame profiler, RAC3_PROFILER_*; the job pool, which nothing calls yet)
target_link_libraries(rac3-native PRIVATE ${RAC3_LEVEL_UNITS})  # (the levels after level 1: src/game/CMakeLists.txt)
if(TARGET rac3_vu0l)
    target_link_libraries(rac3-native PRIVATE rac3_vu0l)  # (M30b: the levels' VU0 copies after level 1 and their index: src/game/CMakeLists.txt)
endif()
target_include_directories(rac3-native PRIVATE ${CMAKE_BINARY_DIR}/generated_glsl)  # (model_light_glsl.inc)
if(RAC3_DEVTOOLS)
    target_link_libraries(rac3-native PRIVATE rac3_devtools)
    target_compile_definitions(rac3-native PRIVATE RAC3_DEVTOOLS=1)
endif()
if(WIN32)
    # (the game's coroutine has its own 64 MB stack; the main thread's is the default)
    target_link_options(rac3-native PRIVATE -static)
endif()
# (online play, RAC3_NET above: its one source and the module; off, the program is as without them)
if(RAC3_NET)
    if(NOT TARGET rac::net)
        message(FATAL_ERROR "RAC3_NET needs an engine with the module net (rac-engine docs/online.md 9.23): -DRAC_ENGINE_DIR=<that checkout>")
    endif()
    target_sources(rac3-native PRIVATE src/net/online.cpp)
    target_link_libraries(rac3-native PRIVATE rac::net)
    target_compile_definitions(rac3-native PRIVATE RAC3_NET=1)
endif()

# ---- the setup's unpacker: the game's executable unpacked by the ported loader, for the code generators ----
# (tools/setup.py builds it first, configured with RAC3_NO_GENERATED, src/game/CMakeLists.txt: it links the loader only)
add_executable(rac3-unpack src/setup/unpack_game.cpp)
target_link_libraries(rac3-unpack PRIVATE rac3_runtime rac3_game)
if(WIN32)
    target_link_options(rac3-unpack PRIVATE -static)
    target_sources(rac3-unpack PRIVATE src/platform/win32/rac3-native.rc)  # (its manifest: paths in UTF-8, as the game)
endif()

# ---- the Bug Fixes' test (tests/bug_fixes/bug_fixes_test.cpp; no game data): only when asked for, --target rac3-bug-fixes-test ----
add_executable(rac3-bug-fixes-test EXCLUDE_FROM_ALL tests/bug_fixes/bug_fixes_test.cpp src/enhance/bug_fixes.cpp)
target_include_directories(rac3-bug-fixes-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3-bug-fixes-test PRIVATE rac3_runtime)

# ---- the setup's mod cooker: each mod in mods/ cooked by the engine's cookers into assets/generated/mods/ (src/setup/mod_cook.cpp) ----
add_executable(rac3-modcook src/setup/mod_cook.cpp)
target_include_directories(rac3-modcook PRIVATE ${CMAKE_SOURCE_DIR})  # (runtime/kernel/mod_steps.h: the steps, shared with the game)
target_link_libraries(rac3-modcook PRIVATE rac::content rac::mods)
if(WIN32)
    target_sources(rac3-modcook PRIVATE src/platform/win32/rac3-native.rc)  # (its manifest: paths in UTF-8, as the game)
    target_link_options(rac3-modcook PRIVATE -static)
endif()

# ---- the skins on made-up pictures, no disc needed: cmake --build build --target rac3-skins-test (tests/skins/skins_test.cpp) ----
add_executable(rac3-skins-test EXCLUDE_FROM_ALL tests/skins/skins_test.cpp src/render/skins.cpp src/enhance/graphics.cpp)
target_include_directories(rac3-skins-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3-skins-test PRIVATE rac::platform rac::skin rac::safe_start stb_headers)

# ---- safe mode's settings, no disc needed: cmake --build build --target rac3-safe-mode-test (tests/safe_mode/safe_mode_test.cpp) ----
add_executable(rac3-safe-mode-test EXCLUDE_FROM_ALL tests/safe_mode/safe_mode_test.cpp src/enhance/graphics.cpp)
target_include_directories(rac3-safe-mode-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3-safe-mode-test PRIVATE rac::platform rac::safe_start)

# ---- the mods and their page on made-up mods, no disc needed: cmake --build build --target rac3-mods-test (tests/mods/mods_test.cpp) ----
add_executable(rac3-mods-test EXCLUDE_FROM_ALL tests/mods/mods_test.cpp src/enhance/mods_page.cpp src/enhance/page_text.cpp)
target_link_libraries(rac3-mods-test PRIVATE rac3_runtime rac::content rac::mods)

# ---- the setup's asset pack: the engine's rac-pack (target rac_pack) beside the game's tools, assets/generated/mrp made into
# assets/generated/mrp.pack (tools/setup.py; the game reads it through src/formats/generated_pack.h) ----
if(TARGET rac_pack)
    set_target_properties(rac_pack PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()

# ---- the setup's level exporter and the core's inspection (src/setup/level_core_tool.cpp; docs/formats/level-core.md) ----
add_executable(rac3-levelcore src/setup/level_core_tool.cpp)
target_link_libraries(rac3-levelcore PRIVATE rac3_formats)
if(WIN32)
    target_link_options(rac3-levelcore PRIVATE -static)
    target_sources(rac3-levelcore PRIVATE src/platform/win32/rac3-native.rc)  # (its manifest: paths in UTF-8, as the game)
endif()

# ---- the setup's world exporter (src/setup/world_export_tool.cpp; docs/formats/level-core.md "The world asset"): the
# levels' tfrags, shrub and tie classes as rac1's world.mrpw (the ties in a record of RAC3's own, the file's version 2), the shrub
# packets traced on RAC3's ported shrub A program, the tie packets on its tie A. It links those generated programs (their exact
# and fast forms, small units of their own), so it exists once the code is
# generated (tools/setup.py runs it then); a build configured with RAC3_NO_GENERATED has it too when they are there ----
set(_rac3_world_vu "${RAC3_GENERATED_SRC}/game/vu/vu1_shrub_a.cpp" "${RAC3_GENERATED_SRC}/game/vu/vu1_shrub_a_fast.cpp"
    "${RAC3_GENERATED_SRC}/game/vu/vu1_tie_a.cpp" "${RAC3_GENERATED_SRC}/game/vu/vu1_tie_a_fast.cpp")
set(_rac3_world_vu_there TRUE)
foreach(_f IN LISTS _rac3_world_vu)
    if(NOT EXISTS "${_f}")
        set(_rac3_world_vu_there FALSE)
    endif()
endforeach()
if(_rac3_world_vu_there)
    add_executable(rac3-worldexport src/setup/world_export_tool.cpp src/setup/world_trace.cpp
                   src/mrp/tie_trace.cpp ${_rac3_world_vu})
    set_source_files_properties(${_rac3_world_vu} PROPERTIES COMPILE_OPTIONS -w)  # (generated: src/game/CMakeLists.txt)
    target_link_libraries(rac3-worldexport PRIVATE rac3_formats rac3_runtime)
    if(WIN32)
        target_link_options(rac3-worldexport PRIVATE -static)
        target_sources(rac3-worldexport PRIVATE src/platform/win32/rac3-native.rc)  # (its manifest: paths in UTF-8, as the game)
    endif()
endif()

# ---- the setup's moby exporter (src/setup/moby_export.cpp; docs/formats/level-core.md "The mobys"): the levels' moby classes
# and the hero's armors as rac1's <class>.mrpm (its version 2), each packet's draw start traced on the generated moby program
# (so it exists once the code is generated; tools/setup.py runs it then) ----
set(_rac3_moby_vu "${RAC3_GENERATED_SRC}/game/vu/vu1_moby.cpp" "${RAC3_GENERATED_SRC}/game/vu/vu1_moby_fast.cpp")
if(EXISTS "${RAC3_GENERATED_SRC}/game/vu/vu1_moby.cpp" AND EXISTS "${RAC3_GENERATED_SRC}/game/vu/vu1_moby_fast.cpp")
    add_executable(rac3-mobyexport src/setup/moby_export.cpp src/mrp/moby_assets.cpp src/mrp/moby_trace.cpp src/mrp/moby_skin_ref.cpp ${_rac3_moby_vu})
    set_source_files_properties(${_rac3_moby_vu} PROPERTIES COMPILE_OPTIONS -w)
    target_link_libraries(rac3-mobyexport PRIVATE rac3_formats rac3_runtime)
    if(WIN32)
        target_link_options(rac3-mobyexport PRIVATE -static)
        target_sources(rac3-mobyexport PRIVATE src/platform/win32/rac3-native.rc)  # (its manifest: paths in UTF-8, as the game)
    endif()
endif()
