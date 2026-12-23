// client/media/video_source.h
// 视频源统一接口：相机(VideoCapture)与测试图案(TestPatternSource)都实现它，
// 便于在无相机环境下用测试图案验证完整视频链路（编码→SFU→解码）。
#pragma once

#include "common/ffmpeg_inc.h"

#include <string>

namespace mmedia {

struct IVideoSource {
  virtual ~IVideoSource() = default;
  // 打开视频源。device 对相机有意义，对测试图案忽略。
  virtual bool start(const std::string& device, int width, int height, int fps) = 0;
  // 产出一帧 yuv420p（尺寸==start 的 width x height）到 out。false=出错。
  virtual bool readFrame(AVFrame* out) = 0;
  virtual bool active() const = 0;
  virtual void stop() = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
};

}  // namespace mmedia
