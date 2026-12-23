// server/main.cpp
// Phase 0 骨架：打印版本与依赖信息后退出。
// Phase 1 起将在此启动信令服务器 + SFU 媒体转发器。
#include "common/version.h"

#include <cstdio>

int main() {
  std::printf("[meeting-server] %s\n", meeting::dependencyReport().c_str());
  std::printf("[meeting-server] skeleton ready (Phase 0).\n");
  return 0;
}
