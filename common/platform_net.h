// common/platform_net.h
// 自实现的跨平台 socket 基础层：统一 POSIX (macOS/Linux) 与 Winsock2 (Windows)。
// 本层只封装“最底层”的 socket 原语（创建/绑定/连接/poll/收发），
// 更高层的 TcpServer / TcpClient / UdpSocket / 事件循环在 Phase 1 基于此构建。
//
// 注意：所有系统头必须在命名空间之外 include，否则会把系统类型（in_addr_t 等）
//       污染进 mnet 命名空间，导致系统头文件在全局作用域引用失败。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// ---------------------------------------------------------------------------
// 平台相关系统头（必须在任何命名空间之外）
// ---------------------------------------------------------------------------
#ifdef PLATFORM_WINDOWS
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET platform_socket_t;
#define PLATFORM_INVALID_SOCKET INVALID_SOCKET
#else
#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>  // sockaddr_in 等
typedef int platform_socket_t;
#define PLATFORM_INVALID_SOCKET (-1)
#endif

namespace mnet {

// 平台 socket 句柄类型与“无效句柄”常量。
using sock_t = platform_socket_t;
inline sock_t invalid_sock() { return PLATFORM_INVALID_SOCKET; }

// 进程启动时调用一次（Windows 下做 WSAStartup，其它平台为 no-op）。
bool initNetwork();
// 进程退出前调用一次（Windows 下 WSACleanup）。
void cleanupNetwork();

// 创建 AF_INET socket。type 取 SOCK_STREAM(TCP) 或 SOCK_DGRAM(UDP)。
// 失败返回 invalid_sock()。
sock_t makeSocket(int type);

// 设置 SO_REUSEADDR。
bool setReuseAddr(sock_t s, bool on);
// 设置非阻塞（IO 复用 + 非阻塞收发的事件循环依赖它）。
bool setNonBlocking(sock_t s, bool on);

// 绑定并 listen（TCP）。ip 为空串时绑定 INADDR_ANY。
bool bindListen(sock_t s, const std::string& ip, int port, int backlog);
// 主动发起 TCP 连接（阻塞式；配合非阻塞 + poll 可实现异步连接）。
bool connectTcp(sock_t s, const std::string& ip, int port);
// 绑定 UDP。ip 为空串时绑定 INADDR_ANY。
bool bindUdp(sock_t s, const std::string& ip, int port);

// 关闭 socket（幂等）。
void closeSock(sock_t s);

// ---------------------------------------------------------------------------
// 非阻塞 I/O（基于 poll，三平台通用）
// ---------------------------------------------------------------------------
enum PollEvent { POLL_READ = 1, POLL_WRITE = 2 };

// 对单个 fd 做 poll。返回 (匹配到的 PollEvent 位) | 0(超时) | -1(错误)。
int pollFd(sock_t s, int events, int timeoutMs);

// 阻塞式“收满 len 字节”（非阻塞 fd + poll 轮询；超时/对端关闭返回 false）。
bool recvExact(sock_t s, uint8_t* data, std::size_t len, int timeoutMs);
// 阻塞式“发完 len 字节”。
bool sendAll(sock_t s, const uint8_t* data, std::size_t len);

// UDP 定向收发。fromIp/fromPort 可为 nullptr（不关心来源时）。
bool sendTo(sock_t s, const uint8_t* data, std::size_t len, const std::string& ip, int port);
// 返回实际收到的字节数；<0 表示错误，0 表示超时。
int recvFrom(sock_t s, uint8_t* data, std::size_t cap, int timeoutMs, std::string* fromIp,
            int* fromPort);

// 把本地 socket 的地址解析成 "ip:port"（用于把本端上行端点告知对端）。
bool localEndpoint(sock_t s, std::string& ip, int& port);

// 探测本机出口 IPv4（UDP "connect" 公共地址，不发实际报文，内核按路由选本地地址）。
// 用于服务器 listen 0.0.0.0 时自动确定跨机客户端应连接的 media IP。失败返回 false。
bool guessEgressIp(std::string& ip);

}  // namespace mnet
