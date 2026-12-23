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

private:
  struct Endpoint {
    mnet::sock_t sock = mnet::invalid_sock();
    int uplinkPort = 0;
    std::string downIp;
    int downPort = 0;
    bool downValid = false;
    std::thread reader;
    std::atomic<bool> active{false};
  };

  void readerLoop(const std::string& userId);
  void forward(const std::string& fromUser, const uint8_t* data, std::size_t len, mnet::sock_t sendSock);

  mserver::RoomManager& rooms_;
  std::function<std::string(const std::string&)> roomOf_;
  std::mutex mu_;
  std::map<std::string, Endpoint> eps_;
  std::atomic<long long> rxCount_{0};
  std::atomic<long long> totalForwarded_{0};
};

}  // namespace mserver
