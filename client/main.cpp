// client/main.cpp
// Phase 0 骨架：打印版本与依赖信息后退出。
// Phase 1 起将在此启动 SDL 窗口、信令客户端、GUI 面板与（Phase 2/3）音视频媒体栈。
#include "common/version.h"

#include <cstdio>

int main() {
  std::printf("[meeting-client] %s\n", meeting::dependencyReport().c_str());
  std::printf("[meeting-client] skeleton ready (Phase 0).\n");
  return 0;
}
