// client/ice_agent.h
// 客户端 ICE agent（Phase 4 公网穿透）：
//  1) 直连探测：用 STUN 向 SFU 发 Binding 请求，看 SFU 能否直达本端（SFU 兼任 STUN 服务器）。
//  2) 直连可达 → 用 SFU 从上行源学习到的地址（默认路径）。
//  3) 不可达（或 --force-turn）且 TURN 可用 → 申请 TURN 中继、对 SFU 建权限、
//     把中继地址登记为下行端点（register-downlink），并启动 TURN 接收线程把下行 RTP
//     （Data 指示）喂给媒体客户端解码。
#pragma once

#include <atomic>
#include <string>
#include <thread>

#include "common/platform_net.h"
#include "common/stun.h"
#include "common/turn_client.h"

namespace mmedia {
class MediaClient;  // 顶层前向声明（避免在 mclient 内重声明成不同类型）
}  // namespace mmedia

namespace mclient {

class SignalingClient;

class IceAgent {
public:
  IceAgent() = default;
  ~IceAgent();
  IceAgent(const IceAgent&) = delete;
  IceAgent& operator=(const IceAgent&) = delete;

  // 媒体启动后调用。返回 "direct" / "turn" / "direct-unreachable" / "turn-failed"。
  // sfuMediaIp/uplinkPort 来自 hello-ack；forceTurn 为真时跳过直连直接用 TURN。
  std::string run(mmedia::MediaClient& media, SignalingClient& signaling,
                  const std::string& sfuMediaIp, int uplinkPort, bool forceTurn = false);
  // 停止 TURN 接收线程并关闭 TURN socket。
  void stop();
  const std::string& mode() const { return mode_; }

private:
  void turnRecvLoop(mmedia::MediaClient& media);

  // 沙箱回环绑定地址（生产用 "0.0.0.0"）。
  static constexpr const char* kProbeBindIp = "127.0.0.1";

  std::string mode_ = "direct";
  mturn::TurnClient turn_;
  std::thread turnRecvTh_;
  std::atomic<bool> running_{false};
};

}  // namespace mclient
