// server/signaling_server.cpp
#include "server/signaling_server.h"

#include <chrono>
#include <cstdio>

#ifdef PLATFORM_WINDOWS
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#endif

namespace mserver {

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------
Session::~Session() { mnet::closeSock(sock_); }

bool Session::send(const mproto::json& msg) {
  std::lock_guard<std::mutex> lk(sendMu_);
  return mproto::writeFrame(sock_, msg);
}

void Session::run() {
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
  const uint32_t audioSsrc = j.value("audioSsrc", 0u);
  const uint32_t videoSsrc = j.value("videoSsrc", 0u);
  server_->registerUser(userId_, this);
  server_->setSsrc(userId_, audioSsrc, videoSsrc);
  const int uplinkPort = server_->media().startUplink(userId_);
  send(mproto::helloAck(server_->mediaAnnounceIpRef(), uplinkPort, server_->turnParams()));
  std::printf("[session] hello user=%s name=%s audioSsrc=%u videoSsrc=%u uplink=%d\n", userId_.c_str(),
              displayName_.c_str(), audioSsrc, videoSsrc, uplinkPort);
  fflush(stdout);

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
  else if (t == mproto::type::kRegDownlink)
    onRegDownlink(j);
  else if (t == mproto::type::kPli)
    onPli(j);
  else if (t == mproto::type::kSpeakerLevel)
    onSpeakerLevel(j);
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
  const std::string reqRoomId = j.value("roomId", std::string());
  auto res = server_->rooms().joinRoom(reqRoomId, userId_, displayName_);
  if (!res.ok) {
    send(mproto::joined(reqRoomId, {}, false, res.msg));
    return;
  }
  // joinRoom 可能按名字回退匹配到真实房间，一律以 res.roomId（房间 ID）为准。
  const std::string roomId = res.roomId;
  room_ = roomId;
  server_->setRoom(userId_, roomId);
  // 向房间内其他成员广播“有人加入”（含 SSRC）。
  mproto::Participant me = server_->makeParticipant(userId_, displayName_, false, false);
  server_->broadcastToRoom(roomId, mproto::partJoined(roomId, me), userId_);
  // 回给本人完整成员列表（含 SSRC）。
  std::vector<mproto::Participant> parts;
  parts.reserve(res.peers.size());
  for (auto& m : res.peers)
    parts.push_back(server_->makeParticipant(m.userId, m.displayName, m.muted, m.camOff));
  send(mproto::joined(roomId, parts, true));
  std::printf("[room] user=%s joined %s%s (now %zu)\n", userId_.c_str(), roomId.c_str(),
              (reqRoomId != roomId) ? " (按名字匹配)" : "", res.peers.size());
  fflush(stdout);
}

void Session::onLeave(const mproto::json& j) {
  const std::string roomId = j.contains("roomId") ? j["roomId"].get<std::string>() : room_;
  if (roomId.empty() || room_ != roomId) {
    send(mproto::left());
    return;
  }
  server_->rooms().leaveRoom(roomId, userId_);
  server_->setRoom(userId_, "");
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
  server_->broadcastToRoom(room_, msg, "");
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

void Session::onRegDownlink(const mproto::json& j) {
  const std::string ip = j.value("downlinkIp", std::string());
  const int port = j.value("downlinkPort", 0);
  const bool viaTurn = j.value("viaTurn", false);
  if (ip.empty() || port <= 0) {
    send(mproto::downlinkAck(false));
    return;
  }
  server_->media().registerDownlink(userId_, ip, port);
  send(mproto::downlinkAck(true));
  std::printf("[session] user=%s registered downlink %s:%d%s\n", userId_.c_str(), ip.c_str(), port,
              viaTurn ? " (via TURN)" : " (direct)");
  fflush(stdout);
}

void Session::onPli(const mproto::json& j) {
  // 接收端请求某发送端的关键帧：转发给该发送端（fromUser=本会话）。
  const std::string target = j.value("targetUser", std::string());
  if (target.empty()) return;
  Session* t = server_->userSession(target);
  if (t) {
    t->send(mproto::pli(userId_, ""));
    std::printf("[pli] user=%s 请求 %s 的关键帧\n", userId_.c_str(), target.c_str());
    fflush(stdout);
  }
}

void Session::onSpeakerLevel(const mproto::json& j) {
  if (room_.empty()) return;
  int level = j.value("level", 0);
  if (level < 0) level = 0;
  if (level > 1000) level = 1000;
  // 广播给房间内其他成员（发送端无需收到自己的电平）。
  server_->broadcastToRoom(room_, mproto::speakerLevel(userId_, level), userId_);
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
    server_->setRoom(userId_, "");
    server_->broadcastToRoom(room_, mproto::partLeft(room_, userId_), userId_);
    room_.clear();
  }
  if (!userId_.empty()) {
    server_->media().stopUplink(userId_);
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

bool SignalingServer::start(const std::string& listenIp, int port, const std::string& mediaAnnounceIp) {
  if (!mnet::initNetwork()) return false;
  mediaAnnounceIp_ = mediaAnnounceIp.empty() ? "127.0.0.1" : mediaAnnounceIp;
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
  std::printf("[server] signaling on %s:%d  media announce ip=%s\n", listenIp.c_str(), port,
              mediaAnnounceIp_.c_str());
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
    std::lock_guard<std::mutex> lk(stateMu_);
    for (auto& kv : userSsrc_) media_.stopUplink(kv.first);
  }
  {
    std::lock_guard<std::mutex> lk(regMu_);
    all_.clear();
    byUser_.clear();
  }
  mnet::cleanupNetwork();
}

void SignalingServer::acceptLoop() {
  while (running_) {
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
  for (size_t i = 0; i < all_.size(); ++i)
    if (all_[i].get() == s) {
      all_.erase(all_.begin() + i);
      break;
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

void SignalingServer::setSsrc(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc) {
  std::lock_guard<std::mutex> lk(stateMu_);
  userSsrc_[userId] = {audioSsrc, videoSsrc};
}
void SignalingServer::setRoom(const std::string& userId, const std::string& roomId) {
  std::lock_guard<std::mutex> lk(stateMu_);
  if (roomId.empty())
    userRoom_.erase(userId);
  else
    userRoom_[userId] = roomId;
}
std::string SignalingServer::userRoomOf(const std::string& userId) {
  std::lock_guard<std::mutex> lk(stateMu_);
  auto it = userRoom_.find(userId);
  return it == userRoom_.end() ? std::string() : it->second;
}

mproto::Participant SignalingServer::makeParticipant(const std::string& userId,
                                                      const std::string& displayName, bool muted,
                                                      bool camOff) {
  mproto::Participant p;
  p.userId = userId;
  p.displayName = displayName;
  p.muted = muted;
  p.camOff = camOff;
  std::lock_guard<std::mutex> lk(stateMu_);
  auto it = userSsrc_.find(userId);
  if (it != userSsrc_.end()) {
    p.audioSsrc = it->second.first;
    p.videoSsrc = it->second.second;
  }
  return p;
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
