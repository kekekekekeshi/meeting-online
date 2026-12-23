// client/media/test_pattern.cpp
#include "client/media/test_pattern.h"

#include <cstdio>

namespace mmedia {

TestPatternSource::~TestPatternSource() { stop(); }

bool TestPatternSource::start(const std::string&, int width, int height, int fps) {
  width_ = width;
  height_ = height;
  fps_ = fps;
  frame_ = av_frame_alloc();
  if (!frame_) return false;
  frame_->format = AV_PIX_FMT_YUV420P;
  frame_->width = width_;
  frame_->height = height_;
  if (av_frame_get_buffer(frame_, 0) < 0) return false;
  active_ = true;
  std::printf("[video] test pattern source %dx%d@%d\n", width_, height_, fps_);
  return true;
}

void TestPatternSource::stop() {
  active_ = false;
  if (frame_) {
    av_frame_free(&frame_);
    frame_ = nullptr;
  }
}

bool TestPatternSource::readFrame(AVFrame* out) {
  if (!active_ || !frame_) return false;
  av_frame_unref(out);  // 清空调用方 frame，保证 av_frame_ref 安全
  // 移动对角渐变 + 明暗条，帧帧不同，便于确认视频在流动。
  const unsigned f = frameNo_++;
  uint8_t* Y = frame_->data[0];
  const int yp = frame_->linesize[0];
  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) {
      Y[y * yp + x] = static_cast<uint8_t>(((x + y + f) * 3) & 0xff);
    }
  }
  const int hw = (width_ + 1) / 2, hh = (height_ + 1) / 2;
  uint8_t* U = frame_->data[1];
  const int up = frame_->linesize[1];
  for (int y = 0; y < hh; ++y)
    for (int x = 0; x < hw; ++x)
      U[y * up + x] = static_cast<uint8_t>(128 + 40 * ((x + f) & 1));
  uint8_t* V = frame_->data[2];
  const int vp = frame_->linesize[2];
  for (int y = 0; y < hh; ++y)
    for (int x = 0; x < hw; ++x)
      V[y * vp + x] = static_cast<uint8_t>(128 + 40 * ((y + f) & 1));
  return av_frame_ref(out, frame_) == 0;
}

}  // namespace mmedia
