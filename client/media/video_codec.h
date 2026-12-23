// client/media/video_codec.h
// H.264 编解码封装（经 FFmpeg AVCodec API，编码器用 libx264）。
#pragma once

#include <mutex>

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
  // 强制下一个输出为关键帧（IDR）：重开编码器，下一帧即带 SPS/PPS 的 IDR（repeat-headers=1）。
  // 用于响应 PLI（接收端丢包时请求）。RTP 时间戳/序号由调用方保持连续，不在此重置。
  void forceKeyframe();
  // 调整码率（自动码率）：重开编码器使新码率生效（下一帧为 IDR）。
  void setBitrate(int bps);
  bool isOpen() const { return enc_ != nullptr; }

private:
  bool openInternal();  // 用已保存参数（含 x264-params）打开编码器（需持有 mu_）
  AVCodecContext* enc_ = nullptr;
  uint64_t ts_ = 0;
  int width_ = 0, height_ = 0, fps_ = 0, bitrate_ = 0;
  bool configured_ = false;
  mutable std::mutex mu_;  // 保护 enc_（发送线程 sendFrame/receivePacket 与信令线程 forceKeyframe 并发）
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
