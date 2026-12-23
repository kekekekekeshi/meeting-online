// client/media/audio_jitter.h
// 音频抖动缓冲（Phase 5 弱网）：按 RTP 时间戳排序、吸收网络乱序与抖动。
//  · push(rtpTs, pcm, frames)：解码线程写入一帧（带 RTP 时间戳，48k 采样单位）。
//  · pop(out, maxFrames)：播放侧按时间戳顺序取帧；初始需缓冲到目标深度（默认 60ms）
//    才起播，以吸收抖动；播放中遇到小间隙用静音补齐（避免爆音/卡顿）。
// 线程安全（解码线程 push、播放回调 pop 并发）。纯逻辑，不依赖 SDL，便于单元测试。
#pragma once

#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace mmedia {

class AudioJitterBuffer {
public:
  // minFrames/maxFrames 以 48k 单声道采样为单位（默认 60ms/120ms）。
  explicit AudioJitterBuffer(int minFrames = 2880, int maxFrames = 5760)
      : minFrames_(minFrames), maxFrames_(maxFrames) {}

  // 写入一帧（按 rtpTs 排序插入；迟于播放位置的帧丢弃，重复时间戳替换）。
  void push(uint32_t rtpTs, const int16_t* pcm, int frames);

  // 播放侧取最多 maxFrames 个采样（时间戳顺序）。返回写入采样数（0=未起播/暂空）。
  // 起播需先缓冲到 minFrames；播放中遇到间隙用 0 补齐（限制在 maxGap 内）。
  int pop(int16_t* out, int maxFrames);

  void clear();
  int bufferedFrames() const;  // 当前缓存采样数

private:
  struct Frame {
    uint32_t ts;
    std::vector<int16_t> pcm;
  };
  int totalFrames() const;

  mutable std::mutex mu_;
  std::deque<Frame> q_;  // 按 ts 升序
  uint32_t nextTs_ = 0;
  bool started_ = false;
  int minFrames_;
  int maxFrames_;
  static constexpr int kMaxGap = 960;  // 间隙补齐上限（20ms），超过则跳到下一帧
};

}  // namespace mmedia
