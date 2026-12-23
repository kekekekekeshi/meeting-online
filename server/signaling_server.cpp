// server/signaling_server.cpp
#include "server/signaling_server.h"

#include <chrono>
#include <cstdio>

#ifdef PLATFORM_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace mserver {

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------
Session::~Session() {
  mnet::closeSock(sock_);
}

bool Session::send(const mproto::json& msg) {
  std::lock_guard<std::mutex> lk(sendMu_);
  return mproto::writeFrame(sock_, msg);
}

void Session::run() {
  // 1) 首个消息必须是 hello（10s 超时）。
  mproto::json j;
  if (!mproto::readFrame(sock_, j, 10000)) {
    cleanup();
    return;
  }
  if (mproto::msgType(j) != mproto::type::kHello) {
    send(mproto::error("bad-hello", "first message must be hello"));
    cleanup();
    return;
  }
  userId_ = j.value("userId", std::string());
  displayName_ = j.value("displayName", userId_);
  if (userId_.empty()) {
    send(mproto::error("empty-user", "userId required"));
    cleanup();
    return;
  }
  server_->registerUser(userId_, this);
  // Phase 1 无媒体端点；Phase 2/4 会填充真实 uplink/TURN。
  send(mproto::helloAck("0.0.0.0", 0));
  std::printf("[session] hello user=%s name=%s\n", userId_.c_str(), displayName_.c_str());
  fflush(stdout);

  // 2) 主循环（30s 无消息视为离线）。
  const int kReadTimeoutMs = 30000;
  while (server_->running()) {
    mproto::json m;
    if (!mproto::readFrame(sock_, m, kReadTimeoutMs)) break;
    handle(m);
    if (!room_.empty()) server_->rooms().touch(room_, userId_);
  }
  cleanup();
}

void Session::handle(const mproto::json& j) {
  const std::string t = mproto::msgType(j);
  if (t == mproto::type::kPing)
    onPing(j);
  else if (t == mproto::type::kListRooms)
    onListRooms();
  else if (t == mproto::type::kCreateRoom)
    onCreateRoom(j);
  else if (t == mproto::type::kJoin)
    onJoin(j);
  else if (t == mproto::type::kLeave)
    onLeave(j);
  else if (t == mproto::type::kChat)
    onChat(j);
  else if (t == mproto::type::kSetMuted)
    onSetMuted(j);
  else if (t == mproto::type::kSetCam)
    onSetCam(j);
}

void Session::onListRooms() {
  auto rooms = server_->rooms().listRooms();
  std::vector<mproto::RoomInfo> infos;
  infos.reserve(rooms.size());
  for (auto& r : rooms) {
    mproto::RoomInfo ri;
    ri.roomId = r.roomId;
    ri.name = r.name;
    ri.count = static_cast<int>(r.members.size());
    ri.maxUsers = r.maxUsers;
    infos.push_back(std::move(ri));
  }
  send(mproto::roomList(infos));
}

void Session::onCreateRoom(const mproto::json& j) {
  const std::string name = j.value("name", std::string());
  int maxUsers = j.value("maxUsers", 9);
  std::string roomId;
  if (!server_->rooms().createRoom(name, maxUsers, roomId)) {
    send(mproto::createRoomAck("", false, "create failed"));
    return;
  }
  send(mproto::createRoomAck(roomId, true));
  std::printf("[room] created id=%s name=%s\n", roomId.c_str(), name.c_str());
  fflush(stdout);
}

void Session::onJoin(const mproto::json& j) {
  const std::string roomId = j.value("roomId", std::string());
  if (room_ == roomId) {
    // 已在该房：直接回 joined。
    auto peers = server_->rooms().membersOf(roomId);
    std::vector<mproto::Participant> parts;
    for (auto& m : peers) {
      mproto::Participant p;
      p.userId = m.userId;
      p.displayName = m.displayName;
      p.muted = m.muted;
      p.camOff = m.camOff;
      parts.push_back(p);
    }
    send(mproto::joined(roomId, parts, true));
    return;
  }
  auto res = server_->rooms().joinRoom(roomId, userId_, displayName_);
  if (!res.ok) {
    send(mproto::joined(roomId, {}, false, res.msg));
    return;
  }
  room_ = roomId;
  // 向房间内其他成员广播“有人加入”。
  mproto::Participant me;
  me.userId = userId_;
  me.displayName = displayName_;
  server_->broadcastToRoom(roomId, mproto::partJoined(roomId, me), userId_);
  // 回给本人完整成员列表。
  std::vector<mproto::Participant> parts;
  for (auto& m : res.peers) {
    mproto::Participant p;
    p.userId = m.userId;
    p.displayName = m.displayName;
    p.muted = m.muted;
    p.camOff = m.camOff;
    parts.push_back(p);
  }
  send(mproto::joined(roomId, parts, true));
  std::printf("[room] user=%s joined %s (now %zu)\n", userId_.c_str(), roomId.c_str(),
              res.peers.size());
  fflush(stdout);
}

void Session::onLeave(const mproto::json& j) {
  const std::string roomId = j.contains("roomId") ? j["roomId"].get<std::string>() : room_;
  if (roomId.empty() || room_ != roomId) {
    send(mproto::left());
    return;
  }
  server_->rooms().leaveRoom(roomId, userId_);
  server_->broadcastToRoom(roomId, mproto::partLeft(roomId, userId_), userId_);
  room_.clear();
  send(mproto::left());
  std::printf("[room] user=%s left %s\n", userId_.c_str(), roomId.c_str());
  fflush(stdout);
}

void Session::onChat(const mproto::json& j) {
  if (room_.empty()) return;
  const std::string text = j.value("text", std::string());
  if (text.empty()) return;
  auto msg = mproto::chat(room_, userId_, displayName_, text, RoomManager::nowMs());
  // 广播给整个房间（含发送者，作为唯一消息来源）。
  server_->broadcastToRoom(room_, msg, /*exceptUser=*/"");
}

void Session::onSetMuted(const mproto::json& j) {
  if (room_.empty()) return;
  const bool muted = j.value("muted", false);
  server_->rooms().setMuted(room_, userId_, muted);
  auto self = server_->rooms().membersOf(room_);
  bool camOff = false;
  for (auto& m : self)
    if (m.userId == userId_) {
      camOff = m.camOff;
      break;
    }
  server_->broadcastToRoom(room_, mproto::state(room_, userId_, muted, camOff), userId_);
}

void Session::onSetCam(const mproto::json& j) {
  if (room_.empty()) return;
  const bool off = j.value("off", false);
  server_->rooms().setCamOff(room_, userId_, off);
  auto self = server_->rooms().membersOf(room_);
  bool muted = false;
  for (auto& m : self)
    if (m.userId == userId_) {
      muted = m.muted;
      break;
    }
  server_->broadcastToRoom(room_, mproto::state(room_, userId_, muted, off), userId_);
}

void Session::onPing(const mproto::json& j) {
  const long long ts = j.value("ts", 0LL);
  send(mproto::pong(ts));
}

void Session::cleanup() {
  if (ended_) return;
  ended_ = true;
  if (!room_.empty()) {
    server_->rooms().leaveRoom(room_, userId_);
    server_->broadcastToRoom(room_, mproto::partLeft(room_, userId_), userId_);
    room_.clear();
  }
  if (!userId_.empty()) {
    server_->unregisterUser(userId_);
    std::printf("[session] user=%s disconnected\n", userId_.c_str());
    fflush(stdout);
  }
  server_->removeOwned(this);
  mnet::closeSock(sock_);
}

// ---------------------------------------------------------------------------
// SignalingServer
// ---------------------------------------------------------------------------
SignalingServer::~SignalingServer() { stop(); }

bool SignalingServer::start(const std::string& listenIp, int port) {
  if (!mnet::initNetwork()) return false;
  listenSock_ = mnet::makeSocket(SOCK_STREAM);
  if (listenSock_ == mnet::invalid_sock()) return false;
  mnet::setReuseAddr(listenSock_, true);
  if (!mnet::bindListen(listenSock_, listenIp, port, 64)) {
    std::fprintf(stderr, "[server] bind %s:%d failed\n", listenIp.c_str(), port);
    mnet::closeSock(listenSock_);
    return false;
  }
  port_ = port;
  running_.store(true);
  acceptThread_ = std::thread([this] { acceptLoop(); });
  gcThread_ = std::thread([this] { gcLoop(); });
  std::printf("[server] signaling listening on %s:%d\n", listenIp.c_str(), port);
  fflush(stdout);
  return true;
}

void SignalingServer::stop() {
  if (!running_.exchange(false)) return;
  if (listenSock_ != mnet::invalid_sock()) {
    mnet::closeSock(listenSock_);
    listenSock_ = mnet::invalid_sock();
  }
  if (acceptThread_.joinable()) acceptThread_.join();
  if (gcThread_.joinable()) gcThread_.join();
  {
    std::lock_guard<std::mutex> lk(regMu_);
    all_.clear();
    byUser_.clear();
  }
  mnet::cleanupNetwork();
}

void SignalingServer::acceptLoop() {
  while (running_) {
    // 用 poll 等待可 accept，避免 stop() 时永久阻塞。
    const int r = mnet::pollFd(listenSock_, mnet::POLL_READ, 250);
    if (r < 0) break;
    if (!(r & mnet::POLL_READ)) continue;
#ifdef PLATFORM_WINDOWS
    sockaddr_in addr{};
    int alen = sizeof(addr);
    SOCKET c = accept(listenSock_, reinterpret_cast<sockaddr*>(&addr), &alen);
    if (c == INVALID_SOCKET) continue;
    auto sp = std::make_shared<Session>(static_cast<mnet::sock_t>(c), this);
#else
    sockaddr_in addr{};
    socklen_t alen = sizeof(addr);
    int c = accept(listenSock_, reinterpret_cast<sockaddr*>(&addr), &alen);
    if (c < 0) continue;
    auto sp = std::make_shared<Session>(static_cast<mnet::sock_t>(c), this);
#endif
    addOwned(sp);
    std::thread([sp] { sp->run(); }).detach();
  }
}

void SignalingServer::gcLoop() {
  // 每 10s 回收：30s 未活动的成员、空闲 120s 的空房间。
  while (running_) {
    for (int i = 0; i < 10 && running_; ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    if (!running_) break;
    auto stale = rooms_.reapStaleMembers(30000);
    for (auto& p : stale) {
      broadcastToRoom(p.first, mproto::partLeft(p.first, p.second));
      std::printf("[gc] stale member user=%s in %s removed\n", p.second.c_str(), p.first.c_str());
      fflush(stdout);
    }
    auto empty = rooms_.reapEmptyRooms(120000);
    for (auto& id : empty) {
      std::printf("[gc] empty room %s reaped\n", id.c_str());
      fflush(stdout);
    }
  }
}

void SignalingServer::addOwned(std::shared_ptr<Session> s) {
  std::lock_guard<std::mutex> lk(regMu_);
  all_.push_back(std::move(s));
}

void SignalingServer::removeOwned(Session* s) {
  std::lock_guard<std::mutex> lk(regMu_);
  for (size_t i = 0; i < all_.size(); ++i) {
    if (all_[i].get() == s) {
      all_.erase(all_.begin() + i);
      break;
    }
  }
}

void SignalingServer::registerUser(const std::string& userId, Session* s) {
  std::lock_guard<std::mutex> lk(regMu_);
  byUser_[userId] = s;
}

void SignalingServer::unregisterUser(const std::string& userId) {
  std::lock_guard<std::mutex> lk(regMu_);
  byUser_.erase(userId);
}

Session* SignalingServer::userSession(const std::string& userId) {
  std::lock_guard<std::mutex> lk(regMu_);
  auto it = byUser_.find(userId);
  return it == byUser_.end() ? nullptr : it->second;
}

void SignalingServer::broadcastToRoom(const std::string& roomId, const mproto::json& msg,
                                      const std::string& exceptUser) {
  auto members = rooms_.membersOf(roomId);
  for (auto& m : members) {
    if (m.userId == exceptUser) continue;
    Session* s = userSession(m.userId);
    if (s) s->send(msg);
  }
}

}  // namespace mserver
