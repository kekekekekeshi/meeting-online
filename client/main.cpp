// client/main.cpp
// Phase 1：启动会议客户端（SDL GUI + 信令）。
// 用法:
//   meeting-client --server <ip:port> --user <id> [--name <显示名>]
//                  [--font <ttf路径>] [--width N] [--height N]
//   默认: --server 127.0.0.1:8000  --user <自动生成>
#include "client/gui/app_window.h"
#include "common/version.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

namespace {
struct Args {
  std::string server = "127.0.0.1:8000";
  std::string user;
  std::string name;
  std::string font;
  int width = 1180, height = 720;
};

std::string randomUser() {
  static const char* cs = "abcdefghijklmnopqrstuvwxyz";
  std::mt19937 rng(std::random_device{}());
  std::string s = "user-";
  for (int i = 0; i < 5; ++i) s += cs[rng() % 26];
  return s;
}

Args parseArgs(int argc, char** argv) {
  Args a;
  for (int i = 1; i < argc; ++i) {
    auto next = [&]() -> const char* {
      if (i + 1 < argc) return argv[++i];
      return "";
    };
    if (std::strcmp(argv[i], "--server") == 0)
      a.server = next();
    else if (std::strncmp(argv[i], "--server=", 9) == 0)
      a.server = argv[i] + 9;
    else if (std::strcmp(argv[i], "--user") == 0)
      a.user = next();
    else if (std::strncmp(argv[i], "--user=", 7) == 0)
      a.user = argv[i] + 7;
    else if (std::strcmp(argv[i], "--name") == 0)
      a.name = next();
    else if (std::strncmp(argv[i], "--name=", 7) == 0)
      a.name = argv[i] + 7;
    else if (std::strcmp(argv[i], "--font") == 0)
      a.font = next();
    else if (std::strcmp(argv[i], "--width") == 0)
      a.width = std::atoi(next());
    else if (std::strcmp(argv[i], "--height") == 0)
      a.height = std::atoi(next());
  }
  if (a.user.empty()) a.user = randomUser();
  if (a.name.empty()) a.name = a.user;
  return a;
}

void splitHostPort(const std::string& s, std::string& host, int& port) {
  auto p = s.rfind(':');
  if (p == std::string::npos) {
    host = s;
    port = 8000;
  } else {
    host = s.substr(0, p);
    port = std::atoi(s.substr(p + 1).c_str());
  }
  if (port <= 0) port = 8000;
}
}  // namespace

int main(int argc, char** argv) {
  const Args a = parseArgs(argc, argv);
  std::printf("%s\n", meeting::dependencyReport().c_str());
  if (!a.font.empty()) setenv("MEETING_FONT", a.font.c_str(), 1);

  std::string host;
  int port = 0;
  splitHostPort(a.server, host, port);

  gui::AppWindow win;
  if (!win.init("meeting-online", a.width, a.height)) return 1;
  win.setServer(host, port);
  win.setIdentity(a.user, a.name);
  std::printf("[client] user=%s name=%s server=%s:%d\n", a.user.c_str(), a.name.c_str(),
              host.c_str(), port);
  return win.run();
}
