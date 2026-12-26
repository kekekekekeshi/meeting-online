// client/media/media_client.h
// 媒体客户端：单一 UDP socket（上行发 RTP 到 SFU 上行端口，下行收 SFU 扇出的流）
// + 音频(采集/编码/发送 + 接收/解码/混音) + 视频(采集/编码/发送 + 接收/重组/解码)。
#pragma once

#include <atomic>
#include <functional>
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
  // videoMode: "off"（默认，纯语音优先：不开相机不发视频）/ "camera"（开相机，失败则
  //            testPatternOnCamFail? 测试图案 : 保持无视频）/ "testpattern"（强制测试图案）。
  bool start(const std::string& serverMediaIp, int uplinkPort, uint32_t audioSsrc,
             uint32_t videoSsrc, const std::string& camDevice = "0",
             const std::string& videoMode = "off", bool testPatternOnCamFail = false);
  void stop();

  // 信令层告知某成员的媒体 SSRC（用于把下行流按 SSRC 归属到该成员）。
  void setSource(const std::string& userId, uint32_t audioSsrc, uint32_t videoSsrc);
  void removeSource(const std::string& userId);

  void setMuted(bool muted);
  // 运行时开关摄像头（语音优先：默认关，用户主动开启；无相机时仅提示、视频保持关）。
  void setCamOn(bool on);

  // Phase 5 弱网（PLI）：
  //  发送端：响应 PLI，强制下一个视频帧为关键帧（IDR）。
  void requestKeyframe();
  //  接收端：注册 PLI 回调（检测到某发送端视频丢包时以该 userId 触发，上层据此发 pli 信令）。
  void setPliCallback(std::function<void(const std::string& userId)> cb) { pliCb_ = std::move(cb); }

  // Phase 5 体验：本端最新音频电平（0-1000，捕获 RMS）。上层周期上送 speaker-level 供活跃说话人标识。
  int audioLevel() const { return audioLevel_.load(); }

  // Phase 5 体验：视频码率控制（自动码率）。
  void setVideoBitrate(int bps);  // 设定码率（夹到 [minBps,maxBps]）
  int videoBitrate() const { return videoBitrate_.load(); }
  // 按容量比（0..1，如可用带宽/RTT 估计）在 [minBps,maxBps] 间粗调码率。
  void autoAdjustVideoBitrate(double capacityRatio);
  // Phase 5 体验：设备热插拔。相机连续读帧失败→判定断开、降级测试图案并周期重探；
  // 麦克风缓冲持续为空→判定断开、周期重连。事件经回调上报（在媒体线程触发）。
  void setDeviceCallback(std::function<void(const std::string& info)> cb) {
    deviceCb_ = std::move(cb);
  }
  // 当前视频源："camera" / "testpattern" / "off"。
  std::string videoSourceDesc() const {
    const IVideoSource* s = videoSrc_.load();
    if (!s) return "off";
    if (s == &videoCap_) return "camera";
    return "testpattern";
  }
  AudioCapture& capture() { return audioCap_; }
  AudioPlayback& playback() { return playback_; }
  bool active() const { return running_.load(); }

  // 统计（供联调/测试）。
  long long sentAudioPackets() const { return sentAudioPackets_.load(); }
  long long rxAudioFrames() const { return rxAudioFrames_.load(); }
  // 播放侧诊断（回调活动/实际写出/非零采样），用于排查“收得到但听不到”。
  long long playCallbacks() const { return playback_.callbacks(); }
  long long playSamples() const { return playback_.samplesOut(); }
  long long playSamplesNonZero() const { return playback_.samplesNonZero(); }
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
  void deviceNotify(const std::string& info);  // 打印 + 触发设备热插拔回调
  bool tryOpenCamera();  // 内部加 camMu_；成功返回 true

  mnet::sock_t sock_ = mnet::invalid_sock();
  std::string uplinkIp_;
  int uplinkPort_ = 0;
  uint32_t myAudioSsrc_ = 0, myVideoSsrc_ = 0;
  std::atomic<bool> running_{false};
  std::atomic<bool> muted_{false};
  bool cameraWanted_ = false;       // 用户是否希望开启摄像头（GUI 默认 false，语音优先）
  bool testPatternOnCamFail_ = false;  // 相机打开失败时是否回退测试图案（av-cli 联调用）
  std::mutex camMu_;                // 保护 videoCap_.start/stop（GUI 线程与视频线程都会开相机）

  std::thread sendAudioThread_, sendVideoThread_, recvThread_;
  AudioCapture audioCap_;
  AudioPlayback playback_;
  OpusStream audioEnc_, audioDec_;
  VideoCapture videoCap_;
  TestPatternSource testPat_;
  // 指向相机或测试图案（start 时确定；热插拔时视频线程原地切换，atomic 供 GUI 线程读取）
  std::atomic<IVideoSource*> videoSrc_{nullptr};
  VideoEncoder videoEnc_;
  bool videoEncOk_ = false;
  int videoW_ = 640, videoH_ = 480, videoFps_ = 15;  // 640x480 为常见相机支持分辨率

  std::mutex ssrcMu_;
  std::map<uint32_t, std::string> audioSsrcToUser_;
  // 用 shared_ptr：接收线程持有副本，即使信令线程 erase，对象仍存活，避免 use-after-free。
  std::map<uint32_t, std::shared_ptr<VideoSource>> videoSources_;  // by ssrc
  std::map<std::string, uint32_t> userVideoSsrc_;
  // Phase 5 弱网（PLI）：按视频 SSRC 跟踪 RTP 序号以检测丢包。
  std::map<uint32_t, uint16_t> lastVideoSeq_;
  std::map<uint32_t, bool> videoSeqInit_;
  std::map<uint32_t, long long> lastPliMs_;
  std::function<void(const std::string& userId)> pliCb_;

  uint16_t audioSeq_ = 0, videoSeq_ = 0;
  uint32_t audioTs_ = 0, videoTs_ = 0;
  std::atomic<long long> sentAudioPackets_{0};
  std::atomic<long long> rxAudioFrames_{0};
  std::atomic<long long> sentVideoPackets_{0};
  std::atomic<long long> rxVideoFrames_{0};
  std::atomic<long long> rxVideoPkts_{0};      // 收到的 PT96 包
  std::atomic<long long> rxVideoUnknownSsrc_{0};  // SSRC 未知
  std::atomic<long long> rxVideoAUnits_{0};      // 重组出的访问单元
  std::atomic<int> audioLevel_{0};               // Phase 5：本端音频电平（0-1000，捕获 RMS）
  std::atomic<int> videoBitrate_{500000};        // Phase 5：当前视频码率
  static constexpr int kMinVideoBps = 120000;
  static constexpr int kMaxVideoBps = 2000000;
  // Phase 5 体验：设备热插拔状态
  std::function<void(const std::string&)> deviceCb_;  // 设备事件回调（媒体线程触发）
  std::string camDevice_ = "0";       // start() 时的相机设备（热插拔重探用）
  bool forceTestPattern_ = false;     // start() 时强制测试图案（为 true 则不做相机重探）
  int camFailStreak_ = 0;             // 相机连续读帧失败次数（仅视频线程读写）
  long long lastCamRetryMs_ = 0;      // 上次相机重探时间（仅视频线程读写）
  long long micEmptySinceMs_ = 0;     // 麦克风缓冲开始持续为空的时间（仅音频线程读写）
  long long lastMicRetryMs_ = 0;      // 上次麦克风重连时间（仅音频线程读写）
  uint8_t rxbuf_[2048];
};

}  // namespace mmedia
