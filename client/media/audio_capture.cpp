// client/media/audio_capture.cpp
#include "client/media/audio_capture.h"

#include <cstdio>

namespace mmedia {

AudioCapture::~AudioCapture() { stop(); }

void AudioCapture::sdlCallback(void* ud, Uint8* stream, int len) {
  auto* self = static_cast<AudioCapture*>(ud);
  const int16_t* in = reinterpret_cast<const int16_t*>(stream);
  const int n = len / 2;
  if (self->deviceRate_ == self->wantRate_) {
    self->buf_.write(in, n);
    return;
  }
  // 线性重采样 deviceRate_ -> wantRate_
  const double ratio = static_cast<double>(self->wantRate_) / self->deviceRate_;
  int outCount = static_cast<int>(n * ratio);
  if (outCount <= 0) return;
  int16_t tmp[4096];
  if (outCount > 4096) outCount = 4096;
  for (int i = 0; i < outCount; ++i) {
    double pos = i / ratio;
    int i0 = static_cast<int>(pos);
    int i1 = i0 + 1;
    if (i0 >= n) i0 = n - 1;
    if (i1 >= n) i1 = n - 1;
    double f = pos - i0;
    tmp[i] = static_cast<int16_t>(in[i0] * (1.0 - f) + in[i1] * f);
  }
  self->buf_.write(tmp, outCount);
}

bool AudioCapture::start(int deviceIndex, int wantRate) {
  if (started_) return true;
  wantRate_ = wantRate;
  SDL_AudioSpec want{}, have{};
  want.freq = wantRate;
  want.format = AUDIO_S16SYS;
  want.channels = 1;
  want.callback = sdlCallback;
  want.userdata = this;
  dev_ = SDL_OpenAudioDevice(nullptr, 1, &want, &have, SDL_AUDIO_ALLOW_ANY_CHANGE);  // 默认麦克风
  if (!dev_) {
    std::fprintf(stderr, "[audio] open input failed: %s\n", SDL_GetError());
    return false;
  }
  deviceRate_ = have.freq;
  if (have.format != AUDIO_S16SYS || have.channels != 1) {
    std::fprintf(stderr, "[audio] 输入格式与预期不符(fmt=%d ch=%d)，可能影响音质\n", have.format,
                 have.channels);
  }
  SDL_PauseAudioDevice(dev_, 0);
  started_ = true;
  std::printf("[audio] capture ok, deviceRate=%d want=%d\n", deviceRate_, wantRate);
  return true;
}

void AudioCapture::stop() {
  if (!started_) return;
  SDL_PauseAudioDevice(dev_, 1);
  SDL_CloseAudioDevice(dev_);
  dev_ = 0;
  started_ = false;
  buf_.clear();
}

}  // namespace mmedia
