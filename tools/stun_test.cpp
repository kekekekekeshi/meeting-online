// tools/stun_test.cpp
// 自包含 STUN 往返自检：同进程创建 "server" 与 "client" 两个 UDP socket，
// client 发 Binding Request 并等待响应，server 线程回 Binding Success
// (XOR-MAPPED-ADDRESS=来源地址)。断言 client 学到的映射地址 == 其本地地址。
// 用法: stun-test
#include <cstdio>
#include <thread>

#include "common/platform_net.h"
#include "common/stun.h"

int main() {
  mnet::initNetwork();
  auto srv = mnet::makeSocket(SOCK_DGRAM);
  if (srv == mnet::invalid_sock() || !mnet::bindUdp(srv, "127.0.0.1", 0)) {
    std::fprintf(stderr, "server socket failed\n");
    return 1;
  }
  std::string srvIp;
  int srvPort = 0;
  mnet::localEndpoint(srv, srvIp, srvPort);

  auto cli = mnet::makeSocket(SOCK_DGRAM);
  if (cli == mnet::invalid_sock() || !mnet::bindUdp(cli, "127.0.0.1", 0)) {
    std::fprintf(stderr, "client socket failed\n");
    return 1;
  }
  std::string cliIp;
  int cliPort = 0;
  mnet::localEndpoint(cli, cliIp, cliPort);

  // server 线程：对 Binding Request 回 Binding Success（映射=来源地址）
  std::thread server([&] {
    uint8_t buf[200];
    for (int i = 0; i < 60; ++i) {
      std::string fip;
      int fport = 0;
      const int n = mnet::recvFrom(srv, buf, sizeof(buf), 250, &fip, &fport);
      if (n > 0 && mstun::isStunMessage(buf, static_cast<size_t>(n)) &&
          mstun::msgType(buf) == mstun::kBindingRequest) {
        auto resp = mstun::makeBindingSuccess(buf, fip, fport);
        if (!resp.empty()) mnet::sendTo(srv, resp.data(), resp.size(), fip, fport);
      }
    }
  });

  std::string mip;
  int mport = 0;
  const bool ok = mstun::query(cli, srvIp, srvPort, 2500, mip, mport);
  server.join();
  mnet::closeSock(srv);
  mnet::closeSock(cli);
  mnet::cleanupNetwork();

  if (!ok) {
    std::printf("RESULT: FAIL (no STUN binding response within timeout)\n");
    return 1;
  }
  std::printf("client local = %s:%d\n", cliIp.c_str(), cliPort);
  std::printf("STUN mapped  = %s:%d\n", mip.c_str(), mport);
  if (mip == cliIp && mport == cliPort) {
    std::printf("RESULT: OK (STUN round-trip; mapped == local)\n");
    return 0;
  }
  std::printf("RESULT: FAIL (mapped != local)\n");
  return 1;
}
