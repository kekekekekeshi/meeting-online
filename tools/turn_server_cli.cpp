// tools/turn_server_cli.cpp
// 精简多客户端 TURN 服务器（供沙箱/内网联调；生产请用 coturn）。
// 每个客户端（按 TURN socket 源地址区分）独立：Allocate（校验长期凭据 MESSAGE-INTEGRITY，
// 绑定独立中继 socket 并下发该客户端的中继地址）+ CreatePermission（登记该客户端的已授权对端）；
// 各客户端中继 socket 上收到的已授权对端包以 Data 指示转发回对应客户端。
// 用法:
//   turn-server-cli --listen 127.0.0.1:3478 [--bind 127.0.0.1]
//                   [--user user1] [--realm testrealm] [--nonce nonce123] [--password secret]
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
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

bool verifyMI(const uint8_t* d, size_t len, const std::string& user, const std::string& realm,
              const std::string& pw) {
  const uint8_t* miVal = nullptr;
  size_t miLen = 0;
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
  std::vector<uint8_t> prefix(d, d + miStart);
  const uint32_t preLen = miStart - 20;
  prefix[2] = (preLen >> 8) & 0xff;
  prefix[3] = preLen & 0xff;
  auto expect = mmd5::hmacMd5(key.data(), key.size(), prefix.data(), prefix.size());
  return std::memcmp(expect.data(), miVal, 16) == 0;
}

struct Client {
  std::string turnIp;
  int turnPort = 0;  // 客户端 TURN socket 地址（Allocate 来源）
  mnet::sock_t relay = mnet::invalid_sock();
  std::string relayIp;
  int relayPort = 0;
  std::string peerAllowed;  // 已授权对端（SFU）
};

struct TurnServer {
  mnet::sock_t listen = mnet::invalid_sock();
  std::string user = "user1", realm = "testrealm", nonce = "nonce123", password = "secret";
  std::string bindIp = "127.0.0.1";  // 中继 socket 绑定地址

  std::mutex mu_;
  std::map<std::string, Client> clients_;  // key = "turnIp:turnPort"
  std::atomic<bool> running{false};

  static std::string keyOf(const std::string& ip, int port) { return ip + ":" + std::to_string(port); }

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
  std::vector<uint8_t> makeSuccess(const uint8_t* req, uint16_t type,
                                   const std::vector<std::vector<uint8_t>>& vals,
                                   const uint16_t* types, size_t n) {
    std::vector<uint8_t> m(20, 0);
    m[0] = (type >> 8) & 0xff;
    m[1] = type & 0xff;
    const uint32_t ck = 0x2112A442;
    m[4] = (ck >> 24) & 0xff;
    m[5] = (ck >> 16) & 0xff;
    m[6] = (ck >> 8) & 0xff;
    m[7] = ck & 0xff;
    for (int i = 0; i < 12; ++i) m[8 + i] = req[8 + i];
    std::vector<uint8_t> body;
    for (size_t i = 0; i < n; ++i) {
      body.push_back((types[i] >> 8) & 0xff);
      body.push_back(types[i] & 0xff);
      body.push_back((vals[i].size() >> 8) & 0xff);
      body.push_back(vals[i].size() & 0xff);
      body.insert(body.end(), vals[i].begin(), vals[i].end());
      const size_t pad = (4 - (vals[i].size() & 3)) & 3;
      for (size_t k = 0; k < pad; ++k) body.push_back(0);
    }
    m.insert(m.end(), body.begin(), body.end());
    const uint32_t fl = body.size();
    m[2] = (fl >> 8) & 0xff;
    m[3] = fl & 0xff;
    return m;
  }

  void listenLoop() {
    uint8_t buf[512];
    while (running.load()) {
      std::string fip;
      int fport = 0;
      const int n = mnet::recvFrom(listen, buf, sizeof(buf), 200, &fip, &fport);
      if (n <= 0) continue;
      if (!mturn::isTurnMessage(buf, static_cast<std::size_t>(n))) continue;
      const uint16_t t = mturn::msgType(buf);
      const std::string key = keyOf(fip, fport);
      std::vector<uint8_t> resp;
      {
        std::lock_guard<std::mutex> lk(mu_);
        auto& c = clients_[key];  // 不存在则默认构造（以源地址识别客户端）
        c.turnIp = fip;
        c.turnPort = fport;
        if (t == mturn::kAllocateReq) {
          if (!verifyMI(buf, static_cast<size_t>(n), user, realm, password)) {
            std::fprintf(stderr, "[turn] Allocate MI 校验失败 (%s)\n", key.c_str());
            continue;
          }
          if (c.relay == mnet::invalid_sock()) {
            c.relay = mnet::makeSocket(SOCK_DGRAM);
            mnet::setReuseAddr(c.relay, true);
            mnet::bindUdp(c.relay, bindIp, 0);
            mnet::localEndpoint(c.relay, c.relayIp, c.relayPort);
            std::printf("[turn] allocated relay %s:%d for client %s\n", c.relayIp.c_str(),
                        c.relayPort, key.c_str());
            fflush(stdout);
          }
          std::vector<std::vector<uint8_t>> vals = {xorAddrVal(c.relayIp, c.relayPort)};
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
            c.peerAllowed = pip;
            std::printf("[turn] permission for peer %s (client %s)\n", pip.c_str(), key.c_str());
            fflush(stdout);
          }
          resp = makeSuccess(buf, mturn::kCreatePermSuccess, {}, nullptr, 0);
        }
      }
      if (!resp.empty()) mnet::sendTo(listen, resp.data(), resp.size(), fip, fport);
    }
  }

  void relayLoop() {
    uint8_t buf[2048];
    while (running.load()) {
      // 快照各客户端的中继 socket 与转发目标（锁内拷贝，锁外 I/O）
      struct Item { mnet::sock_t relay; std::string cip; int cport; std::string peer; };
      std::vector<Item> items;
      {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : clients_) {
          if (kv.second.relay == mnet::invalid_sock()) continue;
          Item it;
          it.relay = kv.second.relay;
          it.cip = kv.second.turnIp;
          it.cport = kv.second.turnPort;
          it.peer = kv.second.peerAllowed;
          items.push_back(it);
        }
      }
      for (auto& it : items) {
        std::string fip;
        int fp = 0;
        const int n = mnet::recvFrom(it.relay, buf, sizeof(buf), 20, &fip, &fp);
        if (n <= 0) continue;
        if (!it.peer.empty() && fip != it.peer) continue;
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
        const uint32_t fl = body.size();
        m[2] = (fl >> 8) & 0xff;
        m[3] = fl & 0xff;
        mnet::sendTo(listen, m.data(), m.size(), it.cip, it.cport);
      }
    }
  }
};
}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::string listen = "127.0.0.1:3478", bindIp = "127.0.0.1";
  TurnServer srv;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--listen") == 0 && i + 1 < argc) listen = argv[++i];
    else if (std::strncmp(argv[i], "--listen=", 9) == 0) listen = argv[i] + 9;
    else if (std::strcmp(argv[i], "--bind") == 0 && i + 1 < argc) bindIp = argv[++i];
    else if (std::strncmp(argv[i], "--bind=", 7) == 0) bindIp = argv[i] + 7;
    else if (std::strcmp(argv[i], "--user") == 0 && i + 1 < argc) srv.user = argv[++i];
    else if (std::strcmp(argv[i], "--realm") == 0 && i + 1 < argc) srv.realm = argv[++i];
    else if (std::strcmp(argv[i], "--nonce") == 0 && i + 1 < argc) srv.nonce = argv[++i];
    else if (std::strcmp(argv[i], "--password") == 0 && i + 1 < argc) srv.password = argv[++i];
  }
  auto pos = listen.rfind(':');
  std::string ip = (pos == std::string::npos) ? listen : listen.substr(0, pos);
  int port = (pos == std::string::npos) ? 3478 : std::atoi(listen.substr(pos + 1).c_str());
  if (ip.empty()) ip = "0.0.0.0";
  srv.bindIp = bindIp;

  mnet::initNetwork();
  srv.listen = mnet::makeSocket(SOCK_DGRAM);
  mnet::setReuseAddr(srv.listen, true);
  if (!mnet::bindUdp(srv.listen, ip, port)) {
    std::fprintf(stderr, "bind %s:%d failed\n", ip.c_str(), port);
    return 1;
  }
  std::string aip;
  int aport = 0;
  mnet::localEndpoint(srv.listen, aip, aport);
  srv.running.store(true);
  std::printf("[turn] server listening on %s:%d (user=%s realm=%s)\n", aip.c_str(), aport,
              srv.user.c_str(), srv.realm.c_str());
  fflush(stdout);
  std::thread lt([&] { srv.listenLoop(); });
  std::thread rt([&] { srv.relayLoop(); });
  while (true) std::this_thread::sleep_for(std::chrono::seconds(1));
  return 0;
}
