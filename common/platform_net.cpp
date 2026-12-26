// common/platform_net.cpp
#include "common/platform_net.h"

#include <cerrno>
#include <cstring>

#ifdef PLATFORM_WINDOWS
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace mnet {

namespace {
// 用 sockaddr_in 填充地址；wildcard=true 时用 INADDR_ANY。
bool fillAddr(sockaddr_in& out, const std::string& ip, int port, bool wildcard) {
  out = sockaddr_in{};
  out.sin_family = AF_INET;
  out.sin_port = htons(static_cast<uint16_t>(port));
  if (wildcard) {
    out.sin_addr.s_addr = htonl(INADDR_ANY);
    return true;
  }
  if (inet_pton(AF_INET, ip.c_str(), &out.sin_addr) == 1) {
    return true;
  }
  // 非纯 IP：尝试主机名解析。
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(ip.c_str(), nullptr, &hints, &res) != 0 || res == nullptr) {
    return false;
  }
  auto* a = reinterpret_cast<sockaddr_in*>(res->ai_addr);
  out.sin_addr = a->sin_addr;
  freeaddrinfo(res);
  return true;
}

bool lastIsWouldBlock() {
#ifdef PLATFORM_WINDOWS
  return WSAGETLASTERROR() == WSAEWOULDBLOCK;
#else
  return errno == EWOULDBLOCK || errno == EAGAIN;
#endif
}
}  // namespace

bool initNetwork() {
#ifdef PLATFORM_WINDOWS
  WSADATA wsa{};
  return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
  return true;
#endif
}

void cleanupNetwork() {
#ifdef PLATFORM_WINDOWS
  WSACleanup();
#endif
}

sock_t makeSocket(int type) {
  return ::socket(AF_INET, type, 0);
}

bool setReuseAddr(sock_t s, bool on) {
  int v = on ? 1 : 0;
#ifdef PLATFORM_WINDOWS
  return setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&v), sizeof(v)) == 0;
#else
  return setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &v, sizeof(v)) == 0;
#endif
}

bool setNonBlocking(sock_t s, bool on) {
#ifdef PLATFORM_WINDOWS
  u_long mode = on ? 1 : 0;
  return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
  int flags = fcntl(s, F_GETFL, 0);
  if (flags < 0) return false;
  flags = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
  return fcntl(s, F_SETFL, flags) == 0;
#endif
}

void closeSock(sock_t s) {
  if (s == invalid_sock()) return;
#ifdef PLATFORM_WINDOWS
  closesocket(s);
#else
  ::close(s);
#endif
}

bool bindListen(sock_t s, const std::string& ip, int port, int backlog) {
  sockaddr_in addr{};
  if (!fillAddr(addr, ip, port, ip.empty())) return false;
  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) return false;
  return listen(s, backlog) == 0;
}

bool connectTcp(sock_t s, const std::string& ip, int port) {
  sockaddr_in addr{};
  if (!fillAddr(addr, ip, port, false)) return false;
  return connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
}

bool bindUdp(sock_t s, const std::string& ip, int port) {
  sockaddr_in addr{};
  if (!fillAddr(addr, ip, port, ip.empty())) return false;
  return bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
}

int pollFd(sock_t s, int events, int timeoutMs) {
  pollfd pfd{};
  pfd.fd = s;
  short ev = 0;
  if (events & POLL_READ) ev |= POLLIN;
  if (events & POLL_WRITE) ev |= POLLOUT;
  pfd.events = ev | POLLERR;  // 始终监听错误
  const int r = ::poll(&pfd, 1, timeoutMs);
  if (r < 0) return -1;       // poll 出错
  if (r == 0) return 0;       // 超时
  // 对端关闭/错误/无效 → 视为错误（便于及时发现断线）
  if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
  int out = 0;
  if (pfd.revents & POLLIN) out |= POLL_READ;
  if (pfd.revents & POLLOUT) out |= POLL_WRITE;
  return out;
}

bool sendAll(sock_t s, const uint8_t* data, std::size_t len) {
  std::size_t off = 0;
  while (off < len) {
    const int n =
        static_cast<int>(::send(s, reinterpret_cast<const char*>(data + off), len - off, 0));
    if (n < 0) {
      if (lastIsWouldBlock()) continue;
      return false;
    }
    if (n == 0) return false;
    off += static_cast<std::size_t>(n);
  }
  return true;
}

bool recvExact(sock_t s, uint8_t* data, std::size_t len, int timeoutMs) {
  std::size_t off = 0;
  while (off < len) {
    const int r = pollFd(s, POLL_READ, timeoutMs);
    if (r < 0) return false;
    if (r == 0) return false;  // 超时
    const int n =
        static_cast<int>(::recv(s, reinterpret_cast<char*>(data + off), len - off, 0));
    if (n < 0) {
      if (lastIsWouldBlock()) continue;
      return false;
    }
    if (n == 0) return false;  // 对端关闭
    off += static_cast<std::size_t>(n);
  }
  return true;
}

bool sendTo(sock_t s, const uint8_t* data, std::size_t len, const std::string& ip, int port) {
  sockaddr_in addr{};
  if (!fillAddr(addr, ip, port, false)) return false;
  const int r = sendto(s, reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
                       reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
  return r == static_cast<int>(len);
}

int recvFrom(sock_t s, uint8_t* data, std::size_t cap, int timeoutMs, std::string* fromIp,
            int* fromPort) {
  const int r = pollFd(s, POLL_READ, timeoutMs);
  if (r < 0) return -1;
  if (r == 0) return 0;  // 超时
  sockaddr_in addr{};
  socklen_t alen = sizeof(addr);
  const int n =
      recvfrom(s, reinterpret_cast<char*>(data), static_cast<int>(cap), 0,
               reinterpret_cast<sockaddr*>(&addr), &alen);
  if (n < 0) {
    if (lastIsWouldBlock()) return 0;
    return -1;
  }
  if (fromIp) {
    char buf[INET_ADDRSTRLEN] = {0};
    inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf));
    *fromIp = buf;
  }
  if (fromPort) *fromPort = ntohs(addr.sin_port);
  return n;
}

bool localEndpoint(sock_t s, std::string& ip, int& port) {
  sockaddr_in addr{};
  socklen_t alen = sizeof(addr);
  if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &alen) < 0) return false;
  char buf[INET_ADDRSTRLEN] = {0};
  if (inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf)) == nullptr) return false;
  ip = buf;
  port = ntohs(addr.sin_port);
  return true;
}

bool guessEgressIp(std::string& ip) {
  initNetwork();  // Windows 需要 WSAStartup；macOS/Linux 为无操作
  // 优先选局域网（RFC1918）接口地址：跨机客户端需要的是局域网地址，
  // 而默认路由出口可能是 VPN 地址（如 Tailscale 的 100.x/198.18.x），局域网对端不可达。
  struct ifaddrs* if0 = nullptr;
  if (getifaddrs(&if0) == 0) {
    for (ifaddrs* ifa = if0; ifa; ifa = ifa->ifa_next) {
      if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
#ifdef IFF_LOOPBACK
      if (ifa->ifa_flags & IFF_LOOPBACK) continue;
#endif
      const auto* sin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_addr);
      const uint8_t* a = reinterpret_cast<const uint8_t*>(&sin->sin_addr);
      const bool isRfc1918 =
          a[0] == 10 || (a[0] == 172 && a[1] >= 16 && a[1] <= 31) || (a[0] == 192 && a[1] == 168);
      if (!isRfc1918) continue;  // 跳过 169.254 链路本地、100.64+/198.18+ VPN/CGNAT 段
      char buf[INET_ADDRSTRLEN] = {0};
      if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) == nullptr) continue;
      ip = buf;
      if (if0) freeifaddrs(if0);
      return true;
    }
    if (if0) freeifaddrs(if0);
  }
  // 兜底：默认路由出口地址（UDP "connect" 仅选路由，不发实际报文）
  const sock_t s = makeSocket(SOCK_DGRAM);
  if (s == invalid_sock()) return false;
  if (!connectTcp(s, "8.8.8.8", 53)) {
    closeSock(s);
    return false;
  }
  std::string eip;
  int eport = 0;
  const bool ok = localEndpoint(s, eip, eport);
  closeSock(s);
  if (!ok || eip.empty() || eip == "127.0.0.1") return false;
  ip = eip;
  return true;
}

}  // namespace mnet
