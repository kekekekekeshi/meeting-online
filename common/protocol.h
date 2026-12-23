// common/protocol.h
// 信令协议：消息类型 + 编解码（长度前缀 JSON 帧）。
// 帧格式：[4 字节大端长度 N][N 字节 UTF-8 JSON]。
#pragma once

#include "common/json.hpp"
#include "common/platform_net.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mproto {

using json = nlohmann::json;

// ---------------------------------------------------------------------------
// 消息类型
// ---------------------------------------------------------------------------
namespace type {
constexpr char kHello[] = "hello";          // C->S 连接后首个消息
constexpr char kHelloAck[] = "hello-ack";   // S->C 分配媒体端点/TURN 参数
constexpr char kListRooms[] = "list-rooms"; // C->S
constexpr char kRoomList[] = "room-list";   // S->C
constexpr char kCreateRoom[] = "create-room";   // C->S
constexpr char kCreateRoomAck[] = "create-room-ack";  // S->C
constexpr char kJoin[] = "join";             // C->S
constexpr char kJoined[] = "joined";         // S->C 加入成功 + 现有成员
constexpr char kLeave[] = "leave";           // C->S
constexpr char kLeft[] = "left";             // S->C 离开确认
constexpr char kPartJoined[] = "participant-joined";  // S->room
constexpr char kPartLeft[] = "participant-left";      // S->room
constexpr char kChat[] = "chat";             // C->S / S->room 广播
constexpr char kSetMuted[] = "set-muted";    // C->S
constexpr char kSetCam[] = "set-cam";        // C->S
constexpr char kState[] = "state";           // S->room 某成员状态变化
constexpr char kPing[] = "ping";             // C->S 心跳
constexpr char kPong[] = "pong";             // S->C
constexpr char kError[] = "error";           // S->C 错误
// Phase 4 公网穿透：客户端把选定下行端点（直连或 TURN 中继）登记给 SFU。
constexpr char kRegDownlink[] = "register-downlink";  // C->S {downlinkIp,downlinkPort,viaTurn}
constexpr char kDownlinkAck[] = "downlink-ack";       // S->C {ok}
// Phase 5 弱网：视频关键帧请求（丢包时接收端请求发送端重发 IDR）。
constexpr char kPli[] = "pli";  // C->S {fromUser,targetUser} / S->C {fromUser}
// Phase 5 体验：活跃说话人电平（发送端周期上送本端音频 RMS，0-1000）。
constexpr char kSpeakerLevel[] = "speaker-level";  // C->S {userId,level} / S->room
}  // namespace type

// ---------------------------------------------------------------------------
// 数据结构
// ---------------------------------------------------------------------------
struct Participant {
  std::string userId;
  std::string displayName;
  bool muted = false;
  bool camOff = false;
  uint32_t audioSsrc = 0;  // 该成员的音频流 RTP SSRC（客户端据此区分多路流）
  uint32_t videoSsrc = 0;  // 该成员的视频流 RTP SSRC

  json to_json() const;
  static Participant from_json(const json& j);
};

struct RoomInfo {
  std::string roomId;
  std::string name;
  int count = 0;
  int maxUsers = 0;

  json to_json() const;
  static RoomInfo from_json(const json& j);
};

// ---------------------------------------------------------------------------
// 消息构造（返回 JSON）
// ---------------------------------------------------------------------------
// TURN 长期凭据参数（SFU 经 hello-ack 下发，供严格防火墙客户端申请中继）。
struct TurnParams {
  std::string turnServer;  // TURN 服务器地址
  int turnPort = 3478;
  std::string username;  // 长期用户名
  std::string realm;
  std::string nonce;
  std::string password;
  bool enabled() const { return !turnServer.empty() && turnPort > 0; }
};

// hello 携带本端媒体 SSRC（音频/视频各一个随机 32 位值）。
json hello(const std::string& userId, const std::string& displayName,
           uint32_t audioSsrc = 0, uint32_t videoSsrc = 0);
// hello-ack 下发媒体上行端点 + 可选 TURN 参数。
json helloAck(const std::string& serverMediaIp, int uplinkPort,
              const TurnParams& turn = TurnParams{});
json createRoom(const std::string& name, int maxUsers);
json createRoomAck(const std::string& roomId, bool ok, const std::string& msg = "");
json listRooms();
json roomList(const std::vector<RoomInfo>& rooms);
json join(const std::string& roomId);
json joined(const std::string& roomId, const std::vector<Participant>& peers, bool ok,
            const std::string& msg = "");
json leave(const std::string& roomId);
json left();
json partJoined(const std::string& roomId, const Participant& p);
json partLeft(const std::string& roomId, const std::string& userId);
json chat(const std::string& roomId, const std::string& userId, const std::string& displayName,
          const std::string& text, long long ts);
json setMuted(bool muted);
json setCam(bool off);
json state(const std::string& roomId, const std::string& userId, bool muted, bool camOff);
json ping(long long ts);
json pong(long long ts);
json error(const std::string& code, const std::string& message);
// 登记下行端点（直连或 TURN 中继）。
json regDownlink(const std::string& downlinkIp, int downlinkPort, bool viaTurn);
json downlinkAck(bool ok);
// 视频关键帧请求（PLI）：接收端→SFU（targetUser=发送端）；SFU 转发给发送端（fromUser=请求方）。
json pli(const std::string& fromUser, const std::string& targetUser = "");
// 活跃说话人电平（发送端上送本端音频 RMS，0-1000）。
json speakerLevel(const std::string& userId, int level);

// 取消息类型字符串（缺失返回 ""）。
std::string msgType(const json& j);

// ---------------------------------------------------------------------------
// 帧读写（4 字节大端长度 + JSON 体）
// ---------------------------------------------------------------------------
// 将 JSON 消息编码为一帧并阻塞发送。
bool writeFrame(mnet::sock_t s, const json& msg);
// 阻塞读取一帧并解析为 out；成功返回 true，错误/超时/对端关闭返回 false。
bool readFrame(mnet::sock_t s, json& out, int timeoutMs);

}  // namespace mproto
