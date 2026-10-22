# src/game/ — the port: every function ports one function of the original (`// orig: 0xADDR`, docs/overview.md).
# Nothing here may include src/_devtools/.
add_library(rac3_game STATIC
    loader/loader.cpp
    core/crt0.cpp
    dispatch.cpp
)
target_include_directories(rac3_game PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rac3_game PUBLIC rac3_runtime)
