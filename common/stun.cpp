// common/stun.cpp
#include "common/stun.h"

#include <chrono>
#include <cstring>
#include <random>

#ifndef PLATFORM_WINDOWS
#include <arpa/inet.h>
#else
#include <winsock2.h>
#endif

namespace mstun {

namespace {
long long nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
// Magic Cookie 的 4 个字节（XOR 用）。
const uint8_t kCk[4] = {0x21, 0x12, 0xA4, 0x42};

void fillTxn(uint8_t* b12) {
  std::random_device rd;
  std::mt19937 rng(rd());
  for (int i = 0; i < 12; ++i) b12[i] = static_cast<uint8_t>(rng() & 0xff);
}
}  // namespace

uint16_t msgType(const uint8_t* d) { return static_cast<uint16_t>((d[0] << 8) | d[1]); }

bool isStunMessage(const uint8_t* d, size_t len) {
  if (!d || len < kHeaderLen) return false;
  if (d[0] & 0x80) return false;  // RTP V=2 首字节 >= 0x80；STUN/TURN 类型首字节 < 0x80
  const uint32_t cookie = (static_cast<uint32_t>(d[4]) << 24) |
                          (static_cast<uint32_t>(d[5]) << 16) |
                          (static_cast<uint32_t>(d[6]) << 8) |
                          static_cast<uint32_t>(d[7]);
  return cookie == kMagicCookie;
}

std::vector<uint8_t> makeBindingRequest(std::vector<uint8_t>* outTxn) {
  std::vector<uint8_t> m(kHeaderLen, 0);
  m[0] = 0x00;
  m[1] = 0x01;  // Binding Request
  // m[2..3] = 长度 0（无属性）
  m[4] = (kMagicCookie >> 24) & 0xff;
  m[5] = (kMagicCookie >> 16) & 0xff;
  m[6] = (kMagicCookie >> 8) & 0xff;
  m[7] = kMagicCookie & 0xff;
  fillTxn(m.data() + 8);
  if (outTxn) outTxn->assign(m.begin() + 8, m.begin() + 20);
  return m;
}

std::vector<uint8_t> makeBindingSuccess(const uint8_t* req, const std::string& srcIp,
                                        int srcPort) {
  uint8_t ipb[4] = {0, 0, 0, 0};
  if (inet_pton(AF_INET, srcIp.c_str(), ipb) != 1) {
    // 非法地址：返回空（调用方应检查来源地址合法性）
    return {};
  }
  uint8_t attr[12];
  attr[0] = 0;
  attr[1] = 0;
  attr[2] = 0x20;  // 0x01 ^ 0x21 (family=IPv4)
  attr[3] = 0x12;  // (cookie >> 16) & 0xff
  const int xport = srcPort ^ 0x2112;
  attr[4] = (xport >> 8) & 0xff;
  attr[5] = xport & 0xff;
  for (int i = 0; i < 4; ++i) attr[6 + i] = ipb[i] ^ kCk[i];

  std::vector<uint8_t> m(kHeaderLen, 0);
  m[0] = 0x01;
  m[1] = 0x01;  // Binding Success
  m[2] = 0;
  m[3] = 16;    // 属性总长：4(头) + 12(值)
  for (int i = 4; i < kHeaderLen; ++i) m[i] = req[i];  // 复制 cookie + 事务 ID
  m.push_back(0x00);
  m.push_back(0x20);  // XOR-MAPPED-ADDRESS (0x0020；0x8028 是 FINGERPRINT)
  m.push_back(0x00);
  m.push_back(12);    // 值长度
  for (int i = 0; i < 12; ++i) m.push_back(attr[i]);
  return m;
}

bool parseMappedAddress(const uint8_t* d, size_t len, std::string& ip, int& port) {
  if (!isStunMessage(d, len)) return false;
  if (msgType(d) != kBindingSuccess) return false;
  const int bodyLen = (static_cast<int>(d[2]) << 8) | d[3];
  const uint8_t* p = d + kHeaderLen;
  const uint8_t* end = d + kHeaderLen + bodyLen;
  while (p + 4 <= end) {
    const uint16_t atype = (static_cast<uint16_t>(p[0]) << 8) | p[1];
    const uint16_t alen = (static_cast<uint16_t>(p[2]) << 8) | p[3];
    if (p + 4 + alen > end + 4) break;  // 越界保护
    if (atype == 0x0020 && alen == 12) {  // XOR-MAPPED-ADDRESS
      const uint8_t* v = p + 4;
      const int xport = (static_cast<int>(v[4]) << 8) | v[5];
      port = xport ^ 0x2112;
      uint8_t ipb[4];
      for (int i = 0; i < 4; ++i) ipb[i] = v[6 + i] ^ kCk[i];
      char buf[32] = {0};
      if (inet_ntop(AF_INET, ipb, buf, sizeof(buf)) == nullptr) return false;
      ip = buf;
      return true;
    }
    const size_t pad = (4 - (alen & 3)) & 3;
    p += 4 + alen + pad;
  }
  return false;
}

bool query(mnet::sock_t sock, const std::string& stunIp, int stunPort, int timeoutMs,
           std::string& mappedIp, int& mappedPort) {
  const std::vector<uint8_t> req = makeBindingRequest();
  if (!mnet::sendTo(sock, req.data(), req.size(), stunIp, stunPort)) return false;
  uint8_t buf[200];
  const long long deadline = nowMs() + timeoutMs;
  while (true) {
    const long long left = deadline - nowMs();
    if (left <= 0) return false;
    const int t = left < 500 ? static_cast<int>(left) : 500;
    std::string fromIp;
    int fromPort = 0;
    const int n = mnet::recvFrom(sock, buf, sizeof(buf), t, &fromIp, &fromPort);
    if (n <= 0) continue;
    if (!isStunMessage(buf, static_cast<size_t>(n))) continue;  // 跳过媒体/其它包
    if (msgType(buf) == kBindingSuccess)
      return parseMappedAddress(buf, static_cast<size_t>(n), mappedIp, mappedPort);
    if (msgType(buf) == kBindingError) return false;
  }
}

}  // namespace mstun
