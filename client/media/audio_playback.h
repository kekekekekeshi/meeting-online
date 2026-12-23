// client/media/audio_playback.h
// 多路语音混音播放：每路远端流一个播放缓冲（RingBuffer），
// 输出回调把所有源的下一批采样累加并软限幅后写到扬声器。
#pragma once

#include <SDL.h>

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "common/ring_buffer.h"

namespace mmedia {

class AudioPlayback {
public:
  AudioPlayback() = default;
  ~AudioPlayback();

  bool start(int rate = 48000, int deviceIndex = -1);
  void stop();

  // 确保某远端源存在并返回其播放缓冲（解码线程向其写入 PCM）。
  RingBuffer<int16_t>* source(const std::string& id);
  void removeSource(const std::string& id);
  int rate() const { return wantRate_; }

private:
  struct Source {
    RingBuffer<int16_t> buf{48000};  // 约 1 秒
  };
  static void sdlCallback(void* ud, Uint8* stream, int len);

  std::mutex mu_;
  std::map<std::string, Source> sources_;
  std::vector<int16_t> scratch_;
  SDL_AudioDeviceID dev_ = 0;
  int wantRate_ = 48000;
  bool started_ = false;
};

}  // namespace mmedia
