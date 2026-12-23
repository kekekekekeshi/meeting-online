// common/version.h
// 版本号与依赖信息报告。
#pragma once
#include <string>

namespace meeting {

// 语义化版本号。
extern const char* kVersion;

// 返回一段多行文本，报告各底层依赖库（FFmpeg / SDL2 / Opus）的运行时版本，
// 用于启动时自检“依赖是否正确链接”。
std::string dependencyReport();

}  // namespace meeting
