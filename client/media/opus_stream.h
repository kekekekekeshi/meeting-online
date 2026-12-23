// client/media/opus_stream.h
// Opus 音频编码/解码封装（48kHz 单声道，20ms 帧 = 960 采样）。
#pragma once

#include <cstddef>
#include <cstdint>

#include <opus.h>

namespace mmedia {

class OpusStream {
public:
  static constexpr int kRate = 48000;
  static constexpr int kFrame = 960;  // 20ms @48k

  OpusStream() = default;
  ~OpusStream();

  bool initEncoder(int bitrate = 32000);
  bool initDecoder();

  // 编码 frames 个采样(<=kFrame) -> out(容量>=maxBytes)。返回编码字节数，<=0 表示无输出/错误。
  int encode(const int16_t* pcm, int frames, uint8_t* out, int maxBytes);
  // 解码 -> out(容量足够容纳 maxFrames 采样)。返回采样数，<0 出错。
  int decode(const uint8_t* data, int len, int16_t* out, int maxFrames);

private:
  OpusEncoder* enc_ = nullptr;
  OpusDecoder* dec_ = nullptr;
};

}  // namespace mmedia
