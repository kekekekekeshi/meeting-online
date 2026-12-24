// client/media/audio_playback.cpp
#include "client/media/audio_playback.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "common/audio_mix.h"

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
    // 从抖动缓冲按时间戳顺序取帧（吸收乱序/抖动），再软限幅混音
    const int got = kv.second.jb.pop(self->scratch_.data(), n);
    for (int i = 0; i < got; ++i) {
      out[i] = mmedia::softLimit(static_cast<int32_t>(out[i]) + self->scratch_[i]);
    }
  }
  // 诊断统计（音频线程写，主线程读）
  self->cbCount_.fetch_add(1, std::memory_order_relaxed);
  self->samplesOut_.fetch_add(n, std::memory_order_relaxed);
  long long nz = 0;
  for (int i = 0; i < n; ++i)
    if (out[i] != 0) ++nz;
  self->nonZeroOut_.fetch_add(nz, std::memory_order_relaxed);
}

AudioJitterBuffer* AudioPlayback::source(const std::string& id) {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = sources_.find(id);
  if (it == sources_.end()) it = sources_.try_emplace(id).first;  // 原地默认构造
  return &it->second.jb;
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
  const char* driver = SDL_GetCurrentAudioDriver();
  std::printf("[audio] playback ok, driver=%s rate=%d fmt=%d ch=%d\n",
              driver ? driver : "?", have.freq, (int)have.format, have.channels);
  if (driver && std::strcmp(driver, "dummy") == 0)
    std::fprintf(stderr,
                 "[audio] 警告: 音频输出落在 SDL dummy 驱动（本机没有可用声卡/音频服务），不会听到任何声音！\n"
                 "        Linux 排查: 1) PulseAudio/PipeWire 是否在运行 (pulseaudio --check / pactl info)\n"
                 "                   2) 虚拟机是否映射了声卡；SSH 裸终端无本地音频属正常现象\n");
  if (have.format != AUDIO_S16SYS || have.channels != 1)
    std::fprintf(stderr,
                 "[audio] 输出格式与预期不符(fmt=%d ch=%d, 期望 s16 单声道)，回调按 s16 解释，可能无声或爆音\n",
                 (int)have.format, have.channels);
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
