// client/ice_agent.cpp
#include "client/ice_agent.h"

#include <cstdio>

#include "client/media/media_client.h"
#include "client/signaling_client.h"

namespace mclient {

IceAgent::~IceAgent() { stop(); }

std::string IceAgent::run(mmedia::MediaClient& media, SignalingClient& signaling,
                          const std::string& sfuMediaIp, int uplinkPort, bool forceTurn) {
  running_.store(true);

  // ---- 1) 直连探测（SFU 兼任 STUN 服务器）----
  bool directOk = false;  // forceTurn 时保持 false → 强制走 TURN
  if (!forceTurn) {
    mnet::initNetwork();
    auto s = mnet::makeSocket(SOCK_DGRAM);
    if (s == mnet::invalid_sock()) {
      directOk = false;
    } else {
      mnet::setReuseAddr(s, true);
      mnet::bindUdp(s, kProbeBindIp, 0);
      std::string mip;
      int mport = 0;
      directOk = mstun::query(s, sfuMediaIp, uplinkPort, 2000, mip, mport);
      mnet::closeSock(s);
      std::printf("[ice] direct probe to %s:%d -> %s%s\n", sfuMediaIp.c_str(), uplinkPort,
                  directOk ? "REACHABLE" : "unreachable",
                  directOk ? (" (mapped " + mip + ":" + std::to_string(mport) + ")").c_str() : "");
    }
  } else {
    std::printf("[ice] force-turn：跳过直连探测\n");
  }

  if (directOk) {
    mode_ = "direct";
    return mode_;
  }

  // ---- 2) 直连不可达 → TURN 回退 ----
  const mproto::TurnParams& tp = signaling.turnParams();
  if (!tp.enabled()) {
    std::printf("[ice] 直连不可达且无 TURN 参数，退回直连（下行可能不可达）\n");
    mode_ = "direct-unreachable";
    return mode_;
  }

  mturn::TurnClient::Config cfg;
  cfg.turnIp = tp.turnServer;
  cfg.turnPort = tp.turnPort;
  cfg.username = tp.username;
  cfg.realm = tp.realm;
  cfg.password = tp.password;
  cfg.nonce = tp.nonce;
  cfg.bindIp = kProbeBindIp;  // 沙箱回环（生产 0.0.0.0）

  std::string rip;
  int rport = 0;
  if (!turn_.allocate(cfg, rip, rport)) {
    std::printf("[ice] TURN allocate 失败\n");
    mode_ = "turn-failed";
    return mode_;
  }
  if (!turn_.createPermission(sfuMediaIp)) {
    std::printf("[ice] TURN createPermission 失败\n");
    mode_ = "turn-failed";
    return mode_;
  }
  // 把中继地址登记为下行端点（SFU 之后把下行发到中继，经 TURN 送达本端）。
  signaling.sendRegDownlink(rip, rport, true);
  std::printf("[ice] 使用 TURN 中继 %s:%d 作为下行端点（已登记给 SFU）\n", rip.c_str(), rport);

  mode_ = "turn";
  turnRecvTh_ = std::thread([this, &media] { turnRecvLoop(media); });
  return mode_;
}

void IceAgent::turnRecvLoop(mmedia::MediaClient& media) {
  uint8_t buf[2048];
  while (running_.load()) {
    std::string fip;
    int fport = 0;
    const int n = mnet::recvFrom(turn_.sock(), buf, sizeof(buf), 200, &fip, &fport);
    if (n <= 0) continue;
    if (!turn_.isDataIndication(buf, static_cast<std::size_t>(n))) continue;
    std::vector<uint8_t> data;
    if (turn_.extractData(buf, static_cast<std::size_t>(n), data))
      media.feedDownlink(data.data(), data.size());
  }
}

void IceAgent::stop() {
  running_.store(false);
  if (turnRecvTh_.joinable()) turnRecvTh_.join();
}

}  // namespace mclient
