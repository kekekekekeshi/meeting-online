// client/media/video_capture.h
// 相机采集（FFmpeg avdevice）：macOS=avfoundation / Linux=v4l2 / Windows=dshow。
// 输出统一的 yuv420p 帧（内部解码 + swscale 转换到目标分辨率）。
#pragma once

#include "client/media/video_source.h"
#include "common/ffmpeg_inc.h"  // FFmpeg 头（extern "C" 包裹）

#include <string>

namespace mmedia {

class VideoCapture : public IVideoSource {
public:
  VideoCapture() = default;
  ~VideoCapture() override;

  // 打开相机。device: mac="0"(设备序号) / linux="/dev/video0" / win=dshow 名。
  bool start(const std::string& device, int width, int height, int fps) override;
  void stop() override;
  // 读取下一帧到 out（out 须为 yuv420p 且尺寸==width_ x height_）。false=出错。
  bool readFrame(AVFrame* out) override;
  int width() const override { return width_; }
  int height() const override { return height_; }
  bool active() const override { return active_; }

private:
  AVFormatContext* ifmt_ = nullptr;
  int videoStream_ = -1;
  AVCodecContext* dec_ = nullptr;
  AVFrame* srcFrame_ = nullptr;  // 解码/原始帧（临时）
  AVFrame* convFrame_ = nullptr; // swscale 输出（yuv420p 目标尺寸）
  struct SwsContext* sws_ = nullptr;
  int swsSrcFmt_ = -1;
  int swsSrcW_ = 0;
  int width_ = 0, height_ = 0, fps_ = 0;
  int srcW_ = 0, srcH_ = 0, srcFmt_ = AV_PIX_FMT_YUV420P;
  bool active_ = false;
};

}  // namespace mmedia
