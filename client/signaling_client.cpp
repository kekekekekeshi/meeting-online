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

bool SignalingClient::connect(const std::string& host, int port, const std::string& userId,
                              const std::string& displayName, uint32_t audioSsrc,
                              uint32_t videoSsrc) {
  disconnect();
  userId_ = userId;
  audioSsrc_ = audioSsrc;
  videoSsrc_ = videoSsrc;
  mnet::initNetwork();
  sock_ = mnet::makeSocket(SOCK_STREAM);
  if (sock_ == mnet::invalid_sock()) {
    status("socket create failed");
    return false;
  }
  if (!mnet::connectTcp(sock_, host, port)) {
    status("connect " + host + ":" + std::to_string(port) + " failed");
    mnet::closeSock(sock_);
    sock_ = mnet::invalid_sock();
    return false;
  }
  connected_.store(true);
  stopHeart_.store(false);
  {
    std::lock_guard<std::mutex> lk(helloMu_);
    helloAcked_ = false;
    helloServerMediaIp_.clear();
    helloUplinkPort_ = 0;
    turnParams_ = mproto::TurnParams{};
  }
  // 发送 hello（携带本端媒体 SSRC）。
  if (!sendRaw(mproto::hello(userId, displayName, audioSsrc_, videoSsrc_))) {
    status("send hello failed");
    connected_.store(false);
    return false;
  }
  recvThread_ = std::thread([this] { recvLoop(); });
  heartThread_ = std::thread([this] { heartLoop(); });
  status("connected to " + host + ":" + std::to_string(port));

  // 等待 hello-ack（最多 5s）。
  std::unique_lock<std::mutex> lk(helloMu_);
  bool ok = helloCv_.wait_for(lk, std::chrono::seconds(5),
                              [this] { return helloAcked_ || !connected_.load(); });
  return ok && helloAcked_;
}

void SignalingClient::disconnect() {
  stopHeart_.store(true);
  connected_.store(false);
  helloCv_.notify_all();
  if (sock_ != mnet::invalid_sock()) {
    mnet::closeSock(sock_);  // 唤醒可能阻塞在 recv 的接收线程
    sock_ = mnet::invalid_sock();
  }
  if (heartThread_.joinable()) heartThread_.join();
  if (recvThread_.joinable()) recvThread_.join();
}

bool SignalingClient::sendRaw(const mproto::json& msg) {
  if (!connected_.load() || sock_ == mnet::invalid_sock()) return false;
  std::lock_guard<std::mutex> lk(sendMu_);
  return mproto::writeFrame(sock_, msg);
}

void SignalingClient::sendCreateRoom(const std::string& name, int maxUsers) {
  sendRaw(mproto::createRoom(name, maxUsers));
}
void SignalingClient::sendListRooms() { sendRaw(mproto::listRooms()); }
void SignalingClient::sendJoin(const std::string& roomId) { sendRaw(mproto::join(roomId)); }
void SignalingClient::sendLeave(const std::string& roomId) { sendRaw(mproto::leave(roomId)); }
void SignalingClient::sendChat(const std::string& roomId, const std::string& text) {
  sendRaw(mproto::chat(roomId, userId_, "", text, nowMs()));
}
void SignalingClient::sendSetMuted(bool muted) { sendRaw(mproto::setMuted(muted)); }
void SignalingClient::sendSetCam(bool off) { sendRaw(mproto::setCam(off)); }
void SignalingClient::sendRegDownlink(const std::string& downlinkIp, int downlinkPort, bool viaTurn) {
  sendRaw(mproto::regDownlink(downlinkIp, downlinkPort, viaTurn));
}

bool SignalingClient::helloInfo(std::string& serverMediaIp, int& uplinkPort) {
  std::lock_guard<std::mutex> lk(helloMu_);
  serverMediaIp = helloServerMediaIp_;
  uplinkPort = helloUplinkPort_;
  return helloAcked_;
}

void SignalingClient::recvLoop() {
  // 用较短的 poll 超时轮询，使 disconnect() 能尽快唤醒本线程（关 socket 未必能唤醒
  // 一次长 poll）。真正的“对端关闭/错误”会在 readFrame 中立即返回 false。
  long long lastDataMs = nowMs();
  while (connected_.load()) {
    if (nowMs() - lastDataMs > 30000) break;  // 30s 无任何数据 => 判离线
    const int r = mnet::pollFd(sock_, mnet::POLL_READ, 300);
    if (!connected_.load()) break;
    if (r < 0) break;  // socket 错误/已关闭
    if (r == 0) continue;  // 300ms 内无数据
    mproto::json j;
    if (!mproto::readFrame(sock_, j, 1000)) break;  // 读失败 = 对端关闭/错误
    lastDataMs = nowMs();
    const std::string t = mproto::msgType(j);
    if (t == mproto::type::kHelloAck) {
      {
        std::lock_guard<std::mutex> lk(helloMu_);
        helloServerMediaIp_ = j.value("serverMediaIp", std::string());
        helloUplinkPort_ = j.value("uplinkPort", 0);
        helloAcked_ = true;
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
      }
      helloCv_.notify_all();
      continue;
    }
    if (t == mproto::type::kPong) continue;
    if (msgCb_) msgCb_(j);
  }
  connected_.store(false);
  stopHeart_.store(true);
  status("disconnected from server");
}

void SignalingClient::heartLoop() {
  while (connected_.load() && !stopHeart_.load()) {
    for (int i = 0; i < 50 && connected_.load() && !stopHeart_.load(); ++i)
      std::this_thread::sleep_for(std::chrono::milliseconds(100));  // 每 5s
    if (!connected_.load() || stopHeart_.load()) break;
    sendRaw(mproto::ping(nowMs()));
  }
}

}  // namespace mclient
