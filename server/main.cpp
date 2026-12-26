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
  std::string mediaIp;  // 空 => 自动（listen IP 非 0.0.0.0 则用它；0.0.0.0 则探测局域网出口 IP）
  // Phase 4：TURN 参数（--turn-server 非空则下发给客户端）。
  mproto::TurnParams turn;
  turn.turnPort = 3478;
  turn.username = "user1";
  turn.realm = "testrealm";
  turn.nonce = "nonce123";
  turn.password = "secret";
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--listen") == 0 && i + 1 < argc)
      listen = argv[++i];
    else if (std::strncmp(argv[i], "--listen=", 9) == 0)
      listen = argv[i] + 9;
    else if (std::strcmp(argv[i], "--media-ip") == 0 && i + 1 < argc)
      mediaIp = argv[++i];
    else if (std::strncmp(argv[i], "--media-ip=", 11) == 0)
      mediaIp = argv[i] + 11;
    else if (std::strcmp(argv[i], "--turn-server") == 0 && i + 1 < argc)
      turn.turnServer = argv[++i];
    else if (std::strncmp(argv[i], "--turn-server=", 14) == 0)
      turn.turnServer = argv[i] + 14;
    else if (std::strcmp(argv[i], "--turn-port") == 0 && i + 1 < argc)
      turn.turnPort = std::atoi(argv[++i]);
    else if (std::strncmp(argv[i], "--turn-port=", 12) == 0)
      turn.turnPort = std::atoi(argv[i] + 12);
    else if (std::strcmp(argv[i], "--turn-username") == 0 && i + 1 < argc)
      turn.username = argv[++i];
    else if (std::strcmp(argv[i], "--turn-realm") == 0 && i + 1 < argc)
      turn.realm = argv[++i];
    else if (std::strcmp(argv[i], "--turn-nonce") == 0 && i + 1 < argc)
      turn.nonce = argv[++i];
    else if (std::strcmp(argv[i], "--turn-password") == 0 && i + 1 < argc)
      turn.password = argv[++i];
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
  if (mediaIp.empty()) {
    mediaIp = (ip == "0.0.0.0") ? "127.0.0.1" : ip;
    if (ip == "0.0.0.0") {
      // 监听 0.0.0.0 时自动探测局域网出口 IP 作为媒体通告地址，
      // 否则跨机客户端（其他机器）会连到对端的 127.0.0.1，音视频全部不通。
      std::string lan;
      if (mnet::guessEgressIp(lan)) mediaIp = lan;
      std::printf("[server] media 通告 IP = %s（自动%s；跨机不通可用 --media-ip 显式指定）\n",
                  mediaIp.c_str(), mediaIp == "127.0.0.1" ? "探测失败，回退回环" : "探测");
    }
  }
  server.setTurnParams(turn);
  if (!turn.enabled()) {
    std::printf("[server] TURN disabled (未指定 --turn-server)；仅支持直连下行\n");
  } else {
    std::printf("[server] TURN: %s:%d realm=%s user=%s\n", turn.turnServer.c_str(), turn.turnPort,
                turn.realm.c_str(), turn.username.c_str());
  }
  fflush(stdout);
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
