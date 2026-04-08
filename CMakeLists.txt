cmake_minimum_required(VERSION 3.16)
project(artillery-game LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Math library (header-only)
add_library(math_lib INTERFACE)
target_include_directories(math_lib INTERFACE extern/libraries/src)

# stb (header-only)
add_library(stb INTERFACE)
target_include_directories(stb INTERFACE extern/stb)

# PNG test executable
add_executable(artillery_test
    src/main.cpp
)
target_include_directories(artillery_test PRIVATE
    src
    extern/libraries/src
)
target_link_libraries(artillery_test PRIVATE math_lib stb)

# SDL3 interactive game
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED sdl3)

add_executable(artillery_game
    src/game.cpp
)
target_include_directories(artillery_game PRIVATE
    src
    extern/libraries/src
    ${SDL3_INCLUDE_DIRS}
)
target_link_libraries(artillery_game PRIVATE
    math_lib
    ${SDL3_LIBRARIES}
)
target_link_directories(artillery_game PRIVATE ${SDL3_LIBRARY_DIRS})
target_compile_options(artillery_game PRIVATE ${SDL3_CFLAGS_OTHER})
