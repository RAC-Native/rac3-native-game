# src/_devtools/ — openly-invented dev tools (decision 3), gated by the top-level RAC3_DEVTOOLS option.
# No header from here may be included by src/game/ or runtime/.
if(NOT RAC3_DEVTOOLS)
    return()
endif()

add_library(rac3_devtools STATIC
    dev_menu.cpp
    dev_profiler.cpp
    sample_prof.cpp
)
target_include_directories(rac3_devtools PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3_devtools PUBLIC rac3_runtime rac3_game glfw imgui)
target_link_libraries(rac3_devtools PRIVATE rac3_vk)  # (M23: the debug menu drawn with Vulkan, ImGui's Vulkan backend)
target_link_libraries(rac3_devtools PRIVATE rac::platform rac::io)  # (A1: the engine's platform.h and mapped_file.h)
target_link_libraries(rac3_devtools PRIVATE rac::vk rac::profiler)  # (A2: the engine's Vulkan device context and frame profiler)
target_link_libraries(rac3_devtools PRIVATE rac::look)  # (the light files: the materials' rows)
