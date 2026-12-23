// client/media/media_client.h
// 媒体客户端：单一 UDP socket（上行发 RTP 到 SFU 上行端口，下行收 SFU 扇出的流）
// + 音频(采集/编码/发送 + 接收/解码/混音) + 视频(采集/编码/发送 + 接收/重组/解码)。
#pragma once

#include <atomic>
#include <map>
#include <memory>  // shared_ptr（videoSources_ 用，防止 use-after-free）
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "client/media/audio_capture.h"
#include "client/media/audio_playback.h"
#include "client/media/opus_stream.h"
#include "client/media/test_pattern.h"
#include "client/media/video_capture.h"
#include "client/media/video_codec.h"
#include "common/h264_rtp.h"
#include "common/protocol.h"

namespace mmedia {

class MediaClient {
public:
  MediaClient() = default;
  ~MediaClient();

  // 启动媒体。serverMediaIp/uplinkPort 来自 hello-ack；本端 SSRC 由信令层生成并上送。
  // camDevice: 相机设备(mac "0" / linux "/dev/video0" / win dshow 名)。
  // forceTestPattern: 为 true 时跳过相机、直接用测试图案（用于无相机环境验证链路）。
  bool start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
             uint32_t videoSsrc, const std::string& camDevice = "0",
             bool forceTestPattern = false);
  void stop();

  // 信令层告知某成员的媒体 SSRC（用于把下行流按 SSRC 归属到该成员）。
  void setSource(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc);
  void removeSource(const std::string& userId);

  void setMuted(bool muted);
  void setCamOff(bool off);
  AudioCapture& capture() { return audioCap_; }
  AudioPlayback& playback() { return playback_; }
  bool active() const { return running_.load(); }

  // 统计（供联调/测试）。
  long long sentAudioPackets() const { return sentAudioPackets_.load(); }
  long long rxAudioFrames() const { return rxAudioFrames_.load(); }
  long long sentVideoPackets() const { return sentVideoPackets_.load(); }
  long long rxVideoFrames() const { return rxVideoFrames_.load(); }

  // 取某成员最新视频帧（yuv420p 平面指针，供 SDL_UpdateYUVTexture 直显）。
  // 返回 true 表示有帧。指针在下次该帧更新前有效。
  bool latestVideo(const std::string& userId, const uint8_t*& y, const uint8_t*& u,
                   const uint8_t*& v, int& yPitch, int& uPitch, int& vPitch, int& w, int& h);

  // 喂入一个下行 RTP 包做解码（音频/视频）。媒体接收线程（直连模式）或
  // ICE agent 的 TURN 接收线程（TURN 模式）调用；下行只走其中一路，互斥。
  void feedDownlink(const uint8_t* data, std::size_t len);

private:
  struct VideoSource {
    VideoSource() { latest = av_frame_alloc(); }  // 必须分配，否则 move_ref 到空指针会段错误
    ~VideoSource() {
      if (latest) {
        av_frame_unref(latest);
        av_frame_free(&latest);
      }
    }
    VideoSource(const VideoSource&) = delete;
    VideoSource& operator=(const VideoSource&) = delete;
    VideoDecoder dec;
    mh264::Reassembler reasm;
    AVFrame* latest = nullptr;  // 最新解码帧（本对象持有；构造时 av_frame_alloc）
    bool decInited = false;
    bool gotKey = false;  // 是否已收到首个 IDR（晚加入者此前 P 帧不送解码器）
  };

  void senderAudioLoop();
  void senderVideoLoop();
  void receiverLoop();

  mnet::sock_t sock_ = mnet::invalid_sock();
  std::string uplinkIp_;
  int uplinkPort_ = 0;
  uint32_t myAudioSsrc_ = 0, myVideoSsrc_ = 0;
  std::atomic<bool> running_{false};
  std::atomic<bool> muted_{false};
  std::atomic<bool> camOff_{false};

  std::thread sendAudioThread_, sendVideoThread_, recvThread_;
  AudioCapture audioCap_;
  AudioPlayback playback_;
  OpusStream audioEnc_, audioDec_;
  VideoCapture videoCap_;
  TestPatternSource testPat_;
  IVideoSource* videoSrc_ = nullptr;  // 指向相机或测试图案（start 时确定）
  VideoEncoder videoEnc_;
  bool videoEncOk_ = false;
  int videoW_ = 640, videoH_ = 480, videoFps_ = 15;  // 640x480 为常见相机支持分辨率

  std::mutex ssrcMu_;
  std::map<uint32_t, std::string> audioSsrcToUser_;
  // 用 shared_ptr：接收线程持有副本，即使信令线程 erase，对象仍存活，避免 use-after-free。
  std::map<uint32_t, std::shared_ptr<VideoSource>> videoSources_;  // by ssrc
  std::map<std::string, uint32_t> userVideoSsrc_;

  uint16_t audioSeq_ = 0, videoSeq_ = 0;
  uint32_t audioTs_ = 0, videoTs_ = 0;
  std::atomic<long long> sentAudioPackets_{0};
  std::atomic<long long> rxAudioFrames_{0};
  std::atomic<long long> sentVideoPackets_{0};
  std::atomic<long long> rxVideoFrames_{0};
  std::atomic<long long> rxVideoPkts_{0};      // 收到的 PT96 包
  std::atomic<long long> rxVideoUnknownSsrc_{0};  // SSRC 未知
  std::atomic<long long> rxVideoAUnits_{0};      // 重组出的访问单元
  uint8_t rxbuf_[2048];
};

}  // namespace mmedia
