// client/media/video_codec.h
// H.264 编解码封装（经 FFmpeg AVCodec API，编码器用 libx264）。
#pragma once

#include "common/ffmpeg_inc.h"  // FFmpeg 头（extern "C" 包裹）

namespace mmedia {

// 编码器：送入 yuv420p AVFrame，产出 annex-b 访问单元 AVPacket。
class VideoEncoder {
public:
  VideoEncoder() = default;
  ~VideoEncoder();
  bool init(int width, int height, int fps, int bitrate);
  // 送入一帧（内部自增时间戳）。
  void sendFrame(const AVFrame* frame);
  // 取一个访问单元；true=有输出（*out 有效）。
  bool receivePacket(AVPacket* out);

private:
  AVCodecContext* enc_ = nullptr;
  uint64_t ts_ = 0;
};

// 解码器：送入 annex-b 访问单元 AVPacket，产出 yuv420p AVFrame。
class VideoDecoder {
public:
  VideoDecoder() = default;
  ~VideoDecoder();
  bool init();
  void sendPacket(const AVPacket* pkt);
  // 取最近一帧（调用方负责 av_frame_unref/引用）；无帧返回 nullptr。
  AVFrame* receiveFrame();

private:
  AVCodecContext* dec_ = nullptr;
};

}  // namespace mmedia
