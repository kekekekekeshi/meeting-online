// client/media/test_pattern.h
// 合成测试图案视频源：程序化生成 yuv420p 帧（移动图案，帧帧不同），
// 用于在无相机环境下验证完整视频链路（编码→SFU→解码）。
#pragma once

#include "client/media/video_source.h"

namespace mmedia {

class TestPatternSource : public IVideoSource {
public:
  TestPatternSource() = default;
  ~TestPatternSource() override;

  bool start(const std::string& /*device*/, int width, int height, int fps) override;
  bool readFrame(AVFrame* out) override;
  bool active() const override { return active_; }
  void stop() override;
  int width() const override { return width_; }
  int height() const override { return height_; }

private:
  AVFrame* frame_ = nullptr;  // 内部帧（持有缓冲）
  int width_ = 0, height_ = 0, fps_ = 0;
  unsigned frameNo_ = 0;
  bool active_ = false;
};

}  // namespace mmedia
