// server/signaling_server.h
// 信令服务器：TCP 接受连接、每连接一个 Session（独立线程读帧/分发），
// 维护用户->Session 注册表，并向房间成员广播信令消息。
#pragma once

#include "common/protocol.h"
#include "server/room_manager.h"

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

  // 读循环：先等待 hello，再循环处理信令；返回前做清理。
  void run();
  // 线程安全发送一帧。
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
  explicit SignalingServer(RoomManager& rooms) : rooms_(rooms) {}
  ~SignalingServer();

  bool start(const std::string& listenIp, int port);
  void stop();
  bool running() const { return running_.load(); }

  RoomManager& rooms() { return rooms_; }

  // 供 Session 调用（内部加锁）。
  void addOwned(std::shared_ptr<Session> s);
  void removeOwned(Session* s);
  void registerUser(const std::string& userId, Session* s);
  void unregisterUser(const std::string& userId);
  Session* userSession(const std::string& userId);
  // 向 roomId 房间内、除 exceptUser 外的所有在线成员广播。
  void broadcastToRoom(const std::string& roomId, const mproto::json& msg,
                       const std::string& exceptUser = "");

private:
  void acceptLoop();
  void gcLoop();

  RoomManager& rooms_;
  mnet::sock_t listenSock_ = mnet::invalid_sock();
  int port_ = 0;
  std::atomic<bool> running_{false};
  std::thread acceptThread_;
  std::thread gcThread_;
  std::mutex regMu_;
  std::vector<std::shared_ptr<Session>> all_;   // 所有权
  std::map<std::string, Session*> byUser_;      // userId -> session
};

}  // namespace mserver
