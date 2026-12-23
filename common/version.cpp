// common/version.cpp
#include "common/version.h"

#include <cstdio>

#include <SDL.h>
#include <libavutil/version.h>
extern "C" {
#include <opus.h>
}

namespace meeting {

const char* kVersion = "0.1.0";

std::string dependencyReport() {
  SDL_version v{};
  SDL_GetVersion(&v);
  char buf[320];
  std::snprintf(buf, sizeof(buf),
                "meeting-online v%s\n"
                "  FFmpeg(avutil) : %d.%d.%d\n"
                "  SDL2           : %d.%d.%d\n"
                "  Opus           : %s",
                kVersion, LIBAVUTIL_VERSION_MAJOR, LIBAVUTIL_VERSION_MINOR,
                LIBAVUTIL_VERSION_MICRO, static_cast<int>(v.major),
                static_cast<int>(v.minor), static_cast<int>(v.patch),
                opus_get_version_string());
  return std::string(buf);
}

}  // namespace meeting
