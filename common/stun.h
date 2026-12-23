// common/stun.h
// STUN (RFC 5389) 精简实现：Binding 客户端 + 可复用的服务器响应构造。
// 仅支持 IPv4、匿名 Binding（无 USERNAME/FINGERPRINT/ICE-CONTROLLING 等），
// 足够 SFU 场景（SFU 兼任 STUN 服务器）与沙箱内往返/可达性验证。
//
// 消息头(20B)：[2B 类型][2B 长度][4B Magic Cookie=0x2112A442][12B 事务ID]
// 属性：[2B 类型][2B 长度][值(4 字节对齐填充)]。XOR-MAPPED-ADDRESS=0x8028。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "common/platform_net.h"

namespace mstun {

constexpr uint32_t kMagicCookie = 0x2112A442;
constexpr int kHeaderLen = 20;

enum Type : uint16_t {
  kBindingRequest = 0x0001,
  kBindingSuccess = 0x0101,
  kBindingError = 0x0110,
};

// 取消息类型（要求 len>=2）。
uint16_t msgType(const uint8_t* d);

// 判断一个 UDP 负载是否为 STUN 消息（首字节 < 0x80 排除 RTP(V=2) 且 Magic Cookie 匹配）。
bool isStunMessage(const uint8_t* d, size_t len);

// 构造一个 Binding Request（20 字节头、无属性）。outTxn 若非空则回填 12 字节事务 ID
// （调用方可据此匹配响应；本实现按"首个合法 Binding Success"匹配，事务 ID 仅记录）。
std::vector<uint8_t> makeBindingRequest(std::vector<uint8_t>* outTxn = nullptr);

// 构造 Binding Success 响应（含 XOR-MAPPED-ADDRESS = srcIp:srcPort）。
// req 传入对应的 Binding Request（用于复制 Magic Cookie 与事务 ID）。
std::vector<uint8_t> makeBindingSuccess(const uint8_t* req, const std::string& srcIp, int srcPort);

// 从 Binding Success 响应解析 XOR-MAPPED-ADDRESS（IPv4）。成功返回 true 并填 ip/port。
bool parseMappedAddress(const uint8_t* d, size_t len, std::string& ip, int& port);

// 客户端查询：用 sock 向 stunIp:stunPort 发 Binding Request，在 timeoutMs 内等待
// Binding Success 并解析出本端映射地址。期间收到的非 STUN 包（如媒体 RTP）会被跳过。
// 成功返回 true 并填 mappedIp/mappedPort。
//
// 注意：sock 上不应有其它线程并发 recvFrom（会抢走 STUN 响应）。ICE agent 应在
// 媒体接收线程启动前，于本端媒体 socket 上调用，使学到的映射与下行媒体一致。
bool query(mnet::sock_t sock, const std::string& stunIp, int stunPort, int timeoutMs,
           std::string& mappedIp, int& mappedPort);

}  // namespace mstun
