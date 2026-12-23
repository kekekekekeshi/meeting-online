// tools/sig_cli.cpp
// 无 GUI 的信令测试/联调工具：连接服务器，执行动作并打印收到的事件。
// 用法:
//   sig-cli --server ip:port --user <id> [--name <显示名>] <动作>... [watch=<秒>]
// 动作（按顺序执行）:
//   create=<名称>   创建房间并自动加入（打印 ROOMID=<id>）
//   join=<roomId>   加入指定房间
//   list           列出房间
//   chat=<文本>     在当前房间发送一条文本消息
//   leave=<roomId>  离开房间
// 示例:
//   sig-cli --server 127.0.0.1:8000 --user alice --name Alice create=AliceRoom chat=hi watch=8
//   sig-cli --server 127.0.0.1:8000 --user bob   --name Bob   join=r1 chat=hello watch=6
#include "client/signaling_client.h"
#include "common/protocol.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {
struct Action {
  std::string kind;
  std::string arg;
};
}  // namespace

int main(int argc, char** argv) {
  std::string server = "127.0.0.1:8000", user, name;
  std::vector<Action> actions;
  int watchSec = 3;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--server" && i + 1 < argc)
      server = argv[++i];
    else if (a.rfind("--server=", 0) == 0)
      server = a.substr(9);
    else if (a == "--user" && i + 1 < argc)
      user = argv[++i];
    else if (a.rfind("--user=", 0) == 0)
      user = a.substr(7);
    else if (a == "--name" && i + 1 < argc)
      name = argv[++i];
    else if (a.rfind("--name=", 0) == 0)
      name = a.substr(7);
    else if (a.rfind("watch=", 0) == 0)
      watchSec = std::atoi(a.c_str() + 6);
    else if (a.rfind("create=", 0) == 0)
      actions.push_back({"create", a.substr(7)});
    else if (a.rfind("join=", 0) == 0)
      actions.push_back({"join", a.substr(5)});
    else if (a.rfind("chat=", 0) == 0)
      actions.push_back({"chat", a.substr(5)});
    else if (a.rfind("leave=", 0) == 0)
      actions.push_back({"leave", a.substr(6)});
    else if (a == "list")
      actions.push_back({"list", ""});
  }
  if (user.empty()) user = "testuser";
  if (name.empty()) name = user;

  auto p = server.rfind(':');
  const std::string host = (p == std::string::npos) ? server : server.substr(0, p);
  int port = (p == std::string::npos) ? 8000 : std::atoi(server.substr(p + 1).c_str());
  if (port <= 0) port = 8000;

  mclient::SignalingClient c;
  std::string currentRoom;
  c.onMessage([&](const mproto::json& j) {
    const std::string t = mproto::msgType(j);
    if (t == mproto::type::kRoomList) {
      std::printf("[%s] room-list:\n", user.c_str());
      if (j.contains("rooms"))
        for (auto& r : j["rooms"])
          std::printf("   %-6s | %-16s | %d/%d\n", r["roomId"].get<std::string>().c_str(),
                      r["name"].get<std::string>().c_str(), r["count"].get<int>(),
                      r["maxUsers"].get<int>());
    } else if (t == mproto::type::kCreateRoomAck) {
      if (j.value("ok", false)) {
        currentRoom = j["roomId"].get<std::string>();
        std::printf("[%s] create-room-ack ok  ROOMID=%s\n", user.c_str(), currentRoom.c_str());
      } else {
        std::printf("[%s] create-room-ack FAIL %s\n", user.c_str(), j.value("msg", "").c_str());
      }
    } else if (t == mproto::type::kJoined) {
      if (j.value("ok", false)) {
        currentRoom = j["roomId"].get<std::string>();
        std::printf("[%s] joined %s  members=%zu:\n", user.c_str(), currentRoom.c_str(),
                    j["participants"].size());
        for (auto& pp : j["participants"])
          std::printf("   %-10s %-14s%s%s\n", pp["userId"].get<std::string>().c_str(),
                      pp["displayName"].get<std::string>().c_str(),
                      pp.value("muted", false) ? " [muted]" : "",
                      pp.value("camOff", false) ? " [camoff]" : "");
      } else {
        std::printf("[%s] join FAIL %s\n", user.c_str(), j.value("msg", "").c_str());
      }
    } else if (t == mproto::type::kPartJoined) {
      auto& pp = j["participant"];
      std::printf("[%s] + %s (%s) 加入\n", user.c_str(), pp["userId"].get<std::string>().c_str(),
                  pp["displayName"].get<std::string>().c_str());
    } else if (t == mproto::type::kPartLeft) {
      std::printf("[%s] - %s 离开\n", user.c_str(), j["userId"].get<std::string>().c_str());
    } else if (t == mproto::type::kChat) {
      std::string disp = j.contains("displayName") ? j["displayName"].get<std::string>()
                                                   : j.value("userId", std::string());
      std::printf("[%s] <chat> %s: %s\n", user.c_str(), disp.c_str(),
                  j["text"].get<std::string>().c_str());
    } else if (t == mproto::type::kState) {
      std::printf("[%s] state %s muted=%d camoff=%d\n", user.c_str(),
                  j["userId"].get<std::string>().c_str(), j["muted"].get<bool>() ? 1 : 0,
                  j["off"].get<bool>() ? 1 : 0);
    } else if (t == mproto::type::kLeft) {
      std::printf("[%s] left room\n", user.c_str());
      currentRoom.clear();
    } else if (t == mproto::type::kError) {
      std::printf("[%s] ERROR %s: %s\n", user.c_str(), j["code"].get<std::string>().c_str(),
                  j["message"].get<std::string>().c_str());
    }
  });
  c.onStatus([&](const std::string& s) {
    std::printf("[%s] <status> %s\n", user.c_str(), s.c_str());
  });

  if (!c.connect(host, port, user, name)) {
    std::fprintf(stderr, "connect to %s:%d failed\n", host.c_str(), port);
    return 1;
  }
  std::printf("[%s] connected, running %zu actions...\n", user.c_str(), actions.size());

  for (auto& act : actions) {
    if (act.kind == "list") {
      c.sendListRooms();
    } else if (act.kind == "create") {
      c.sendCreateRoom(act.arg, 9);
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      if (!currentRoom.empty()) {
        c.sendJoin(currentRoom);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
      }
    } else if (act.kind == "join") {
      c.sendJoin(act.arg);
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
    } else if (act.kind == "chat") {
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      if (!currentRoom.empty())
        c.sendChat(currentRoom, act.arg);
      else
        std::printf("[%s] chat skipped (not in a room)\n", user.c_str());
    } else if (act.kind == "leave") {
      c.sendLeave(currentRoom.empty() ? act.arg : currentRoom);
    }
  }

  std::printf("[%s] watching %d s for events...\n", user.c_str(), watchSec);
  for (int i = 0; i < watchSec * 10 && c.connected(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  c.disconnect();
  std::printf("[%s] done.\n", user.c_str());
  return 0;
}
