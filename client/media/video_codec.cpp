// client/media/video_codec.cpp
#include "client/media/video_codec.h"

#include <cstdio>

namespace mmedia {

// ---------------------------------------------------------------------------
// VideoEncoder
// ---------------------------------------------------------------------------
VideoEncoder::~VideoEncoder() {
  std::lock_guard<std::mutex> lk(mu_);
  if (enc_) avcodec_free_context(&enc_);
}

bool VideoEncoder::init(int width, int height, int fps, int bitrate) {
  std::lock_guard<std::mutex> lk(mu_);
  width_ = width;
  height_ = height;
  fps_ = fps;
  bitrate_ = bitrate;
  configured_ = true;
  return openInternal();
}

bool VideoEncoder::openInternal() {  // 调用方需持有 mu_
  if (!configured_) return false;
  if (enc_) {
    avcodec_free_context(&enc_);
    enc_ = nullptr;
  }
  const AVCodec* codec = avcodec_find_encoder_by_name("libx264");
  if (!codec) codec = avcodec_find_encoder(AV_CODEC_ID_H264);
  if (!codec) {
    std::fprintf(stderr, "[video] no H.264 encoder found\n");
    return false;
  }
  enc_ = avcodec_alloc_context3(codec);
  if (!enc_) return false;
  enc_->width = width_;
  enc_->height = height_;
  enc_->pix_fmt = AV_PIX_FMT_YUV420P;
  enc_->time_base = (AVRational){1, fps_};
  enc_->framerate = (AVRational){fps_, 1};
  enc_->bit_rate = bitrate_;
  enc_->gop_size = fps_ * 2;  // 2 秒一个关键帧
  enc_->max_b_frames = 0;

  AVDictionary* opts = nullptr;
  av_dict_set(&opts, "profile", "baseline", 0);
  av_dict_set(&opts, "tune", "zerolatency", 0);
  av_dict_set(&opts, "preset", "ultrafast", 0);
  // repeat-headers=1: 每个 IDR 前重复 SPS/PPS，便于中途加入/重同步的客户端解码
  av_dict_set(&opts, "x264-params", "keyint=30:min-keyint=30:scenecut=0:repeat-headers=1", 0);
  const int r = avcodec_open2(enc_, codec, &opts);
  if (opts) av_dict_free(&opts);
  if (r < 0) {
    std::fprintf(stderr, "[video] encoder open failed: %d\n", r);
    avcodec_free_context(&enc_);
    enc_ = nullptr;
    return false;
  }
  return true;
}

void VideoEncoder::sendFrame(const AVFrame* frame) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!enc_ || !frame) return;
  AVFrame* f = av_frame_clone(frame);
  if (!f) return;
  f->pts = ts_++;
  int r = avcodec_send_frame(enc_, f);
  if (r < 0 && r != EAGAIN && r != EBUSY)
    std::fprintf(stderr, "[video] send_frame: %d\n", r);
  av_frame_free(&f);
}

bool VideoEncoder::receivePacket(AVPacket* out) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!enc_ || !out) return false;
  int r = avcodec_receive_packet(enc_, out);
  if (r == 0) return true;
  return false;  // EAGAIN/EINVAL
}

void VideoEncoder::forceKeyframe() {
  std::lock_guard<std::mutex> lk(mu_);
  // 重开编码器 → 下一帧即 IDR（带 SPS/PPS）。用于响应 PLI。
  openInternal();
}

void VideoEncoder::setBitrate(int bps) {
  std::lock_guard<std::mutex> lk(mu_);
  if (!configured_ || bps <= 0) return;
  bitrate_ = bps;
  openInternal();  // 重开使新码率生效（下一帧为 IDR）
}

// ---------------------------------------------------------------------------
// VideoDecoder
// ---------------------------------------------------------------------------
VideoDecoder::~VideoDecoder() {
  if (dec_) avcodec_free_context(&dec_);
}

bool VideoDecoder::init() {
  const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_H264);
  if (!codec) {
    std::fprintf(stderr, "[video] no H.264 decoder found\n");
    return false;
  }
  dec_ = avcodec_alloc_context3(codec);
  if (!dec_) return false;
  const int r = avcodec_open2(dec_, codec, nullptr);
  if (r < 0) {
    std::fprintf(stderr, "[video] decoder open failed: %d\n", r);
    return false;
  }
  return true;
}

void VideoDecoder::sendPacket(const AVPacket* pkt) {
  if (!dec_ || !pkt) return;
  const int r = avcodec_send_packet(dec_, pkt);
  if (r < 0 && r != EAGAIN && r != EBUSY)
    std::fprintf(stderr, "[video] send_packet: %d\n", r);
}

AVFrame* VideoDecoder::receiveFrame() {
  if (!dec_) return nullptr;
  static thread_local AVFrame* frame = av_frame_alloc();
  if (!frame) return nullptr;
  const int r = avcodec_receive_frame(dec_, frame);
  if (r == 0) {
    // 统一转为 yuv420p 由调用方处理；这里直接返回（baseline 通常为 yuv420p）
    return frame;
  }
  return nullptr;
}

}  // namespace mmedia
