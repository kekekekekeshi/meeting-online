// common/turn_client.cpp
#include "common/turn_client.h"

#include <chrono>
#include <cstring>
#include <random>

#include "common/md5.h"

#ifndef PLATFORM_WINDOWS
#include <arpa/inet.h>
#else
#include <winsock2.h>
#endif

namespace mturn {

using mstun_cookie_t = uint32_t;
constexpr uint32_t kCookie = 0x2112A442;  // 与 STUN 相同的 Magic Cookie
const uint8_t kCk[4] = {0x21, 0x12, 0xA4, 0x42};

namespace {
long long nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
void appendAttr(std::vector<uint8_t>& out, uint16_t type, const uint8_t* val, size_t len) {
  out.push_back((type >> 8) & 0xff);
  out.push_back(type & 0xff);
  out.push_back((len >> 8) & 0xff);
  out.push_back(len & 0xff);
  for (size_t i = 0; i < len; ++i) out.push_back(val[i]);
  const size_t pad = (4 - (len & 3)) & 3;
  for (size_t i = 0; i < pad; ++i) out.push_back(0);
}
}  // namespace

uint16_t msgType(const uint8_t* d) { return static_cast<uint16_t>((d[0] << 8) | d[1]); }

bool isTurnMessage(const uint8_t* d, size_t len) {
  if (!d || len < 20) return false;
  if (d[0] & 0x80) return false;
  const uint32_t cookie = (static_cast<uint32_t>(d[4]) << 24) |
                          (static_cast<uint32_t>(d[5]) << 16) |
                          (static_cast<uint32_t>(d[6]) << 8) | static_cast<uint32_t>(d[7]);
  return cookie == kCookie;
}

bool findAttr(const uint8_t* d, size_t len, uint16_t type, const uint8_t** outVal, size_t* outLen) {
  if (!isTurnMessage(d, len)) return false;
  const int bodyLen = (d[2] << 8) | d[3];
  const uint8_t* p = d + 20;
  const uint8_t* end = d + 20 + bodyLen;
  while (p + 4 <= end) {
    const uint16_t at = (static_cast<uint16_t>(p[0]) << 8) | p[1];
    const uint16_t al = (static_cast<uint16_t>(p[2]) << 8) | p[3];
    if (p + 4 + al > end + 4) break;
    if (at == type) {
      if (outVal) *outVal = p + 4;
      if (outLen) *outLen = al;
      return true;
    }
    const size_t pad = (4 - (al & 3)) & 3;
    p += 4 + al + pad;
  }
  return false;
}

bool parseXorAddr(const uint8_t* v, size_t len, std::string& ip, int& port) {
  if (len != 12) return false;
  const int xport = (v[4] << 8) | v[5];
  port = xport ^ 0x2112;
  uint8_t ipb[4];
  for (int i = 0; i < 4; ++i) ipb[i] = v[6 + i] ^ kCk[i];
  char buf[32] = {0};
  if (inet_ntop(AF_INET, ipb, buf, sizeof(buf)) == nullptr) return false;
  ip = buf;
  return true;
}

// ---------------------------------------------------------------------------
// TurnClient
// ---------------------------------------------------------------------------
TurnClient::~TurnClient() {
  if (sock_ != mnet::invalid_sock()) mnet::closeSock(sock_);
}

std::vector<uint8_t> TurnClient::buildAuthMessage(
    uint16_t type,
    const std::vector<std::pair<uint16_t, std::vector<uint8_t>>>& bodyAttrs) {
  // 1) 拼 body（不含 MI）
  std::vector<uint8_t> body;
  for (auto& a : bodyAttrs) {
    appendAttr(body, a.first, a.second.data(), a.second.size());
  }
  // 2) 头（长度先取 body 长度，用于计算 MI）
  std::vector<uint8_t> msg(20, 0);
  msg[0] = (type >> 8) & 0xff;
  msg[1] = type & 0xff;
  msg[2] = (body.size() >> 8) & 0xff;
  msg[3] = body.size() & 0xff;
  msg[4] = (kCookie >> 24) & 0xff;
  msg[5] = (kCookie >> 16) & 0xff;
  msg[6] = (kCookie >> 8) & 0xff;
  msg[7] = kCookie & 0xff;
  for (int i = 0; i < 12; ++i) msg[8 + i] = txn_[i];
  // 3) MI = HMAC-MD5(key, header + body)
  std::vector<uint8_t> miInput;
  miInput.reserve(20 + body.size());
  miInput.insert(miInput.end(), msg.begin(), msg.end());
  miInput.insert(miInput.end(), body.begin(), body.end());
  std::vector<uint8_t> mi = mmd5::hmacMd5(reinterpret_cast<const uint8_t*>(key_.data()), key_.size(),
                                           miInput.data(), miInput.size());
  // 4) 追加 body 与 MI 属性，更新长度
  std::vector<uint8_t> out;
  out.reserve(20 + body.size() + 20);
  for (int i = 0; i < 20; ++i) out.push_back(msg[i]);
  out.insert(out.end(), body.begin(), body.end());
  appendAttr(out, kAttrMessageIntegrity, mi.data(), mi.size());
  const uint32_t finalLen = out.size() - 20;
  out[2] = (finalLen >> 8) & 0xff;
  out[3] = finalLen & 0xff;
  return out;
}

bool TurnClient::sendAndWait(const std::vector<uint8_t>& req, uint16_t successType, int timeoutMs,
                             std::vector<uint8_t>& resp) {
  if (!mnet::sendTo(sock_, req.data(), req.size(), cfg_.turnIp, cfg_.turnPort)) return false;
  uint8_t buf[512];
  const long long deadline = nowMs() + timeoutMs;
  while (true) {
    const long long left = deadline - nowMs();
    if (left <= 0) return false;
    const int t = left < 500 ? static_cast<int>(left) : 500;
    std::string fip;
    int fport = 0;
    const int n = mnet::recvFrom(sock_, buf, sizeof(buf), t, &fip, &fport);
    if (n <= 0) continue;
    if (!isTurnMessage(buf, static_cast<size_t>(n))) continue;
    const uint16_t t2 = msgType(buf);
    if (t2 == successType) {
      resp.assign(buf, buf + n);
      return true;
    }
    if ((t2 & 0x00f0) == 0x0010) {  // error response (0x011x)
      return false;
    }
  }
}

bool TurnClient::allocate(const Config& cfg, std::string& relayedIp, int& relayedPort) {
  cfg_ = cfg;
  // key = MD5(username:realm:password)
  const std::string keySrc = cfg.username + ":" + cfg.realm + ":" + cfg.password;
  auto k = mmd5::md5(keySrc);
  key_.assign(k.begin(), k.end());

  if (sock_ == mnet::invalid_sock()) {
    mnet::initNetwork();
    sock_ = mnet::makeSocket(SOCK_DGRAM);
    if (sock_ == mnet::invalid_sock()) return false;
    mnet::setReuseAddr(sock_, true);
    if (!mnet::bindUdp(sock_, cfg.bindIp, 0)) {
      mnet::closeSock(sock_);
      sock_ = mnet::invalid_sock();
      return false;
    }
  }
  // 随机事务 ID
  std::random_device rd;
  std::mt19937 rng(rd());
  for (int i = 0; i < 12; ++i) txn_[i] = static_cast<uint8_t>(rng() & 0xff);

  std::vector<std::pair<uint16_t, std::vector<uint8_t>>> attrs;
  auto sv = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
  attrs.emplace_back(kAttrUsername, sv(cfg.username));
  attrs.emplace_back(kAttrRealm, sv(cfg.realm));
  attrs.emplace_back(kAttrNonce, sv(cfg.nonce));

  const std::vector<uint8_t> req = buildAuthMessage(kAllocateReq, attrs);
  std::vector<uint8_t> resp;
  if (!sendAndWait(req, kAllocateSuccess, 3000, resp)) return false;
  const uint8_t* val = nullptr;
  size_t vlen = 0;
  if (!findAttr(resp.data(), resp.size(), kAttrXorRelayedAddress, &val, &vlen)) return false;
  if (!parseXorAddr(val, vlen, relayedIp, relayedPort)) return false;
  relayedIp_ = relayedIp;
  relayedPort_ = relayedPort;
  return true;
}

bool TurnClient::createPermission(const std::string& peerIp) {
  // 解析 peerIp 为 4 字节
  uint8_t ipb[4] = {0};
  if (inet_pton(AF_INET, peerIp.c_str(), ipb) != 1) return false;
  // XOR-PEER-ADDRESS：port=0（SFU 监听端口可变，建权限只需 IP；0 表示"任意端口"）
  uint8_t val[12];
  val[0] = 0; val[1] = 0; val[2] = 0x20; val[3] = 0x12;
  val[4] = 0x21; val[5] = 0x12;  // 0 ^ 0x2112
  for (int i = 0; i < 4; ++i) val[6 + i] = ipb[i] ^ kCk[i];

  std::vector<std::pair<uint16_t, std::vector<uint8_t>>> attrs;
  auto sv = [](const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); };
  attrs.emplace_back(kAttrUsername, sv(cfg_.username));
  attrs.emplace_back(kAttrRealm, sv(cfg_.realm));
  attrs.emplace_back(kAttrNonce, sv(cfg_.nonce));
  attrs.emplace_back(kAttrXorPeerAddress, std::vector<uint8_t>(val, val + 12));

  const std::vector<uint8_t> req = buildAuthMessage(kCreatePermReq, attrs);
  std::vector<uint8_t> resp;
  return sendAndWait(req, kCreatePermSuccess, 3000, resp);
}

bool TurnClient::sendToPeer(const std::string& peerIp, const uint8_t* data, size_t len) {
  uint8_t ipb[4] = {0};
  if (inet_pton(AF_INET, peerIp.c_str(), ipb) != 1) return false;
  uint8_t val[12];
  val[0] = 0; val[1] = 0; val[2] = 0x20; val[3] = 0x12;
  val[4] = 0x21; val[5] = 0x12;
  for (int i = 0; i < 4; ++i) val[6 + i] = ipb[i] ^ kCk[i];

  std::vector<std::pair<uint16_t, std::vector<uint8_t>>> attrs;
  attrs.emplace_back(kAttrXorPeerAddress, std::vector<uint8_t>(val, val + 12));
  attrs.emplace_back(kAttrData, std::vector<uint8_t>(data, data + len));
  // Send 无需 MI（使用已建立的权限）
  std::vector<uint8_t> msg(20, 0);
  msg[0] = (kSend >> 8) & 0xff;
  msg[1] = kSend & 0xff;
  for (int i = 0; i < 12; ++i) msg[8 + i] = txn_[i];
  msg[4] = (kCookie >> 24) & 0xff;
  msg[5] = (kCookie >> 16) & 0xff;
  msg[6] = (kCookie >> 8) & 0xff;
  msg[7] = kCookie & 0xff;
  std::vector<uint8_t> body;
  for (auto& a : attrs) appendAttr(body, a.first, a.second.data(), a.second.size());
  msg.insert(msg.end(), body.begin(), body.end());
  const uint32_t finalLen = body.size();
  msg[2] = (finalLen >> 8) & 0xff;
  msg[3] = finalLen & 0xff;
  return mnet::sendTo(sock_, msg.data(), msg.size(), cfg_.turnIp, cfg_.turnPort);
}

bool TurnClient::isDataIndication(const uint8_t* d, size_t len) {
  if (!isTurnMessage(d, len)) return false;
  return msgType(d) == kData;
}

bool TurnClient::extractData(const uint8_t* d, size_t len, std::vector<uint8_t>& out) {
  const uint8_t* val = nullptr;
  size_t vlen = 0;
  if (!findAttr(d, len, kAttrData, &val, &vlen)) return false;
  out.assign(val, val + vlen);
  return true;
}

}  // namespace mturn
