// client/media/audio_playback.cpp
#include "client/media/audio_playback.h"

#include <cstdio>
#include <cstdlib>

namespace mmedia {

AudioPlayback::~AudioPlayback() { stop(); }

void AudioPlayback::sdlCallback(void* ud, Uint8* stream, int len) {
  auto* self = static_cast<AudioPlayback*>(ud);
  const int n = len / 2;
  int16_t* out = reinterpret_cast<int16_t*>(stream);
  if (static_cast<int>(self->scratch_.size()) < n) self->scratch_.resize(n);
  std::lock_guard<std::mutex> lk(self->mu_);
  for (int i = 0; i < n; ++i) out[i] = 0;
  for (auto& kv : self->sources_) {
    const int got = static_cast<int>(kv.second.buf.read(self->scratch_.data(), n));
    for (int i = 0; i < got; ++i) {
      int32_t s = static_cast<int32_t>(out[i]) + self->scratch_[i];
      if (s > 32767)
        s = 32767;
      else if (s < -32768)
        s = -32768;
      out[i] = static_cast<int16_t>(s);
    }
  }
}

RingBuffer<int16_t>* AudioPlayback::source(const std::string& id) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = sources_.find(id);
  if (it == sources_.end()) it = sources_.try_emplace(id).first;  // 原地默认构造
  return &it->second.buf;
}

void AudioPlayback::removeSource(const std::string& id) {
  std::lock_guard<std::mutex> lk(mu_);
  sources_.erase(id);
}

bool AudioPlayback::start(int rate, int deviceIndex) {
  if (started_) return true;
  wantRate_ = rate;
  SDL_AudioSpec want{}, have{};
  want.freq = rate;
  want.format = AUDIO_S16SYS;
  want.channels = 1;
  want.callback = sdlCallback;
  want.userdata = this;
  dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_ANY_CHANGE);  // 默认扬声器
  if (!dev_) {
    std::fprintf(stderr, "[audio] open output failed: %s\n", SDL_GetError());
    return false;
  }
  SDL_PauseAudioDevice(dev_, 0);
  started_ = true;
  std::printf("[audio] playback ok, rate=%d\n", have.freq);
  return true;
}

void AudioPlayback::stop() {
  if (!started_) return;
  SDL_PauseAudioDevice(dev_, 1);
  SDL_CloseAudioDevice(dev_);
  dev_ = 0;
  started_ = false;
}

}  // namespace mmedia
