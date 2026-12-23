// client/media/audio_capture.h
// 麦克风采集：SDL 音频输入 -> 48kHz 单声道 int16 环形缓冲。
#pragma once

#include <SDL.h>

#include "common/ring_buffer.h"

namespace mmedia {

class AudioCapture {
public:
  AudioCapture() = default;
  ~AudioCapture();

  // 打开默认（deviceIndex<0）或指定麦克风，请求 48k 单声道 s16。
  // 若设备实际采样率不是 48k，则在回调内做线性重采样到 48k。
  bool start(int deviceIndex = -1, int wantRate = 48000);
  void stop();

  RingBuffer<int16_t>& buffer() { return buf_; }  // 48k 单声道
  bool active() const { return started_; }

private:
  static void sdlCallback(void* ud, Uint8* stream, int len);

  RingBuffer<int16_t> buf_{48000 * 3};  // 3 秒
  SDL_AudioDeviceID dev_ = 0;
  int deviceRate_ = 48000;  // 设备实际采样率
  int wantRate_ = 48000;
  bool started_ = false;
};

}  // namespace mmedia
