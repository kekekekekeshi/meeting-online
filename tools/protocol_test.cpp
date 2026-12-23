// tools/protocol_test.cpp
// 单元测试：信令协议消息编解码往返一致（含中文、多成员 Participant、各消息类型）。
// 用法: protocol_test
#include <cstdio>
#include <string>

#include "common/protocol.h"

namespace {
int g_fail = 0;
#define CHECK(cond)                                            \
  do {                                                         \
    if (!(cond)) {                                             \
      std::printf("  FAIL: %s (line %d)\n", #cond, __LINE__); \
      ++g_fail;                                                \
    }                                                          \
  } while (0)

mproto::json msg(const mproto::json& j) { return j; }  // 直接取（本协议 JSON 即编码）
}  // namespace

int main() {
  using namespace mproto;
  using namespace mproto::type;

  // ---- Participant 往返 ----
  {
    Participant p;
    p.userId = "u-中文";
    p.displayName = "显示名·Bob";
    p.muted = true;
    p.camOff = false;
    p.audioSsrc = 0xDEADBEEF;
    p.videoSsrc = 0x12345678;
    auto q = Participant::from_json(p.to_json());
    CHECK(q.userId == p.userId);
    CHECK(q.displayName == p.displayName);
    CHECK(q.muted == p.muted);
    CHECK(q.camOff == p.camOff);
    CHECK(q.audioSsrc == p.audioSsrc);
    CHECK(q.videoSsrc == p.videoSsrc);
  }
  // ---- RoomInfo 往返 ----
  {
    RoomInfo r;
    r.roomId = "r1";
    r.name = "会议·Room";
    r.count = 3;
    r.maxUsers = 9;
    auto q = RoomInfo::from_json(r.to_json());
    CHECK(q.roomId == r.roomId);
    CHECK(q.name == r.name);
    CHECK(q.count == r.count);
    CHECK(q.maxUsers == r.maxUsers);
  }
  // ---- hello ----
  {
    auto j = hello("alice", "Alice·甲", 111, 222);
    CHECK(msgType(j) == std::string(kHello));
    CHECK(j["userId"].get<std::string>() == "alice");
    CHECK(j["displayName"].get<std::string>() == "Alice·甲");
    CHECK(j["audioSsrc"].get<uint32_t>() == 111);
    CHECK(j["videoSsrc"].get<uint32_t>() == 222);
  }
  // ---- helloAck 含 TURN 参数 ----
  {
    TurnParams tp;
    tp.turnServer = "1.2.3.4";
    tp.turnPort = 3478;
    tp.username = "user1";
    tp.realm = "realm";
    tp.nonce = "nonce";
    tp.password = "pass";
    auto j = helloAck("9.9.9.9", 5000, tp);
    CHECK(msgType(j) == std::string(kHelloAck));
    CHECK(j["serverMediaIp"].get<std::string>() == "9.9.9.9");
    CHECK(j["uplinkPort"].get<int>() == 5000);
    CHECK(j["turnServer"].get<std::string>() == "1.2.3.4");
    CHECK(j["turnPort"].get<int>() == 3478);
    CHECK(j["turnPassword"].get<std::string>() == "pass");
  }
  // ---- joined 多成员 ----
  {
    std::vector<Participant> parts;
    Participant a;
    a.userId = "A";
    a.audioSsrc = 1;
    a.videoSsrc = 2;
    Participant b;
    b.userId = "B";
    b.muted = true;
    b.audioSsrc = 3;
    parts = {a, b};
    auto j = joined("r1", parts, true);
    CHECK(msgType(j) == std::string(kJoined));
    CHECK(j["roomId"].get<std::string>() == "r1");
    CHECK(j["ok"].get<bool>() == true);
    CHECK(j["participants"].size() == 2);
    auto pa = Participant::from_json(j["participants"][0]);
    auto pb = Participant::from_json(j["participants"][1]);
    CHECK(pa.userId == "A");
    CHECK(pa.audioSsrc == 1);
    CHECK(pb.userId == "B");
    CHECK(pb.muted == true);
  }
  // ---- partJoined ----
  {
    Participant p;
    p.userId = "C";
    p.displayName = "C·丙";
    auto j = partJoined("r1", p);
    CHECK(msgType(j) == std::string(kPartJoined));
    auto q = Participant::from_json(j["participant"]);
    CHECK(q.userId == "C");
    CHECK(q.displayName == "C·丙");
  }
  // ---- partLeft ----
  {
    auto j = partLeft("r1", "A");
    CHECK(msgType(j) == std::string(kPartLeft));
    CHECK(j["userId"].get<std::string>() == "A");
  }
  // ---- chat（中文） ----
  {
    auto j = chat("r1", "A", "甲", "你好，世界！👋", 12345);
    CHECK(msgType(j) == std::string(kChat));
    CHECK(j["text"].get<std::string>() == "你好，世界！👋");
    CHECK(j["ts"].get<long long>() == 12345);
    CHECK(j["displayName"].get<std::string>() == "甲");
  }
  // ---- setMuted / state ----
  {
    auto jm = setMuted(true);
    CHECK(msgType(jm) == std::string(kSetMuted));
    CHECK(jm["muted"].get<bool>() == true);
    auto js = state("r1", "A", true, false);
    CHECK(msgType(js) == std::string(kState));
    CHECK(js["userId"].get<std::string>() == "A");
    CHECK(js["muted"].get<bool>() == true);
    CHECK(js["camOff"].get<bool>() == false);
  }
  // ---- ping / pong ----
  {
    auto jp = ping(999);
    CHECK(msgType(jp) == std::string(kPing));
    CHECK(jp["ts"].get<long long>() == 999);
    auto jo = pong(999);
    CHECK(msgType(jo) == std::string(kPong));
    CHECK(jo["ts"].get<long long>() == 999);
  }
  // ---- regDownlink / downlinkAck ----
  {
    auto jd = regDownlink("1.2.3.4", 5000, true);
    CHECK(msgType(jd) == std::string(kRegDownlink));
    CHECK(jd["downlinkIp"].get<std::string>() == "1.2.3.4");
    CHECK(jd["downlinkPort"].get<int>() == 5000);
    CHECK(jd["viaTurn"].get<bool>() == true);
    auto ja = downlinkAck(true);
    CHECK(msgType(ja) == std::string(kDownlinkAck));
    CHECK(ja["ok"].get<bool>() == true);
  }
  // ---- error ----
  {
    auto je = error("bad-hello", "first must be hello");
    CHECK(msgType(je) == std::string(kError));
    CHECK(je["code"].get<std::string>() == "bad-hello");
  }
  // ---- createRoom / createRoomAck / roomList ----
  {
    auto jc = createRoom("TP", 9);
    CHECK(msgType(jc) == std::string(kCreateRoom));
    CHECK(jc["name"].get<std::string>() == "TP");
    auto ja = createRoomAck("r9", true);
    CHECK(msgType(ja) == std::string(kCreateRoomAck));
    CHECK(ja["roomId"].get<std::string>() == "r9");
    CHECK(ja["ok"].get<bool>() == true);
  }

  if (g_fail == 0) {
    std::printf("RESULT: OK (protocol round-trip, all messages)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (%d checks failed)\n", g_fail);
  return 1;
}
