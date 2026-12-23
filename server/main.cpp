// server/main.cpp
// Phase 1：启动 SFU 信令服务器（会议室管理 + 文本消息）。
// 用法: meeting-server [--listen ip:port]   默认 0.0.0.0:8000
#include "common/protocol.h"
#include "common/version.h"
#include "server/room_manager.h"
#include "server/signaling_server.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>

namespace {
std::atomic<bool> g_stop{false};
void onSig(int) { g_stop.store(true); }

void parseListen(const std::string& s, std::string& ip, int& port) {
  auto pos = s.rfind(':');
  if (pos == std::string::npos) {
    ip = s;
    port = 8000;
  } else {
    ip = s.substr(0, pos);
    port = std::atoi(s.substr(pos + 1).c_str());
  }
  if (ip.empty()) ip = "0.0.0.0";
  if (port <= 0) port = 8000;
}
}  // namespace

int main(int argc, char** argv) {
  std::string listen = "0.0.0.0:8000";
  std::string mediaIp;  // 空 => 自动（listen IP 非 0.0.0.0 则用它，否则 127.0.0.1）
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--listen") == 0 && i + 1 < argc)
      listen = argv[++i];
    else if (std::strncmp(argv[i], "--listen=", 9) == 0)
      listen = argv[i] + 9;
    else if (std::strcmp(argv[i], "--media-ip") == 0 && i + 1 < argc)
      mediaIp = argv[++i];
    else if (std::strncmp(argv[i], "--media-ip=", 11) == 0)
      mediaIp = argv[i] + 11;
  }

  std::printf("%s\n", meeting::dependencyReport().c_str());
  std::signal(SIGINT, onSig);
#ifdef SIGTERM
  std::signal(SIGTERM, onSig);
#endif

  mserver::RoomManager rooms;
  mserver::SignalingServer server(rooms);

  std::string ip;
  int port = 0;
  parseListen(listen, ip, port);
  if (mediaIp.empty()) mediaIp = (ip == "0.0.0.0") ? "127.0.0.1" : ip;
  if (!server.start(ip, port, mediaIp)) {
    std::fprintf(stderr, "failed to start signaling server on %s:%d\n", ip.c_str(), port);
    return 1;
  }
  std::printf("[server] ready. press Ctrl+C to stop.\n");
  fflush(stdout);

  while (!g_stop.load()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  std::printf("\n[server] shutting down...\n");
  server.stop();
  return 0;
}
