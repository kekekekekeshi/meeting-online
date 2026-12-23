// server/server_media.cpp
#include "server/server_media.h"

#include <chrono>
#include <cstdio>
#include <vector>

namespace mserver {

ServerMedia::~ServerMedia() {
  std::vector<std::thread*> readers;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& kv : eps_) {
      kv.second.active.store(false);
      readers.push_back(&kv.second.reader);
    }
  }
  for (auto* r : readers)
    if (r->joinable()) r->join();  // 锁外 join，避免死锁
  std::lock_guard<std::mutex> lk(mu_);
  for (auto& kv : eps_)
    if (kv.second.sock != mnet::invalid_sock()) mnet::closeSock(kv.second.sock);
  eps_.clear();
}

int ServerMedia::startUplink(const std::string& userId) {
  mnet::initNetwork();
  mnet::sock_t s = mnet::makeSocket(SOCK_DGRAM);
  if (s == mnet::invalid_sock()) return 0;
  mnet::setReuseAddr(s, true);
  if (!mnet::bindUdp(s, "0.0.0.0", 0)) {
    mnet::closeSock(s);
    return 0;
  }
  std::string ip;
  int port = 0;
  if (!mnet::localEndpoint(s, ip, port)) {
    mnet::closeSock(s);
    return 0;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    auto& e = eps_[userId];  // 不存在则默认构造
    e.sock = s;
    e.uplinkPort = port;
    e.downValid = false;
    e.downIp.clear();
    e.active.store(true);
    // 在锁内启动 reader 线程（其首迭代会阻塞等待 mu_ 释放，无死锁）。
    e.reader = std::thread([this, userId] { readerLoop(userId); });
  }
  std::printf("[media] uplink for %s on port %d\n", userId.c_str(), port);
  fflush(stdout);
  return port;
}

void ServerMedia::stopUplink(const std::string& userId) {
  std::thread* reader = nullptr;
  {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = eps_.find(userId);
    if (it == eps_.end()) return;
    it->second.active.store(false);
    reader = &it->second.reader;  // map 节点稳定，地址有效；先不 erase
  }
  if (reader->joinable()) reader->join();  // 锁外 join，避免与 reader 抢 mu_ 死锁
  std::lock_guard<std::mutex> lk(mu_);
  auto it = eps_.find(userId);
  if (it == eps_.end()) return;
  if (it->second.sock != mnet::invalid_sock()) mnet::closeSock(it->second.sock);
  eps_.erase(it);
}

int ServerMedia::uplinkPort(const std::string& userId) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = eps_.find(userId);
  return it == eps_.end() ? 0 : it->second.uplinkPort;
}

void ServerMedia::readerLoop(const std::string& userId) {
  uint8_t buf[2048];
  while (true) {
    mnet::sock_t sock = mnet::invalid_sock();
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = eps_.find(userId);
      if (it == eps_.end() || !it->second.active.load()) break;
      sock = it->second.sock;  // 复制句柄；stopUplink 先置 active=false 并 join 本线程后才关闭
    }
    std::string fromIp;
    int fromPort = 0;
    const int n = mnet::recvFrom(sock, buf, sizeof(buf), 500, &fromIp, &fromPort);
    if (n > 0) {
      // 学习/更新该成员的下行端点（上行包源地址）。
      std::lock_guard<std::mutex> lk(mu_);
      auto it = eps_.find(userId);
      if (it == eps_.end() || !it->second.active.load()) break;
      it->second.downIp = fromIp;
      it->second.downPort = fromPort;
      it->second.downValid = true;
    }
    if (n <= 0) continue;  // 超时/错误
    forward(userId, buf, static_cast<std::size_t>(n), sock);
    rxCount_.fetch_add(1);
    if ((rxCount_.load() & 0x3ff) == 0) {
      std::printf("[fwd] user=%s rx=%lld forwarded=%lld\n", userId.c_str(), rxCount_.load(),
                  totalForwarded_.load());
      fflush(stdout);
    }
  }
}

void ServerMedia::forward(const std::string& fromUser, const uint8_t* data, std::size_t len,
                          mnet::sock_t sendSock) {
  const std::string roomId = roomOf_ ? roomOf_(fromUser) : std::string();
  if (roomId.empty()) return;
  const auto members = rooms_.membersOf(roomId);
  for (const auto& m : members) {
    if (m.userId == fromUser) continue;
    std::string dip;
    int dport = 0;
    bool valid = false;
    {
      std::lock_guard<std::mutex> lk(mu_);
      auto it = eps_.find(m.userId);
      if (it != eps_.end() && it->second.downValid) {
        dip = it->second.downIp;
        dport = it->second.downPort;
        valid = true;
      }
    }
    if (!valid) continue;
    if (mnet::sendTo(sendSock, data, len, dip, dport)) totalForwarded_.fetch_add(1);
  }
}

}  // namespace mserver
