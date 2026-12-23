# meeting-online 顶层 CMake
# 构建产物：meeting-server / meeting-client（+ common 静态库）
cmake_minimum_required(VERSION 3.16)
project(meeting_online CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
message(STATUS "Build type : ${CMAKE_BUILD_TYPE}")

# ---------------- 平台宏 ----------------
if(APPLE)
  set(PLATFORM_MACOS ON)
elseif(WIN32)
  set(PLATFORM_WINDOWS ON)
else()
  set(PLATFORM_LINUX ON)
endif()
message(STATUS "Platform   : ${CMAKE_SYSTEM_NAME} (${CMAKE_SYSTEM_PROCESSOR})")

# ---------------- 依赖探测（pkg-config，macOS 追加 Homebrew 前缀） ----------------
find_package(PkgConfig REQUIRED)
if(APPLE)
  set(_brew /opt/homebrew/opt)
  set(PKG_CONFIG_PATH
      "${PKG_CONFIG_PATH}:${_brew}/ffmpeg/lib/pkgconfig:${_brew}/sdl2-compat/lib/pkgconfig:${_brew}/opus/lib/pkgconfig")
endif()

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
                 libavcodec libavformat libavdevice libavutil libswscale)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)

message(STATUS "FFmpeg     : ${FFMPEG_VERSION}")
message(STATUS "SDL2       : ${SDL2_VERSION}")
message(STATUS "Opus       : ${OPUS_VERSION}")

# ---------------- common 静态库 ----------------
add_library(common STATIC
  common/version.cpp
  common/platform_net.cpp
)
target_include_directories(common PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_definitions(common PUBLIC
  $<$<BOOL:${PLATFORM_MACOS}>:PLATFORM_MACOS>
  $<$<BOOL:${PLATFORM_WINDOWS}>:PLATFORM_WINDOWS>
  $<$<BOOL:${PLATFORM_LINUX}>:PLATFORM_LINUX>
)
target_link_libraries(common PUBLIC
  PkgConfig::FFMPEG
  PkgConfig::SDL2
  PkgConfig::OPUS
)
if(WIN32)
  target_link_libraries(common PUBLIC ws2_32)
endif()

# ---------------- 可执行目标 ----------------
add_executable(meeting-server server/main.cpp)
target_link_libraries(meeting-server PRIVATE common)

add_executable(meeting-client client/main.cpp)
target_link_libraries(meeting-client PRIVATE common)

# ---------------- 编译告警 ----------------
if(MSVC)
  target_compile_options(common PRIVATE /W4)
else()
  target_compile_options(common PRIVATE -Wall -Wextra)
endif()
