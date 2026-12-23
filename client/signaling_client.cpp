// client/signaling_client.cpp
#include "client/signaling_client.h"

#include <chrono>

namespace mclient {

namespace {
long long nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
}  // namespace

SignalingClient::~SignalingClient() { disconnect(); }

void SignalingClient::enableAutoReconnect(bool on) { reconnectEnabled_.store(on); }

bool SignalingClient::connect(const std::string& host, int port, const std::string& userId,
                              const std::string& displayName, uint32_t audioSsrc,
                              uint32_t videoSsrc) {
  const bool wantReconnect = reconnectEnabled_.load();  // 保留重连设置（disconnect 会重置）
  disconnect();
  stopAll_.store(false);  // connect 重置后允许长寿命线程运行
  reconnectEnabled_.store(wantReconnect);
  userId_ = userId;
  displayName_ = displayName;
  audioSsrc_ = audioSsrc;
  videoSsrc_ = videoSsrc;
  rcHost_ = host;
  rcPort_ = port;
  mnet::initNetwork();
  {
    std::lock_guard<std::mutex> lk(helloMu_);
    helloAcked_ = false;
    helloServerMediaIp_.clear();
    helloUplinkPort_ = 0;
    turnParams_ = mproto::TurnParams{};
  }
  if (!recvThread_.joinable())
    recvThread_ = std::thread([this] { recvLoop(); });
  if (!heartThread_.joinable())
    heartThread_ = std::thread([this] { heartLoop(); });

  // 等待初次 hello-ack（由接收循环处理后置位）
  std::unique_lock<std::mutex> lk(helloMu_);
  helloCv_.wait_for(lk, std::chrono::seconds(6),
                    [this] { return helloAcked_ || stopAll_.load(); });
  return helloAcked_;
}

// 建 socket + 连接 + 发送 hello（由接收线程调用，独占 socket）。不等待 hello-ack。
bool SignalingClient::establish() {
  {
    std::lock_guard<std::mutex> lk(sockMu_);
    if (sock_ != mnet::invalid_sock()) {
      mnet::closeSock(sock_);
      sock_ = mnet::invalid_sock();
    }
    sock_ = mnet::makeSocket(SOCK_STREAM);
  }
  mnet::sock_t s;
  {
    std::lock_guard<std::mutex> lk(sockMu_);
    s = sock_;
  }
  if (s == mnet::invalid_sock()) {
    status("socket create failed");
    connected_.store(false);
    return false;
  }
  if (!mnet::connectTcp(s, rcHost_, rcPort_)) {
    status("connect " + rcHost_ + ":" + std::to_string(rcPort_) + " failed");
    std::lock_guard<std::mutex> lk(sockMu_);
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
    connected_.store(false);
    return false;
  }
  connected_.store(true);
  {
    std::lock_guard<std::mutex> lk(helloMu_);
    helloAcked_ = false;
  }
  if (!sendRaw(mproto::hello(userId_, displayName_, audioSsrc_, videoSsrc_))) {
    connected_.store(false);
    return false;
  }
  return true;
}

void SignalingClient::disconnect() {
  stopAll_.store(true);
  reconnectEnabled_.store(false);
  connected_.store(false);
  helloCv_.notify_all();
  {
    std::lock_guard<std::mutex> lk(sockMu_);
    if (sock_ != mnet::invalid_sock()) {
      mnet::closeSock(sock_);
      sock_ = mnet::invalid_sock();
    }
  }
  if (recvThread_.joinable()) recvThread_.join();
  if (heartThread_.joinable()) heartThread_.join();
}

bool SignalingClient::sendRaw(const mproto::json& msg) {
  if (!connected_.load()) return false;
  mnet::sock_t s;
  {
    std::lock_guard<std::mutex> lk(sockMu_);
    s = sock_;
  }
  if (s == mnet::invalid_sock()) return false;
  std::lock_guard<std::mutex> lk(sendMu_);
  return mproto::writeFrame(s, msg);
}

void SignalingClient::sendCreateRoom(const std::string& name, int maxUsers) {
  sendRaw(mproto::createRoom(name, maxUsers));
}
void SignalingClient::sendListRooms() { sendRaw(mproto::listRooms()); }
void SignalingClient::sendJoin(const std::string& roomId) {
  lastRoom_ = roomId;  // 记住要重新加入的房间（断线重连后恢复，保留会议）
  sendRaw(mproto::join(roomId));
}
void SignalingClient::sendLeave(const std::string& roomId) {
  if (lastRoom_ == roomId) lastRoom_.clear();
  sendRaw(mproto::leave(roomId));
}
void SignalingClient::sendChat(const std::string& roomId, const std::string& text) {
  sendRaw(mproto::chat(roomId, userId_, "", text, nowMs()));
}
void SignalingClient::sendSetMuted(bool muted) { sendRaw(mproto::setMuted(muted)); }
void SignalingClient::sendSetCam(bool off) { sendRaw(mproto::setCam(off)); }
void SignalingClient::sendRegDownlink(const std::string& downlinkIp, int downlinkPort, bool viaTurn) {
  sendRaw(mproto::regDownlink(downlinkIp, downlinkPort, viaTurn));
}
void SignalingClient::sendPli(const std::string& targetUser) {
  sendRaw(mproto::pli(userId_, targetUser));
}
void SignalingClient::sendSpeakerLevel(int level) {
  sendRaw(mproto::speakerLevel(userId_, level));
}

bool SignalingClient::helloInfo(std::string& serverMediaIp, int& uplinkPort) {
  std::lock_guard<std::mutex> lk(helloMu_);
  serverMediaIp = helloServerMediaIp_;
  uplinkPort = helloUplinkPort_;
  return helloAcked_;
}

void SignalingClient::recvLoop() {
  bool everConnected = false;
  bool initialAttempted = false;
  bool shownInitialConnect = false;
  while (!stopAll_.load()) {
    if (!connected_.load()) {
      // 未连接：初次连接或（自动）重连
      if (initialAttempted && !reconnectEnabled_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        continue;  // 未开启自动重连：不再重试
      }
      initialAttempted = true;
      establish();
      if (!connected_.load()) {
        if (!reconnectEnabled_.load()) continue;
        std::this_thread::sleep_for(std::chrono::milliseconds(2000));  // 重连失败，稍后重试
        continue;
      }
      if (everConnected && !lastRoom_.empty()) {
        // 曾连接过 → 本次为重连：重新加入原房间，保留会议
        sendJoin(lastRoom_);
        status("reconnected, rejoined room " + lastRoom_);
      }
    }
    if (connected_.load()) everConnected = true;

    // 已连接：收帧（独占 socket）
    mnet::sock_t s;
    {
      std::lock_guard<std::mutex> lk(sockMu_);
      s = sock_;
    }
    if (s == mnet::invalid_sock()) {
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      continue;
    }
    const int r = mnet::pollFd(s, mnet::POLL_READ, 300);
    if (stopAll_.load()) break;
    if (!connected_.load()) continue;
    if (r < 0) {
      connected_.store(false);  // 对端关闭/错误 → 触发重连
      status("disconnected from server");
      continue;
    }
    if (r == 0) continue;  // 300ms 无数据
    mproto::json j;
    if (!mproto::readFrame(s, j, 1000)) {
      connected_.store(false);
      status("disconnected from server");
      continue;
    }
    const std::string t = mproto::msgType(j);
    if (t == mproto::type::kHelloAck) {
      {
        std::lock_guard<std::mutex> lk(helloMu_);
        helloServerMediaIp_ = j.value("serverMediaIp", std::string());
        helloUplinkPort_ = j.value("uplinkPort", 0);
        mproto::TurnParams tp;
        if (j.contains("turnServer")) {
          tp.turnServer = j.value("turnServer", std::string());
          tp.turnPort = j.value("turnPort", 3478);
          tp.username = j.value("turnUsername", std::string());
          tp.realm = j.value("turnRealm", std::string());
          tp.nonce = j.value("turnNonce", std::string());
          tp.password = j.value("turnPassword", std::string());
        }
        turnParams_ = tp;
        helloAcked_ = true;
      }
      helloCv_.notify_all();
      if (!shownInitialConnect) {
        shownInitialConnect = true;  // 初次连接成功（重连不重复提示）
        status("connected to " + rcHost_ + ":" + std::to_string(rcPort_));
      }
      continue;
    }
    if (t == mproto::type::kPong) continue;
    if (msgCb_) msgCb_(j);
  }
}

void SignalingClient::heartLoop() {
  while (!stopAll_.load()) {
    for (int i = 0; i < 50 && !stopAll_.load(); ++i) {
      if (!connected_.load()) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));  // 每 5s
    }
    if (stopAll_.load() || !connected_.load()) continue;
    sendRaw(mproto::ping(nowMs()));
  }
}

}  // namespace mclient
