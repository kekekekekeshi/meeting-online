// client/media/media_client.h
// 媒体客户端：单一 UDP socket（上行发 RTP 到 SFU 上行端口，下行收 SFU 扇出的流）
// + 音频采集/编码/发送 + 接收/解码/混音。Phase 2 仅音频；Phase 3 在此基础上加视频。
#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>

#include "client/media/audio_capture.h"
#include "client/media/audio_playback.h"
#include "client/media/opus_stream.h"
#include "common/protocol.h"

namespace mmedia {

class MediaClient {
public:
  MediaClient() = default;
  ~MediaClient();

  // 启动媒体。serverMediaIp/uplinkPort 来自 hello-ack；本端 SSRC 由信令层生成并上送。
  bool start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
             uint32_t videoSsrc);
  void stop();

  // 信令层告知某成员的媒体 SSRC（用于把下行流按 SSRC 归属到该成员）。
  void setSource(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc);
  void removeSource(const std::string& userId);

  void setMuted(bool muted);
  AudioCapture& capture() { return capture_; }
  AudioPlayback& playback() { return playback_; }
  bool active() const { return running_.load(); }
  // 统计（供联调/测试）。
  long long sentPackets() const { return sentPackets_.load(); }
  long long rxDecodedFrames() const { return rxDecodedFrames_.load(); }

private:
  void senderLoop();
  void receiverLoop();

  mnet::sock_t sock_ = mnet::invalid_sock();
  std::string uplinkIp_;
  int uplinkPort_ = 0;
  uint32_t myAudioSsrc_ = 0, myVideoSsrc_ = 0;
  std::atomic<bool> running_{false};
  std::atomic<bool> muted_{false};

  std::thread sendThread_, recvThread_;
  AudioCapture capture_;
  AudioPlayback playback_;
  OpusStream encoder_, decoder_;

  std::mutex ssrcMu_;
  std::map<uint32_t, std::string> audioSsrcToUser_;
  std::map<uint32_t, std::string> videoSsrcToUser_;

  uint16_t audioSeq_ = 0;
  uint32_t audioTs_ = 0;
  std::atomic<long long> sentPackets_{0};
  std::atomic<long long> rxDecodedFrames_{0};
  uint8_t rxbuf_[2048];
};

}  // namespace mmedia
