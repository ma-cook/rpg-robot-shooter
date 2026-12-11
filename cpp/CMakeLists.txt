# CMake build for the C++ port (portable alternative to build.ps1).
#
# Requires a C++20 compiler and raylib. This project's build.ps1 drives zig c++
# directly against third_party/raylib/lib/libraylib.a; this CMakeLists is for
# environments with a full toolchain (MSVC/MinGW + CMake), where raylib can be
# provided by pointing RAYLIB_INCLUDE/RAYLIB_LIBRARY at a prebuilt static lib.
#
#   cmake -B build -S . -DRAYLIB_ROOT=third_party/raylib
#   cmake --build build --config Release

cmake_minimum_required(VERSION 3.24)
project(robot-duel CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(RAYLIB_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/raylib" CACHE PATH
    "raylib distribution root (contains include/ and lib/)")

find_library(RAYLIB_LIBRARY
    NAMES raylib libraylib
    PATHS "${RAYLIB_ROOT}/lib"
    NO_DEFAULT_PATH REQUIRED)

add_executable(robot-duel)

file(GLOB_RECURSE ROBOT_DUEL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
target_sources(robot-duel PRIVATE ${ROBOT_DUEL_SOURCES})

target_include_directories(robot-duel PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${RAYLIB_ROOT}/include")
target_link_libraries(robot-duel PRIVATE ${RAYLIB_LIBRARY})

if(WIN32)
    target_link_libraries(robot-duel PRIVATE opengl32 gdi32 winmm user32 shell32)
endif()
