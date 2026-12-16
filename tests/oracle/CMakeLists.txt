# tests/oracle/ — the oracle: the ported game code run against the original, executed by the EE interpreter (decision 6,
# docs/oracle.md). For developers: built only with -DRAC3_ORACLE=ON, never by ./setup.sh for players. It needs the
# player's disc (the NTSC-U one) and, for many batches, RAM dumps that are never in the repository.

add_library(oracle_env STATIC oracle_env.cpp)
target_link_libraries(oracle_env PUBLIC rac3_runtime)
target_include_directories(oracle_env PUBLIC ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR})

# every port's batch: one batch_<N>.cpp each (docs/oracle.md: adding a batch); run from the repository's root
file(GLOB OVL_ORACLE_BATCHES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/batch_*.cpp)
add_executable(ovl_oracle ovl_oracle.cpp ${OVL_ORACLE_BATCHES})
target_link_libraries(ovl_oracle PRIVATE oracle_env rac3_game ${RAC3_LEVEL_UNITS})  # (level 1 among the folded levels: src/game/CMakeLists.txt)
set_target_properties(ovl_oracle PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests)
