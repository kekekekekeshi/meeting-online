// client/signaling_client.h
// 信令客户端：TCP 连接服务器、hello 握手、心跳保活、收发信令消息。
// 收到的消息经 onMessage 回调（在接收线程中触发）交给上层处理。
// Phase 5：断线自动重连——接收线程独占 socket，断线后自动重连并重新加入原房间（保留会议）。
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

  // 连接并启动接收/心跳线程（长寿命）。阻塞至 hello-ack 或超时，成功返回 true。
  bool connect(const std::string& host, int port, const std::string& userId,
               const std::string& displayName, uint32_t audioSsrc = 0, uint32_t videoSsrc = 0);
  void disconnect();
  // Phase 5 体验：断线自动重连并重新加入原房间（保留会议）。
  void enableAutoReconnect(bool on);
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
  // 请求 targetUser 发送视频关键帧（PLI，Phase 5 弱网）。
  void sendPli(const std::string& targetUser);
  // 上送本端音频电平（活跃说话人标识，Phase 5 体验）。
  void sendSpeakerLevel(int level);

  void onMessage(MsgCallback cb) { msgCb_ = std::move(cb); }
  void onStatus(StatusCallback cb) { statusCb_ = std::move(cb); }

private:
  bool sendRaw(const mproto::json& msg);
  // 建 socket + 连接 + hello（由接收线程调用，独占 socket；不等待 hello-ack，ack 由接收循环处理）。
  bool establish();
  void recvLoop();   // 长寿命：独占 socket，收帧 + 断线重连 + 重入房间
  void heartLoop();  // 长寿命：连接后周期心跳
  void status(const std::string& s) {
    if (statusCb_) statusCb_(s);
  }

  mnet::sock_t sock_ = mnet::invalid_sock();  // 由 sockMu_ 保护
  std::mutex sockMu_;
  std::thread recvThread_;
  std::thread heartThread_;
  std::mutex sendMu_;
  std::atomic<bool> connected_{false};
  std::atomic<bool> stopAll_{false};        // 停止所有长寿命线程（disconnect/析构）
  std::atomic<bool> reconnectEnabled_{false};
  std::mutex helloMu_;
  std::condition_variable helloCv_;
  bool helloAcked_ = false;
  std::string helloServerMediaIp_;
  int helloUplinkPort_ = 0;
  mproto::TurnParams turnParams_;
  MsgCallback msgCb_;
  StatusCallback statusCb_;
  std::string userId_;
  std::string displayName_;
  uint32_t audioSsrc_ = 0, videoSsrc_ = 0;
  // Phase 5：重连目标与要重新加入的房间
  std::string rcHost_;
  int rcPort_ = 0;
  std::string lastRoom_;
};

}  // namespace mclient
