// tools/av_cli.cpp
// 无 GUI 的媒体联调工具：连接服务器、加入房间、启动媒体（麦克风采集/扬声器混音），
// 运行 --duration 秒后打印收发统计，用于端到端验证“多人同时语音”链路。
// 用法:
//   av-cli --server ip:port --user <id> [--name <名>] [--room r1] [--duration 6] [--nomedia]
#include "client/ice_agent.h"
#include "client/media/media_client.h"
#include "client/signaling_client.h"
#include "common/protocol.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace {
struct Args {
  std::string server = "127.0.0.1:8000";
  std::string user, name, room = "r1";
  int duration = 6;
  bool nomedia = false;
  bool testpattern = false;  // 强制用测试图案（跳过相机，便于无相机环境验证）
  bool forceTurn = false;    // Phase 4：跳过直连，强制走 TURN 中继下行（需服务器启用 TURN）
};
}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // 不缓冲：崩溃时不丢失进度日志
  Args a;
  for (int i = 1; i < argc; ++i) {
    const std::string s = argv[i];
    auto nxt = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
    if (s == "--server" && i + 1 < argc) a.server = nxt();
    else if (s.rfind("--server=", 0) == 0) a.server = s.substr(9);
    else if (s == "--user" && i + 1 < argc) a.user = nxt();
    else if (s.rfind("--user=", 0) == 0) a.user = s.substr(7);
    else if (s == "--name" && i + 1 < argc) a.name = nxt();
    else if (s.rfind("--name=", 0) == 0) a.name = s.substr(7);
    else if (s == "--room" && i + 1 < argc) a.room = nxt();
    else if (s.rfind("--room=", 0) == 0) a.room = s.substr(7);
    else if (s == "--duration" && i + 1 < argc) a.duration = std::atoi(nxt());
    else if (s.rfind("--duration=", 0) == 0) a.duration = std::atoi(s.c_str() + 11);
    else if (s == "--nomedia") a.nomedia = true;
    else if (s == "--testpattern") a.testpattern = true;
    else if (s == "--force-turn") a.forceTurn = true;
  }
  if (a.user.empty()) a.user = "avuser";
  if (a.name.empty()) a.name = a.user;

  auto p = a.server.rfind(':');
  const std::string host = (p == std::string::npos) ? a.server : a.server.substr(0, p);
  int port = (p == std::string::npos) ? 8000 : std::atoi(a.server.substr(p + 1).c_str());
  if (port <= 0) port = 8000;

  std::mt19937 rng(std::random_device{}());
  auto rnd32 = [&] {
    uint32_t v = 0;
    do v = rng(); while (v == 0);
    return v;
  };
  const uint32_t audioSsrc = rnd32(), videoSsrc = rnd32();

  mclient::SignalingClient client;
  mmedia::MediaClient media;
  mclient::IceAgent ice;
  std::atomic<bool> joined{false};
  int memberCount = 0;
  client.onMessage([&](const mproto::json& j) {
    const std::string t = mproto::msgType(j);
    if (t == mproto::type::kJoined) {
      if (j.value("ok", false)) {
        joined.store(true);
        memberCount = j.contains("participants") ? static_cast<int>(j["participants"].size()) : 0;
        std::printf("[%s] joined %s members=%d\n", a.user.c_str(), j["roomId"].get<std::string>().c_str(),
                    memberCount);
        // 登记远端 SSRC
        if (j.contains("participants"))
          for (auto& mp : j["participants"]) {
            auto pp = mproto::Participant::from_json(mp);
            if (pp.userId != a.user && pp.audioSsrc != 0)
              media.setSource(pp.userId, pp.audioSsrc, pp.videoSsrc);
          }
      } else {
        std::printf("[%s] join failed: %s\n", a.user.c_str(), j.value("msg", "").c_str());
      }
    } else if (t == mproto::type::kPartJoined) {
      auto pp = mproto::Participant::from_json(j["participant"]);
      if (pp.userId != a.user && pp.audioSsrc != 0) media.setSource(pp.userId, pp.audioSsrc, pp.videoSsrc);
    } else if (t == mproto::type::kPartLeft) {
      media.removeSource(j["userId"].get<std::string>());
    }
  });
  client.onStatus([&](const std::string& s) {
    std::printf("[%s] <status> %s\n", a.user.c_str(), s.c_str());
  });

  if (!client.connect(host, port, a.user, a.name, audioSsrc, videoSsrc)) {
    std::fprintf(stderr, "connect failed\n");
    return 1;
  }
  client.sendJoin(a.room);
  // 等待 joined（最多 3s）
  for (int i = 0; i < 30 && !joined.load(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

  if (!a.nomedia) {
    std::string mediaIp;
    int uplinkPort = 0;
    if (client.helloInfo(mediaIp, uplinkPort) && uplinkPort > 0) {
      if (media.start(mediaIp, uplinkPort, audioSsrc, videoSsrc, "0", a.testpattern)) {
        // Phase 4：ICE agent 探测直连，不可达则回退 TURN 中继下行。
        ice.run(media, client, mediaIp, uplinkPort, a.forceTurn);
      } else {
        std::printf("[%s] 媒体启动失败（将仅信令）\n", a.user.c_str());
      }
    } else {
      std::printf("[%s] 无上行端口，媒体未启动\n", a.user.c_str());
    }
  }

  std::printf("[%s] 运行 %d 秒...\n", a.user.c_str(), a.duration);
  for (int i = 0; i < a.duration * 10 && client.connected(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

  std::printf("==== [%s] 结果 ====\n", a.user.c_str());
  std::printf("  joined=%d members=%d\n", joined.load() ? 1 : 0, memberCount);
  if (!a.nomedia) {
    std::printf("  上行音频RTP包数 = %lld\n", media.sentAudioPackets());
    std::printf("  上行视频RTP包数 = %lld\n", media.sentVideoPackets());
    std::printf("  下行解码音频帧数 = %lld  (>0 表示收到并解码了远端语音)\n", media.rxAudioFrames());
    std::printf("  下行解码视频帧数 = %lld  (>0 表示收到并解码了远端视频)\n", media.rxVideoFrames());
    std::printf("  ICE 下行模式 = %s\n", ice.mode().c_str());
  }
  ice.stop();
  media.stop();
  client.disconnect();
  std::printf("[%s] done.\n", a.user.c_str());
  return 0;
}
