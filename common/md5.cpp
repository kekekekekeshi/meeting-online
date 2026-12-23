// common/md5.cpp
// 精简 MD5 (RFC 1321) + HMAC-MD5 (RFC 2104)。
#include "common/md5.h"

#include <cstring>

namespace mmd5 {

namespace {

inline uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

void md5Core(const uint8_t* data, size_t len, uint8_t out[16]) {
  static const uint32_t K[64] = {
      0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613,
      0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193,
      0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d,
      0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
      0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122,
      0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
      0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
      0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
      0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
      0xeb86d391};
  static const int S[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                            5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20,
                            4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23,
                            6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21};

  uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;

  // 填充：len%8==56 后追加 0x80 与 8 字节长度
  const size_t totalLen = len + 1;
  size_t paddedLen = (totalLen % 64 < 56) ? totalLen + (56 - totalLen % 64)
                                           : totalLen + (64 + 56 - totalLen % 64);
  paddedLen = ((paddedLen / 64) + 1) * 64;
  std::vector<uint8_t> buf(paddedLen, 0);
  std::memcpy(buf.data(), data, len);
  buf[len] = 0x80;
  const uint64_t bitLen = static_cast<uint64_t>(len) * 8;
  // 64 位消息长度（小端）放在填充缓冲的最后 8 字节
  for (int i = 0; i < 8; ++i) buf[paddedLen - 8 + i] = static_cast<uint8_t>((bitLen >> (8 * i)) & 0xff);

  uint32_t a = a0, b = b0, c = c0, d = d0;
  uint32_t M[16];
  for (size_t chunk = 0; chunk < paddedLen; chunk += 64) {
    for (int i = 0; i < 16; ++i) {
      M[i] = static_cast<uint32_t>(buf[chunk + i * 4]) |
             (static_cast<uint32_t>(buf[chunk + i * 4 + 1]) << 8) |
             (static_cast<uint32_t>(buf[chunk + i * 4 + 2]) << 16) |
             (static_cast<uint32_t>(buf[chunk + i * 4 + 3]) << 24);
    }
    // RFC 1321 官方 C 实现的轮次形式（最可靠）：
    //   F = f(B,C,D); F = F + A + K[i] + M[g]; A=D; D=C; C=B; B = B + rotl(F, s)
    uint32_t A = a, B = b, C = c, D = d;
    for (int i = 0; i < 64; ++i) {
      uint32_t F;
      int g;
      if (i < 16) { F = (B & C) | (~B & D); g = i; }
      else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
      else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
      else { F = C ^ (B | ~D); g = (7 * i) % 16; }
      F = F + A + K[i] + M[g];
      A = D;
      D = C;
      C = B;
      B = B + rotl(F, S[i]);
    }
    a += A; b += B; c += C; d += D;
  }

  auto put32 = [&](uint8_t* p, uint32_t v) {
    p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff;
  };
  put32(out, a); put32(out + 4, b); put32(out + 8, c); put32(out + 12, d);
}

}  // namespace

std::vector<uint8_t> md5(const uint8_t* data, size_t len) {
  uint8_t out[16];
  md5Core(data, len, out);
  return {out, out + 16};
}

std::vector<uint8_t> hmacMd5(const uint8_t* key, size_t keyLen, const uint8_t* msg,
                             size_t msgLen) {
  constexpr size_t kBlock = 64;
  std::vector<uint8_t> k(key, key + keyLen);
  if (k.size() > kBlock) {
    auto hk = md5(k.data(), k.size());
    k.assign(hk.begin(), hk.end());
  }
  if (k.size() < kBlock) k.resize(kBlock, 0);
  std::vector<uint8_t> ipad(kBlock), opad(kBlock);
  for (size_t i = 0; i < kBlock; ++i) {
    ipad[i] = k[i] ^ 0x36;
    opad[i] = k[i] ^ 0x5c;
  }
  // inner = MD5(ipad || msg)
  std::vector<uint8_t> inner;
  inner.reserve(kBlock + msgLen);
  inner.insert(inner.end(), ipad.begin(), ipad.end());
  inner.insert(inner.end(), msg, msg + msgLen);
  auto innerHash = md5(inner.data(), inner.size());
  // outer = MD5(opad || innerHash)
  std::vector<uint8_t> outer;
  outer.reserve(kBlock + 16);
  outer.insert(outer.end(), opad.begin(), opad.end());
  outer.insert(outer.end(), innerHash.begin(), innerHash.end());
  return md5(outer.data(), outer.size());
}

std::string toHex(const uint8_t* data, size_t len) {
  static const char* h = "0123456789abcdef";
  std::string s;
  s.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    s.push_back(h[data[i] >> 4]);
    s.push_back(h[data[i] & 0xf]);
  }
  return s;
}

}  // namespace mmd5
