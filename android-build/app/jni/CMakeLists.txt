cmake_minimum_required(VERSION 3.16)
project(artillery-game)

# SDL3
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../extern/SDL ${CMAKE_CURRENT_BINARY_DIR}/SDL)

# Game shared library
add_library(main SHARED
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/game_android.cpp
)

target_include_directories(main PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../src
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../extern/libraries/src
)

target_link_libraries(main PRIVATE
    SDL3::SDL3
    log
)
