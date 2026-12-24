// client/media/audio_playback.h
// 多路语音混音播放：每路远端流一个播放缓冲（RingBuffer），
// 输出回调把所有源的下一批采样累加并软限幅后写到扬声器。
#pragma once

#include <SDL.h>

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "client/media/audio_jitter.h"

namespace mmedia {

class AudioPlayback {
public:
  AudioPlayback() = default;
  ~AudioPlayback();

  bool start(int rate = 48000, int deviceIndex = -1);
  void stop();

  // 确保某远端源存在并返回其抖动缓冲（解码线程按 RTP 时间戳向其 push PCM）。
  AudioJitterBuffer* source(const std::string& id);
  void removeSource(const std::string& id);
  int rate() const { return wantRate_; }

  // 诊断：播放回调活动统计（区分“回调没跑”/“跑了但输出全零”/“输出正常但设备是 dummy”）。
  long long callbacks() const { return cbCount_.load(); }
  long long samplesOut() const { return samplesOut_.load(); }
  long long samplesNonZero() const { return nonZeroOut_.load(); }

private:
  struct Source {
    AudioJitterBuffer jb{2880, 5760};  // 60ms 起播 / 120ms 上限（48k 采样）
  };
  static void sdlCallback(void* ud, Uint8* stream, int len);

  std::mutex mu_;
  std::map<std::string, Source> sources_;
  std::vector<int16_t> scratch_;
  SDL_AudioDeviceID dev_ = 0;
  int wantRate_ = 48000;
  bool started_ = false;
  std::atomic<long long> cbCount_{0};     // 播放回调调用次数
  std::atomic<long long> samplesOut_{0};  // 写入输出设备的采样总数
  std::atomic<long long> nonZeroOut_{0};  // 其中非零采样数（>0 说明有真实声音输出）
};

}  // namespace mmedia
