// tools/turn_test.cpp
// 自包含 TURN 中继往返自检：同进程起一个"测试 TURN 服务器"（含中继 socket），
// 客户端完成 Allocate(长期凭据, 服务器校验 MESSAGE-INTEGRITY) + CreatePermission(SFU)，
// 随后"SFU"向中继地址发一个 UDP 包，测试服务器经中继以 Data 指示转发给客户端 TURN socket，
// 客户端取出负载并校验一致。验证：TURN 客户端消息/认证正确 + 入站中继路径可用。
// 用法: turn-test
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef PLATFORM_WINDOWS
#include <arpa/inet.h>
#endif

#include "common/md5.h"
#include "common/platform_net.h"
#include "common/turn_client.h"

namespace {

// 在 msg[0..miStart) 上以 pre-MI 长度重算并校验 MESSAGE-INTEGRITY。
bool verifyMI(const uint8_t* d, size_t len, const std::string& user, const std::string& realm,
              const std::string& pw) {
  const uint8_t* miVal = nullptr;
  size_t miLen = 0;
  // 找 MI 属性及其起始偏移
  const int bodyLen = (d[2] << 8) | d[3];
  const uint8_t* p = d + 20;
  const uint8_t* end = d + 20 + bodyLen;
  size_t miStart = 0;
  while (p + 4 <= end) {
    const uint16_t at = (p[0] << 8) | p[1];
    const uint16_t al = (p[2] << 8) | p[3];
    if (at == mturn::kAttrMessageIntegrity) {
      miStart = static_cast<size_t>(p - d);
      miVal = p + 4;
      miLen = al;
      break;
    }
    const size_t pad = (4 - (al & 3)) & 3;
    p += 4 + al + pad;
  }
  if (miLen != 16) return false;
  const std::string keySrc = user + ":" + realm + ":" + pw;
  auto key = mmd5::md5(keySrc);
  // prefix = [0..miStart)，头部长字段重写为 miStart-20
  std::vector<uint8_t> prefix(d, d + miStart);
  const uint32_t preLen = miStart - 20;
  prefix[2] = (preLen >> 8) & 0xff;
  prefix[3] = preLen & 0xff;
  auto expect = mmd5::hmacMd5(key.data(), key.size(), prefix.data(), prefix.size());
  return std::memcmp(expect.data(), miVal, 16) == 0;
}

struct TestTurnServer {
  mnet::sock_t listen = mnet::invalid_sock();
  std::string ip;
  int port = 0;
  std::string user = "user1", realm = "testrealm", nonce = "nonce123", password = "secret";

  // 共享状态（listen 线程写、relay 线程读）——用 mu_ 保护，避免数据竞争。
  std::mutex mu_;
  std::string clientIp;
  int clientPort = 0;
  std::string peerAllowed;
  mnet::sock_t relay = mnet::invalid_sock();
  std::string relayIp;
  int relayPort = 0;
  std::atomic<bool> running{false};
  std::thread listenTh, relayTh;

  bool start() {
    mnet::initNetwork();
    listen = mnet::makeSocket(SOCK_DGRAM);
    mnet::setReuseAddr(listen, true);
    if (!mnet::bindUdp(listen, "127.0.0.1", 0)) return false;
    mnet::localEndpoint(listen, ip, port);
    running.store(true);
    listenTh = std::thread([this] { listenLoop(); });
    relayTh = std::thread([this] { relayLoop(); });
    return true;
  }
  void stop() {
    running.store(false);
    if (listenTh.joinable()) listenTh.join();
    if (relayTh.joinable()) relayTh.join();
    if (listen != mnet::invalid_sock()) mnet::closeSock(listen);
    mnet::sock_t r = mnet::invalid_sock();
    { std::lock_guard<std::mutex> lk(mu_); r = relay; }
    if (r != mnet::invalid_sock()) mnet::closeSock(r);
  }

  std::vector<uint8_t> makeSuccess(const uint8_t* req, uint16_t type,
                                   const std::vector<std::vector<uint8_t>>& attrVals,
                                   const uint16_t* attrTypes, size_t nAttrs) {
    std::vector<uint8_t> m(20, 0);
    m[0] = (type >> 8) & 0xff;
    m[1] = type & 0xff;
    const uint32_t ck = 0x2112A442;
    m[4] = (ck >> 24) & 0xff;
    m[5] = (ck >> 16) & 0xff;
    m[6] = (ck >> 8) & 0xff;
    m[7] = ck & 0xff;
    for (int i = 0; i < 12; ++i) m[8 + i] = req[8 + i];  // 复制事务 ID
    std::vector<uint8_t> body;
    for (size_t i = 0; i < nAttrs; ++i) {
      body.push_back((attrTypes[i] >> 8) & 0xff);
      body.push_back(attrTypes[i] & 0xff);
      body.push_back((attrVals[i].size() >> 8) & 0xff);
      body.push_back(attrVals[i].size() & 0xff);
      body.insert(body.end(), attrVals[i].begin(), attrVals[i].end());
      const size_t pad = (4 - (attrVals[i].size() & 3)) & 3;
      for (size_t k = 0; k < pad; ++k) body.push_back(0);
    }
    m.insert(m.end(), body.begin(), body.end());
    const uint32_t finalLen = body.size();
    m[2] = (finalLen >> 8) & 0xff;
    m[3] = finalLen & 0xff;
    return m;
  }
  std::vector<uint8_t> xorAddrVal(const std::string& ip, int port) {
    uint8_t ipb[4] = {0};
    inet_pton(AF_INET, ip.c_str(), ipb);
    static const uint8_t ck[4] = {0x21, 0x12, 0xA4, 0x42};
    std::vector<uint8_t> v(12);
    v[2] = 0x20;
    v[3] = 0x12;
    const int xport = port ^ 0x2112;
    v[4] = (xport >> 8) & 0xff;
    v[5] = xport & 0xff;
    for (int i = 0; i < 4; ++i) v[6 + i] = ipb[i] ^ ck[i];
    return v;
  }

  void listenLoop() {
    uint8_t buf[512];
    while (running.load()) {
      std::string fip;
      int fport = 0;
      const int n = mnet::recvFrom(listen, buf, sizeof(buf), 200, &fip, &fport);
      if (n <= 0) continue;
      if (!mturn::isTurnMessage(buf, static_cast<size_t>(n))) continue;
      const uint16_t t = mturn::msgType(buf);
      std::vector<uint8_t> resp;
      std::string sendIp;
      int sendPort = 0;
      {
        std::lock_guard<std::mutex> lk(mu_);
        if (clientIp.empty()) {
          clientIp = fip;
          clientPort = fport;
        } else if (fip != clientIp) {
          continue;  // 非本客户端
        }
        if (t == mturn::kAllocateReq) {
          if (!verifyMI(buf, static_cast<size_t>(n), user, realm, password)) {
            std::printf("[turn-srv] Allocate MI 校验失败\n");
            continue;
          }
          if (relay == mnet::invalid_sock()) {
            relay = mnet::makeSocket(SOCK_DGRAM);
            mnet::setReuseAddr(relay, true);
            mnet::bindUdp(relay, "127.0.0.1", 0);
            mnet::localEndpoint(relay, relayIp, relayPort);
          }
          std::vector<std::vector<uint8_t>> vals = {xorAddrVal(relayIp, relayPort)};
          const uint16_t types[1] = {mturn::kAttrXorRelayedAddress};
          resp = makeSuccess(buf, mturn::kAllocateSuccess, vals, types, 1);
        } else if (t == mturn::kCreatePermReq) {
          if (!verifyMI(buf, static_cast<size_t>(n), user, realm, password)) continue;
          const uint8_t* v = nullptr;
          size_t vl = 0;
          if (mturn::findAttr(buf, static_cast<size_t>(n), mturn::kAttrXorPeerAddress, &v, &vl)) {
            std::string pip;
            int pp;
            mturn::parseXorAddr(v, vl, pip, pp);
            peerAllowed = pip;
          }
          resp = makeSuccess(buf, mturn::kCreatePermSuccess, {}, nullptr, 0);
        }
        sendIp = clientIp;
        sendPort = clientPort;
      }
      if (!resp.empty()) mnet::sendTo(listen, resp.data(), resp.size(), sendIp, sendPort);
    }
  }

  void relayLoop() {
    uint8_t buf[2048];
    while (running.load()) {
      // 锁内拷贝共享状态，锁外做 I/O
      mnet::sock_t r = mnet::invalid_sock();
      std::string peer, cip;
      int cport = 0;
      {
        std::lock_guard<std::mutex> lk(mu_);
        r = relay;
        peer = peerAllowed;
        cip = clientIp;
        cport = clientPort;
      }
      if (r == mnet::invalid_sock() || cip.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        continue;
      }
      std::string fip;
      int fport = 0;
      const int n = mnet::recvFrom(r, buf, sizeof(buf), 100, &fip, &fport);
      if (n <= 0) continue;
      if (!peer.empty() && fip != peer) continue;  // 只转发已授权对端
      // 以 Data 指示转发给客户端
      std::vector<uint8_t> m(20, 0);
      const uint32_t ck = 0x2112A442;
      m[0] = (mturn::kData >> 8) & 0xff;
      m[1] = mturn::kData & 0xff;
      m[4] = (ck >> 24) & 0xff;
      m[5] = (ck >> 16) & 0xff;
      m[6] = (ck >> 8) & 0xff;
      m[7] = ck & 0xff;
      std::vector<uint8_t> body;
      body.push_back((mturn::kAttrData >> 8) & 0xff);
      body.push_back(mturn::kAttrData & 0xff);
      body.push_back((n >> 8) & 0xff);
      body.push_back(n & 0xff);
      body.insert(body.end(), buf, buf + n);
      const size_t pad = (4 - (n & 3)) & 3;
      for (size_t k = 0; k < pad; ++k) body.push_back(0);
      m.insert(m.end(), body.begin(), body.end());
      const uint32_t finalLen = body.size();
      m[2] = (finalLen >> 8) & 0xff;
      m[3] = finalLen & 0xff;
      mnet::sendTo(listen, m.data(), m.size(), cip, cport);
    }
  }
};

}  // namespace

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);  // 不缓冲：崩溃时保留进度
  TestTurnServer srv;
  if (!srv.start()) {
    std::fprintf(stderr, "test turn server failed to start\n");
    return 1;
  }
  std::printf("test TURN server on %s:%d (realm=%s user=%s)\n", srv.ip.c_str(), srv.port,
              srv.realm.c_str(), srv.user.c_str());

  // 模拟 SFU 的一个 UDP socket（作为已授权对端）
  auto sfu = mnet::makeSocket(SOCK_DGRAM);
  mnet::bindUdp(sfu, "127.0.0.1", 0);
  std::string sfuIp;
  int sfuPort = 0;
  mnet::localEndpoint(sfu, sfuIp, sfuPort);

  // ---- 客户端 ----
  mturn::TurnClient client;
  mturn::TurnClient::Config cfg;
  cfg.turnIp = srv.ip;
  cfg.turnPort = srv.port;
  cfg.username = srv.user;
  cfg.realm = srv.realm;
  cfg.password = srv.password;
  cfg.nonce = srv.nonce;
  cfg.bindIp = "127.0.0.1";  // 沙箱回环（生产用默认 0.0.0.0）

  std::string relayIp;
  int relayPort = 0;
  if (!client.allocate(cfg, relayIp, relayPort)) {
    std::printf("RESULT: FAIL (allocate failed / MI rejected)\n");
    srv.stop();
    return 1;
  }
  std::printf("allocated relay = %s:%d\n", relayIp.c_str(), relayPort);

  if (!client.createPermission(sfuIp)) {
    std::printf("RESULT: FAIL (createPermission failed)\n");
    srv.stop();
    return 1;
  }
  std::printf("permission created for SFU %s\n", sfuIp.c_str());

  // SFU 向中继地址反复发下行包（对抗 relay 转发线程就绪竞态；生产为连续媒体流，
  // 偶发丢包可被后续包恢复，单次发包的测试需重发才稳定）。
  const std::string payload = "DOWNLINK_RTP_PAYLOAD";
  std::atomic<bool> stopSfu{false};
  std::thread sfuSends([&] {
    for (int i = 0; i < 40 && !stopSfu.load(); ++i) {
      mnet::sendTo(sfu, reinterpret_cast<const uint8_t*>(payload.data()), payload.size(), relayIp,
                   relayPort);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
  });

  // 客户端从 TURN socket 收 Data 指示并取出负载
  bool got = false;
  std::string gotPayload;
  for (int i = 0; i < 60 && !got; ++i) {
    uint8_t buf[1024];
    std::string fip;
    int fport = 0;
    const int n = mnet::recvFrom(client.sock(), buf, sizeof(buf), 250, &fip, &fport);
    if (n <= 0) continue;
    if (!client.isDataIndication(buf, static_cast<size_t>(n))) continue;
    std::vector<uint8_t> data;
    if (client.extractData(buf, static_cast<size_t>(n), data)) {
      gotPayload.assign(data.begin(), data.end());
      got = true;
    }
  }

  stopSfu.store(true);
  if (sfuSends.joinable()) sfuSends.join();
  srv.stop();
  mnet::closeSock(sfu);
  mnet::cleanupNetwork();

  if (!got) {
    std::printf("RESULT: FAIL (no Data indication received from relay)\n");
    return 1;
  }
  if (gotPayload != payload) {
    std::printf("RESULT: FAIL (payload mismatch: got '%s')\n", gotPayload.c_str());
    return 1;
  }
  std::printf("relay delivered payload = '%s'\n", gotPayload.c_str());
  std::printf("RESULT: OK (TURN allocate+permission+relay Data round-trip)\n");
  return 0;
}
