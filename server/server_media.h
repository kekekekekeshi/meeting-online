// server/server_media.h
// SFU 媒体转发器：为每个成员分配一个上行 UDP socket（绑定 0.0.0.0:0，临时端口），
// 从上行包源地址学习该成员的下行端点；收到任一成员的上行 RTP 后，原样扇出给
// 同房间其他成员的下行端点。不转码，只做转发。
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "common/platform_net.h"
#include "server/room_manager.h"

namespace mserver {

class ServerMedia {
public:
  // roomOf: 由信令层提供，返回某 userId 当前所在 roomId（不在房间返回 ""）。
  ServerMedia(mserver::RoomManager& rooms, std::function<std::string(const std::string&)> roomOf)
      : rooms_(rooms), roomOf_(std::move(roomOf)) {}
  ~ServerMedia();

  // 为成员建立上行 UDP socket，返回其上行端口（告知客户端往哪发）。
  int startUplink(const std::string& userId);
  void stopUplink(const std::string& userId);
  int uplinkPort(const std::string& userId);
  // 客户端登记下行端点覆盖（直连地址或 TURN 中继地址）。设置后 forward 优先使用它。
  // ip 为空表示清除覆盖（回退到从上行源学习的地址）。
  void registerDownlink(const std::string& userId, const std::string& ip, int port);

private:
  struct Endpoint {
    mnet::sock_t sock = mnet::invalid_sock();
    int uplinkPort = 0;
    // 从上行包源地址学习到的下行端点（默认路径，多数 NAT 可达）。
    std::string downIp;
    int downPort = 0;
    bool downValid = false;
    // 客户端显式登记的下行端点（直连/TURN 中继）；有效时优先于学习值。
    std::string regIp;
    int regPort = 0;
    bool regValid = false;
    std::thread reader;
    std::atomic<bool> active{false};
  };

  void readerLoop(const std::string& userId);
  void forward(const std::string& fromUser, const uint8_t* data, std::size_t len, mnet::sock_t sendSock);
  // 处理本端上行 socket 上的 STUN Binding 请求（SFU 兼任 STUN 服务器，供客户端探测可达性）。
  void handleStun(mnet::sock_t sock, const uint8_t* data, int len, const std::string& fromIp,
                  int fromPort);

  mserver::RoomManager& rooms_;
  std::function<std::string(const std::string&)> roomOf_;
  std::mutex mu_;
  std::map<std::string, Endpoint> eps_;
  std::atomic<long long> rxCount_{0};
  std::atomic<long long> totalForwarded_{0};
};

}  // namespace mserver
