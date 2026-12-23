// server/room_manager.h
// 房间/成员的内存数据模型（纯数据，不做 I/O）。
// 所有信令 I/O 由 SignalingServer 完成；本类只在锁内维护状态并返回结果。
#pragma once

#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace mserver {

struct Member {
  std::string userId;
  std::string displayName;
  bool muted = false;
  bool camOff = false;
  long long lastSeenMs = 0;  // 最近一次心跳/活动
};

struct Room {
  std::string roomId;
  std::string name;
  int maxUsers = 9;
  long long createdAtMs = 0;
  long long lastActivityMs = 0;
  std::map<std::string, Member> members;  // userId -> member
};

// 事件结果：用于让 SignalingServer 知道需要向谁推送什么。
struct JoinResult {
  bool ok = false;
  std::string roomId;
  std::string msg;
  std::vector<Member> peers;  // 加入成功时，房间内现有成员（含自己）
};

class RoomManager {
public:
  // 创建房间；成功返回 true 并填充 outRoomId。
  bool createRoom(const std::string& name, int maxUsers, std::string& outRoomId);
  // 房间列表（含计数）。
  std::vector<Room> listRooms();
  // 加入房间；容量满/房间不存在/已在房中均返回 ok=false + msg。
  JoinResult joinRoom(const std::string& roomId, const std::string& userId,
                      const std::string& displayName);
  // 离开房间（幂等）。
  void leaveRoom(const std::string& roomId, const std::string& userId);
  // 更新成员状态。
  void setMuted(const std::string& roomId, const std::string& userId, bool muted);
  void setCamOff(const std::string& roomId, const std::string& userId, bool off);
  // 记录活动（心跳）。
  void touch(const std::string& roomId, const std::string& userId);
  // 踢掉超过 timeoutMs 未活动的成员；返回被踢的 (roomId, userId) 列表。
  std::vector<std::pair<std::string, std::string>> reapStaleMembers(long long timeoutMs);
  // 回收空闲超过 idleMs 的空房间；返回被回收的 roomId。
  std::vector<std::string> reapEmptyRooms(long long idleMs);
  // 查询。
  std::vector<Member> membersOf(const std::string& roomId);
  bool roomExists(const std::string& roomId) const;

  static long long nowMs();

private:
  mutable std::mutex mu_;
  std::map<std::string, Room> rooms_;  // roomId -> room
  unsigned int roomSeq_ = 0;
};

}  // namespace mserver
