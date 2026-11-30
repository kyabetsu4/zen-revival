cmake_minimum_required(VERSION 3.16)
project(zen-revival LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Native x86 Android .so loading requires a 32-bit x86 host binary on Linux/SteamOS
option(ZEN_FORCE_M32 "Build 32-bit x86 binary (-m32) for native x86 Android .so loading" ON)

if(ZEN_FORCE_M32 AND UNIX AND NOT APPLE)
    add_compile_options(-m32)
    add_link_options(-m32)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(GL REQUIRED gl)
pkg_check_modules(ZLIB REQUIRED zlib)

# Unicorn ARM32 JIT backend (optional auto-detect for ARM32 Android .so games like Zenonia 1 & 2)
set(ZEN_UNICORN_INCLUDE_DIR "$ENV{HOME}/unicorn-src/include" CACHE PATH "Path to Unicorn include directory")
set(ZEN_UNICORN_LIB "$ENV{HOME}/unicorn-build32/libunicorn.a" CACHE FILEPATH "Path to 32-bit libunicorn.a")
if(EXISTS "${ZEN_UNICORN_LIB}" AND EXISTS "${ZEN_UNICORN_INCLUDE_DIR}/unicorn/unicorn.h")
    set(ZEN_HAS_ARM32 TRUE)
    message(STATUS "Zenonia Revival: ARM32 Unicorn JIT enabled (${ZEN_UNICORN_LIB})")
else()
    set(ZEN_HAS_ARM32 FALSE)
    message(WARNING "Zenonia Revival: 32-bit libunicorn.a not found; ARM32 games disabled")
endif()

add_library(zen_runtime STATIC
    runtime/src/apk_vfs.cpp
    runtime/src/audio_mixer.cpp
    runtime/src/bionic_shim.cpp
    runtime/src/elf_loader.cpp
    runtime/src/gles1_bridge.cpp
    runtime/src/host_app.cpp
    runtime/src/jni_env.cpp
    third_party/stb_vorbis.c
)

if(ZEN_HAS_ARM32)
    target_sources(zen_runtime PRIVATE runtime/src/arm32_runtime.cpp)
    target_include_directories(zen_runtime PUBLIC ${ZEN_UNICORN_INCLUDE_DIR})
    target_link_libraries(zen_runtime PUBLIC ${ZEN_UNICORN_LIB})
    target_compile_definitions(zen_runtime PUBLIC ZEN_HAS_ARM32=1)
endif()

target_include_directories(zen_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${SDL2_INCLUDE_DIRS}
    ${GL_INCLUDE_DIRS}
    ${ZLIB_INCLUDE_DIRS}
)

target_link_libraries(zen_runtime PUBLIC
    ${SDL2_LIBRARIES}
    ${GL_LIBRARIES}
    ${ZLIB_LIBRARIES}
    dl
    m
    pthread
)

add_library(zen_game_zenonia3 STATIC
    games/zenonia3/zenonia3_plugin.cpp
)

target_include_directories(zen_game_zenonia3 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/games/zenonia3
)

target_link_libraries(zen_game_zenonia3 PUBLIC
    zen_runtime
)

add_library(zen_game_zenonia4 STATIC
    games/zenonia4/zenonia4_plugin.cpp
)

target_include_directories(zen_game_zenonia4 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/games/zenonia4
)

target_link_libraries(zen_game_zenonia4 PUBLIC
    zen_runtime
)

if(ZEN_HAS_ARM32)
    add_library(zen_game_nexus2_arm32 STATIC
        games/nexus2_arm32/nexus2_arm32_plugin.cpp
    )
    target_include_directories(zen_game_nexus2_arm32 PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/games/nexus2_arm32
    )
    target_link_libraries(zen_game_nexus2_arm32 PUBLIC
        zen_runtime
    )
endif()

add_executable(zen-revival
    launcher/collection_ui.cpp
    launcher/main.cpp
)

target_link_libraries(zen-revival PRIVATE
    zen_runtime
    zen_game_zenonia3
    zen_game_zenonia4
)

if(ZEN_HAS_ARM32)
    target_link_libraries(zen-revival PRIVATE zen_game_nexus2_arm32)
endif()
