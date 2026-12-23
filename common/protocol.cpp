// common/protocol.cpp
#include "common/protocol.h"

#include <cstring>

namespace mproto {

// ---------------------------------------------------------------------------
// 数据结构序列化
// ---------------------------------------------------------------------------
json Participant::to_json() const {
  json j;
  j["userId"] = userId;
  j["displayName"] = displayName;
  j["muted"] = muted;
  j["camOff"] = camOff;
  j["audioSsrc"] = audioSsrc;
  j["videoSsrc"] = videoSsrc;
  return j;
}
Participant Participant::from_json(const json& j) {
  Participant p;
  p.userId = j.value("userId", std::string());
  p.displayName = j.value("displayName", std::string());
  p.muted = j.value("muted", false);
  p.camOff = j.value("camOff", false);
  p.audioSsrc = j.value("audioSsrc", 0u);
  p.videoSsrc = j.value("videoSsrc", 0u);
  return p;
}

json RoomInfo::to_json() const {
  json j;
  j["roomId"] = roomId;
  j["name"] = name;
  j["count"] = count;
  j["maxUsers"] = maxUsers;
  return j;
}
RoomInfo RoomInfo::from_json(const json& j) {
  RoomInfo r;
  r.roomId = j.value("roomId", std::string());
  r.name = j.value("name", std::string());
  r.count = j.value("count", 0);
  r.maxUsers = j.value("maxUsers", 0);
  return r;
}

// ---------------------------------------------------------------------------
// 消息构造
// ---------------------------------------------------------------------------
static json base(const std::string& t) {
  json j;
  j["type"] = t;
  return j;
}

json hello(const std::string& userId, const std::string& displayName, uint32_t audioSsrc,
           uint32_t videoSsrc) {
  json j = base(type::kHello);
  j["userId"] = userId;
  j["displayName"] = displayName;
  j["audioSsrc"] = audioSsrc;
  j["videoSsrc"] = videoSsrc;
  return j;
}
json helloAck(const std::string& serverMediaIp, int uplinkPort, const TurnParams& turn) {
  json j = base(type::kHelloAck);
  j["serverMediaIp"] = serverMediaIp;
  j["uplinkPort"] = uplinkPort;
  if (turn.enabled()) {
    j["turnServer"] = turn.turnServer;
    j["turnPort"] = turn.turnPort;
    j["turnUsername"] = turn.username;
    j["turnRealm"] = turn.realm;
    j["turnNonce"] = turn.nonce;
    j["turnPassword"] = turn.password;
  }
  return j;
}
json createRoom(const std::string& name, int maxUsers) {
  json j = base(type::kCreateRoom);
  j["name"] = name;
  j["maxUsers"] = maxUsers;
  return j;
}
json createRoomAck(const std::string& roomId, bool ok, const std::string& msg) {
  json j = base(type::kCreateRoomAck);
  j["roomId"] = roomId;
  j["ok"] = ok;
  j["msg"] = msg;
  return j;
}
json listRooms() { return base(type::kListRooms); }
json roomList(const std::vector<RoomInfo>& rooms) {
  json j = base(type::kRoomList);
  json arr = json::array();
  for (auto& r : rooms) arr.push_back(r.to_json());
  j["rooms"] = arr;
  return j;
}
json join(const std::string& roomId) {
  json j = base(type::kJoin);
  j["roomId"] = roomId;
  return j;
}
json joined(const std::string& roomId, const std::vector<Participant>& peers, bool ok,
            const std::string& msg) {
  json j = base(type::kJoined);
  j["roomId"] = roomId;
  j["ok"] = ok;
  j["msg"] = msg;
  json arr = json::array();
  for (auto& p : peers) arr.push_back(p.to_json());
  j["participants"] = arr;
  return j;
}
json leave(const std::string& roomId) {
  json j = base(type::kLeave);
  j["roomId"] = roomId;
  return j;
}
json left() { return base(type::kLeft); }
json partJoined(const std::string& roomId, const Participant& p) {
  json j = base(type::kPartJoined);
  j["roomId"] = roomId;
  j["participant"] = p.to_json();
  return j;
}
json partLeft(const std::string& roomId, const std::string& userId) {
  json j = base(type::kPartLeft);
  j["roomId"] = roomId;
  j["userId"] = userId;
  return j;
}
json chat(const std::string& roomId, const std::string& userId, const std::string& displayName,
          const std::string& text, long long ts) {
  json j = base(type::kChat);
  j["roomId"] = roomId;
  j["userId"] = userId;
  j["displayName"] = displayName;
  j["text"] = text;
  j["ts"] = ts;
  return j;
}
json setMuted(bool muted) {
  json j = base(type::kSetMuted);
  j["muted"] = muted;
  return j;
}
json setCam(bool off) {
  json j = base(type::kSetCam);
  j["off"] = off;
  return j;
}
json state(const std::string& roomId, const std::string& userId, bool muted, bool camOff) {
  json j = base(type::kState);
  j["roomId"] = roomId;
  j["userId"] = userId;
  j["muted"] = muted;
  j["camOff"] = camOff;
  return j;
}
json ping(long long ts) {
  json j = base(type::kPing);
  j["ts"] = ts;
  return j;
}
json pong(long long ts) {
  json j = base(type::kPong);
  j["ts"] = ts;
  return j;
}
json error(const std::string& code, const std::string& message) {
  json j = base(type::kError);
  j["code"] = code;
  j["message"] = message;
  return j;
}

json regDownlink(const std::string& downlinkIp, int downlinkPort, bool viaTurn) {
  json j = base(type::kRegDownlink);
  j["downlinkIp"] = downlinkIp;
  j["downlinkPort"] = downlinkPort;
  j["viaTurn"] = viaTurn;
  return j;
}
json downlinkAck(bool ok) {
  json j = base(type::kDownlinkAck);
  j["ok"] = ok;
  return j;
}

json pli(const std::string& fromUser, const std::string& targetUser) {
  json j = base(type::kPli);
  j["fromUser"] = fromUser;
  if (!targetUser.empty()) j["targetUser"] = targetUser;
  return j;
}

json speakerLevel(const std::string& userId, int level) {
  json j = base(type::kSpeakerLevel);
  j["userId"] = userId;
  j["level"] = level;
  return j;
}

std::string msgType(const json& j) {
  if (!j.is_object() || !j.contains("type")) return std::string();
  return j["type"].get<std::string>();
}

// ---------------------------------------------------------------------------
// 帧读写
// ---------------------------------------------------------------------------
bool writeFrame(mnet::sock_t s, const json& msg) {
  const std::string body = msg.dump();
  uint32_t n = static_cast<uint32_t>(body.size());
  uint8_t hdr[4] = {
      static_cast<uint8_t>((n >> 24) & 0xff),
      static_cast<uint8_t>((n >> 16) & 0xff),
      static_cast<uint8_t>((n >> 8) & 0xff),
      static_cast<uint8_t>(n & 0xff),
  };
  if (!mnet::sendAll(s, hdr, 4)) return false;
  if (n == 0) return true;
  return mnet::sendAll(s, reinterpret_cast<const uint8_t*>(body.data()), body.size());
}

bool readFrame(mnet::sock_t s, json& out, int timeoutMs) {
  uint8_t hdr[4];
  if (!mnet::recvExact(s, hdr, 4, timeoutMs)) return false;
  uint32_t n = (static_cast<uint32_t>(hdr[0]) << 24) | (static_cast<uint32_t>(hdr[1]) << 16) |
               (static_cast<uint32_t>(hdr[2]) << 8) | static_cast<uint32_t>(hdr[3]);
  if (n == 0 || n > (16u * 1024u * 1024u)) return false;  // 合理上限 16MB
  std::string body;
  body.resize(n);
  if (!mnet::recvExact(s, reinterpret_cast<uint8_t*>(&body[0]), n, timeoutMs)) return false;
  out = json::parse(body, nullptr, false);
  if (out.is_discarded()) return false;
  return true;
}

}  // namespace mproto
