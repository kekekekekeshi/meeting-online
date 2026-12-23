// client/signaling_client.h
// 信令客户端：TCP 连接服务器、hello 握手、心跳保活、收发信令消息。
// 收到的消息经 onMessage 回调（在接收线程中触发）交给 GUI 主线程处理。
#pragma once

#include "common/protocol.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace mclient {

class SignalingClient {
public:
  using MsgCallback = std::function<void(const mproto::json&)>;
  using StatusCallback = std::function<void(const std::string&)>;

  SignalingClient() = default;
  ~SignalingClient();

  // 连接并完成 hello 握手（阻塞至 hello-ack 或超时）。成功返回 true。
  // audioSsrc/videoSsrc 为本端媒体流标识（随 hello 上送）。
  bool connect(const std::string& host, int port, const std::string& userId,
               const std::string& displayName, uint32_t audioSsrc = 0, uint32_t videoSsrc = 0);
  void disconnect();
  bool connected() const { return connected_.load(); }
  const std::string& userId() const { return userId_; }
  // hello-ack 携带的媒体端点（连接成功后读取）。
  bool helloInfo(std::string& serverMediaIp, int& uplinkPort);
  // hello-ack 携带的 TURN 参数（Phase 4；无则 enabled()==false）。
  const mproto::TurnParams& turnParams() const { return turnParams_; }

  void sendCreateRoom(const std::string& name, int maxUsers);
  void sendListRooms();
  void sendJoin(const std::string& roomId);
  void sendLeave(const std::string& roomId);
  void sendChat(const std::string& roomId, const std::string& text);
  void sendSetMuted(bool muted);
  void sendSetCam(bool off);
  // 登记下行端点（直连/TURN 中继）给 SFU（Phase 4）。
  void sendRegDownlink(const std::string& downlinkIp, int downlinkPort, bool viaTurn);

  void onMessage(MsgCallback cb) { msgCb_ = std::move(cb); }
  void onStatus(StatusCallback cb) { statusCb_ = std::move(cb); }

private:
  bool sendRaw(const mproto::json& msg);
  void recvLoop();
  void heartLoop();
  void status(const std::string& s) {
    if (statusCb_) statusCb_(s);
  }

  mnet::sock_t sock_ = mnet::invalid_sock();
  std::thread recvThread_;
  std::thread heartThread_;
  std::mutex sendMu_;
  std::atomic<bool> connected_{false};
  std::atomic<bool> stopHeart_{false};
  std::mutex helloMu_;
  std::condition_variable helloCv_;
  bool helloAcked_ = false;
  std::string helloServerMediaIp_;
  int helloUplinkPort_ = 0;
  mproto::TurnParams turnParams_;
  MsgCallback msgCb_;
  StatusCallback statusCb_;
  std::string userId_;
  uint32_t audioSsrc_ = 0, videoSsrc_ = 0;
};

}  // namespace mclient
