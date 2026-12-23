// server/signaling_server.h
// 信令服务器：TCP 接受连接、每连接一个 Session（独立线程读帧/分发），
// 维护用户->Session 注册表与 userId->房间/SSRC 映射，向房间成员广播信令，
// 并驱动 SFU 媒体转发（ServerMedia）。
#pragma once

#include "common/protocol.h"
#include "server/room_manager.h"
#include "server/server_media.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mserver {

class SignalingServer;

class Session {
public:
  Session(mnet::sock_t sock, SignalingServer* server) : sock_(sock), server_(server) {}
  ~Session();

  void run();  // 读循环：先等待 hello，再循环处理信令；返回前做清理。
  bool send(const mproto::json& msg);

  mnet::sock_t sock() const { return sock_; }
  const std::string& userId() const { return userId_; }
  const std::string& displayName() const { return displayName_; }
  const std::string& room() const { return room_; }
  void setRoom(const std::string& r) { room_ = r; }

private:
  void handle(const mproto::json& j);
  void onListRooms();
  void onCreateRoom(const mproto::json& j);
  void onJoin(const mproto::json& j);
  void onLeave(const mproto::json& j);
  void onChat(const mproto::json& j);
  void onSetMuted(const mproto::json& j);
  void onSetCam(const mproto::json& j);
  void onRegDownlink(const mproto::json& j);
  void onPli(const mproto::json& j);
  void onSpeakerLevel(const mproto::json& j);
  void onPing(const mproto::json& j);
  void cleanup();

  mnet::sock_t sock_;
  SignalingServer* server_;
  std::string userId_;
  std::string displayName_;
  std::string room_;
  std::mutex sendMu_;
  bool ended_ = false;
};

class SignalingServer {
public:
  explicit SignalingServer(RoomManager& rooms) : rooms_(rooms), media_(rooms_, [this](const std::string& uid) { return userRoomOf(uid); }) {}
  ~SignalingServer();

  bool start(const std::string& listenIp, int port, const std::string& mediaAnnounceIp = "127.0.0.1");
  void stop();
  bool running() const { return running_.load(); }
  // 配置 TURN 参数（经 hello-ack 下发给客户端，Phase 4）。
  void setTurnParams(const mproto::TurnParams& tp) { turn_ = tp; }
  const mproto::TurnParams& turnParams() const { return turn_; }

  RoomManager& rooms() { return rooms_; }
  ServerMedia& media() { return media_; }
  const std::string& mediaAnnounceIpRef() const { return mediaAnnounceIp_; }

  // 供 Session 调用（内部加锁）。
  void addOwned(std::shared_ptr<Session> s);
  void removeOwned(Session* s);
  void registerUser(const std::string& userId, Session* s);
  void unregisterUser(const std::string& userId);
  Session* userSession(const std::string& userId);
  void setSsrc(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc);
  void setRoom(const std::string& userId, const std::string& roomId);  // 空 roomId 表示离开
  std::string userRoomOf(const std::string& userId);
  // 组装某成员的 Participant（含 SSRC）。
  mproto::Participant makeParticipant(const std::string& userId, const std::string& displayName,
                                       bool muted, bool camOff);
  // 向 roomId 房间内、除 exceptUser 外的所有在线成员广播。
  void broadcastToRoom(const std::string& roomId, const mproto::json& msg,
                       const std::string& exceptUser = "");

private:
  void acceptLoop();
  void gcLoop();

  RoomManager& rooms_;
  ServerMedia media_;
  std::string mediaAnnounceIp_ = "127.0.0.1";
  mproto::TurnParams turn_;
  mnet::sock_t listenSock_ = mnet::invalid_sock();
  int port_ = 0;
  std::atomic<bool> running_{false};
  std::thread acceptThread_;
  std::thread gcThread_;
  std::mutex regMu_;
  std::vector<std::shared_ptr<Session>> all_;   // 所有权
  std::map<std::string, Session*> byUser_;      // userId -> session
  std::mutex stateMu_;
  std::map<std::string, std::string> userRoom_;                       // userId -> roomId
  std::map<std::string, std::pair<uint32_t, uint32_t>> userSsrc_;     // userId -> (audio,video)
};

}  // namespace mserver
