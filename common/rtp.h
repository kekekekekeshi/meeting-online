// common/rtp.h
// 最小 RTP（RFC 3550）头封装 + 负载类型常量。
// 头为 12 字节：V/P/X/CC(1) | M/PT(1) | seq(2) | timestamp(4) | ssrc(4)。
#pragma once

#include <cstddef>
#include <cstdint>

namespace mrtp {

// 负载类型（动态范围，本系统内约定）。
constexpr uint8_t kPtOpus = 111;  // 音频
constexpr uint8_t kPtH264 = 96;   // 视频

constexpr uint32_t kAudioClock = 48000;  // Opus 采样率
constexpr uint32_t kVideoClock = 90000;  // H.264 时钟

struct Header {
  uint8_t payloadType = 0;
  bool marker = false;
  uint16_t seq = 0;
  uint32_t timestamp = 0;
  uint32_t ssrc = 0;

  // 写入 12 字节头，返回写入字节数。
  size_t pack(uint8_t* out) const;
  // 从 in（长度须 >=12）解析头；成功返回 true。
  static bool unpack(const uint8_t* in, size_t len, Header& out);
};

}  // namespace mrtp
