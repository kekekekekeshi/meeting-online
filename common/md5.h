// common/md5.h
// 精简 MD5 与 HMAC-MD5（RFC 1321 / RFC 2104）。
// 用于 TURN 长期凭据的 MESSAGE-INTEGRITY（HMAC-MD5）。仅内部使用，非密码学安全场景勿用于其它用途。
#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace mmd5 {

// 计算 data 的 MD5，输出 16 字节摘要。
std::vector<uint8_t> md5(const uint8_t* data, size_t len);
inline std::vector<uint8_t> md5(const std::string& s) {
  return md5(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

// 计算 HMAC-MD5(key, msg)，输出 16 字节。key 长度 > 64 时先取 MD5(key)。
std::vector<uint8_t> hmacMd5(const uint8_t* key, size_t keyLen, const uint8_t* msg,
                             size_t msgLen);
inline std::vector<uint8_t> hmacMd5(const std::string& key, const std::string& msg) {
  return hmacMd5(reinterpret_cast<const uint8_t*>(key.data()), key.size(),
                 reinterpret_cast<const uint8_t*>(msg.data()), msg.size());
}

// 把字节串格式化为 32 位小写十六进制。
std::string toHex(const uint8_t* data, size_t len);

}  // namespace mmd5
