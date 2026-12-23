// client/media/audio_jitter.cpp
#include "client/media/audio_jitter.h"

namespace mmedia {

int AudioJitterBuffer::totalFrames() const {
  int t = 0;
  for (const auto& f : q_) t += static_cast<int>(f.pcm.size());
  return t;
}

void AudioJitterBuffer::push(uint32_t rtpTs, const int16_t* pcm, int frames) {
  if (frames <= 0 || !pcm) return;
  std::lock_guard<std::mutex> lk(mu_);
  // 已起播且该帧晚于播放位置 → 迟到，丢弃（无法再插入）。
  if (started_ && rtpTs < nextTs_) return;

  Frame fr;
  fr.ts = rtpTs;
  fr.pcm.assign(pcm, pcm + frames);

  // 按 ts 升序插入；若已有相同 ts 的帧则替换（去重）。
  auto it = q_.begin();
  while (it != q_.end() && it->ts < rtpTs) ++it;
  if (it != q_.end() && it->ts == rtpTs) {
    *it = fr;
  } else {
    q_.insert(it, std::move(fr));
  }
  // 上限保护：缓存过深时丢弃最旧（未起播前丢弃最早帧）。
  while (totalFrames() > maxFrames_ && q_.size() > 1) q_.pop_front();

  // 首次起播：缓冲达到目标深度后，从最早帧开始。
  if (!started_ && totalFrames() >= minFrames_) {
    started_ = true;
    nextTs_ = q_.front().ts;
  }
}

int AudioJitterBuffer::pop(int16_t* out, int maxFrames) {
  if (out == nullptr || maxFrames <= 0) return 0;
  std::lock_guard<std::mutex> lk(mu_);
  if (!started_) return 0;  // 仍在填充初始缓冲
  int written = 0;
  while (written < maxFrames && !q_.empty()) {
    const Frame& front = q_.front();
    // 间隙：front.ts 落后于 nextTs_（丢包）→ 用静音补齐（限制在 kMaxGap 内），再对齐。
    if (front.ts > nextTs_) {
      int gap = static_cast<int>(front.ts - nextTs_);
      if (gap > kMaxGap) {
        // 大间隙：直接跳到下一帧（避免长时间静音拖住）。
        nextTs_ = front.ts;
        continue;
      }
      while (written < maxFrames && gap > 0) {
        int take = gap < (maxFrames - written) ? gap : (maxFrames - written);
        for (int i = 0; i < take; ++i) out[written++] = 0;
        nextTs_ += static_cast<uint32_t>(take);
        gap -= take;
      }
      continue;
    }
    // front.ts == nextTs_：交付该帧采样。
    int remain = static_cast<int>(front.pcm.size());
    const int16_t* p = front.pcm.data();
    int delivered = 0;
    while (remain > 0 && written < maxFrames) {
      int take = remain < (maxFrames - written) ? remain : (maxFrames - written);
      for (int i = 0; i < take; ++i) out[written++] = p[delivered + i];
      remain -= take;
      delivered += take;
      nextTs_ += static_cast<uint32_t>(take);
    }
    if (remain == 0) q_.pop_front();  // 整帧交付完，弹出
    // 若还有 maxFrames 之外未交付完（remain>0 因 maxFrames 用尽），保留该帧待下次。
  }
  return written;
}

void AudioJitterBuffer::clear() {
  std::lock_guard<std::mutex> lk(mu_);
  q_.clear();
  started_ = false;
  nextTs_ = 0;
}

int AudioJitterBuffer::bufferedFrames() const {
  std::lock_guard<std::mutex> lk(mu_);
  return totalFrames();
}

}  // namespace mmedia
