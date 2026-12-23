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
      "${PKG_CONFIG_PATH}:${_brew}/ffmpeg/lib/pkgconfig:${_brew}/sdl2-compat/lib/pkgconfig:${_brew}/opus/lib/pkgconfig:${_brew}/freetype/lib/pkgconfig")
endif()

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
                 libavcodec libavformat libavdevice libavutil libswscale)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)
pkg_check_modules(FREETYPE2 REQUIRED IMPORTED_TARGET freetype2)

message(STATUS "FFmpeg     : ${FFMPEG_VERSION}")
message(STATUS "SDL2       : ${SDL2_VERSION}")
message(STATUS "Opus       : ${OPUS_VERSION}")
message(STATUS "FreeType   : ${FREETYPE2_VERSION}")

# ---------------- common 静态库 ----------------
add_library(common STATIC
  common/version.cpp
  common/platform_net.cpp
  common/protocol.cpp
  common/rtp.cpp
  common/h264_rtp.cpp
  common/text_font.cpp
  common/stun.cpp
  common/turn_client.cpp
  common/md5.cpp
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
  PkgConfig::FREETYPE2
)
if(WIN32)
  target_link_libraries(common PUBLIC ws2_32)
endif()

# ---------------- meeting-server ----------------
add_executable(meeting-server
  server/main.cpp
  server/room_manager.cpp
  server/signaling_server.cpp
  server/server_media.cpp
)
target_link_libraries(meeting-server PRIVATE common)

# ---------------- meeting-client ----------------
add_executable(meeting-client
  client/main.cpp
  client/signaling_client.cpp
  client/ice_agent.cpp
  client/media/opus_stream.cpp
  client/media/audio_capture.cpp
  client/media/audio_playback.cpp
  client/media/video_codec.cpp
  client/media/video_capture.cpp
  client/media/test_pattern.cpp
  client/media/media_client.cpp
  client/gui/ui_widgets.cpp
  client/gui/app_window.cpp
)
target_link_libraries(meeting-client PRIVATE common)
# Windows 下手动调用 SDL_Init，需 SDL_MAIN_HANDLED
target_compile_definitions(meeting-client PRIVATE SDL_MAIN_HANDLED)

# ---------------- sig-cli（无 GUI 信令联调工具） ----------------
add_executable(sig-cli tools/sig_cli.cpp client/signaling_client.cpp)
target_link_libraries(sig-cli PRIVATE common)

# ---------------- av-cli（无 GUI 媒体联调工具） ----------------
add_executable(av-cli
  tools/av_cli.cpp
  client/signaling_client.cpp
  client/ice_agent.cpp
  client/media/opus_stream.cpp
  client/media/audio_capture.cpp
  client/media/audio_playback.cpp
  client/media/video_codec.cpp
  client/media/video_capture.cpp
  client/media/test_pattern.cpp
  client/media/media_client.cpp
)
target_link_libraries(av-cli PRIVATE common)

# ---------------- codec-test（视频 round-trip 单测） ----------------
add_executable(codec-test
  tools/codec_test.cpp
  client/media/video_codec.cpp
  client/media/test_pattern.cpp
)
target_link_libraries(codec-test PRIVATE common)

# ---------------- stun-test（STUN 往返单测） ----------------
add_executable(stun-test tools/stun_test.cpp)
target_link_libraries(stun-test PRIVATE common)

# ---------------- turn-test（TURN 中继往返单测） ----------------
add_executable(turn-test tools/turn_test.cpp)
target_link_libraries(turn-test PRIVATE common)

# ---------------- turn-server-cli（独立精简 TURN 服务器，供联调/内网） ----------------
add_executable(turn-server-cli tools/turn_server_cli.cpp)
target_link_libraries(turn-server-cli PRIVATE common)

# ---------------- 编译告警 ----------------
if(MSVC)
  target_compile_options(common PRIVATE /W4)
else()
  target_compile_options(common PRIVATE -Wall -Wextra)
endif()
