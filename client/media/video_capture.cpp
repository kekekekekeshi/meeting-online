// client/media/video_capture.cpp
#include "client/media/video_capture.h"

#include <cstdio>
#include <cstring>

namespace mmedia {

VideoCapture::~VideoCapture() { stop(); }

void VideoCapture::stop() {
  active_ = false;
  if (sws_) {
    sws_freeContext(sws_);
    sws_ = nullptr;
  }
  if (srcFrame_) {
    av_frame_free(&srcFrame_);
    srcFrame_ = nullptr;
  }
  if (convFrame_) {
    av_frame_free(&convFrame_);
    convFrame_ = nullptr;
  }
  if (dec_) {
    avcodec_free_context(&dec_);
    dec_ = nullptr;
  }
  if (ifmt_) {
    avformat_close_input(&ifmt_);
    ifmt_ = nullptr;
  }
}

bool VideoCapture::start(const std::string& device, int width, int height, int fps) {
  width_ = width;
  height_ = height;
  fps_ = fps;

  const char* inFmtName;
  std::string filename;
#ifdef PLATFORM_MACOS
  inFmtName = "avfoundation";
  filename = device + ":none";  // 视频设备, 无音频
#elif defined(PLATFORM_WINDOWS)
  inFmtName = "dshow";
  filename = "video=" + device;
#else
  inFmtName = "v4l2";
  filename = device;
#endif

  const AVInputFormat* inFmt = av_find_input_format(inFmtName);
  if (!inFmt) {
    std::fprintf(stderr, "[video] input format %s not found\n", inFmtName);
    return false;
  }
  AVDictionary* opts = nullptr;
  av_dict_set(&opts, "framerate", std::to_string(fps).c_str(), 0);
  av_dict_set(&opts, "video_size", (std::to_string(width) + "x" + std::to_string(height)).c_str(), 0);
  // 注: 不强制 pixel_format（avfoundation 无此选项, 且相机会提供原生格式, 由 swscale 转换）
  ifmt_ = nullptr;  // 交由 avformat_open_input 分配
  const int openR = avformat_open_input(&ifmt_, filename.c_str(), inFmt, &opts);
  if (opts) av_dict_free(&opts);
  if (openR < 0) {
    char eb[256] = {0};
    av_strerror(openR, eb, sizeof(eb));
    std::fprintf(stderr, "[video] open device '%s' failed: %s\n", filename.c_str(), eb);
    return false;
  }
  // 注：open 成功后的任一失败都须 stop() 收尾，释放 ifmt_（热插拔重探会反复走到这里）
  if (avformat_find_stream_info(ifmt_, nullptr) < 0) {
    std::fprintf(stderr, "[video] find_stream_info failed\n");
    stop();
    return false;
  }
  videoStream_ = av_find_best_stream(ifmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  if (videoStream_ < 0) {
    std::fprintf(stderr, "[video] no video stream\n");
    stop();
    return false;
  }
  const AVStream* st = ifmt_->streams[videoStream_];
  srcW_ = st->codecpar->width;
  srcH_ = st->codecpar->height;
  srcFmt_ = st->codecpar->format;  // 该版本字段名为 format（像素/采样格式）
  AVCodecID cid = st->codecpar->codec_id;

  const AVCodec* decCodec;
  if (cid != AV_CODEC_ID_NONE)
    decCodec = avcodec_find_decoder(cid);
  else
    decCodec = avcodec_find_decoder_by_name("rawvideo");
  if (!decCodec) {
    std::fprintf(stderr, "[video] no decoder for raw source\n");
    stop();
    return false;
  }
  dec_ = avcodec_alloc_context3(decCodec);
  if (!dec_) {
    stop();
    return false;
  }
  if (cid == AV_CODEC_ID_NONE) {
    dec_->pix_fmt = (AVPixelFormat)srcFmt_;
    dec_->width = srcW_;
    dec_->height = srcH_;
  }
  if (avcodec_open2(dec_, decCodec, nullptr) < 0) {
    std::fprintf(stderr, "[video] decoder open failed\n");
    stop();
    return false;
  }
  srcFrame_ = av_frame_alloc();
  convFrame_ = av_frame_alloc();
  if (!srcFrame_ || !convFrame_) {
    stop();
    return false;
  }
  convFrame_->width = width_;
  convFrame_->height = height_;
  convFrame_->format = AV_PIX_FMT_YUV420P;
  if (av_frame_get_buffer(convFrame_, 0) < 0) {
    stop();
    return false;
  }

  active_ = true;
  std::printf("[video] capture ok: %dx%d fmt=%d src=%dx%d@%d\n", width_, height_, srcFmt_, srcW_,
              srcH_, fps_);
  return true;
}

bool VideoCapture::readFrame(AVFrame* out) {
  if (!active_ || !ifmt_) return false;
  av_frame_unref(out);  // 清空调用方 frame，保证 av_frame_ref 安全
  AVPacket pkt{};
  while (true) {
    const int rr = av_read_frame(ifmt_, &pkt);
    if (rr < 0) {
      if (rr == AVERROR(EAGAIN)) continue;
      return false;
    }
    if (pkt.stream_index == videoStream_) break;
    av_packet_unref(&pkt);
  }
  const int sr = avcodec_send_packet(dec_, &pkt);
  av_packet_unref(&pkt);
  if (sr < 0 && sr != EAGAIN && sr != EBUSY) return false;
  const int fr = avcodec_receive_frame(dec_, srcFrame_);
  if (fr != 0) return false;

  // swscale 到目标 yuv420p（源尺寸/格式变化时重建）
  const bool needRebuild =
      !sws_ || swsSrcFmt_ != srcFrame_->format || convFrame_->width != width_ ||
      convFrame_->height != height_ ||
      (swsSrcW_ != srcFrame_->width && swsSrcW_ != 0);
  if (needRebuild) {
    if (sws_) sws_freeContext(sws_);
    av_frame_unref(convFrame_);
    convFrame_->width = width_;
    convFrame_->height = height_;
    convFrame_->format = AV_PIX_FMT_YUV420P;
    if (av_frame_get_buffer(convFrame_, 0) < 0) return false;
    sws_ = sws_getContext(srcFrame_->width, srcFrame_->height, (AVPixelFormat)srcFrame_->format,
                          width_, height_, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr, nullptr,
                          nullptr);
    if (!sws_) return false;
    swsSrcFmt_ = srcFrame_->format;
    swsSrcW_ = srcFrame_->width;
  }
  sws_scale(sws_, srcFrame_->data, srcFrame_->linesize, 0, srcFrame_->height,
            convFrame_->data, convFrame_->linesize);
  return av_frame_ref(out, convFrame_) == 0;  // 共享缓冲; 调用方用完即弃
}

}  // namespace mmedia
