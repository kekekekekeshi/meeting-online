// common/turn_client.h
// TURN (RFC 5766) 精简客户端：Allocate / CreatePermission / 接收 Data 指示。
// 支持长期凭据（username/realm/password → key=MD5(user:realm:pw)，
// MESSAGE-INTEGRITY=HMAC-MD5）。
//
// SFU 场景只需"入站中继"：客户端向 TURN 申请一个中继地址 R 并对 SFU 建权限，
// 之后 SFU 把下行发到 R，TURN 转发到客户端的 TURN socket（以 Data 指示形式）。
// 上行仍走直连（客户端→SFU 出站始终可达），无需经 TURN 发送。
//
// 属性码/方法码在本头统一定义，客户端与测试 TURN 服务器共用，保证内部一致。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "common/platform_net.h"

namespace mturn {

// ---------------- 方法/消息类型（type = method 或 method|0x0100(success)） ----------------
constexpr uint16_t kAllocateReq = 0x0003;
constexpr uint16_t kAllocateSuccess = 0x0103;
constexpr uint16_t kRefreshReq = 0x0004;
constexpr uint16_t kRefreshSuccess = 0x0104;
constexpr uint16_t kCreatePermReq = 0x0008;
constexpr uint16_t kCreatePermSuccess = 0x0108;
constexpr uint16_t kSend = 0x0006;
constexpr uint16_t kData = 0x0007;  // Data 指示：relay→client 的下行负载

// ---------------- 属性类型（客户端/测试服务器共用） ----------------
constexpr uint16_t kAttrErrorCode = 0x0009;
constexpr uint16_t kAttrUsername = 0x0006;
constexpr uint16_t kAttrRealm = 0x0014;
constexpr uint16_t kAttrNonce = 0x0015;
constexpr uint16_t kAttrMessageIntegrity = 0x0008;
constexpr uint16_t kAttrXorRelayedAddress = 0x0050;  // Allocate 响应中的中继地址
constexpr uint16_t kAttrXorPeerAddress = 0x0012;     // CreatePermission/Send 的对端
constexpr uint16_t kAttrData = 0x0013;               // Data 指示 / Send 的负载

// ---------------- 通用消息工具 ----------------
uint16_t msgType(const uint8_t* d);
bool isTurnMessage(const uint8_t* d, size_t len);
// 在 [data,len) 的 TURN 属性中查找 type，返回 (值指针, 值长度)；未找到返回 false。
bool findAttr(const uint8_t* d, size_t len, uint16_t type, const uint8_t** outVal,
              size_t* outLen);
// 解析 XOR 编码的 IPv4 地址属性（XOR-RELAYED-ADDRESS / XOR-PEER-ADDRESS，12 字节值）。
bool parseXorAddr(const uint8_t* val, size_t len, std::string& ip, int& port);

class TurnClient {
public:
  struct Config {
    std::string turnIp;   // TURN 服务器地址
    int turnPort = 3478;  // TURN 端口（UDP）
    std::string username;  // 长期用户名
    std::string realm;
    std::string password;
    std::string nonce;     // 服务器下发（本实现经 hello-ack 预下发，省去 401 挑战往返）
    std::string bindIp = "0.0.0.0";  // 本端 TURN socket 绑定地址（沙箱回环建议 "127.0.0.1"）
  };

  TurnClient() = default;
  ~TurnClient();
  TurnClient(const TurnClient&) = delete;
  TurnClient& operator=(const TurnClient&) = delete;

  // 建 TURN socket 并发送 Allocate（带长期凭据认证），等待 Allocate Success，
  // 解析出中继地址 relayedIp:relayedPort。成功返回 true。
  bool allocate(const Config& cfg, std::string& relayedIp, int& relayedPort);
  // 对 peerIp 建权限（使 peerIp 能到达本中继地址）。成功返回 true。
  bool createPermission(const std::string& peerIp);
  // 经中继向 peerIp 发送一个负载（本 SFU 场景一般不用：上行走直连）。
  bool sendToPeer(const std::string& peerIp, const uint8_t* data, size_t len);

  // 判断 TURN socket 收到的包是否为 Data 指示，是则取出负载（下行 RTP）返回 true。
  bool isDataIndication(const uint8_t* d, size_t len);
  bool extractData(const uint8_t* d, size_t len, std::vector<uint8_t>& out);

  mnet::sock_t sock() const { return sock_; }
  const std::string& relayedIp() const { return relayedIp_; }
  int relayedPort() const { return relayedPort_; }

private:
  // 构造带 MESSAGE-INTEGRITY 的 TURN 消息（先拼 body 属性，再算 HMAC 追加 MI，最后更新长度）。
  std::vector<uint8_t> buildAuthMessage(uint16_t type,
                                        const std::vector<std::pair<uint16_t, std::vector<uint8_t>>>& bodyAttrs);
  // 发送 req 并在 timeoutMs 内等待 successType 响应；成功返回 true 并回填 resp。
  bool sendAndWait(const std::vector<uint8_t>& req, uint16_t successType, int timeoutMs,
                   std::vector<uint8_t>& resp);

  mnet::sock_t sock_ = mnet::invalid_sock();
  Config cfg_;
  std::string key_;  // MD5(user:realm:pw)
  uint8_t txn_[12] = {0};
  std::string relayedIp_;
  int relayedPort_ = 0;
};

}  // namespace mturn
