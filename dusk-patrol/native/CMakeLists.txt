cmake_minimum_required(VERSION 3.13)

# DUSK PATROL — 原生部分。Phase 0 只有实机探针一个目标；后续阶段在此追加 native 游戏目标。
project(dusk_patrol_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# 运行时不依赖构建机的 RPATH：SDL2 由设备上的 PortMaster libs/<arch>/ 或系统目录提供
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)
set(CMAKE_INSTALL_RPATH "")

# SDL2：优先 pkg-config（Debian/Ubuntu 的 libsdl2-dev 最可靠），其次 CMake 配置包
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(SDL2 QUIET sdl2)
endif()
if(NOT SDL2_FOUND)
  find_package(SDL2 REQUIRED)
endif()

add_executable(dusk-patrol-probe
  src/main.cpp
  src/probe_common.cpp
  src/ui_font.cpp
  src/platform_probe.cpp
  src/graphics_probe.cpp
  src/gl_util.cpp
  src/gl_tests.cpp
  src/input_probe.cpp
  src/audio_probe.cpp
  src/selftest_pad.cpp
)

target_include_directories(dusk-patrol-probe PRIVATE src third_party/khronos)
target_compile_definitions(dusk-patrol-probe PRIVATE _GNU_SOURCE)

if(SDL2_FOUND AND NOT TARGET SDL2::SDL2)
  # pkg-config 结果
  target_include_directories(dusk-patrol-probe PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_libraries(dusk-patrol-probe PRIVATE ${SDL2_LIBRARIES})
  target_compile_options(dusk-patrol-probe PRIVATE ${SDL2_CFLAGS_OTHER})
elseif(TARGET SDL2::SDL2)
  target_link_libraries(dusk-patrol-probe PRIVATE SDL2::SDL2)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # 设备固件自带的 libstdc++ 可能很旧：静态链接 libstdc++ / libgcc，只动态依赖 glibc 与 SDL2
  target_link_options(dusk-patrol-probe PRIVATE -static-libstdc++ -static-libgcc)
  target_compile_options(dusk-patrol-probe PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# EGL / GLES 入口点全部运行时加载（见 src/gl_dyn.hpp），因此不链接 libEGL / libGLESv2
set_target_properties(dusk-patrol-probe PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

install(TARGETS dusk-patrol-probe RUNTIME DESTINATION bin)
