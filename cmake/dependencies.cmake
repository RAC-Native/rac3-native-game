# Third-party libraries downloaded at configure time (FetchContent), each pinned to a release
# and checked against its SHA-256. The libraries kept in third_party/ are listed in
# THIRD_PARTY_NOTICES.md with the reason they are kept there.
include(FetchContent)
# (the downloaded files get the extraction time, so that a changed URL rebuilds what uses them)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# (fetched sources are reused by later configures; a parallel build tree can share them with
#  -DFETCHCONTENT_BASE_DIR=<dir>, and FETCHCONTENT_FULLY_DISCONNECTED=ON builds offline)
set(FETCHCONTENT_QUIET ON)

# GLFW 3.4 (zlib): window, OpenGL context, keyboard / mouse / gamepad
FetchContent_Declare(glfw
    URL      https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
    URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01)
set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)

# GLM 1.0.1 (MIT): vector / matrix math (headers only)
FetchContent_Declare(glm
    URL      https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
    URL_HASH SHA256=9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c
    SOURCE_SUBDIR _no_cmake)

# Dear ImGui 1.91.4, docking branch (MIT): the menus' and the debug tools' widgets
FetchContent_Declare(imgui
    URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.91.4-docking.tar.gz
    URL_HASH SHA256=7405bdaf304b77d6d03e6d17d1f31ca3586fa0c65a466fa1dd71b6ca6a222023
    SOURCE_SUBDIR _no_cmake)

# miniaudio 0.11.25 (public domain / MIT-0): the audio output
FetchContent_Declare(miniaudio
    URL      https://github.com/mackron/miniaudio/archive/refs/tags/0.11.25.tar.gz
    URL_HASH SHA256=b900edcffe979816e2560a0580b9b1216d674b4f17fbadeca8f777a7f8ab0274
    SOURCE_SUBDIR _no_cmake)

# (M23) Vulkan-Headers 1.3.296 (Apache-2.0 / MIT): the Vulkan API headers (rac1-native-game's, the same release)
FetchContent_Declare(vulkan_headers
    URL      https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.3.296.tar.gz
    URL_HASH SHA256=e204e0b3c19f622d197df945737f5db913d6621830999b8578d34e80a7c90585
    SOURCE_SUBDIR _no_cmake)

# (M23) volk 1.3.296.0 (MIT): the Vulkan runtime loader (dlopen / LoadLibrary, no SDK needed to build)
FetchContent_Declare(volk
    URL      https://github.com/zeux/volk/archive/refs/tags/vulkan-sdk-1.3.296.0.tar.gz
    URL_HASH SHA256=8ffd0e81e29688f4abaa39e598937160b098228f37503903b10d481d4862ab85
    SOURCE_SUBDIR _no_cmake)

# stb, 2024-09 (public domain / MIT): stb_image 2.30 and stb_image_write 1.16, the skins' PNGs (src/render/skins.cpp)
FetchContent_Declare(stb
    URL      https://github.com/nothings/stb/archive/5c205738c191bcb0abc65c4febfa9bd25ff35234.tar.gz
    URL_HASH SHA256=cfeab9f800961882d6d22ddf36e965523b33002f4f937de08321304c9ba72af3
    SOURCE_SUBDIR _no_cmake)

FetchContent_MakeAvailable(glm imgui miniaudio vulkan_headers volk stb)
if(ANDROID)
    # Use GLFW's input types and constants only. SDL owns the Android window.
    FetchContent_GetProperties(glfw)
    if(NOT glfw_POPULATED)
        FetchContent_Populate(glfw)
    endif()
    add_library(glfw STATIC ports/android/window.cpp)
    target_include_directories(glfw PUBLIC ${glfw_SOURCE_DIR}/include)
    target_compile_definitions(glfw PUBLIC GLFW_INCLUDE_NONE)
    target_link_libraries(glfw PRIVATE SDL3::SDL3 volk)
else()
    FetchContent_MakeAvailable(glfw)
endif()

# sse2neon 1.8.0 (MIT): the SSE intrinsics on AArch64 (rac2-native's pin; cmake/arm/immintrin.h includes it)
if(RAC3_ARM64)
    FetchContent_Declare(sse2neon
        URL      https://github.com/DLTcollab/sse2neon/archive/refs/tags/v1.8.0.tar.gz
        URL_HASH SHA256=e251746e3b761f3f0de1ad462b1efe53532341b6b0498d394765fceb85ce8a46
        SOURCE_SUBDIR _no_cmake)
    FetchContent_MakeAvailable(sse2neon)
    include_directories(SYSTEM ${sse2neon_SOURCE_DIR})
endif()

# (the Vulkan renderer's loader: linked by the program's host code and runtime/'s drawing only, PRIVATE - its definitions never
# reach the game's generated units, whose flags must not change)
add_library(volk STATIC ${volk_SOURCE_DIR}/volk.c)
target_include_directories(volk SYSTEM PUBLIC ${volk_SOURCE_DIR} ${vulkan_headers_SOURCE_DIR}/include)
target_compile_definitions(volk PUBLIC VK_NO_PROTOTYPES)
if(ANDROID)
    target_compile_definitions(volk PUBLIC VK_USE_PLATFORM_ANDROID_KHR)
endif()
if(NOT WIN32)
    target_link_libraries(volk PUBLIC ${CMAKE_DL_LIBS})
endif()

add_library(glm_headers INTERFACE)
target_include_directories(glm_headers SYSTEM INTERFACE ${glm_SOURCE_DIR})

add_library(stb_headers INTERFACE)
target_include_directories(stb_headers SYSTEM INTERFACE ${stb_SOURCE_DIR})

add_library(miniaudio_headers INTERFACE)
target_include_directories(miniaudio_headers SYSTEM INTERFACE ${miniaudio_SOURCE_DIR})

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    $<$<NOT:$<BOOL:${ANDROID}>>:${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp>
    $<$<NOT:$<BOOL:${ANDROID}>>:${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp>
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glad glfw volk)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_LOADER_GLAD=1 IMGUI_IMPL_VULKAN_USE_VOLK=1)
