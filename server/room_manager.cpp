// server/room_manager.cpp
#include "server/room_manager.h"

#include <algorithm>
#include <cctype>

namespace mserver {

long long RoomManager::nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool RoomManager::createRoom(const std::string& name, int maxUsers, std::string& outRoomId) {
  std::lock_guard<std::mutex> lk(mu_);
  const long long now = nowMs();
  std::string id = "r" + std::to_string(++roomSeq_);
  // 保证唯一（极小概率碰撞时重试）。
  while (rooms_.count(id)) id = "r" + std::to_string(++roomSeq_);
  Room r;
  r.roomId = id;
  r.name = name.empty() ? ("Room " + id) : name;
  r.maxUsers = (maxUsers <= 0) ? 9 : (maxUsers > 64 ? 64 : maxUsers);
  r.createdAtMs = now;
  r.lastActivityMs = now;
  rooms_[id] = std::move(r);
  outRoomId = id;
  return true;
}

std::vector<Room> RoomManager::listRooms() {
  std::lock_guard<std::mutex> lk(mu_);
  std::vector<Room> out;
  out.reserve(rooms_.size());
  for (auto& kv : rooms_) out.push_back(kv.second);
  return out;
}

JoinResult RoomManager::joinRoom(const std::string& roomId, const std::string& userId,
                                 const std::string& displayName) {
  JoinResult res;
  res.roomId = roomId;
  std::lock_guard<std::mutex> lk(mu_);
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) {
    // 容错：按房间名字回退匹配（客户端/工具误传名字时仍可按名加入；
    // 同名取第一个）。匹配后 res.roomId 更新为真实房间 ID。
    std::string matched;
    for (auto& kv : rooms_)
      if (kv.second.name == roomId) {
        matched = kv.first;
        break;
      }
    if (matched.empty()) {
      res.ok = false;
      res.msg = "room not found (按 ID 和名字均未匹配，可用 sig-cli list 查看房间 ID)";
      return res;
    }
    it = rooms_.find(matched);
    res.roomId = matched;
  }
  Room& r = it->second;
  const long long now = nowMs();
  r.lastActivityMs = now;
  auto mit = r.members.find(userId);
  if (mit != r.members.end()) {
    // 已在房中：刷新信息后返回当前成员。
    mit->second.displayName = displayName;
    mit->second.lastSeenMs = now;
    res.ok = true;
    for (auto& m : r.members) res.peers.push_back(m.second);
    return res;
  }
  if (static_cast<int>(r.members.size()) >= r.maxUsers) {
    res.ok = false;
    res.msg = "room is full";
    return res;
  }
  Member m;
  m.userId = userId;
  m.displayName = displayName;
  m.lastSeenMs = now;
  r.members[userId] = m;
  res.ok = true;
  for (auto& mm : r.members) res.peers.push_back(mm.second);
  return res;
}

void RoomManager::leaveRoom(const std::string& roomId, const std::string& userId) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) return;
  Room& r = it->second;
  r.members.erase(userId);
  r.lastActivityMs = nowMs();
}

void RoomManager::setMuted(const std::string& roomId, const std::string& userId, bool muted) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) return;
  auto mit = it->second.members.find(userId);
  if (mit != it->second.members.end()) mit->second.muted = muted;
}

void RoomManager::setCamOff(const std::string& roomId, const std::string& userId, bool off) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) return;
  auto mit = it->second.members.find(userId);
  if (mit != it->second.members.end()) mit->second.camOff = off;
}

void RoomManager::touch(const std::string& roomId, const std::string& userId) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) return;
  auto mit = it->second.members.find(userId);
  if (mit != it->second.members.end()) {
    mit->second.lastSeenMs = nowMs();
    it->second.lastActivityMs = nowMs();
  }
}

std::vector<std::pair<std::string, std::string>> RoomManager::reapStaleMembers(long long timeoutMs) {
  std::vector<std::pair<std::string, std::string>> out;
  const long long now = nowMs();
  std::lock_guard<std::mutex> lk(mu_);
  for (auto& kv : rooms_) {
    Room& r = kv.second;
    std::vector<std::string> toErase;
    for (auto& mm : r.members) {
      if (now - mm.second.lastSeenMs > timeoutMs) {
        toErase.push_back(mm.first);
        out.emplace_back(r.roomId, mm.first);
      }
    }
    for (auto& uid : toErase) r.members.erase(uid);
  }
  return out;
}

std::vector<std::string> RoomManager::reapEmptyRooms(long long idleMs) {
  std::vector<std::string> out;
  const long long now = nowMs();
  std::lock_guard<std::mutex> lk(mu_);
  std::vector<std::string> toErase;
  for (auto& kv : rooms_) {
    if (kv.second.members.empty() && now - kv.second.lastActivityMs > idleMs) {
      toErase.push_back(kv.first);
      out.push_back(kv.first);
    }
  }
  for (auto& id : toErase) rooms_.erase(id);
  return out;
}

std::vector<Member> RoomManager::membersOf(const std::string& roomId) {
  std::lock_guard<std::mutex> lk(mu_);
  std::vector<Member> out;
  auto it = rooms_.find(roomId);
  if (it == rooms_.end()) return out;
  for (auto& m : it->second.members) out.push_back(m.second);
  return out;
}

bool RoomManager::roomExists(const std::string& roomId) const {
  std::lock_guard<std::mutex> lk(mu_);
  return rooms_.count(roomId) > 0;
}

}  // namespace mserver
